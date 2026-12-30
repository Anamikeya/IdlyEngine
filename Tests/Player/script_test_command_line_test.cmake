# engine_player --test (Milestone 14, slice T1), as an assistant or a person runs it: a project's tests, one file, one test;
# the exit code 0, 1 for a failed test and 2 for a mistake or a run that could not be made; the results file the same twice;
# and the switches it refuses. Run by CTest:
#   cmake -DPLAYER=<engine_player.exe> -DPROJECT=<the Physics Shooter> -DFOLDER=<a folder of the test's own>
#         -P script_test_command_line_test.cmake
foreach(required PLAYER PROJECT FOLDER)
	if(NOT ${required})
		message(FATAL_ERROR "script_test_command_line_test.cmake needs -D${required}=...")
	endif()
endforeach()
file(REMOVE_RECURSE "${FOLDER}")
file(MAKE_DIRECTORY "${FOLDER}")
function(run expected_code expected_text)
	execute_process(COMMAND "${PLAYER}" ${ARGN} RESULT_VARIABLE code OUTPUT_VARIABLE output ERROR_VARIABLE errors TIMEOUT 60 WORKING_DIRECTORY "${FOLDER}")
	string(FIND "${output}${errors}" "${expected_text}" found)
	if(NOT code EQUAL expected_code OR found EQUAL -1)
		message(FATAL_ERROR "engine_player ${ARGN} exited with ${code}, not ${expected_code}, or did not say '${expected_text}':\n${output}\n${errors}")
	endif()
endfunction()

run(0 "4 tests: 4 passed, 0 failed" --test "${PROJECT}" --results "${FOLDER}/first.json")
run(0 "4 tests: 4 passed, 0 failed" --test --project "${PROJECT}" --results "${FOLDER}/second.json")
file(READ "${FOLDER}/first.json" first)
file(READ "${FOLDER}/second.json" second)
if(NOT first STREQUAL second OR NOT first MATCHES "^{\"passed\":4,\"failed\":0,\"errors\":0,\"tests\":")
	message(FATAL_ERROR "The results differ between two runs, or are not results:\n${first}\n${second}")
endif()
run(0 "1 test: 1 passed" --test "${PROJECT}" --only "E out of reach does nothing")
run(0 "4 tests: 4 passed" --test "${PROJECT}" --only "Tests/scripts.test")
run(2 "no test file or test named" --test "${PROJECT}" --only "Tests/other.test")

# A project of its own: no tests, then one that fails, then one with a mistake, from inside its folder.
file(WRITE "${FOLDER}/Game.project" "ENGINE_PROJECT 1\nname \"Small\"\nstart_scene \"main.scene\"\n")
file(WRITE "${FOLDER}/main.scene" "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Box\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 0\n")
run(2 "has no tests" --test)
file(WRITE "${FOLDER}/Tests/box.test" "test \"The box\"\ntick 2: expect \"Box\" x is 1\n")
run(1 "Tests/box.test:2: tick 2: expected \"Box\" x is 1; it was 0" --test)
file(WRITE "${FOLDER}/Tests/wrong.test" "test \"Wrong\"\ntick 2: expect \"Bix\" exists\n")
run(2 "Tests/wrong.test:2: mistake in the test: there is no entity named \"Bix\"" --test .)
run(1 "1 test: 0 passed, 1 failed" --test --only "The box")

run(2 "a packed game holds no tests" --test --pack "${FOLDER}/none.pak")
run(2 "needs a project's folder" --test "${FOLDER}/none")
run(2 "--test takes only" --test "${PROJECT}" --ticks 5)
run(2 "Unknown argument '--onyl'" --test "${PROJECT}" --onyl x)
run(1 "need --test" --only x)
run(2 "Game.project" --test "${PROJECT}/Assets")
