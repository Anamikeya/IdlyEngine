# Milestone 14, slice 2b: the flow

2026-12-29, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. Lengths and times are counted in ticks of 1/60 s and in metres, in tests
without a window, so the PC and its load do not change them. `measured.txt` is what the tests print, `timing_runs.txt` the timed series with its load.

| Target of row 2b | Measured | Test |
|---|---|---|
| Every cell of 2.2's table has a test, and after each one nothing is held or reserved | Every cell, for the body and for the hands, also during `first` (its Leave too) and from posture to posture; for a character without legs and for one whose steps are waited for | `interaction_tests`, from `a_push_in_approach_or_align_frees_at_once` to `who_reads_standing_stops_when_they_walk`; real ragdolls in `interaction_figure_tests.who_falls_down_in_the_middle_lets_go_of_everything` |
| Two characters and one chair: one sits, one is told `in_use` | so | `two_characters_and_one_chair` |
| A sofa seats two | so | `a_sofa_seats_two` |
| Random runs (section 4) | 20 seeds of 3,600 ticks, two characters, once without legs and once with: 929 and 943 actions begun, 192 and 190 cancelled by a script: after every tick nobody out of the room, free where there is no room, or keeping something for nothing | `twenty_random_runs_leave_nobody_stuck_or_in_a_wall` |
| 300 objects: at most 0.2 ms a tick (2.11) | 0.0020 to 0.0039 ms on average over 900 ticks, 0.172 ms the longest tick, 0.057 to 0.086 ms to ask for one action with a straight way, 0.099 to 0.151 ms with one round a chair and two tables. Seven runs, other programs at 6 to 11 % of the processor. **The flow alone:** no clips and no legs in that room | `three_hundred_things_cost_less_than_a_fifth_of_a_millisecond_a_tick` |
| Beside it, in a game with two characters | the flow 0.0046 to 0.0061 ms a tick, the figures (which clip, where palms and feet go) 0.0050 to 0.0063 ms and at most 0.066 ms. Without the solving of the poses, which is the animation's time | `what_two_figures_cost` |
| The same game in the editor's Play and in the player; with and without frames; 1 and 3 ticks a frame | every entity the same in 900 ticks; the same state text | `play_parity_tests.the_editors_play_and_the_player_use_things_the_same_way`, `interaction_figure_tests.the_run_is_the_same_however_it_is_drawn` |

| How it looks, from the joints as they are drawn | Measured |
|---|---|
| The body at its point as the action begins | 0.000 mm and 0.0000 degrees off, 34 ways to a chair and a drawer |
| The ankles there | at most 4.45 mm off |
| A standing foot | slides at most 0.004 mm |
| The palm on its grip as the drawer and the bell change | 1.19 mm and 0.92 mm |
| The largest step of a joint in a tick, beside the largest in the clips themselves | 0.83 to 1.04 times |
| The held body | at most 0.87 m/s and 318 degrees a second; in first person 169 degrees a second |

`sit_and_get_up.jpg` and `open_a_drawer.jpg` are frames of a headless run (`--capture`), in the proof's room and with its mannequin, played from object files.
**The drawer's front and the chair do not move** in this slice's files; parts move since 2c (`docs/evidence/m14-parts/`). Nobody but the agent has looked at it yet.

`python -I docs/evidence/m14-flow/make_project.py <build>/bin/interaction-proof <new folder>` writes that game. Then, for example, with an input file:

```
tick 10: use "chair" sit
tick 10: use "chair" sit as "Ann"
tick 10: expect actor "Ann" refused is in_use
tick 300: expect actor posture is sitting
tick 330: press MoveForward
tick 490: use "drawer" open
tick 640: expect object "drawer" drawer is open within 100 ticks
```

`engine_player.exe --headless <folder> --ticks 810 --input <file> --capture <picture.png>`.

**Unchanged:** `headless_tests.reference_json_unchanged` and the reference scenes, byte for byte.

**Broken on purpose,** one at a time; the tests that failed:

| Broken | Failed |
|---|---|
| `release()` gives no reservation back | 28 of `interaction_tests` |
| The `hold` point is not reserved | 2 (posture to posture) |
| States are not reserved | 1 |
| A script's cancel does not end Enter | 2 |
| Any push of the stick counts, not only a new one | 1 |
| Exits are not looked at for room | 2 |
| The hands do not see that their thing is gone | 1 |
| A ragdoll keeps its action until the next tick | 1 |
| Nobody waits for the feet | 2 of `interaction_figure_tests` |
| A push, or a script's cancel, in the Leave of `first` does not end the second half | 1 each |
| A stick that rests since before the request shortens the standing still in it | 1 |
| Each leg of a walk has 4 s, however slow the character | 1 |
| `after` is not made by a fall for the body, for the hands, or when the place is gone | 1 each |
| A cancel in Leave says `cancelled` of an action that was done | 1 |
| The ragdoll of a model that is a child of its character is not seen, as it begins or later | 1 each |
| Characters with one file and model share what is measured of them | 1 |
| A hand already out follows to another grip at once, without setting out again | **none**: no test has a hand go from one grip straight to another |

**Not measured:** anything on the phone.
