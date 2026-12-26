# Hordes (Milestone 9): many characters simulated as one group on a level's ground. Plain C++ with no dependency, so
# the editor, the runtime, games and tests all use it, and the host and clients agree on it.
add_library(engine_horde STATIC
	include/engine/horde/flow_tiles.h
	include/engine/horde/horde.h
	include/engine/horde/orca.h
	src/flow_tiles.cpp
	src/horde.cpp
	src/orca.cpp
)
add_library(engine::horde ALIAS engine_horde)
target_include_directories(engine_horde PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
gameengine_target_defaults(engine_horde)
set_target_properties(engine_horde PROPERTIES FOLDER "Engine")
