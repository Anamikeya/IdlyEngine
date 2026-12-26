Milestone 12, slice 1b: builds, tests and references, 2026-12-22 (c225ffb plus this slice, before it was committed)

windows_build.log       tools\msvc.cmd cmake --build build-m8-windows-msvc-release, after every C/C++ source and header of
                        Engine, Tests, Games, Samples and Templates was touched: exit 0, 254 steps, 0 lines with "warning"
android_build.log       tools\android.cmd cmake --build build-m8-android-arm64, after the same touch: exit 0, 0 lines with
                        "warning"; the three APKs were built. None was installed or run.
ctest_summary.txt       the full suite on that Windows build: 1,074 of 1,074 passed
ctest_list.txt          its names; all 1,063 of ../slice1a/ctest_list.txt are among them
references_after.txt    ../../m12-baseline/tools/record_references.py on that build: the same as slice 0's

The logs are of the code after the slice's review.

Broken on purpose, one at a time, and physics_scene_tests run (62 cases; all pass on the code as it is):
  what was taken out                                     cases that failed
  a placed body is visited                               placing_a_body_that_does_not_move_leaves_its_next_move_a_sweep,
                                                         following_random_edits_while_simulating_...
  a swept body is visited again, to stop it              a_kinematic_body_under_a_moved_parent_is_swept_and_stops,
                                                         kinematic_body_follows_scene_without_teleport_and_stops,
                                                         following_random_edits_while_simulating_...
  dynamic bodies are visited after a structural change   bodies_follow_a_moved_scaled_or_changed_parent,
                                                         hierarchy_issues_follow_changes_that_keep_the_world_transform
  what the scene moved is visited                        11 cases, both following_random_edits_... among them
  entries marked by the bridge itself are visited        6 cases, both following_random_edits_... among them
  a mesh's count goes down with its shapes               a_shared_mesh_is_freed_with_the_last_of_its_shapes,
                                                         a_mesh_no_shape_uses_is_freed_with_its_model,
                                                         destroying_twenty_thousand_mesh_bodies_costs_their_number
