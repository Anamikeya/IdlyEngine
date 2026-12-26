Milestone 12, slice 1d: builds, tests and references, 2026-12-25 (8037806 plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source and header of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 254 steps, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the three APKs were built. None was installed or run.
                        After these two builds only tests were changed: Tests/Editor/editor_ux_tests.cpp (the timed case is
                        one round) and Engine/Core/tests/CoreTests.cpp (the RAGBONE limit's words). Built again on Windows,
                        and CoreTests.cpp on Android too, with no warning.
ctest_summary.txt       the full suite after that: 1,077 of 1,077 passed
ctest_list.txt          its names; all 1,076 of ../slice1c/ctest_list.txt are among them (engine.core.acceptance holds 44
                        cases, 40 before)
references_after.txt    ../../m12-baseline/tools/record_references.py on the last Windows build: the same as slice 0's
broken_on_purpose.txt   ../../m12-scale/slice1d/tools/break_on_purpose.py: the code broken in 17 places, one at a time, and the
                        cases of engine_core_tests that failed for each. At least one did for every one of them. Run
                        before the RAGBONE case was added.
