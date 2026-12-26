Milestone 12, slice 0: builds, tests and references, 2026-12-22 (afa0733 plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source and header of
                        Engine, Tests, Games, Samples and Templates (284 files) was touched, so all of the engine's own code
                        was compiled again: exit 0, 253 steps, lines with "warning" (case ignored): 0
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, lines with
                        "warning": 0; the three APKs were built. No phone was connected, so none was installed or run.
ctest_summary.txt       the full suite on that Windows build: 1,043 of 1,043 passed. The names are in
                        ../../m12-baseline/ctest_list_slice0.txt; all 1,036 of afa0733 are among them.
references_after.txt    ../../m12-baseline/tools/record_references.py on that build: the six JSON files have the hashes of
                        ../../m12-baseline/reference_json/SHA256SUMS, and script_stress and Dead Signal those in
                        ../../m12-baseline/references.txt.
