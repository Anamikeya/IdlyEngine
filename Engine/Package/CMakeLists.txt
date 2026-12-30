# Packaging a game (Milestone 7): cooking what its scenes use into one content pack (cook.h), and the package folder
# around it (package.h). The editor and its command line use it; a game never does. So the script checker (Milestone 13),
# which lists what it finds in the packaged scripts, is linked here and not by the player.
add_library(engine_package STATIC
	include/engine/package/cook.h
	include/engine/package/package.h
	include/engine/package/script_names.h
	include/engine/package/texture_cook.h
	src/cook.cpp
	src/glb_pictures.cpp
	src/package.cpp
	src/script_names.cpp
	src/texture_codec.cpp
	src/texture_codec.h
	src/texture_cook.cpp
)
add_library(engine::package ALIAS engine_package)
target_include_directories(engine_package PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_package PUBLIC engine::runtime engine::assets engine::script_check)
# Models are taken apart with its JSON (glb_pictures.cpp).
target_link_libraries(engine_package PRIVATE engine::remote)
# Compressed textures (Milestone 14, slice 6a): by this library alone, so no player holds an encoder (package_tests looks).
if(TARGET gameengine_texture_encoders)
	target_link_libraries(engine_package PRIVATE gameengine_texture_encoders)
	target_compile_definitions(engine_package PRIVATE ENGINE_PACKAGE_HAVE_ENCODERS)
endif()
gameengine_target_defaults(engine_package)
set_target_properties(engine_package PROPERTIES FOLDER "Engine")
