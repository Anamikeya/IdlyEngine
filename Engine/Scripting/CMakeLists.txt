# Lua scripts (Milestone 6). The runtime, its sandbox and budgets, script classes and their properties, and finding
# scripts by package name. Lua and sol2 stay private: nothing outside src/ includes a Lua header, so sol2's templates
# compile here only.
add_library(engine_scripting STATIC
	include/engine/scripting/script_types.h
	include/engine/scripting/script_profile.h
	include/engine/scripting/script_runtime.h
	include/engine/scripting/script_loader.h
	include/engine/scripting/scene_values.h
	include/engine/scripting/script_host.h
	include/engine/scripting/script_debug_hook.h
	src/script_recorder.h
	src/script_runtime.cpp
	src/script_loader.cpp
	src/scene_values.cpp
)
add_library(engine::scripting ALIAS engine_scripting)
target_include_directories(engine_scripting PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_scripting PUBLIC engine::assets engine::core PRIVATE gameengine::sol2)
gameengine_target_defaults(engine_scripting)
set_target_properties(engine_scripting PROPERTIES FOLDER "Engine")

# The script checker (Milestone 13): reads scripts without running them. A library of its own: Package Project and the
# editor link it, the player and its phone builds do not. It uses neither Lua nor the engine; what it knows of the API is docs/lua/engine.lua,
# put into it here.
set(_stub "${CMAKE_SOURCE_DIR}/docs/lua/engine.lua")
set(_stub_source "${CMAKE_CURRENT_BINARY_DIR}/engine_stub.cpp")
set(_embed "${CMAKE_SOURCE_DIR}/cmake/scripts/embed_text.cmake")
add_custom_command(OUTPUT "${_stub_source}"
	COMMAND "${CMAKE_COMMAND}" "-DINPUT=${_stub}" "-DOUTPUT=${_stub_source}" -DNAMESPACE=engine::scripting::check
		-DNAME=embedded_stub -P "${_embed}"
	DEPENDS "${_stub}" "${_embed}"
	VERBATIM)
add_library(engine_script_check STATIC
	include/engine/scripting/api_model.h
	include/engine/scripting/lua_syntax.h
	include/engine/scripting/script_check.h
	src/api_model.cpp
	src/lua_syntax.cpp
	src/script_check.cpp
	"${_stub_source}"
)
add_library(engine::script_check ALIAS engine_script_check)
target_include_directories(engine_script_check PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
gameengine_target_defaults(engine_script_check)
set_target_properties(engine_script_check PROPERTIES FOLDER "Engine")

# The script debugger (Milestone 13): breakpoints, steps, stopping and reading a stopped script, over what the runtime tells it. A library of its own
# for the editor: the player and its phone builds do not link it.
add_library(engine_script_debug STATIC
	include/engine/scripting/debug_values.h
	include/engine/scripting/script_debugger.h
	src/debug_reader.h
	src/debug_reader.cpp
	src/debug_values.cpp
	src/script_debugger.cpp
)
add_library(engine::script_debug ALIAS engine_script_debug)
target_link_libraries(engine_script_debug PUBLIC engine::scripting PRIVATE gameengine::sol2)
gameengine_target_defaults(engine_script_debug)
set_target_properties(engine_script_debug PROPERTIES FOLDER "Engine")

# The engine API over a play session's scene, physics and game (script_host.h), for any host that runs scripts: the
# editor now, the standalone player later. No Lua here: the runtime binds the interface.
if(TARGET engine::gameplay)
	add_library(engine_script_world STATIC
		include/engine/scripting/script_world.h
		src/script_world.cpp
	)
	add_library(engine::script_world ALIAS engine_script_world)
	target_link_libraries(engine_script_world PUBLIC engine::scripting engine::gameplay)
	gameengine_target_defaults(engine_script_world)
	set_target_properties(engine_script_world PROPERTIES FOLDER "Engine")
endif()
