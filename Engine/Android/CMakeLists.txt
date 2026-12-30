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

# What every game's activity shares: files out of the APK, and Android's touches to the fingers of engine::touch
# (sticks, drags and buttons; Milestone 11 moved the tracking into Engine/Gameplay, where it is tested on Windows).
add_library(engine_android_host STATIC
	src/apk_files.cpp
	src/apk_files.h
	src/phone_host.cpp
	src/phone_host.h
	src/touch_input.cpp
	src/touch_input.h
)
target_include_directories(engine_android_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(engine_android_host PUBLIC engine::touch engine::runtime gameengine_native_app_glue android log)
gameengine_target_defaults(engine_android_host)
set_target_properties(engine_android_host PROPERTIES FOLDER "Engine")

add_library(engine_android_game SHARED
	src/android_main.cpp
)
target_link_libraries(engine_android_game PRIVATE engine_android_host engine_play_hud engine_desktop_renderer gameengine_native_app_glue
	android nativewindow log EGL GLESv3)
gameengine_target_defaults(engine_android_game)
# native_app_glue's entry point must survive the linker: nothing in the library calls it, Android does.
target_link_options(engine_android_game PRIVATE "-u" "ANativeActivity_onCreate" "-Wl,-z,max-page-size=16384")
set_target_properties(engine_android_game PROPERTIES OUTPUT_NAME game FOLDER "Engine")

# ---- The APK ---------------------------------------------------------------------------------------------------------
# gameengine_add_apk(<target> NAME <file name> LABEL <home screen name> PACKAGE <java package> PROJECT <project folder>
#                    [LIBRARY <the activity's shared library target, engine_android_game by default>] [VERSION <x.y>]
#                    [PROJECT_DEPENDS <files>])
# PROJECT_DEPENDS: for a project the build writes itself, what stands for its files, which do not exist yet when CMake runs.
function(gameengine_add_apk target)
	cmake_parse_arguments(PARSE_ARGV 1 ARG "" "NAME;LABEL;PACKAGE;PROJECT;LIBRARY;VERSION" "PROJECT_DEPENDS")
	if(NOT ARG_LIBRARY)
		set(ARG_LIBRARY engine_android_game)
	endif()
	if(NOT ARG_VERSION)
		set(ARG_VERSION "0.1")
	endif()
	set(APK_LABEL "${ARG_LABEL}")
	set(APK_PACKAGE "${ARG_PACKAGE}")
	set(APK_VERSION "${ARG_VERSION}")
	get_target_property(APK_LIB_NAME ${ARG_LIBRARY} OUTPUT_NAME)
	if(NOT APK_LIB_NAME)
		set(APK_LIB_NAME ${ARG_LIBRARY})
	endif()
	set(_host_editor "${GAMEENGINE_HOST_BUILD_DIR}/bin/engine_editor.exe")
	set(_out "${CMAKE_BINARY_DIR}/apk/${target}")
	set(_pack_dir "${_out}/package")
	if(ARG_PROJECT_DEPENDS)
		set(_project_files ${ARG_PROJECT_DEPENDS})
	else()
		# All but Saved/, where packing itself writes: its texture cache.
		set(_project_files "")
		file(GLOB _entries CONFIGURE_DEPENDS "${ARG_PROJECT}/*")
		foreach(_entry IN LISTS _entries)
			get_filename_component(_name "${_entry}" NAME)
			if(_name STREQUAL "Saved")
				continue()
			endif()
			if(IS_DIRECTORY "${_entry}")
				file(GLOB_RECURSE _inside CONFIGURE_DEPENDS "${_entry}/*")
				list(APPEND _project_files ${_inside})
			else()
				list(APPEND _project_files "${_entry}")
			endif()
		endforeach()
	endif()
	get_target_property(_materials editor_materials ENGINE_MATERIAL_FILES)
	add_custom_command(OUTPUT "${_out}/assets/game/Game.pak"
		COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_pack_dir}"
		COMMAND "${_host_editor}" --package "${ARG_PROJECT}" "${_pack_dir}" --textures astc
		COMMAND "${CMAKE_COMMAND}" "-DFOLDER=${_pack_dir}" "-DOUTPUT=${_out}/assets/game/Game.pak" -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/copy_pack.cmake"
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
	configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/AndroidManifest.xml.in" "${_out}/AndroidManifest.xml" @ONLY)
	set(_apk "${CMAKE_BINARY_DIR}/apk/${ARG_NAME}.apk")
	# The SDK the NDK sits in: computed here, as the function is called from other folders too.
	get_filename_component(_sdk "${ANDROID_NDK}/../.." ABSOLUTE)
	add_custom_command(OUTPUT "${_apk}"
		COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${GameEngine_SOURCE_DIR}/cmake/scripts/build_apk.ps1"
			-Sdk "${_sdk}" -Platform "${ANDROID_APK_PLATFORM}" -Manifest "${_out}/AndroidManifest.xml"
			-Assets "${_out}/assets" -Library "$<TARGET_FILE:${ARG_LIBRARY}>" -Abi "${ANDROID_ABI}"
			-Keystore "${CMAKE_BINARY_DIR}/apk/debug.keystore" -Out "${_apk}"
		DEPENDS ${ARG_LIBRARY} "$<TARGET_FILE:${ARG_LIBRARY}>" "${_out}/assets/game/Game.pak" ${_material_copies}
			"${_out}/AndroidManifest.xml" "${GameEngine_SOURCE_DIR}/cmake/scripts/build_apk.ps1" VERBATIM
		COMMENT "Building ${ARG_NAME}.apk")
	add_custom_target(${target} ALL DEPENDS "${_apk}")
endfunction()

# The platform's android.jar to link the manifest against.
set(ANDROID_APK_PLATFORM "android-36" CACHE STRING "The Android platform whose android.jar the APK's manifest links against")

if(EXISTS "${GAMEENGINE_HOST_BUILD_DIR}/bin/engine_editor.exe")
	gameengine_add_apk(physics_shooter_apk NAME PhysicsShooter LABEL "Physics Shooter" PACKAGE "com.gameengine.physicsshooter"
		PROJECT "${GameEngine_SOURCE_DIR}/Samples/PhysicsShooter")
	# Milestone 11: the Third Person template as it is in the engine, on the touch layout its bindings make.
	gameengine_add_apk(third_person_apk NAME ThirdPerson LABEL "Third Person" PACKAGE "com.gameengine.thirdperson"
		PROJECT "${GameEngine_SOURCE_DIR}/Templates/ThirdPerson/Project")
	# Milestone 14, slice 7: the room to sit, open, take and read in, as the template is in the engine.
	gameengine_add_apk(room_apk NAME Room LABEL "Room" PACKAGE "com.gameengine.room" PROJECT "${GameEngine_SOURCE_DIR}/Templates/Room/Project")
	# Milestone 12: the generated district at four sizes with a horde, to measure what a phone can draw. Nothing of it is in
	# git: tools/district/phone_district.py writes the project into the build folder. How to measure: docs/evidence/m13-phone.
	find_package(Python3 COMPONENTS Interpreter QUIET)
	if(Python3_Interpreter_FOUND)
		set(_district "${CMAKE_BINARY_DIR}/apk/district_project")
		set(_district_tools "${GameEngine_SOURCE_DIR}/tools/district")
		set(_mannequin "${GameEngine_SOURCE_DIR}/Samples/PhysicsShooter/Assets/models/Mannequin.glb")
		add_custom_command(OUTPUT "${_district}/Game.project"
			COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_district}"
			COMMAND "${Python3_EXECUTABLE}" -I "${_district_tools}/phone_district.py" --out "${_district}"
			DEPENDS "${_district_tools}/phone_district.py" "${_district_tools}/generate_district.py" "${_mannequin}" "${_mannequin}.meta" VERBATIM
			COMMENT "Generating the phone's districts")
		gameengine_add_apk(district_apk NAME District LABEL "District" PACKAGE "com.gameengine.district"
			PROJECT "${_district}" PROJECT_DEPENDS "${_district}/Game.project")
		# Milestone 14, slice 0: a room of 100 to 300 different objects, to measure what a phone holds. Since slice 6b its
		# textures are of full size and compressed, which takes some minutes the first time it is packaged; before, they were four
		# times narrower (--divide 4) and as they are. tools/room/generate_full_room.py writes the project into the build folder.
		# A phone asks its owner before it takes a new app: another package name here updates one of ours already there.
		set(GAMEENGINE_FULL_ROOM_PACKAGE "com.gameengine.fullroom" CACHE STRING "The Java package of the full room's APK")
		set(_room "${CMAKE_BINARY_DIR}/apk/full_room_project")
		set(_room_tool "${GameEngine_SOURCE_DIR}/tools/room/generate_full_room.py")
		# Slice 8a: interactive_300.scene has the same objects as things to use, and the Room template's person using them.
		file(GLOB_RECURSE _room_person CONFIGURE_DEPENDS "${GameEngine_SOURCE_DIR}/Templates/Room/Project/Assets/models/*"
			"${GameEngine_SOURCE_DIR}/Templates/Room/Project/Assets/Animation/*" "${GameEngine_SOURCE_DIR}/Templates/Room/Project/Assets/objects/mannequin.object*")
		add_custom_command(OUTPUT "${_room}/Game.project"
			COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_room}"
			COMMAND "${Python3_EXECUTABLE}" -I "${_room_tool}" --out "${_room}" --objects 100 200 225 250 275 300 --compressed --checks --interactive
			DEPENDS "${_room_tool}" "${GameEngine_SOURCE_DIR}/tools/room/interactive_room.py" "${_district_tools}/generate_district.py" ${_room_person} VERBATIM
			COMMENT "Generating the phone's full rooms")
		gameengine_add_apk(full_room_apk NAME FullRoom LABEL "Full Room" PACKAGE "${GAMEENGINE_FULL_ROOM_PACKAGE}"
			PROJECT "${_room}" PROJECT_DEPENDS "${_room}/Game.project")
	else()
		message(STATUS "Engine/Android: no district_apk and full_room_apk, as Python 3, which writes their projects, was not found")
	endif()
else()
	message(STATUS "Engine/Android: no APK, as GAMEENGINE_HOST_BUILD_DIR has no engine_editor.exe to package the game with")
endif()
