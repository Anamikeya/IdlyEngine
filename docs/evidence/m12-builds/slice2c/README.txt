Milestone 12, slice 2c: builds, tests and references, 2026-12-25 (2f94581 plus this slice with the
review's changes, before it was committed). All of it was taken again after the review.

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source, header and material of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the three APKs were built. None was installed or run.
ctest_summary.txt       the full suite on that Windows build: 1,126 of 1,126 passed (1,120 before the review's six new cases)
ctest_list.txt          its names; all 1,092 of ../slice2b/ctest_list.txt are among them
references_after.txt    ../../m12-baseline/tools/record_references.py on that build: the same as slice 2b's, and so as slice 0's
