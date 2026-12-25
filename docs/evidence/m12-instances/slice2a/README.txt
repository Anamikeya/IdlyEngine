Milestone 12, slice 2a: instance sets as data, 2026-12-25 (72661ee plus this slice, before it was committed)
Every time was taken on an AMD Ryzen 7 5800X; nothing here draws.

costs_and_round_trip.txt   tools/check_instances.py: generated districts of 20,000 and 200,000 pieces as instance sets (tools/district,
                           --mode instances, 200 sets) read, written, read again and compared, and committed; then 200 single edits
                           of a set of 65,536 with undo and redo compared with the scene before and after; and the 20,000 opened
                           headless by this engine and by Milestone 10's player (build-m10-windows-msvc-release), which refuses it
                           by the record's name. The memory is the process's private bytes, so it includes the allocator's slack
                           and the redo steps' second copy of a block.
old_scenes_trace.txt       tools/compare_serialization.py: slice 1d's trace (every .scene of the repository, 4,000 random scenes, 150,000
                           damaged texts, files round the 256 MiB limit) on the sources of 72661ee and on these. The 33 lines
                           that differ are damaged texts into which the trace puts the word INSTANCES as an unknown record.
broken_on_purpose.txt      tools/break_on_purpose.py: the code broken in 25 places, one at a time, and the cases of engine_core_tests
                           that failed for each. At least one did for every one of them.
overflow_check_cost.txt    tools/overflow_check_cost.py: the same costs with and without the check that refuses placements which would
                           overflow in the world, run in turn. No difference shows: one run without the check was
                           slower than the others. Other programs were using about three cores of the machine at the time,
                           and earlier runs, not kept, were up to twice as slow in every part, writing included, with the
                           check and without it.
timed_tests.txt            the timed cases of slices 1a to 1d again, one after another, on this build: every one passed
