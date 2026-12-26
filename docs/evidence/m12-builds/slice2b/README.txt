Milestone 12, slice 2b: builds, tests and references, 2026-12-25 (e3f9391 plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source, header and material of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the new materials were compiled for mobile and the three APKs built. None was installed or run.
                        After these two builds only tests changed (play_parity_tests, editor_package_tests). Built again on both, exit 0,
                        with no warning.
*_after_review.log      the last builds, after the review's changes (DesktopRenderer.cpp, two materials, tests): only what changed was
                        compiled. Exit 0, 0 lines with "warning" on both; the three APKs were built again. The Windows log is the last of
                        three builds; the tests were compiled in the two before it, also with 0 warnings.
ctest_summary.txt       the full suite on the last build: 1,092 of 1,092 passed. An earlier run, before the review, failed two:
                        editor_package_tests counted 18 files of a package, now 22 (four materials more), and the new parity case asked
                        for more than holds (the same object each frame, where only the placements are shared).
ctest_list.txt          its names; all 1,080 of ../slice2a/ctest_list.txt are among them
references_after.txt    ../../m12-baseline/tools/record_references.py on the last Windows build: the same as slice 0's
