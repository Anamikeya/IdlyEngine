# The Android game host (Milestone 8): a NativeActivity with no Java code that plays a packaged game.
#   libgame.so      the activity's library: the window, touch input, lifecycle, the renderer, the game
#   <name>_apk      the installable APK: the library, the game's pack and the renderer's materials (mobile), signed
#                   with a debug key made in the build folder
# The pack comes from the host (Windows) build's editor: engine_editor --package, as Package Project does.
include(GameEngineSceneRenderer)
gameengine_add_scene_renderer()

add_library(gameengine_native_app_glue STATIC "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_include_directories(gameengine_native_app_glue SYSTEM PUBLIC "${ANDROID_NDK}/sources/android/native_app_glue")
set_target_properties(gameengine_native_app_glue PROPERTIES FOLDER "ThirdParty")

add_library(engine_android_game SHARED
	src/android_main.cpp
	src/apk_files.cpp
	src/apk_files.h
	src/touch_input.cpp
	src/touch_input.h
)
target_link_libraries(engine_android_game PRIVATE engine_play_hud engine_desktop_renderer gameengine_native_app_glue
	android nativewindow log EGL GLESv3)
gameengine_target_defaults(engine_android_game)
# native_app_glue's entry point must survive the linker: nothing in the library calls it, Android does.
target_link_options(engine_android_game PRIVATE "-u" "ANativeActivity_onCreate" "-Wl,-z,max-page-size=16384")
set_target_properties(engine_android_game PROPERTIES OUTPUT_NAME game FOLDER "Engine")

# ---- The APK ---------------------------------------------------------------------------------------------------------
# gameengine_add_apk(<target> NAME <label> PACKAGE <java package> PROJECT <project folder>)
function(gameengine_add_apk target)
	cmake_parse_arguments(PARSE_ARGV 1 ARG "" "NAME;PACKAGE;PROJECT" "")
	set(_host_editor "${GAMEENGINE_HOST_BUILD_DIR}/bin/engine_editor.exe")
	set(_out "${CMAKE_BINARY_DIR}/apk/${target}")
	set(_pack_dir "${_out}/package")
	file(GLOB_RECURSE _project_files CONFIGURE_DEPENDS "${ARG_PROJECT}/*")
	get_target_property(_materials editor_materials ENGINE_MATERIAL_FILES)
	add_custom_command(OUTPUT "${_out}/assets/game/Game.pak"
		COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_pack_dir}"
		COMMAND "${_host_editor}" --package "${ARG_PROJECT}" "${_pack_dir}"
		COMMAND "${CMAKE_COMMAND}" "-DFOLDER=${_pack_dir}" "-DOUTPUT=${_out}/assets/game/Game.pak" -P "${CMAKE_CURRENT_SOURCE_DIR}/copy_pack.cmake"
		DEPENDS ${_project_files} "${_host_editor}" VERBATIM
		COMMENT "Packaging ${ARG_PROJECT} with the host editor")
	set(_material_copies)
	foreach(m IN LISTS _materials)
		get_filename_component(_name "${m}" NAME)
		add_custom_command(OUTPUT "${_out}/assets/materials/${_name}"
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${m}" "${_out}/assets/materials/${_name}"
			DEPENDS "${m}" editor_materials VERBATIM)
		list(APPEND _material_copies "${_out}/assets/materials/${_name}")
	endforeach()
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/AndroidManifest.xml.in" "${_out}/AndroidManifest.xml" @ONLY)
	set(_apk "${CMAKE_BINARY_DIR}/apk/${ARG_NAME}.apk")
	add_custom_command(OUTPUT "${_apk}"
		COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${GameEngine_SOURCE_DIR}/cmake/scripts/build_apk.ps1"
			-Sdk "${ANDROID_SDK_ROOT_FOR_APK}" -Platform "${ANDROID_APK_PLATFORM}" -Manifest "${_out}/AndroidManifest.xml"
			-Assets "${_out}/assets" -Library "$<TARGET_FILE:engine_android_game>" -Abi "${ANDROID_ABI}"
			-Keystore "${CMAKE_BINARY_DIR}/apk/debug.keystore" -Out "${_apk}"
		DEPENDS engine_android_game "$<TARGET_FILE:engine_android_game>" "${_out}/assets/game/Game.pak" ${_material_copies}
			"${_out}/AndroidManifest.xml" "${GameEngine_SOURCE_DIR}/cmake/scripts/build_apk.ps1" VERBATIM
		COMMENT "Building ${ARG_NAME}.apk")
	add_custom_target(${target} ALL DEPENDS "${_apk}")
endfunction()

# The SDK the NDK sits in, and the newest platform's android.jar to link the manifest against.
get_filename_component(ANDROID_SDK_ROOT_FOR_APK "${ANDROID_NDK}/../.." ABSOLUTE)
set(ANDROID_APK_PLATFORM "android-36" CACHE STRING "The Android platform whose android.jar the APK's manifest links against")

if(EXISTS "${GAMEENGINE_HOST_BUILD_DIR}/bin/engine_editor.exe")
	set(APK_LABEL "Physics Shooter")
	set(APK_PACKAGE "com.gameengine.physicsshooter")
	gameengine_add_apk(physics_shooter_apk NAME PhysicsShooter PACKAGE "${APK_PACKAGE}" PROJECT "${GameEngine_SOURCE_DIR}/Samples/PhysicsShooter")
else()
	message(STATUS "Engine/Android: no APK, as GAMEENGINE_HOST_BUILD_DIR has no engine_editor.exe to package the game with")
endif()
