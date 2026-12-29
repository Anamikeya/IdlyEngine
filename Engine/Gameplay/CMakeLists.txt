# Fingers on a touch screen (Milestone 11: out of the Android host, so every platform builds and tests it). No
# dependencies, so Dead Signal's Android host links it alone.
add_library(engine_touch STATIC
	include/engine/gameplay/touch_fingers.h
	src/touch_fingers.cpp
)
add_library(engine::touch ALIAS engine_touch)
target_include_directories(engine_touch PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
gameengine_target_defaults(engine_touch)
set_target_properties(engine_touch PROPERTIES FOLDER "Engine")

# Runtime gameplay: input actions, player controller, weapons, damage and game rules. It reads the scene and drives the
# physics bridge. It knows nothing of ImGui, Filament, Box3D or the editor, so any host can run it.
add_library(engine_gameplay STATIC
	include/engine/gameplay/input.h
	include/engine/gameplay/game.h
	include/engine/gameplay/character_mover.h
	include/engine/gameplay/third_person_camera.h
	include/engine/gameplay/touch_controls.h
	include/engine/gameplay/interactions.h
	include/engine/gameplay/interaction_choice.h
	include/engine/gameplay/object_use.h
	src/input.cpp
	src/game.cpp
	src/character_mover.cpp
	src/third_person_camera.cpp
	src/touch_controls.cpp
	src/interaction_way.h
	src/interaction_way.cpp
	src/interaction_parts.h
	src/interaction_parts.cpp
	src/interactions.cpp
	src/interaction_choice.cpp
	src/object_use.cpp
)
add_library(engine::gameplay ALIAS engine_gameplay)
target_include_directories(engine_gameplay PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_gameplay PUBLIC engine::physics_scene engine::horde engine::touch engine::assets)
gameengine_target_defaults(engine_gameplay)
set_target_properties(engine_gameplay PROPERTIES FOLDER "Engine")
