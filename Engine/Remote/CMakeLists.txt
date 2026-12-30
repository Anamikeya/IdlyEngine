# What the engine says to programs outside it (Milestone 10): JSON (written and read), PNG images, JSON-RPC and the MCP
# bridge's tool table, and on Windows the named pipe to the editor and engine_mcp.exe, the relay an MCP client starts.
# Plain C++ on engine::core, so the player, the editor, the relay and tests all use it.
add_library(engine_remote STATIC
	include/engine/remote/json.h
	include/engine/remote/jsonrpc.h
	include/engine/remote/png.h
	include/engine/remote/tools.h
	src/json_reader.cpp
	src/json_writer.cpp
	src/jsonrpc.cpp
	src/png_writer.cpp
	src/tools.cpp
	src/utf8.h
)
if(WIN32)
	target_sources(engine_remote PRIVATE include/engine/remote/pipe.h src/pipe.cpp)
	target_link_libraries(engine_remote PRIVATE advapi32) # The pipe's security descriptor.
endif()
add_library(engine::remote ALIAS engine_remote)
target_include_directories(engine_remote PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_remote PUBLIC engine::core)
# PNG compression: stb_image_write from Filament's third_party directory (its licence is already in the player's
# notices), compiled into png_writer.cpp. A tree without Filament builds without it, and encode_png says so.
set(ENGINE_REMOTE_STB "${GAMEENGINE_RESOURCES_DIR}/filament/third_party/stb")
if(EXISTS "${ENGINE_REMOTE_STB}/stb_image_write.h")
	target_include_directories(engine_remote SYSTEM PRIVATE "${ENGINE_REMOTE_STB}")
	target_compile_definitions(engine_remote PRIVATE ENGINE_REMOTE_HAVE_STB_WRITE)
endif()
gameengine_target_defaults(engine_remote)
set_target_properties(engine_remote PROPERTIES FOLDER "Engine")

# What the MCP tool `guide` answers (Milestone 14, slice T3): the texts of docs/guide and the Lua functions of docs/lua/engine.lua, put
# into it here. A library of its own for the relay and the editor: the player does not link it.
set(_embed "${CMAKE_SOURCE_DIR}/cmake/scripts/embed_text.cmake")
set(_guide_sources "")
foreach(_text topics:docs/guide/topics.md functions:docs/guide/functions.txt calls:docs/guide/calls.txt stub:docs/lua/engine.lua)
	string(REPLACE ":" ";" _text "${_text}")
	list(GET _text 0 _name)
	list(GET _text 1 _file)
	set(_source "${CMAKE_CURRENT_BINARY_DIR}/guide_${_name}.cpp")
	add_custom_command(OUTPUT "${_source}"
		COMMAND "${CMAKE_COMMAND}" "-DINPUT=${CMAKE_SOURCE_DIR}/${_file}" "-DOUTPUT=${_source}" -DNAMESPACE=engine::remote::guide
			-DNAME=${_name}_text -P "${_embed}"
		DEPENDS "${CMAKE_SOURCE_DIR}/${_file}" "${_embed}"
		VERBATIM)
	list(APPEND _guide_sources "${_source}")
endforeach()
add_library(engine_guide STATIC include/engine/remote/guide.h src/guide.cpp ${_guide_sources})
add_library(engine::guide ALIAS engine_guide)
target_link_libraries(engine_guide PUBLIC engine::remote)
gameengine_target_defaults(engine_guide)
set_target_properties(engine_guide PROPERTIES FOLDER "Engine")

# The MCP relay: a console program whose stdout carries only protocol (docs/MCP.md).
if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
	add_executable(engine_mcp src/mcp_main.cpp)
	target_link_libraries(engine_mcp PRIVATE engine_guide)
	target_link_options(engine_mcp PRIVATE /ENTRY:wmainCRTStartup)
	gameengine_target_defaults(engine_mcp)
	set_target_properties(engine_mcp PROPERTIES FOLDER "Engine")
endif()
