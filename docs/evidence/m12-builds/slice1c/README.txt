Milestone 12, slice 1c: builds, tests and references, 2026-12-22 (7ece0ae plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source and header of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 254 steps, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the three APKs were built. None was installed or run.
                        No source, header or test was changed after these two builds.
ctest_summary.txt       the full suite on that Windows build: 1,076 of 1,076 passed
ctest_list.txt          its names; all 1,074 of ../slice1b/ctest_list.txt are among them (engine_core_tests is one of them,
                        engine.core.acceptance, whatever number of cases it holds: 40 now, 37 before)
references_after.txt    ../../m12-baseline/tools/record_references.py on that build: the same as slice 0's
broken_on_purpose.txt   ../../m12-scale/slice1c/tools/break_on_purpose.py: the slice's code broken in 18 places, one at a
                        time, and the tests that failed for each. At least one did for every one of them; all pass on the
                        code as it is. All of engine_core_tests was run, and the eight cases the script names of
                        physics_scene_tests and editor_ux_tests, so others may fail as well.
