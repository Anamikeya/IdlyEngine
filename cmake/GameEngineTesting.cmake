# Test executables use Tests/Framework (engine_test_framework). Each executable lists its cases with
# `--list`; after every build the cases are written to a CTest include file so each case is its own
# CTest test and can be filtered, labelled and timed individually.

# For machines slower than a developer's PC, and builds without optimization: every test may take this many times longer.
set(GAMEENGINE_TEST_TIMEOUT_SCALE 1 CACHE STRING "Multiplies the time after which CTest stops a test")

set(GAMEENGINE_TEST_DISCOVERY_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/scripts/DiscoverTests.cmake")

# gameengine_add_test_executable(<target> LABELS <labels...> SOURCES <sources...> LIBRARIES <libs...>
#     [TIMEOUT <seconds>] [SERIAL_CASES <cases...>] [GPU_CASES <cases...|ALL>])
# SERIAL_CASES: cases that assert a time, run with no other test beside them (Milestone 12). Labelled `timing`.
# GPU_CASES: cases that draw, so they need a graphics driver with OpenGL 4.1. Labelled `gpu`.
# GitHub's hosted runners have no such driver and are slower than the PC the times were set on: .github/workflows/ci.yml
# leaves both labels out. Everywhere else they run.
function(gameengine_add_test_executable target)
	cmake_parse_arguments(ARG "" "TIMEOUT" "SOURCES;LIBRARIES;LABELS;SERIAL_CASES;GPU_CASES" ${ARGN})
	if(NOT ARG_TIMEOUT)
		set(ARG_TIMEOUT 60)
	endif()
	math(EXPR ARG_TIMEOUT "${ARG_TIMEOUT} * ${GAMEENGINE_TEST_TIMEOUT_SCALE}")

	add_executable(${target} ${ARG_SOURCES})
	target_link_libraries(${target} PRIVATE engine_test_framework ${ARG_LIBRARIES})
	gameengine_target_defaults(${target})
	set_target_properties(${target} PROPERTIES FOLDER "Tests")

	# A cross build's tests run on the device (cmake/scripts/run_android_tests.ps1), not here: nothing to discover.
	if(CMAKE_CROSSCOMPILING)
		return()
	endif()

	set(ctest_file "${CMAKE_CURRENT_BINARY_DIR}/${target}_tests.cmake")
	string(REPLACE ";" "\\;" labels_escaped "${ARG_LABELS}")
	string(REPLACE ";" "\\;" serial_escaped "${ARG_SERIAL_CASES}")
	string(REPLACE ";" "\\;" gpu_escaped "${ARG_GPU_CASES}")
	add_custom_command(TARGET ${target} POST_BUILD
		COMMAND "${CMAKE_COMMAND}"
			"-DTEST_EXECUTABLE=$<TARGET_FILE:${target}>"
			"-DTEST_PREFIX=${target}."
			"-DTEST_LABELS=${labels_escaped}"
			"-DTEST_TIMEOUT=${ARG_TIMEOUT}"
			"-DTEST_SERIAL_CASES=${serial_escaped}"
			"-DTEST_GPU_CASES=${gpu_escaped}"
			"-DTEST_WORKING_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}"
			"-DCTEST_FILE=${ctest_file}"
			-P "${GAMEENGINE_TEST_DISCOVERY_SCRIPT}"
		BYPRODUCTS "${ctest_file}"
		VERBATIM)

	# Placeholder until the first build so `ctest` reports a clear failure instead of silently passing.
	if(NOT EXISTS "${ctest_file}")
		file(WRITE "${ctest_file}" "add_test(${target}.NOT_BUILT \"${CMAKE_COMMAND}\" -E false)\n")
	endif()
	set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${ctest_file}")
endfunction()
