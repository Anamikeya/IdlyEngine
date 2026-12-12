# Builds a third-party CMake project from GAMEENGINE_RESOURCES_DIR at configure time and installs it under the build
# folder, for dependencies that other dependencies find with find_package (GNS finds protobuf and OpenSSL that way).
# The sources are only read: the project's own build folder and install prefix are both under CMAKE_BINARY_DIR.
#
#   gameengine_external_build(<name> SOURCE <dir> [ARGS <cache args>...])
#
# Sets <name>_INSTALL_DIR in the caller and appends it to CMAKE_PREFIX_PATH. The build runs again only when its
# arguments change (a stamp file holds them), so re-configures cost nothing.

function(gameengine_external_build name)
	cmake_parse_arguments(PARSE_ARGV 1 ARG "" "SOURCE" "ARGS")
	set(_build "${CMAKE_BINARY_DIR}/_deps/${name}-build")
	set(_install "${CMAKE_BINARY_DIR}/_deps/${name}-install")
	set(_stamp "${_install}/.gameengine-stamp")

	set(_args
		-G "${CMAKE_GENERATOR}"
		"-DCMAKE_INSTALL_PREFIX=${_install}"
		"-DCMAKE_BUILD_TYPE=Release"
		-DCMAKE_POLICY_VERSION_MINIMUM=3.5
		-DCMAKE_POSITION_INDEPENDENT_CODE=ON
		-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL)
	foreach(_var IN ITEMS CMAKE_MAKE_PROGRAM CMAKE_C_COMPILER CMAKE_CXX_COMPILER CMAKE_TOOLCHAIN_FILE ANDROID_ABI
			ANDROID_PLATFORM ANDROID_STL CMAKE_ANDROID_NDK)
		if(DEFINED ${_var} AND NOT "${${_var}}" STREQUAL "")
			list(APPEND _args "-D${_var}=${${_var}}")
		endif()
	endforeach()
	list(APPEND _args ${ARG_ARGS})
	string(SHA256 _key "${ARG_SOURCE};${_args}")

	set(_previous "")
	if(EXISTS "${_stamp}")
		file(READ "${_stamp}" _previous)
	endif()
	if(NOT _previous STREQUAL _key)
		message(STATUS "${name}: building into ${_install} (once per build folder)")
		file(REMOVE_RECURSE "${_build}" "${_install}")
		execute_process(COMMAND "${CMAKE_COMMAND}" -S "${ARG_SOURCE}" -B "${_build}" ${_args}
			RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
		if(NOT _result EQUAL 0)
			message(FATAL_ERROR "${name}: configure failed\n${_out}")
		endif()
		execute_process(COMMAND "${CMAKE_COMMAND}" --build "${_build}" --target install --config Release
			RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
		if(NOT _result EQUAL 0)
			message(FATAL_ERROR "${name}: build failed\n${_out}")
		endif()
		file(WRITE "${_stamp}" "${_key}")
	endif()

	set(${name}_INSTALL_DIR "${_install}" PARENT_SCOPE)
	list(APPEND CMAKE_PREFIX_PATH "${_install}")
	set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" PARENT_SCOPE)
	# A cross toolchain (the NDK's) searches only under its find roots; the install is one of them.
	if(CMAKE_CROSSCOMPILING)
		list(APPEND CMAKE_FIND_ROOT_PATH "${_install}")
		set(CMAKE_FIND_ROOT_PATH "${CMAKE_FIND_ROOT_PATH}" PARENT_SCOPE)
	endif()
endfunction()
