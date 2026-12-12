# What the engine says to programs outside it (Milestone 10): JSON, PNG images, and from slice 2 the JSON-RPC the
# editor's MCP bridge speaks. Plain C++ on engine::core, so the player, the editor and tests all use it.
add_library(engine_remote STATIC
	include/engine/remote/json.h
	include/engine/remote/png.h
	src/json_writer.cpp
	src/png_writer.cpp
)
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
