# The scene renderer and what it stands on, for every host that draws: the editor and player on Windows, the game on
# Android (Milestone 8). A macro, so the targets belong to the directory that calls it.
#
#   gameengine_imgui_core      Dear ImGui without any platform backend (the renderer draws its lists itself)
#   filament ...               Filament from resources: OpenGL on Windows, OpenGL ES on Android
#   editor_materials           the renderer's Filament materials, compiled by matc for the platform
#                              (desktop or mobile); ENGINE_MATERIAL_FILES lists them
#   engine_desktop_renderer    DesktopRenderer: the scene and the UI through Filament
#
# Filament's binary folder is <build>/Engine/Editor/filament on every host, wherever the macro is called, so that a
# Windows build keeps its place and a cross build knows where the host's tools are: matc and the rest come from
# GAMEENGINE_HOST_BUILD_DIR's filament-tools when cross-compiling.
macro(gameengine_add_scene_renderer)
	gameengine_verify_dependency(filament)
	set(_sr_filament_bin "${CMAKE_BINARY_DIR}/Engine/Editor/filament")
	set(USE_STATIC_CRT OFF CACHE BOOL "" FORCE)
	set(FILAMENT_BUILD_TESTING OFF CACHE BOOL "" FORCE)
	set(SPIRV_SKIP_TESTS ON CACHE BOOL "Do not register dependency maintenance tests" FORCE)
	set(FILAMENT_SKIP_SAMPLES ON CACHE BOOL "" FORCE)
	set(FILAMENT_SKIP_SDL2 ON CACHE BOOL "" FORCE)
	set(FILAMENT_SUPPORTS_OPENGL ON CACHE BOOL "" FORCE)
	set(FILAMENT_SUPPORTS_VULKAN OFF CACHE BOOL "" FORCE)
	set(FILAMENT_SUPPORTS_WEBGPU OFF CACHE BOOL "" FORCE)
	set(FILAMENT_ENABLE_MATDBG OFF CACHE BOOL "" FORCE)
	# ON (upstream default) adds /D_ITERATOR_DEBUG_LEVEL=0 to Debug, which cannot link against the engine's Debug libraries.
	set(FILAMENT_SHORTEN_MSVC_COMPILATION OFF CACHE BOOL "" FORCE)
	if(ANDROID)
		# Filament's JNI and Java parts are not used: the game is a NativeActivity.
		set(FILAMENT_SKIP_SDL2 ON CACHE BOOL "" FORCE)
		set(FILAMENT_ENABLE_PERFETTO OFF CACHE BOOL "" FORCE)
		# Filament's own Android toolchain files say EGL; the NDK's does not, and without it the EGL platform is left out.
		set(EGL TRUE)
	endif()
	if(CMAKE_CROSSCOMPILING AND CMAKE_HOST_WIN32)
		# Filament wraps the compiler in a shell script when it finds ccache and the target is not Windows; a Windows
		# host cannot run that script. (Strawberry Perl puts a ccache on PATH.)
		set(ENV{CCACHE_DISABLE} 1)
		unset(CCACHE_PROGRAM CACHE)
	endif()
	# Filament's glslang force-caches CMAKE_INSTALL_PREFIX to the relative "install" when the prefix was defaulted, after
	# which every re-configure fails in Box3D's file(RELATIVE_PATH). Directory scope: hides the flag from Filament only.
	set(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT OFF)
	# Upstream concatenates this path with its source root even for export, so it is given relative to that root. A host
	# build writes its tools' manifest there; a cross build reads the host build's. file(RELATIVE_PATH) cannot cross
	# drives, so build folders must be on the same drive as GAMEENGINE_RESOURCES_DIR.
	if(CMAKE_CROSSCOMPILING)
		if(NOT EXISTS "${GAMEENGINE_HOST_BUILD_DIR}/Engine/Editor/filament-tools")
			message(FATAL_ERROR "A cross build draws with Filament, whose matc and other tools come from a Windows build: "
				"set GAMEENGINE_HOST_BUILD_DIR to one (it has Engine/Editor/filament-tools).")
		endif()
		file(RELATIVE_PATH IMPORT_EXECUTABLES_DIR "${GAMEENGINE_RESOURCES_DIR}/filament" "${GAMEENGINE_HOST_BUILD_DIR}/Engine/Editor/filament-tools")
	else()
		file(RELATIVE_PATH IMPORT_EXECUTABLES_DIR "${GAMEENGINE_RESOURCES_DIR}/filament" "${_sr_filament_bin}-tools")
	endif()
	add_subdirectory("${GAMEENGINE_RESOURCES_DIR}/filament" "${_sr_filament_bin}" EXCLUDE_FROM_ALL SYSTEM)
	if(CMAKE_CROSSCOMPILING AND CMAKE_HOST_WIN32)
		# Filament gives the assembler its resource folder as -I'<dir>', quoted for a POSIX shell; Windows passes the
		# quotes on, and .incbin finds nothing. The same flag, unquoted, on every generated .S file.
		foreach(_sr_target IN ITEMS filament filament-iblprefilter)
			if(NOT TARGET ${_sr_target})
				continue()
			endif()
			get_target_property(_sr_dir ${_sr_target} SOURCE_DIR)
			get_target_property(_sr_srcs ${_sr_target} SOURCES)
			foreach(_sr_src IN LISTS _sr_srcs)
				if(_sr_src MATCHES "\\.S$")
					get_filename_component(_sr_inc "${_sr_src}" DIRECTORY)
					set_source_files_properties("${_sr_src}" DIRECTORY "${_sr_dir}" PROPERTIES COMPILE_FLAGS "-I${_sr_inc}")
				endif()
			endforeach()
		endforeach()
		unset(_sr_target)
		unset(_sr_dir)
		unset(_sr_srcs)
		unset(_sr_src)
		unset(_sr_inc)
	endif()

	set(_sr_imgui "${GAMEENGINE_RESOURCES_DIR}/imgui")
	add_library(gameengine_imgui_core STATIC
		"${_sr_imgui}/imgui.cpp" "${_sr_imgui}/imgui_draw.cpp" "${_sr_imgui}/imgui_widgets.cpp" "${_sr_imgui}/imgui_tables.cpp")
	target_include_directories(gameengine_imgui_core SYSTEM PUBLIC "${_sr_imgui}")
	set_target_properties(gameengine_imgui_core PROPERTIES FOLDER "ThirdParty")

	set(_sr_renderer "${GameEngine_SOURCE_DIR}/Engine/Renderer")
	set(MATERIAL_DIR "${CMAKE_BINARY_DIR}/Engine/Editor/materials")
	file(MAKE_DIRECTORY "${MATERIAL_DIR}")
	if(ANDROID)
		set(_sr_matc_platform mobile)
	else()
		set(_sr_matc_platform desktop)
	endif()
	# Filament's imported host tools are only visible in its own folder, so a cross build names the host's matc itself.
	if(CMAKE_CROSSCOMPILING)
		set(_sr_matc "${GAMEENGINE_HOST_BUILD_DIR}/bin/matc.exe")
		if(NOT EXISTS "${_sr_matc}")
			message(FATAL_ERROR "No ${_sr_matc}: build the host (Windows) build first")
		endif()
	else()
		set(_sr_matc matc)
	endif()
	set(EDITOR_MATERIALS)
	# What materials #include: matc reads it, the build has to be told.
	set(_sr_surface "${_sr_renderer}/materials/pbr_surface.glsl")
	set(_sr_placement "${_sr_renderer}/materials/instance_placement.glsl")
	foreach(name ui grid selection_mask selection_mask_instanced selection_outline crowd)
		add_custom_command(OUTPUT "${MATERIAL_DIR}/${name}.filamat"
			COMMAND "${_sr_matc}" -p ${_sr_matc_platform} -a opengl -o "${MATERIAL_DIR}/${name}.filamat" "${_sr_renderer}/materials/${name}.mat"
			DEPENDS ${_sr_matc} "${_sr_renderer}/materials/${name}.mat" "${_sr_placement}" VERBATIM)
		list(APPEND EDITOR_MATERIALS "${MATERIAL_DIR}/${name}.filamat")
	endforeach()
	# One Filament material per blend mode; everything else is set per material instance.
	foreach(blending opaque masked transparent)
		set(transparency default)
		if(blending STREQUAL "transparent")
			set(transparency twoPassesOneSide) # Writes depth first, so a blended mesh does not show its own far side.
		endif()
		add_custom_command(OUTPUT "${MATERIAL_DIR}/pbr_${blending}.filamat"
			COMMAND "${_sr_matc}" -p ${_sr_matc_platform} -a opengl "-TBLENDING=${blending}" "-TTRANSPARENCY=${transparency}" -o "${MATERIAL_DIR}/pbr_${blending}.filamat" "${_sr_renderer}/materials/pbr.mat"
			DEPENDS ${_sr_matc} "${_sr_renderer}/materials/pbr.mat" "${_sr_surface}" VERBATIM)
		list(APPEND EDITOR_MATERIALS "${MATERIAL_DIR}/pbr_${blending}.filamat")
		# The same for instance sets (Milestone 12).
		add_custom_command(OUTPUT "${MATERIAL_DIR}/pbr_instanced_${blending}.filamat"
			COMMAND "${_sr_matc}" -p ${_sr_matc_platform} -a opengl "-TBLENDING=${blending}" -o "${MATERIAL_DIR}/pbr_instanced_${blending}.filamat" "${_sr_renderer}/materials/pbr_instanced.mat"
			DEPENDS ${_sr_matc} "${_sr_renderer}/materials/pbr_instanced.mat" "${_sr_surface}" "${_sr_placement}" VERBATIM)
		list(APPEND EDITOR_MATERIALS "${MATERIAL_DIR}/pbr_instanced_${blending}.filamat")
	endforeach()
	# Particles: one Filament material per blend mode (additive light, alpha over the scene).
	foreach(blending add transparent)
		add_custom_command(OUTPUT "${MATERIAL_DIR}/particle_${blending}.filamat"
			COMMAND "${_sr_matc}" -p ${_sr_matc_platform} -a opengl "-TBLENDING=${blending}" -o "${MATERIAL_DIR}/particle_${blending}.filamat" "${_sr_renderer}/materials/particle.mat"
			DEPENDS ${_sr_matc} "${_sr_renderer}/materials/particle.mat" VERBATIM)
		list(APPEND EDITOR_MATERIALS "${MATERIAL_DIR}/particle_${blending}.filamat")
	endforeach()
	add_custom_target(editor_materials DEPENDS ${EDITOR_MATERIALS})
	# The player copies them beside itself (Engine/Player); the Android game puts them in its APK.
	set_target_properties(editor_materials PROPERTIES ENGINE_MATERIAL_FILES "${EDITOR_MATERIALS}")

	set(_sr_sources "${_sr_renderer}/src/desktop/DesktopRenderer.cpp" "${_sr_renderer}/src/desktop/ImGuiRenderer.cpp"
		"${_sr_renderer}/src/desktop/ThreadTime.cpp")
	if(WIN32)
		list(APPEND _sr_sources "${_sr_renderer}/src/desktop/WglPlatform.cpp")
	endif()
	add_library(engine_desktop_renderer STATIC ${_sr_sources})
	target_link_libraries(engine_desktop_renderer PUBLIC engine::renderer PRIVATE filament filament-iblprefilter gameengine_imgui_core engine::assets)
	if(MSVC)
		target_compile_options(engine_desktop_renderer PRIVATE /W4 /permissive- /utf-8)
	else()
		target_compile_options(engine_desktop_renderer PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
	endif()
	add_dependencies(engine_desktop_renderer editor_materials)
	unset(_sr_filament_bin)
	unset(_sr_imgui)
	unset(_sr_renderer)
	unset(_sr_matc_platform)
	unset(_sr_matc)
	unset(_sr_sources)
	unset(_sr_surface)
	unset(_sr_placement)
endmacro()
