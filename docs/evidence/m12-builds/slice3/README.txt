Milestone 12, slice 3: builds, tests and references, 2026-12-26 (3cf26ba plus this slice, before it was committed)

windows_build.log        tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source, header and material of
                         Engine, Tests, Games, Samples and Templates was touched: exit 0, 0 lines with "warning"
android_build.log        tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                         "warning"; the three APKs were built. None was installed or run.
meshoptimizer_build.log  Filament's meshoptimizer target alone, cleaned and built on both, without ccache: 0 warnings. As
                         first linked, cl gave D9025 twice for each of its files (its /W4 after Filament's /W0, our C++20 after
                         Filament's /std:c++latest); gameengine_link_meshoptimizer leaves it Filament's flags alone.
ctest_summary.txt        the full suite on that Windows build: 1,146 of 1,146 passed. Six full runs before the slice's
                         review: three passed whole. Three failed cases that assert a time, in code this slice does not
                         touch, while other programs of the PC (a file synchroniser, the virus scanner) were busy:
                         1. editor_ux_tests' editing and editor_remote_tests' page of 20,000 (and a renderer test since corrected)
                         2. editor_ux_tests' opening and saving of 20,000, and horde_tests.a_thousand_agents_step_quickly
                         3. horde_tests.a_thousand_agents_step_quickly again (1.106 ms against 1.0; alone 0.47 to 0.56)
                         After the review five: the first passed whole (before the last change of the import), the last is the
                         one kept. Between them, on the final build, three failed:
                         4. and 5. while another program of this PC took 15 cores: editor_ux_tests' and editor_remote_tests'
                            cases of 20,000, and once player_tests' hidden timed run
                         6. editor_ux_tests' editing of 20,000 (Quick Open over its 2 ms); it passed in the run after it
ctest_list.txt           its names; all 1,126 of ../slice2c/ctest_list.txt are among them
references_after.txt     ../../m12-baseline/tools/record_references.py on that build: the same as slice 2c's, and so as slice 0's
