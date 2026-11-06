# The standalone player (Milestone 7, D6), and what the editor's Play shares with it.
#   engine_player_core    the game behind the menus, its settings and logs: no window, so player_tests drive it
#   engine_play_frontend  the HUD, the game's input and the UI map, on ImGui and GLFW: the editor links it too
#   engine_player         the executable, which Package Project ships as <Game>.exe
# The player finds its materials in materials\ beside it and its game in <exe name>.pak: no build path is compiled in.
add_library(engine_player_core STATIC
	include/engine/player/log_file.h
	include/engine/player/player_game.h
	include/engine/player/run_logs.h
	include/engine/player/user_settings.h
	src/log_file.cpp
	src/player_game.cpp
	src/run_logs.cpp
	src/user_settings.cpp
)
target_include_directories(engine_player_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_player_core PUBLIC engine::runtime engine::package)
gameengine_target_defaults(engine_player_core)
set_target_properties(engine_player_core PROPERTIES FOLDER "Engine")

add_library(engine_play_frontend STATIC
	include/engine/player/game_hud.h
	include/engine/player/game_input.h
	include/engine/player/ui_map.h
	src/game_hud.cpp
	src/ui_map.cpp
)
target_link_libraries(engine_play_frontend PUBLIC engine_player_core editor_imgui)
gameengine_target_defaults(engine_play_frontend)
set_target_properties(engine_play_frontend PROPERTIES FOLDER "Engine")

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
