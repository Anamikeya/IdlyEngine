Milestone 13, slice 4: the phone, 2026-12-27

Phone: Xiaomi 24116RNC1I, Android 16, SM4635 (6 cores 0xd05 at 1.80 GHz, 2 cores 0xd41 at 2.05 GHz, Adreno 611), 3.5 GB,
1640x720, plugged in. The APKs of this slice's build, installed over the ones of 2026-12-26. Every number here was measured on it
unless it says PC. Made with measure.py (its docstring says how), as docs/evidence/m12-phone/README.txt describes: the first line
after Play is left out, then six lines of 10 s, which are one tour of the district. Raw logs in logs/. By the logs only: nobody
looked at the screen, and no picture was taken.

THE DISTRICT WITH ITS NEW DEFAULTS (started with autopilot 1 and nothing else)

The log says "scale 0.50, msaa 1, fxaa 1, shadows up to 0 within 30 m, autopilot, at most 16 agents skinned" and
"scene district_6000.scene": the budget the user accepted (6,000 pieces, 150 agents, 16 skinned, no shadows, half resolution).

  Run    fps     lowest line    slowest frame    GPU ms      ticks in 10 s    battery
  1      32.6    30.5           39 ms            26 to 36    600 to 601       31 to 32 C
  2      32.2    29.8           59 ms            27 to 36    600 to 601       32 C
  3      32.5    30.5           42 ms            26 to 35    600 to 601       32 to 33 C

The mean is over 30 in every run. NOT every 10 s: one line of 18 is 29.8. 2026-12-26 had 32.6, lowest 30.5, in one run.
district_trial.txt is a run before these with seven lines, made to try the script: 33.1, lowest 30.4. It was called district_1 then, so its
header says district_1; it was renamed when the first run of the three took that name.

Extras still win (extras_win.txt): started with shadows 1, skinned 48, scale 0.6 and scene district_2000.scene, the log names those.

HEAT (heat_district.txt): 12 minutes of play without a pause

  Minute    1     2     3     4     5     6     7     8     9     10    11    12
  fps       32.5  32.6  32.4  32.4  32.5  32.5  32.5  32.5  32.1  32.4  32.4  32.4
  battery   34    34    34    34    34    35    35    35    35    35    35    35 C

No slowing down with heat: mean 32.4 over 71 lines, the lowest 29.9 (the only one under 30), the slowest frame 55 ms, 599 to 601
ticks a line. Android's thermal status stayed 0 (none). The battery's sensor shows whole degrees; the chip's own temperature was not read. In a room, plugged
in, nobody holding it.

THE OTHER GAMES, one run each: Milestone 13 cost them nothing that shows

                      fps     lowest line    slowest frame    GPU ms      2026-12-26
  Third Person        59.9    59.8           27 ms            14 to 19    59.9
  Physics Shooter     59.8    59.8           28 ms            15 to 19    59.9
Both are held at 60 by the screen, so a small cost would not show in the fps; the milliseconds of the frame's parts are the same
too, to 0.5 ms (update 0.7 and 0.8 to 0.9). Dead Signal was built and not run on the phone.

AFTER THE REVIEW the host was changed: it logs its "Graphics:" line also when the game's files do not open. damaged_pack.txt is such a start, with
a District.apk whose pack was cut short on purpose. Then the final APKs were installed and started once each: District 32.5 fps, lowest
30.5 (final_district.txt, one tour); Third Person and Physics Shooter 59.8 (final_*.txt, 20 s each). All other numbers here are from before that change.

MEMORY (dumpsys meminfo again and again for 70 s and 40 s from the start; the most of any sample)

                      PSS       RSS       native heap    graphics
  District            234 MB    349 MB    128 MB         67 MB
  Third Person        162 MB    276 MB     76 MB         30 MB
  Physics Shooter     523 MB    636 MB    293 MB        187 MB
In thousands of KB. A peak between two samples (0.1 to 0.5 s apart) is not seen. There is no older number to compare with.

THE DEVICE TESTS, AS SLICE 4 FOUND THEM (device_tests.txt; corrected since, see the end): 777 passed, 4 failed; 22 of the 26 programs passed whole. Milestone 11: 598 and 2, in 25 programs.
What stands behind the four causes, output by output: failures.txt.

1. an_animator_without_a_graph_is_posed_exactly_as_before (known). 76 values differ by up to 1.9e-4 from numbers recorded on the PC,
   where 1e-6 is allowed. CAUSE, measured: ozz takes fast SSE estimates of 1/x and 1/sqrt(x) on x64, and its portable maths on arm64.
   animation_tests built on the PC with that portable maths (OZZ_BUILD_SIMD_REF, in a scratch folder) fails with the same
   76 lines, digit for digit. So it is not arm64's floating point: the phone's poses are right, by the more exact formula.
   PROPOSED: keep 1e-6 where ozz has SSE; elsewhere compare with a second table recorded with the portable maths, also at 1e-6.
   That keeps the test as strict. (Or 5e-4 there: simpler, weaker.)
2. json_numbers_are_the_shortest_that_read_back_the_same (known). std::stod throws "out of range" for 4.94e-324. CAUSE, measured: Android's strtod
   gives the right number and sets errno to ERANGE, as C allows for numbers this small; stod turns that into an exception. json_number is right.
   PROPOSED: read back with std::strtod in the test. It checks the same.
3. following_random_edits_while_simulating_gives_what_a_fresh_bridge_builds (Milestone 12's, never run on a phone). It stops
   while making its first entities: "A Mesh collider only works on a static body". CAUSE, measured: the test takes its random
   numbers inside the arguments of one call, and C++ leaves their order to the compiler, so clang draws another scene than MSVC.
   A copy that draws them into variables first, in MSVC's order, is the same run on the PC and passes on the phone with the same
   counts. So the engine does on arm64 what the test asks; the test in the repository does not check it there yet.
   PROPOSED: that copy's change.
4. a_horde_level_of_twenty_thousand_pieces_is_ready_in_time (Milestone 12's, never run on a phone). It asserts the PC's target of
   200 ms; the phone takes 156 by box, 152 by hull and 239 by mesh (three runs, to 2 ms). Not a fault: 20,000 pieces is the PC's level.
   PROPOSED: assert the time in Windows builds only, and print it elsewhere.
None of the four was changed in slice 4. The debugger's and the scripts' tests pass (44, 26 and 57). engine_core_tests and
engine_renderer_tests count no cases; they passed. A first run had engine_renderer_tests failing, as the script did not copy
Engine/Renderer/materials to the phone; run_android_tests.ps1 copies it now, and Games and tools too.

LEFT ON THE PHONE: the three apps of this build. No app of ours is running. What the tests pushed was deleted; the
small folders asset_tests_tmp and virtual_path_tests_tmp under /data/local/tmp/gameengine-tests, which the tests made themselves
(some on 2026-12-16), are still there: 0.5 MB.

THE FOUR TESTS CORRECTED, later on 2026-12-27, as the user approved (device_tests_corrected.txt; the same phone, plugged in)

                          passed    failed    programs that passed whole
  device_tests.txt        777       4         22 of 26
  device_tests_corrected  781       0         26 of 26

1. an_animator_without_a_graph_is_posed_exactly_as_before has a second table for arm64, at the same 1e-6. Its numbers were recorded on
   the PC, from this test with ozz's portable maths, as above (../m13-builds/slice_close.txt), not on the phone; the phone gives them.
2. json_numbers_are_the_shortest_that_read_back_the_same reads back with std::strtod.
3. following_random_edits_while_simulating_gives_what_a_fresh_bridge_builds draws its numbers into variables, in MSVC's order. Seven other
   places drew two or more in one call's arguments and were mended the same way: following_random_edits_gives_what_a_fresh_bridge_builds,
   following_random_edits_of_sets_gives_what_a_fresh_bridge_builds, the_history_says_what_comparing_the_whole_scene_says, and
   engine_renderer_tests' tiles and culling of sets (all of which run here too); and on Windows only
   picking_matches_the_same_pieces_as_entities, names_mean_the_locals_lua_takes_them_for and the renderer's scattered placements.
   Those that run here had passed before as well; clang was free to give them other numbers than the PC's.
4. a_horde_level_of_twenty_thousand_pieces_is_ready_in_time asserts its 200 ms on the PC only. It ran here and prints its times, but
   run_android_tests.ps1 keeps only failures, so there are no newer ones than the 156, 152 and 239 ms above.

Only run_android_tests.ps1 was run, and the battery (100 %, 30 C) and the lock state read. No app was installed or started. What the
script pushed is still under /data/local/tmp/gameengine-tests.
