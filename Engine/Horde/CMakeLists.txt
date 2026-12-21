# Hordes (Milestone 9): many characters simulated as one group on a level's ground, and the AI director that paces
# them (LMS work). Plain C++ with no dependency, so the editor, the runtime, games and tests all use it, and the host
# and clients agree on it.
add_library(engine_horde STATIC
	include/engine/horde/director.h
	include/engine/horde/horde.h
	src/director.cpp
	src/horde.cpp
)
add_library(engine::horde ALIAS engine_horde)
target_include_directories(engine_horde PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
gameengine_target_defaults(engine_horde)
set_target_properties(engine_horde PROPERTIES FOLDER "Engine")
