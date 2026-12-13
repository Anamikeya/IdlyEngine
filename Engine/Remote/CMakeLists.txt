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

# The MCP relay: a console program whose stdout carries only protocol (docs/MCP.md).
if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
	add_executable(engine_mcp src/mcp_main.cpp)
	target_link_libraries(engine_mcp PRIVATE engine_remote)
	target_link_options(engine_mcp PRIVATE /ENTRY:wmainCRTStartup)
	gameengine_target_defaults(engine_mcp)
	set_target_properties(engine_mcp PROPERTIES FOLDER "Engine")
endif()
