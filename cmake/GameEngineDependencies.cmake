# Resolves the shared, read-only third-party directory and adds the dependencies the engine links.
# Nothing here downloads or writes inside GAMEENGINE_RESOURCES_DIR; all build output goes to the binary dir.

include(DependencyLock)

if(NOT DEFINED GAMEENGINE_RESOURCES_DIR OR GAMEENGINE_RESOURCES_DIR STREQUAL "")
	if(DEFINED ENV{GAMEENGINE_RESOURCES_DIR})
		set(_gameengine_default_resources "$ENV{GAMEENGINE_RESOURCES_DIR}")
	else()
		set(_gameengine_default_resources "${CMAKE_SOURCE_DIR}/resources")
	endif()
	set(GAMEENGINE_RESOURCES_DIR "${_gameengine_default_resources}" CACHE PATH "Shared third-party source directory")
endif()
file(TO_CMAKE_PATH "${GAMEENGINE_RESOURCES_DIR}" GAMEENGINE_RESOURCES_DIR)

if(NOT IS_DIRECTORY "${GAMEENGINE_RESOURCES_DIR}")
	message(FATAL_ERROR
		"GAMEENGINE_RESOURCES_DIR does not exist: '${GAMEENGINE_RESOURCES_DIR}'.\n"
		"Set the GAMEENGINE_RESOURCES_DIR environment variable or pass -DGAMEENGINE_RESOURCES_DIR=<path>.")
endif()
message(STATUS "GameEngine resources: ${GAMEENGINE_RESOURCES_DIR}")

option(GAMEENGINE_STRICT_DEPENDENCY_LOCK "Fail configuration when a dependency is not at its locked commit" OFF)
find_package(Git QUIET)

# Compares the checkout in GAMEENGINE_RESOURCES_DIR/<name> against DependencyLock.cmake.
function(gameengine_verify_dependency name)
	set(dir "${GAMEENGINE_RESOURCES_DIR}/${name}")
	if(NOT IS_DIRECTORY "${dir}")
		message(FATAL_ERROR "Required dependency '${name}' not found at ${dir}")
	endif()

	set(expected "")
	foreach(entry IN LISTS GAMEENGINE_DEPENDENCY_LOCK)
		string(REPLACE "|" ";" fields "${entry}")
		list(GET fields 0 entry_name)
		if(entry_name STREQUAL name)
			list(GET fields 2 expected)
		endif()
	endforeach()
	if(expected STREQUAL "")
		message(FATAL_ERROR "Dependency '${name}' has no entry in cmake/DependencyLock.cmake")
	endif()

	set(actual "")
	if(GIT_FOUND AND EXISTS "${dir}/.git")
		execute_process(
			COMMAND "${GIT_EXECUTABLE}" -C "${dir}" rev-parse HEAD
			OUTPUT_VARIABLE actual
			RESULT_VARIABLE git_result
			ERROR_QUIET
			OUTPUT_STRIP_TRAILING_WHITESPACE)
		if(NOT git_result EQUAL 0)
			set(actual "")
		endif()
	endif()

	if(actual STREQUAL "")
		message(STATUS "Dependency ${name}: revision unverifiable (no git metadata), expected ${expected}")
	elseif(NOT actual STREQUAL expected)
		set(msg "Dependency ${name} is at ${actual}, lock expects ${expected}")
		if(GAMEENGINE_STRICT_DEPENDENCY_LOCK)
			message(FATAL_ERROR "${msg}")
		else()
			message(WARNING "${msg}")
		endif()
	else()
		message(STATUS "Dependency ${name}: ${actual} (locked)")
	endif()
endfunction()

# ---- Box3D ------------------------------------------------------------------------------------
if(GAMEENGINE_WITH_PHYSICS)
	gameengine_verify_dependency(box3d)

	# Box3D hides samples, tests and docs when it is not the top-level project.
	set(BUILD_SHARED_LIBS OFF)
	set(BOX3D_DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
	set(BOX3D_DISABLE_SIMD OFF CACHE BOOL "" FORCE)
	add_subdirectory("${GAMEENGINE_RESOURCES_DIR}/box3d" "${CMAKE_BINARY_DIR}/_deps/box3d" EXCLUDE_FROM_ALL SYSTEM)
	set_target_properties(box3d PROPERTIES FOLDER "ThirdParty")

	# MinGW-w64 GCC does not realign the stack to 32 bytes (GCC bug 54412), so Box3D's AVX2 path
	# faults on aligned spills (vmovaps to the stack). Have the assembler emit unaligned moves
	# instead; requires binutils >= 2.38. Verified with GCC 13.2 / binutils 2.42.
	if(MINGW AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
		target_compile_options(box3d PRIVATE "-Wa,-muse-unaligned-vector-move")
	endif()
endif()

# ---- ozz-animation ----------------------------------------------------------------------------
# Runtime and offline libraries only. Its tools, samples, howtos and tests stay off, so its bundled GLFW, gtest and
# jsoncpp never enter the build. Its CMake writes only under the binary dir. Never build its BUILD_CLANG_FORMAT
# target: it reformats the read-only sources in place (it is not part of `all`).
if(GAMEENGINE_WITH_ANIMATION)
	gameengine_verify_dependency(ozz-animation)
	if(CMAKE_VERSION VERSION_LESS 3.30)
		message(FATAL_ERROR "ozz-animation needs CMake 3.30 or later (this is ${CMAKE_VERSION}). "
			"Upgrade CMake, or configure with -DGAMEENGINE_WITH_ANIMATION=OFF.")
	endif()
	set(BUILD_SHARED_LIBS OFF)
	# The engine uses the DLL runtime (/MD, /MDd); ozz defaults to the static one.
	set(ozz_build_msvc_rt_dll ON CACHE BOOL "" FORCE)
	foreach(ozz_option IN ITEMS ozz_build_tools ozz_build_fbx ozz_build_gltf ozz_build_data ozz_build_samples
			ozz_build_howtos ozz_build_tests ozz_build_postfix ozz_build_simd_ref)
		set(${ozz_option} OFF CACHE BOOL "" FORCE)
	endforeach()
	add_subdirectory("${GAMEENGINE_RESOURCES_DIR}/ozz-animation" "${CMAKE_BINARY_DIR}/_deps/ozz" EXCLUDE_FROM_ALL SYSTEM)
	foreach(ozz_target IN ITEMS ozz_base ozz_options ozz_animation ozz_animation_offline ozz_geometry)
		set_target_properties(${ozz_target} PROPERTIES FOLDER "ThirdParty/ozz")
	endforeach()
	# Only ozz's own code: the engine's targets include ozz's headers as SYSTEM and keep their own warning settings.
	add_library(gameengine_ozz INTERFACE)
	target_link_libraries(gameengine_ozz INTERFACE ozz_animation_offline ozz_animation ozz_base)
	add_library(gameengine::ozz ALIAS gameengine_ozz)
endif()

# ---- Lua and sol2 -----------------------------------------------------------------------------
# Lua 5.4 compiled as C++, so its errors are C++ exceptions: they unwind through engine code, running destructors,
# instead of longjmp-ing over it. Only the library is built: lua.c, onelua.c and ltests.c are the interpreter, a
# one-file build and the Lua team's test hooks. engine_lua_user.h fixes the string hash seed, so a script's run repeats
# exactly. sol2 is header-only; its users include Lua's headers without extern "C", and keep every safety check.
if(GAMEENGINE_WITH_SCRIPTING)
	gameengine_verify_dependency(lua)
	gameengine_verify_dependency(sol2)
	set(_lua_dir "${GAMEENGINE_RESOURCES_DIR}/lua")
	set(_lua_sources "")
	foreach(lua_file IN ITEMS lapi lauxlib lbaselib lcode lcorolib lctype ldblib ldebug ldo ldump lfunc lgc linit
			liolib llex lmathlib lmem loadlib lobject lopcodes loslib lparser lstate lstring lstrlib ltable ltablib ltm
			lundump lutf8lib lvm lzio)
		list(APPEND _lua_sources "${_lua_dir}/${lua_file}.c")
	endforeach()
	# Some Lua sources are patched copies that charge the work a script decides against its budget (fix F2).
	include("${CMAKE_CURRENT_LIST_DIR}/thirdparty/lua_budget/lua_budget.cmake")
	gameengine_patch_lua_budget(_lua_sources "${_lua_dir}")
	set_source_files_properties(${_lua_sources} PROPERTIES LANGUAGE CXX)
	# Lua's os.tmpname calls tmpnam, which the NDK marks deprecated. The source is Lua's own, so only the warning goes.
	set_source_files_properties("${_lua_dir}/loslib.c" PROPERTIES
		COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wno-deprecated-declarations>")
	add_library(gameengine_lua STATIC EXCLUDE_FROM_ALL ${_lua_sources})
	target_include_directories(gameengine_lua SYSTEM PUBLIC "${_lua_dir}" "${CMAKE_CURRENT_LIST_DIR}/thirdparty/lua_budget")
	target_include_directories(gameengine_lua PRIVATE "${CMAKE_CURRENT_LIST_DIR}/thirdparty")
	# Debug builds also check every use of Lua's C API, so a mistake in a binding stops at once.
	target_compile_definitions(gameengine_lua PRIVATE "LUA_USER_H=\"engine_lua_user.h\"" "$<$<CONFIG:Debug>:LUA_USE_APICHECK>")
	target_compile_features(gameengine_lua PUBLIC cxx_std_20)
	set_target_properties(gameengine_lua PROPERTIES FOLDER "ThirdParty")
	add_library(gameengine::lua ALIAS gameengine_lua)

	add_library(gameengine_sol2 INTERFACE)
	target_include_directories(gameengine_sol2 SYSTEM INTERFACE "${GAMEENGINE_RESOURCES_DIR}/sol2/include")
	target_link_libraries(gameengine_sol2 INTERFACE gameengine_lua)
	# ALWAYS_UNSAFE: an exception thrown by engine code bound to Lua is caught where Lua called it and becomes an
	# ordinary Lua error with its message, which a script's pcall can catch, rather than passing through Lua's own frames.
	# PRINT_ERRORS off: the safeties would also write each error to std::cerr; the engine reports them itself.
	target_compile_definitions(gameengine_sol2 INTERFACE SOL_USING_CXX_LUA=1 SOL_ALL_SAFETIES_ON=1 SOL_EXCEPTIONS_ALWAYS_UNSAFE=1
		SOL_PRINT_ERRORS=0)
	# sol2's templates put more sections in one object file than MSVC allows by default.
	target_compile_options(gameengine_sol2 INTERFACE "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
	add_library(gameengine::sol2 ALIAS gameengine_sol2)
	unset(_lua_dir)
	unset(_lua_sources)
endif()

# ---- GameNetworkingSockets --------------------------------------------------------------------
if(GAMEENGINE_WITH_GNS)
	gameengine_verify_dependency(GameNetworkingSockets)

	# GNS requires protobuf (protoc and libprotobuf of the same version). protobuf v21.12 is the last release without
	# Abseil; it is built from resources into this build folder. A cross build (Android) cannot run its own protoc, so
	# it takes the host's from a Windows build: GAMEENGINE_HOST_PROTOC.
	include("${CMAKE_CURRENT_LIST_DIR}/GameEngineExternalBuild.cmake")
	gameengine_verify_dependency(protobuf)
	set(_protobuf_args -Dprotobuf_BUILD_TESTS=OFF -Dprotobuf_BUILD_SHARED_LIBS=OFF -Dprotobuf_WITH_ZLIB=OFF
		-Dprotobuf_MSVC_STATIC_RUNTIME=OFF -Dprotobuf_BUILD_LIBPROTOC=OFF)
	if(CMAKE_CROSSCOMPILING)
		if(NOT GAMEENGINE_HOST_PROTOC AND GAMEENGINE_HOST_BUILD_DIR)
			set(GAMEENGINE_HOST_PROTOC "${GAMEENGINE_HOST_BUILD_DIR}/_deps/protobuf-install/bin/protoc.exe")
		endif()
		if(NOT EXISTS "${GAMEENGINE_HOST_PROTOC}")
			message(FATAL_ERROR "A cross build with GNS needs GAMEENGINE_HOST_PROTOC: protoc.exe from a Windows build "
				"(build-*/_deps/protobuf-install/bin/protoc.exe).")
		endif()
		list(APPEND _protobuf_args -Dprotobuf_BUILD_PROTOC_BINARIES=OFF)
		set(GNS_HOST_PROTOC "${GAMEENGINE_HOST_PROTOC}" CACHE FILEPATH "" FORCE)
	endif()
	gameengine_external_build(protobuf SOURCE "${GAMEENGINE_RESOURCES_DIR}/protobuf" ARGS ${_protobuf_args})
	set(Protobuf_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
	unset(_protobuf_args)

	if(WIN32)
		set(USE_CRYPTO "BCrypt" CACHE STRING "" FORCE)
	else()
		# AES, SHA-256 and the 25519 curves from BoringSSL (GNS's libsodium option is x86 only).
		gameengine_verify_dependency(boringssl)
		gameengine_external_build(boringssl SOURCE "${GAMEENGINE_RESOURCES_DIR}/boringssl"
			ARGS -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF)
		set(OPENSSL_ROOT_DIR "${boringssl_INSTALL_DIR}" CACHE PATH "" FORCE)
		set(OPENSSL_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
		# BoringSSL is C++ inside, so whatever links libcrypto.a needs the C++ runtime, even GNS's plain-C symbol
		# checks. Found here first so the target carries it; GNS's own find_package then reuses the target.
		find_package(OpenSSL REQUIRED)
		if(ANDROID)
			set_property(TARGET OpenSSL::Crypto APPEND PROPERTY INTERFACE_LINK_LIBRARIES c++_static c++abi)
		endif()
		set(USE_CRYPTO "OpenSSL" CACHE STRING "" FORCE)
		set(USE_CRYPTO25519 "OpenSSL" CACHE STRING "" FORCE)
	endif()
	set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
	set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
	set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
	set(ENABLE_ICE OFF CACHE BOOL "" FORCE)
	add_subdirectory("${GAMEENGINE_RESOURCES_DIR}/GameNetworkingSockets" "${CMAKE_BINARY_DIR}/_deps/gns" EXCLUDE_FROM_ALL SYSTEM)
	include("${CMAKE_CURRENT_LIST_DIR}/thirdparty/gns_loopback/gns_loopback.cmake")
	gameengine_patch_gns_loopback_client(GameNetworkingSockets_s "${GAMEENGINE_RESOURCES_DIR}/GameNetworkingSockets")
	if(USE_CRYPTO STREQUAL "OpenSSL" AND DEFINED boringssl_INSTALL_DIR)
		# Two OpenSSL calls GNS makes are gone from BoringSSL: a patched copy of the HMAC file replaces the original,
		# and a force-included header stands in for CRYPTO_cleanup_all_ex_data. Resources stay untouched.
		set(_gns_patch "${CMAKE_CURRENT_LIST_DIR}/thirdparty/gns_boringssl")
		get_target_property(_gns_sources GameNetworkingSockets_s SOURCES)
		list(TRANSFORM _gns_sources REPLACE "^.*common/crypto_digest_opensslevp\\.cpp$" "${_gns_patch}/crypto_digest_opensslevp.cpp")
		set_target_properties(GameNetworkingSockets_s PROPERTIES SOURCES "${_gns_sources}")
		target_include_directories(GameNetworkingSockets_s PRIVATE "${GAMEENGINE_RESOURCES_DIR}/GameNetworkingSockets/src/common")
		target_compile_options(GameNetworkingSockets_s PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${_gns_patch}/gns_boringssl_compat.h>")
		unset(_gns_patch)
		unset(_gns_sources)
	endif()
endif()

# ---- Texture encoders ----------------------------------------------------------------------------
# What packing a game compresses its textures with (Milestone 14, slice 6a), from folders inside the pinned Filament checkout:
# Arm's astcenc, whole, as tinyexr carries it (Apache 2.0), and stb_dxt.h (public domain or MIT). Only engine_package links it.
# Built for SSE4.1 and POPCNT, which processors have had since about 2008 and packing asks for before it starts: AVX2 writes the
# same bytes only 1 to 14 % sooner (docs/evidence/m14-textures). A phone packs nothing, so an Android build has none.
set(_astcenc "${GAMEENGINE_RESOURCES_DIR}/filament/third_party/tinyexr/deps/astcenc")
set(_stb_dxt "${GAMEENGINE_RESOURCES_DIR}/filament/third_party/stb")
if(NOT ANDROID AND EXISTS "${_astcenc}/astcenc.h" AND EXISTS "${_stb_dxt}/stb_dxt.h")
	file(GLOB _astcenc_files "${_astcenc}/*.cpp")
	add_library(gameengine_texture_encoders STATIC ${_astcenc_files})
	target_include_directories(gameengine_texture_encoders SYSTEM PUBLIC "${_astcenc}" "${_stb_dxt}")
	if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")
		target_compile_definitions(gameengine_texture_encoders PRIVATE ASTCENC_SSE=41 ASTCENC_AVX=0 ASTCENC_POPCNT=1 ASTCENC_F16C=0)
		if(NOT MSVC)
			target_compile_options(gameengine_texture_encoders PRIVATE -msse4.1 -mpopcnt)
		endif()
	endif()
	if(MSVC)
		target_compile_options(gameengine_texture_encoders PRIVATE /w)
	else()
		target_compile_options(gameengine_texture_encoders PRIVATE -w)
	endif()
	set_target_properties(gameengine_texture_encoders PROPERTIES FOLDER "ThirdParty")
	message(STATUS "Texture encoders: Filament's astcenc and stb_dxt")
else()
	message(STATUS "Texture encoders: none in this build (it cannot compress a game's textures)")
endif()
unset(_astcenc)
unset(_stb_dxt)

# ---- meshoptimizer ----------------------------------------------------------------------------
# Levels of detail of models (Milestone 12, slice 3) are made by meshoptimizer 0.18, the copy the pinned Filament carries
# in third_party/meshoptimizer and builds as its target `meshoptimizer` with its own flags. A second target over the same
# sources would give duplicate symbols, so that one is linked. Filament is added long after engine_assets and only where
# something draws, hence a function the root calls last. Without Filament models keep their full detail, and importing
# one that asks for levels says so.
function(gameengine_link_meshoptimizer)
	if(NOT TARGET meshoptimizer OR NOT TARGET engine_assets)
		message(STATUS "Levels of detail: not made in this build (no Filament, so no meshoptimizer)")
		return()
	endif()
	if(MSVC)
		# Its own /W4 comes after Filament's /W0, and our C++20 after Filament's /std:c++latest: cl warns of each (D9025) for
		# every file. Filament's flags alone are left; the property is of this build's target, resources stay untouched.
		get_target_property(_mo_options meshoptimizer COMPILE_OPTIONS)
		list(REMOVE_ITEM _mo_options /W4)
		set_property(TARGET meshoptimizer PROPERTY COMPILE_OPTIONS ${_mo_options})
		set_property(TARGET meshoptimizer PROPERTY CXX_STANDARD)
	endif()
	target_link_libraries(engine_assets PRIVATE meshoptimizer)
	target_compile_definitions(engine_assets PRIVATE ENGINE_ASSETS_HAVE_MESHOPTIMIZER)
	message(STATUS "Levels of detail: Filament's meshoptimizer")
endfunction()
