Milestone 12, slice 2c: instances picked, selected, moved, duplicated, deleted and hidden in the editor, 2026-12-25
(2f94581 plus this slice, before it was committed)
Every number was taken on an AMD Ryzen 7 5800X and an NVIDIA RTX 3080 (driver 576.28), with no window shown and nothing else
of ours running.

drags.txt               tools/run_drags.py: 10 s of the hidden editor on 20,000 pieces, idle, dragging one instance (three runs) and
                        dragging a whole set, on 200 sets of cubes, 200 sets of models and one set of 20,000. The dragged thing
                        moves every frame. cpu_frame_ms_mean is what criterion 9 asks for; frame_ms_mean is the time from one
                        frame to the next. title_ms_mean has the dirty check of the window's title.
editor/                 the logs behind it
                        (both taken again on the final build, after the review's changes)
step_times.txt          editor_instances_tests' serial case: a drag step with its dirty check, picks and the other actions, without
                        a renderer; and instanced_drawing_tests' what_edits_of_large_sets_cost, the drawing thread's cost
                        of an edit (before the review, which changed nothing the renderer runs)
pictures/               the hidden editor's --screenshot with one instance selected (--select-instance) and with its whole set:
                        the outline, the gizmo's place, the Hierarchy's row and the Inspector (before the review; the Inspector
                        with instances of several sets selected was not looked at)
broken_on_purpose.txt   thirteen parts broken, one at a time, and the cases that failed; thirteen more after the review
