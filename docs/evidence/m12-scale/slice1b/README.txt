Milestone 12, slice 1b: 20,000 entities before it (c225ffb) and with it, 2026-12-22. Ryzen 7 5800X / RTX 3080, Release,
Windows 10. "before" and "after" in a file's name are the two builds, run one after the other in one session with nothing
else started; each log ends with its command, the CPU use of other programs before it and the program's SHA-256.

player_1080p/, editor/  hidden perf runs by tools/measure.py: standing 20 s, the tour with 200 models and 500 agents (3,600
                        ticks), editing at rest and while a piece is dragged, Play in the editor (5800X / 3080)
headless/per_tick.txt   tools/headless_ticks.py: wall time a headless tick, without and with the state written every 20
                        ticks, and the first 16 digits of that JSON's SHA-256, equal before and after for each of three
                        districts (240 ticks, walking and shooting; 5800X / -). Measured again after the slice's review.
mcp/play_<n>_*.txt      Play and Stop on the hidden editor, ../../m12-limits/fixes/F4/tools/mcp_play.py (5800X / 3080). Paths
                        of the scratch folder are cut out. 98,000 pieces: the generator writes at most 99,000.
timed_tests.txt         the two tests that assert the slice's times, three times each: with the slice, and with
                        scene_physics.cpp and physics_world.cpp as they were in c225ffb (5800X / -)

The districts: tools/district/generate_district.py --pieces <n> [--models Models --tour --horde 500], made in a scratch
folder and deleted.

First frame in Play less a steady Play frame, ms (the part F4 found growing about as n^1.5; from mcp/, single runs):
                 20,000   50,000   98,000
  before          163      686      2,043
  with 1b         164      656      1,932
It is as it was: from 20,000 to 50,000 it grows as n^1.5, on to 98,000 as n^1.6. A steady Play frame has no part in it, and
physics had none (reasoned: the slice took about 12 ms a tick of physics away at 20,000 and this did not move). Not
attributed further.
