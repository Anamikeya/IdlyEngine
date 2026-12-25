Milestone 12, slice 3: levels of detail, 2026-12-26 (3cf26ba plus this slice, before it was committed)
Every number was taken on an AMD Ryzen 7 5800X and an NVIDIA RTX 3080 (driver 576.28), with no window shown.
All of it comes from tools/run_levels.py; "off" is the same district with --lod-count 1, so with no lod.* in any .meta.
After the runs of player_1080p/ only the import changed (a faster measure of a level's error, and it makes the same levels: the
kind_ lines of levels_of_the_models.txt before and after are the same); the drawing is as it was committed.

player_1080p/              the whole tour, 3,600 ticks, 20,000 pieces of 200 models, hidden at 1920x1080, vsync off: as instance sets
                           five times without levels and five times with, in turn, and once each as entities. What the
                           fields mean is in docs/PLAYER.md. Other programs of the PC took cores now and then: of the pairs only
                           4 and 5 are undisturbed (279 and 276 fps off, 264 and 263 on; CPU frame 2.52 and 2.53 ms off, 2.75
                           and 2.77 on; GPU 2.56 and 2.59 off, 1.96 and 1.97 on). In runs 1 to 3 at least one of each pair was
                           not (off_run1 and on_run1 started at 100 % other use; p99 66.8 ms in on_run2; a frame of 427 ms in
                           off_run3). Triangle counts hardly depend on that, frame times do.
                           The triangles: camera 3.27 to 3.29 times fewer, casters 2.08 to 2.13, both added 2.94 to 2.96. That
                           counts a caster once, which flatters the sum: the casters drop least, and the sun draws up to 3 shadow
                           maps at the default quality. Were each caster in all three, (camera + 3 x casters) drops 2.64 to
                           2.65 times. How many maps each reaches was not counted, so what is drawn lies between.
player_1080p_first_series/ the same runs on earlier states of the slice, before its review, most of the first disturbed (off 179 to 273 fps,
player_1080p_second_series/ on 189 to 221). Of the second only pair 2 is undisturbed (269 and 260 fps; run 3 of both was disturbed,
                           off_run1 started at 65 % other use). Kept because the entity form's GPU time went either way: 31.4 ms off
                           and 27.3 on, then 30.7 and 32.4; in player_1080p/ 33.1 and 30.3.
arena_messages.txt         what Filament said of its arenas in runs 1 to 3 of player_1080p/ (4 and 5 were added by hand, by the same tool): nothing for the sets; for entities as before
switches.txt               instanced_drawing_tests' a_level_comes_in_without_a_pop, for a dented ball and each of the 200 models: a
                           capture at 640x360 on each side of every level's threshold, the camera 2 mm further, on the way out and on the
                           way back; over the whole picture, and over the pixels the object covers alone. 412 pairs. Worst
                           over the picture: mean 1.13 of 255, 0.38 % of pixels over 16. Worst over the object: 5.3 of 255 and
                           11 %, the ball at 41 m when it falls to 140 triangles.
                           The 412 are 200 x 2, one switch a model, and the ball's 12: 46 models have two levels, but with the same
                           error, so only the coarser is ever drawn (and since the review only that one is uploaded). Without
                           GAMEENGINE_TEST_MODELS, as in CTest, the case tries the ball and two of the models, kind_161 and
                           kind_188 (Tests/Renderer/models), which have the worst mean and the most pixels over 16.
levels_of_the_models.txt   asset_tests' what_levels_cost: what each model's levels hold, and what making them adds to the import
edits_of_large_sets.txt    instanced_drawing_tests' what_edits_of_large_sets_cost: the call that draws after an edit, for sets without
                           levels and with
pictures/, pictures.txt    the headless player's 1024x576 captures of the tour at ticks 600, 1800 and 3000 without levels and with, and how they
                           differ. At 1800 generated buildings that stand in each other show the relief of one through the
                           other, right of the middle: only in full detail.
broken_on_purpose.txt      twenty-six parts broken, one at a time, and the tests that failed
