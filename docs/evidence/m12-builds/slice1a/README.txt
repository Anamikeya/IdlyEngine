Milestone 12, slice 1a: builds, tests and references, 2026-12-22 (045f11f plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source and header of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 254 steps, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the three APKs were built. None was installed or run.
ctest_summary.txt       the full suite on that Windows build: 1,063 of 1,063 passed
ctest_list.txt          its names; all 1,043 of ../../m12-baseline/ctest_list_slice0.txt are among them
references_after.txt    ../../m12-baseline/tools/record_references.py on that build: the same as slice 0's
