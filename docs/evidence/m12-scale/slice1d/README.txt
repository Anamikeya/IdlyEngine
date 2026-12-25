Milestone 12, slice 1d: reading and writing scenes before it (8037806) and with it, 2026-12-25. Ryzen 7 5800X / RTX 3080,
Release, Windows 10.

timed_tests.txt         editor_ux_tests.opening_and_saving_twenty_thousand_pieces_meets_its_times (5800X / -): the editor
                        opens and saves 20,000 pieces from and to a file, medians of 9; then the parts. Two scenes: the
                        audit's pieces (scale_costs), and the same turned and scaled, with numbers of 17 digits. First the
                        committed test, then the slice without its changes to Scene.cpp and CommandBus.cpp, then earlier
                        runs. Three of those missed (298, 355 and 411 ms): every part was slower, including the scene copy;
                        cause not identified, other load suspected.
mcp_open_save.txt       tools/mcp_open_save.py on the hidden editor (5800X / 3080): round trips of scene_open and scene_save on
                        the generated district of 20,000, medians of 11. Another scene of 20,000 is open each time. No run of
                        the editor before this slice was made: the audit's own is in ../../m12-audit/baseline.md.
trace.txt               tools/compare_serialization.py: tools/serialization_trace.cpp built with the engine of 8037806 and with
                        this one. Each of 156,597 lines is a result: every .scene of the repository and every reference, read
                        and written; 4,000 random scenes with every component and numbers of any bits, 2,547 of them valid,
                        written and read back, the other 1,453 refused by the writer; 150,000 damaged texts; files around
                        256 MiB. Text hashes, error codes and messages are identical.
commit_trace.txt        ../slice1c/tools/compare_trace.py against 8037806: the whole-scene check and commit, which this slice
                        changed as well, give the same in 60,378 steps.
tools/break_on_purpose.py   breaks the slice's code in 17 places, one at a time, in a scratch folder; its log is
                        ../../m12-builds/slice1d/broken_on_purpose.txt.

One thing differs and is not in the trace: the words of a refusal when the stream throws while it is read. The engine sets no
stream to do so.
- A stream buffer that throws loses what it gave in that read of up to 64 KiB, so the refusal may name an earlier record.
- A stream with exceptions(failbit) or exceptions(eofbit) now throws as soon as a read reaches its end, which for a file under
  64 KiB is the first one. A malformed file is then refused with "Scene input stream threw an I/O failure", where the old
  reader could still name the record ("Malformed MESH record"). A valid scene was refused on such a stream before too.
  Run with the code of 8037806 and with this one: a valid scene, a bad header, a bad entity and a bad record.
Each is refused all the same.
