Milestone 12, slice 2a: builds, tests and references, 2026-12-25 (72661ee plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source and header of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 255 steps, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the three APKs were built. None was installed or run.
                        After these two builds the engine changed in a loop of WholeScene::replace
                        (Engine/Commands/src/CommandBus.cpp) and a comment of Scene.hpp. Built again on both, exit 0, with no warning.
ctest_summary.txt       the full suite after that: 1,080 of 1,080 passed
ctest_list.txt          its names; all 1,077 of ../slice1d/ctest_list.txt are among them (engine.core.acceptance holds 51
                        cases, 44 before)
references_after.txt    ../../m12-baseline/tools/record_references.py on the last Windows build: the same as slice 0's
