# Milestone 14, slice 5a: the editor

2026-12-30, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. How to use it: `docs/EDITOR_GUIDE.md`, "Make things usable". The table's figures ran in a hidden editor. **With a real mouse,** the same steps passed the same day, 13 of 13 checks (`Tests/RealInput/milestone14_interactions.ps1`, output in `real_input.txt`, pictures `real_input_preview.jpg` and `real_input_drag.jpg`). In the first picture Focus had put the camera behind the room's wall, so the chair and the body are hidden and only the outline and the bones show; from above both are seen.

| Target of the slice's row | Measured | Test (`editor_interaction_tests`) |
|---|---|---|
| A chair is made and fitted without typing a number | By clicks and drags given to ImGui: select, Something to Sit On, Preview, drag `seat` from above. 0 findings; the point stays within 2 mm of the floor. `chair_made.object` is such a file | `a_chair_is_made_and_fitted_by_clicks_in_the_hidden_editor`, `a_chair_is_made_and_fitted_without_a_number` |
| Each change is one undo step | One each for making, dragging, placing, a new file, a state; undo gives the file back to the letter | the same, and `a_dragged_point_changes_its_line_alone_in_one_step`, `an_object_is_placed_from_its_file_in_one_step`, `editor_ux_tests.object_file_and_scene_edits_share_one_order` |
| Comments in the file survive | All lines but the point's are the same bytes, and the comment behind it stays | `a_dragged_point_changes_its_line_alone_in_one_step` |
| One file, 40 chairs (acceptance 9) | All 40 have the point elsewhere after one drag, in one step | `forty_chairs_follow_one_file` |

| Cost, 5 runs with all programs at 48 to 87 % of the CPU (`timings.txt`) | |
|---|---|
| A preview made, in the proof's room | 7 to 35 ms where it can be done; the first one 142 to 145 ms, which I think loads the character (not looked into) |
| What is wrong with the scene, asked 0.3 s after the last change | 4.3 to 5.5 ms in the proof's room (92 entities), 25 to 27 ms with 300 more chairs (2,492 entities) |

They say how large it is, no more. The question is only asked while the panel is open or an object is selected.

**Pictures**, made by `room.steps` and `chair.steps` (`engine_editor --hidden --ui-map <file> --ui-steps <these>`; the second on the proof's scene with the chair's `INTERACT` line taken out and the chair at -1.6 0 0.2):

- `1_points`: the chair's points and what the panel says of them. `2_preview`: its sitting, at the moment one sits. `3_dragged`: the point `seat` dragged aside, the body with it, on purpose wrong.
- `4_take`: the folder taken. `5_inspector`: the lamp that follows its switch. `6_place`: Place Object.
- `7_plain`, `8_made`, `9_fitted_from_above`: a plain chair, made something to sit on, its seat moved back in the view from above.

What looking at them changed: colliders are not drawn over a preview; quotes no longer break at a line's end; a chair that is made has its eyes where the clip has them (1.30 m, it was 1.15, the neck); and the view from above.

**A fault older than this slice:** in a view from above (front and side go the same way, not measured) a thing dragged by its middle went 997 m along the view, since ImGuizmo starts its ray at depth 0 and took OpenGL's -1 to 1 for 0 to 1. The chair of the proof, dragged 30 by 60 pixels from above, was at -997.099 m; now 0.0004 (one run by hand, no output kept). Points and entities both; `without_gizmo_camera.txt` is a point's drag with the correction taken out again.

**Builds:** `build_windows.txt` and `build_android.txt` are the logs of all sources compiled again on the final code, without a warning. The full suite then: 1792 of 1792 passed, 105.40 s.
