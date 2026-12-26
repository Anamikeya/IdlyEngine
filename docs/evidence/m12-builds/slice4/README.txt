Milestone 12, slice 4: builds, tests and references, 2026-12-26 (08802c1 plus this slice, before it was committed)

windows_build.log     tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source, header and material of
                      Engine, Tests, Games, Samples and Templates was touched: exit 0, 0 lines with "warning"
android_build.log     tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with "warning" (the first
                      build had 7, float to double, since corrected); the three APKs were built. None was installed or run.
*_test_change.log     gameplay_tests.cpp alone built again after that, for a check of a shot added to one case: 0 warnings
*_after_review.log    both built again with the review's fixes (what they touch: 121 and 70 steps): exit 0, 0 lines with "warning"
ctest_summary.txt     the full suite on that build: 1,164 of 1,164 passed (1,162 of 1,162 before the review)
ctest_list.txt        its names; all 1,146 of ../slice3/ctest_list.txt are among them
references_after.txt  ../../m12-baseline/tools/record_references.py on the build after the review: the same as slice 3's
