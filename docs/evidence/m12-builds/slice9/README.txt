Milestone 12, slice 9: the final builds, tests and references, 2026-12-26 (efe9a48 plus this slice, before it was committed)

windows_build.log     tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source, header and material of
                      Engine, Tests, Games, Samples and Templates (315 files) was touched: 297 steps, exit 0, 0 lines with "warning"
android_build.log     tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: 266 steps, exit 0, 0 lines with
                      "warning"; the four APKs were built (bytes): ThirdPerson 20,121,230, PhysicsShooter 36,718,223, DeadSignal
                      31,151,766, District 27,444,881. None was installed or run.
android_build_after_review.log   the review then changed one source, Engine/Android/src/android_main.cpp: built again, 5 steps, exit 0, 0 lines
                      with "warning", three APKs packed again at the same sizes. The Windows build had nothing to do.
ctest_summary.txt     the full suite, -j 8, run again after the review: 1,191 of 1,191 passed
ctest_list.txt        its names: those of ../slice6/ctest_list.txt, and all 979 of ../../m12-baseline/ctest_list_m11_979.txt among them
references_after.txt  ../../m12-baseline/tools/record_references.py on that build: the same as slice 6's, and the same again after the review
docs_diff_stat.txt    git diff --stat of docs/ without docs/evidence, 7469abc (Milestone 11) to this slice, the report included (criterion 20)

A build from a fresh folder was not done: each new Windows build folder can raise a firewall prompt, and this slice was not to make one.
