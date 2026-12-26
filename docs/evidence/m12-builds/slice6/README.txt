Milestone 12, slice 6: builds, tests and references, 2026-12-26 (1e9bcf9 plus this slice, before it was committed)

windows_build.log     tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source, header and material of
                      Engine, Tests, Games, Samples and Templates was touched: exit 0, 0 lines with "warning"
android_build.log     tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with "warning"; the
                      three APKs were built. None was installed or run.
*_after_review.log    both built again with the review's fixes (117 and 63 steps): exit 0, 0 lines with "warning"
ctest_summary.txt     the full suite on the build after the review: 1,191 of 1,191 passed (1,184 of 1,184 before it)
ctest_list.txt        its names; all 1,164 of ../slice4/ctest_list.txt are among them
references_after.txt  ../../m12-baseline/tools/record_references.py on the build after the review: the same as slice 4's
