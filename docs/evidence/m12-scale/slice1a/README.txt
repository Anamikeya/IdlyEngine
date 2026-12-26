Milestone 12, slice 1a: 20,000 entities after it, 2026-12-22. Ryzen 7 5800X / RTX 3080, Release, Windows 10.

editor/edit_20000*.txt  hidden editor, editing, 10 s each, by ../../m12-baseline/tools/run_baseline.py (M12_EVIDENCE set to
                        this folder); compare with the files of the same name in ../../m12-baseline/editor
editor/live_drag.txt    the printed cost of a drag step, three times (5800X / -)
mcp/*.txt               round trips on the hidden editor through engine_mcp; each waits for an editing frame
timed_tests.txt         the two tests that assert the slice's times, three times (5800X / -)

The districts: generate_district.py --pieces 20000 [--models Models], made in a scratch folder and deleted.
All of it was measured again after the review's fixes, on the build that was committed and tested: engine_editor.exe
1bb0f275..., the program_sha256 in each editor log.
timed_tests.txt also prints Quick Open's ranking over 20,000 names that all begin with what is typed: 3.6 ms, over the 2 ms
that a district's mix of names meets. It is not asserted.
Other programs used 7 to 14 % of the CPU before the runs (cpu_use_before_percent in each file).
