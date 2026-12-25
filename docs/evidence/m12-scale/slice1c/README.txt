Milestone 12, slice 1c: 20,000 entities before it (7ece0ae) and with it, 2026-12-22. Ryzen 7 5800X / RTX 3080, Release,
Windows 10.

timed_tests.txt         editor_ux_tests.structural_edits_of_twenty_thousand_pieces_meet_their_times, three times (5800X / -).
                        It asserts the slice's targets and prints: 20,000 pieces made as one step, undone and redone; one
                        edit of each kind through EditorSession; what building the next frame costs after an edit, by part;
                        and the same edits on a bus made to commit whole scenes, the old way.
mcp/edits_20000_*.txt   tools/mcp_edits.py on the hidden editor: before, after, before, after, one behind the other
                        (5800X / 3080). `edit` is a call's own round trip, `after` that of an editor_status sent at once
                        behind it, which pays for the frame the edit made. Medians of 11; the undos back to back of 15. The
                        program's SHA-256 and the CPU use of other programs before and after stand in each file: 8 to 12 %
                        in all four. They replace a first pair that was not taken under equal load (19 % before, 9 % after;
                        undo 111 and 37 ms; back to back 138 and 41, medians of only 5).
                        The "before" editor was built in the same build folder from 7ece0ae's CommandBus, Scene and
                        EditorSession, the only engine code this slice changes.
trace.txt               tools/compare_trace.py: tools/trace.cpp built with the Scene, ECS and Commands of 7ece0ae and with
                        this slice's, with the flags of the build. 12 random runs, 60,378 batches, undos, redos and
                        transactions taken back, printed with a hash of the scene, the world matrices, the lists of children
                        and what a watch and the listener were told. The two texts are identical, refusals and their
                        operation included; the whole hashes and how many steps of each kind stand in the file. 1,453 steps
                        hold a ReplaceScene, alone or between other commands. CreateEntities is not in it: 7ece0ae has none.
                        This is the check against the old code itself; CoreTests' reference shares code with the new way.
tools/break_on_purpose.py   breaks the slice's code in 18 places, one at a time, in a scratch folder; its log is
                        ../../m12-builds/slice1c/broken_on_purpose.txt.

The district: tools/district/generate_district.py --pieces 20000, made in a scratch folder and deleted.

Why an undo over MCP cost more than an entity_set, and what is left (criterion: slice 1a's 164 against 47 ms):
  A call is answered between two frames, so it takes what is left of a frame (36 to 38 ms here) and its own work.
  1. The undo copied and committed the whole scene: about 70 ms on top (105 and 109 against 36 and 37). Gone: 37 against 37.
  2. It also counted as a change of the scene's structure, so the next frame made its lists again, about 28 ms, which undo
     after undo pays each time (128 here, 164 in slice 1a). Gone for moves: 36 and 37.
  Left: 2. after a change that is one of structure (create, delete, reparent, a name or component; the edit itself, its undo
  and its redo): 63 to 65 against 37 ms. By part (timed_tests.txt, 5800X / -) building that frame takes 31.6 ms and not 7.9:
  the frame's copy of all records 13.6, the mesh bindings 5.4 more, physics comparing every component 4.6. The rest of the 28
  is the Hierarchy's rows (1.3, slice 1a) and what was not attributed (about 3). It is the frame's work, for slice 2 on.
