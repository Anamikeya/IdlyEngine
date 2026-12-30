# The game's runtime (Milestone 7, D1): what the editor's Play and the standalone player both run. The game's content,
# a play session with its physics, game, scripts, animation, particles and ragdolls, and the frame it draws. No window,
# ImGui, Filament or editor here, so any host can run a game.
add_library(engine_runtime STATIC
	include/engine/runtime/content_loading.h
	include/engine/runtime/game_content.h
	include/engine/runtime/scene_view.h
	include/engine/runtime/frame_parts.h
	include/engine/runtime/frame_timing.h
	include/engine/runtime/phone_graphics.h
	include/engine/runtime/play_session.h
	include/engine/runtime/project_settings.h
	include/engine/runtime/transform_history.h
	src/matrix_tools.h
	src/content_loading.cpp
	src/game_content.cpp
	src/scene_view.cpp
	src/frame_parts.cpp
	src/horde_parts.cpp
	src/vertex_animation.cpp
	src/phone_graphics.cpp
	src/drawn_solid.h
	src/drawn_solid.cpp
	src/interaction_figures.h
	src/interaction_figures.cpp
	src/play_session.cpp
	src/project_settings.cpp
	src/project_templates.cpp
	src/transform_history.cpp
)
add_library(engine::runtime ALIAS engine_runtime)
target_include_directories(engine_runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(engine_runtime SYSTEM PRIVATE "${GAMEENGINE_RESOURCES_DIR}/glm")
target_link_libraries(engine_runtime PUBLIC engine::renderer engine::assets engine::animation engine::effects engine::scripting
	engine::script_world engine::gameplay engine::physics_scene)
gameengine_target_defaults(engine_runtime)
set_target_properties(engine_runtime PROPERTIES FOLDER "Engine")
