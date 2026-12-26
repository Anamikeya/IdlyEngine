Milestone 12, slice 4: collision for instance sets, 2026-12-26 (08802c1 plus this slice, before it was committed)
AMD Ryzen 7 5800X, NVIDIA RTX 3080 (driver 576.28). No window was shown. Other programs used 7 to 10 % of the CPU before each timed run
(each log says how much; not noted for bridge_times.txt). Everything was measured again on the code as committed, after the review.
walk.txt, player_1080p/, editor/ and dense/ come from tools/run_collision.py, but for the drag with colliders off. 20,000 pieces unless said.

walk.txt              headless: the player turns 45 degrees at its crossing and walks for 10 s. It ends against a building at (8.445, 46.694)
                      with sets that collide by box, hull and mesh and with entities, to within 0.3 mm; without collision it walks on
                      to (41.7, 22.6). Then 200 agents of a horde for 1,200 ticks among the pieces as sets and as entities. Every case
                      twice, the JSON the same.
player_1080p/start_*  hidden 1920x1080 player, 5 s, three runs of each form. play_start_ms is PlaySession::start: scene, physics, game.
                      Box 58 to 61 ms (cubes and 200 models), hull 73 to 74, mesh 115 to 117, no collision 2.4 to 2.7, entities 254 to 261.
                      The 200 models have 90,784 triangles, 454 each; see dense/ for larger ones.
player_1080p/tour_*   the whole tour, 3,600 ticks, vsync off, no horde, as the checkpoint's runs, with the pieces colliding by box and not
                      at all, in turn, twice. fps mean / p95 ms / CPU frame ms:
                          without levels, none   280.4 / 6.26 / 2.51    277.1 / 6.53 / 2.53
                          without levels, box    278.2 / 6.45 / 2.52    276.9 / 6.56 / 2.53
                          with levels, none      264.0 / 7.35 / 2.76    262.0 / 7.34 / 2.77
                          with levels, box       262.0 / 7.39 / 2.79    261.5 / 7.37 / 2.78
                      The checkpoint's are in ../m12-checkpoint.
editor/               the hidden editor while something is dragged a little every frame, 10 s, colliders shown as is the default: a whole set of
                      100 and of 20,000, and one instance of each, all colliding by box. CPU frame 6.7, 6.7, 7.4 and 7.2 ms on average, of which
                      the viewport panel is 4.7 to 5.9: the outlines of the pieces' colliders. With colliders hidden (--run
                      Viewport.ToggleColliders) the set of 20,000 takes 1.5 ms, 0.04 of it the panel. Physics takes 0.006, 0.002, 0.45 and 0.47.
dense/                after the review, tools/dense_district.py cutting the generator's triangles finer:
                      start_*: 200 models of 5,538 triangles on average (1,107,672), three runs each: box 60 to 61 ms, hull 110 to 111,
                      mesh 889 to 892: OVER the 300 ms wanted. Box3D makes each model's mesh once, about 4 ms here.
                      drag_*: as editor/, 5 s, by hull and by mesh. CPU frame, mean (p95 of the frame):
                                                     hull          mesh
                          set of 100, 454 triangles  15.3 (16.6)   15.7 (17.4)
                          one instance of it         16.0 (18.0)   16.3 (18.6)
                          set of 100, 5,538          12.5 (13.5)   12.6 (13.5)
                          one instance of it         13.3 (14.3)   13.2 (14.4)
                          one of 2, 49,280           4.0 (4.7)     4.0 (4.5)    colliders hidden
                      10 to 13 ms of it is the viewport panel, which outlines a selected set's hulls and meshes edge by edge up to
                      60,000 lines, then as boxes. Physics is at most 0.51 ms. Before the review's fix the last line by mesh was 49.9 ms (the
                      review's measurement of a like model, 45.4 of it physics).
bridge_times.txt      physics_scene_tests' twenty_thousand_pieces_collide_within_their_times: ScenePhysics alone, 200 sets of 100, then one set of
                      20,000 of a small model moved whole in every tick. Three runs
broken_on_purpose.txt nineteen parts broken, one at a time, and the tests of physics_scene_tests, character_mover_tests and gameplay_tests
                      that failed. The hull cache's check of the model failed none at first; its test was extended, and that line is the second run.
                      The last two lines are the review's two fixes undone

Found on the way, on earlier states of this slice; those logs were not kept:
- The player and the editor asked ScenePhysics::diagnostics() for the number of bodies every frame. Box3D then goes through every hull it holds
  to count its bytes: about 1 ms of every frame at 20,000 pieces. They ask body_count() now.
- Dragging a whole set of 20,000 in the editor took 29.7 ms a frame, 22.3 of it moving its bodies. Nothing asks the editor's world in most
  frames, so they are moved when something does.

tools/tile_bench.cpp  the choice of a body for many pieces, on Box3D alone: 20,000 hulls, a body each against 200 bodies of 100 each, two rounds; the
                      ranges cover both rounds, and pieces of scale 1 (scaled ones in brackets). Its output was not kept, only these:
                                          made, ms          memory, MiB   ray, us      mover: collide, cast, us
                          8 corners       39-40 (52-54)     21 (34)       1.0-1.2      2.8-2.9, 3.4-3.5
                            100 a body    49-51 (48-50)     23            0.92-0.97    2.7-2.8, 3.3-3.4
                          24 corners      40 (69-71)        21 (52)       1.2-1.6      4.4-5.0, 5.1-5.7
                            100 a body    67-69 (66-67)     41            1.2-1.3      3.8-4.0, 4.5-4.7
                          44 corners      41-42 (91-93)     21 (74)       1.4-1.6      5.7-6.2, 6.3-6.9
                            100 a body    89-90 (89-90)     63            1.4-1.5      4.9-5.0, 5.6-5.8
                      100 crates falling on them: 0.06 to 0.08 ms a step in all.
