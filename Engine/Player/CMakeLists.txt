# The standalone player (Milestone 7, D6), and what the editor's Play shares with it.
#   engine_player_core    the game behind the menus, its settings and logs, and the headless runner (Milestone 10): no
#                         window, so player_tests and headless_tests drive it
#   engine_play_hud       the HUD and the UI map, on ImGui's core alone: every platform
#   engine_play_frontend  the HUD with the game's input on GLFW: the editor links it too
#   engine_player         the executable, which Package Project ships as <Game>.exe
#   player_kit            what Package Project takes from beside the editor: the player, its materials, Visual Studio's
#                         runtime DLLs and the notices
# The player finds its materials in materials\ beside it and its game in <exe name>.pak: no build path is compiled in.
add_library(engine_player_core STATIC
	include/engine/player/headless.h
	include/engine/player/interaction_proof.h
	include/engine/player/log_file.h
	include/engine/player/memory_fill.h
	include/engine/player/picture_timing.h
	include/engine/player/player_game.h
	include/engine/player/resume_when_back.h
	include/engine/player/run_logs.h
	include/engine/player/script_test.h
	include/engine/player/test_check.h
	src/input_checks.h
	src/input_words.h
	include/engine/player/user_settings.h
	src/headless.cpp
	src/interaction_proof.cpp
	src/input_script.cpp
	src/log_file.cpp
	src/memory_fill.cpp
	src/picture_timing.cpp
	src/player_game.cpp
	src/run_logs.cpp
	src/script_test.cpp
	src/user_settings.cpp
)
target_include_directories(engine_player_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_player_core PUBLIC engine::runtime engine::remote)
gameengine_target_defaults(engine_player_core)
set_target_properties(engine_player_core PROPERTIES FOLDER "Engine")

# The HUD and the UI map need only ImGui's core, so the Android game draws them too (Milestone 8).
add_library(engine_play_hud STATIC
	include/engine/player/game_hud.h
	include/engine/player/page_picture.h
	include/engine/player/ui_map.h
	src/game_hud.cpp
	src/ui_map.cpp
)
target_link_libraries(engine_play_hud PUBLIC engine_player_core gameengine_imgui_core)
gameengine_target_defaults(engine_play_hud)
set_target_properties(engine_play_hud PROPERTIES FOLDER "Engine")

# Everything below is the Windows player: GLFW's window and input, and what Package Project ships beside it.
if(NOT WIN32)
	return()
endif()

add_library(engine_play_frontend INTERFACE include/engine/player/game_input.h)
target_link_libraries(engine_play_frontend INTERFACE engine_play_hud editor_imgui)

# A window program: no console opens beside the game. Its entry point is wmain, for paths in any language.
add_executable(engine_player WIN32 src/main.cpp)
target_link_libraries(engine_player PRIVATE engine_play_frontend engine_desktop_renderer shell32)
target_link_options(engine_player PRIVATE /ENTRY:wmainCRTStartup)
gameengine_target_defaults(engine_player)
set_target_properties(engine_player PROPERTIES FOLDER "Engine")

# The editor's materials, copied beside the player.
get_target_property(ENGINE_PLAYER_MATERIALS editor_materials ENGINE_MATERIAL_FILES)
set(ENGINE_PLAYER_MATERIAL_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/materials")
set(ENGINE_PLAYER_MATERIAL_COPIES)
foreach(source IN LISTS ENGINE_PLAYER_MATERIALS)
	get_filename_component(name "${source}" NAME)
	add_custom_command(OUTPUT "${ENGINE_PLAYER_MATERIAL_DIR}/${name}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${ENGINE_PLAYER_MATERIAL_DIR}"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${source}" "${ENGINE_PLAYER_MATERIAL_DIR}/${name}"
		DEPENDS "${source}" VERBATIM)
	list(APPEND ENGINE_PLAYER_MATERIAL_COPIES "${ENGINE_PLAYER_MATERIAL_DIR}/${name}")
endforeach()
add_custom_target(player_materials DEPENDS ${ENGINE_PLAYER_MATERIAL_COPIES})
add_dependencies(player_materials editor_materials)
add_dependencies(engine_player player_materials)

# The interaction proof's project beside the player (Milestone 14), for engine_player --interaction-proof: the files of
# Samples/InteractionProof and the Physics Shooter's mannequin, which is not in the repository a second time.
set(ENGINE_PROOF_DIR "${CMAKE_SOURCE_DIR}/Samples/InteractionProof")
set(ENGINE_PROOF_OUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/interaction-proof")
file(GLOB_RECURSE ENGINE_PROOF_FILES CONFIGURE_DEPENDS RELATIVE "${ENGINE_PROOF_DIR}" "${ENGINE_PROOF_DIR}/Assets/*" "${ENGINE_PROOF_DIR}/Scenes/*.scene" "${ENGINE_PROOF_DIR}/Tests/*.test")
list(APPEND ENGINE_PROOF_FILES Game.project ASSET_LICENSES.md)
set(ENGINE_PROOF_COPIES)
foreach(name IN LISTS ENGINE_PROOF_FILES)
	add_custom_command(OUTPUT "${ENGINE_PROOF_OUT}/${name}"
		COMMAND "${CMAKE_COMMAND}" -E copy "${ENGINE_PROOF_DIR}/${name}" "${ENGINE_PROOF_OUT}/${name}"
		DEPENDS "${ENGINE_PROOF_DIR}/${name}" VERBATIM)
	list(APPEND ENGINE_PROOF_COPIES "${ENGINE_PROOF_OUT}/${name}")
endforeach()
set(ENGINE_PROOF_MANNEQUIN "${CMAKE_SOURCE_DIR}/Samples/PhysicsShooter/Assets/models/Mannequin.glb")
add_custom_command(OUTPUT "${ENGINE_PROOF_OUT}/Assets/models/Mannequin.glb"
	COMMAND "${CMAKE_COMMAND}" -E copy "${ENGINE_PROOF_MANNEQUIN}" "${ENGINE_PROOF_OUT}/Assets/models/Mannequin.glb"
	DEPENDS "${ENGINE_PROOF_MANNEQUIN}" VERBATIM)
add_custom_target(interaction_proof_project DEPENDS ${ENGINE_PROOF_COPIES} "${ENGINE_PROOF_OUT}/Assets/models/Mannequin.glb")
add_dependencies(engine_player interaction_proof_project)

# What Package Project puts beside the player besides the game (decision 3, D5), beside the editor, where it looks:
#   msvc-runtime\             Visual Studio's C++ runtime DLLs, from the Redist folder that matches the compiler, as
#                             CMake's InstallRequiredSystemLibraries finds it. The package takes those the player imports.
#                             In a folder of their own, the build's programs keep using the system's.
#   THIRD_PARTY_NOTICES.txt   the licences of the libraries in the player (ThirdPartyNotices.cmake)
set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE) # Windows 10 has the Universal CRT.
set(CMAKE_INSTALL_DEBUG_LIBRARIES FALSE) # A Debug player's are not redistributable: Package Project refuses one.
set(CMAKE_INSTALL_OPENMP_LIBRARIES FALSE)
include(InstallRequiredSystemLibraries)
set(ENGINE_PLAYER_RUNTIME_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/msvc-runtime")
set(ENGINE_PLAYER_KIT_FILES)
foreach(dll IN LISTS CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
	get_filename_component(name "${dll}" NAME)
	add_custom_command(OUTPUT "${ENGINE_PLAYER_RUNTIME_DIR}/${name}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${ENGINE_PLAYER_RUNTIME_DIR}"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dll}" "${ENGINE_PLAYER_RUNTIME_DIR}/${name}"
		DEPENDS "${dll}" VERBATIM)
	list(APPEND ENGINE_PLAYER_KIT_FILES "${ENGINE_PLAYER_RUNTIME_DIR}/${name}")
endforeach()
if(NOT ENGINE_PLAYER_KIT_FILES)
	message(WARNING "Visual Studio's C++ runtime DLLs were not found: Package Project will say the player needs them")
endif()
set(ENGINE_PLAYER_NOTICES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/THIRD_PARTY_NOTICES.txt")
set(ENGINE_PLAYER_LICENCES)
foreach(licence filament/LICENSE filament/third_party/zstd/LICENSE filament/third_party/robin-map/LICENSE filament/third_party/cgltf/LICENSE
		filament/third_party/stb/LICENSE glfw/LICENSE.md imgui/LICENSE.txt box3d/LICENSE ozz-animation/LICENSE.md lua/lua.h sol2/LICENSE.txt
		flecs/LICENSE glm/copying.txt)
	list(APPEND ENGINE_PLAYER_LICENCES "${GAMEENGINE_RESOURCES_DIR}/${licence}")
endforeach()
add_custom_command(OUTPUT "${ENGINE_PLAYER_NOTICES}"
	COMMAND "${CMAKE_COMMAND}" "-DRESOURCES=${GAMEENGINE_RESOURCES_DIR}" "-DLOCK=${CMAKE_SOURCE_DIR}/cmake/DependencyLock.cmake"
		"-DOUTPUT=${ENGINE_PLAYER_NOTICES}" -P "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyNotices.cmake"
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ThirdPartyNotices.cmake" "${CMAKE_SOURCE_DIR}/cmake/DependencyLock.cmake" ${ENGINE_PLAYER_LICENCES} VERBATIM)
list(APPEND ENGINE_PLAYER_KIT_FILES "${ENGINE_PLAYER_NOTICES}")
add_custom_target(player_kit ALL DEPENDS ${ENGINE_PLAYER_KIT_FILES})
add_dependencies(player_kit engine_player player_materials)
# Package Project needs the kit, so the editor brings it with it.
if(TARGET engine_editor)
	add_dependencies(engine_editor player_kit)
endif()
