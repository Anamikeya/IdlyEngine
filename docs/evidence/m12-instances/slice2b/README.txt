Milestone 12, slice 2b: instance sets drawn, 2026-12-25 (e3f9391 plus this slice, before it was committed)
Every number was taken on an AMD Ryzen 7 5800X and an NVIDIA RTX 3080 (driver 576.28), with no window shown.

player_1080p/              tools/run_instances.py: the baseline's hidden 1920x1080 player runs (../../m12-baseline), vsync off, the
                           pieces as instance sets (instances_*) and as entities (entities_*), one build, one after the other
                           with nothing else of ours running (other CPU use before each run is in its file, 6 to 14 %).
                           Standing runs last 20 s; a tour is the whole 3,600 ticks. In the instance form nothing collides with
                           the pieces until slice 4, so its physics has 2 bodies, not 20,000.
districts_*.txt            what the generator said of those districts
arena_messages.txt         what Filament said of its arenas in those runs, by run
editor/                    the hidden editor on the 20,000 models as sets: Play for 20 s, and editing for 10. What Filament said in
                           them is in arena_messages.txt too, as editor_*: nothing of an arena.
ambient_occlusion/         tools/run_ambient_occlusion.py: the tour of 20,000 models as sets with ambient occlusion on and off, before
                           and after opaque parts' shadows left its depth pass (drawn with the blended material). Mean fps:
                           before 242.2 and 241.9 on, 333.8 and 332.8 off; after 278.5 and 276.8 on, 330.7 and 331.9 off. A first
                           series "after" was thrown away and run again: other programs used 14 and 37 % of the CPU before two
                           of its runs.
editing_costs.txt          instanced_drawing_tests' what_edits_of_large_sets_cost: the first render() after an edit, on its thread
mobile_precision.txt       how the mobile shaders declare `base`, before and after it was given its precision
pictures/                  the tour at tick 1800 with 200 models, drawn by the headless player from sets and from entities
broken_on_purpose.txt      the drawing broken in six places, one at a time, and the cases of instanced_drawing_tests that
                           failed (the sixth after the review). Two of the first five failed nothing at first (blended order, the box of a moved placement); the
                           cases were made to see them.
picture_noise.txt          why the comparison of pictures allows what it allows
