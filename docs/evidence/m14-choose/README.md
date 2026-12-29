# Milestone 14, slice 2d: choosing

2026-12-29, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. How it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Choosing"; for a player and a game's maker: `docs/PLAYER.md`, "Using things"; to try it:
`docs/evidence/m14-proof/README.md`. Ticks are 1/60 s and do not depend on the processor. `measured.txt` holds what the tests print.

## The targets of the row

| Target | Measured | Test |
|---|---|---|
| Twenty objects within reach: one target | one target and one marked line, looking 9 ways from the middle of a ring of 20 | `twenty_things_one_target_and_one_press_does_one_thing` |
| Never two actions on one press | each of 9 presses began exactly the marked line of the target and nothing else; a script that counts the key's presses and holds sees none that was for a thing, and all others | the same, `the_keys_use_what_is_in_front_and_scripts_see_only_what_is_left` |
| Along a slow turn the target changes once, not back and forth | a whole turn at a quarter of a degree a tick, both ways: all 20 things, each once, in 21 changes, the 21st back at the first. Two things with a hand that trembles by two degrees: 1 change | `along_a_slow_turn_the_target_changes_once_from_each_to_the_next` |
| "Stand up" is always in the list | in all of 121 looks round from a chair, also with four lines above it; it is never one of the four | `stand_up_is_always_in_the_list_and_never_one_of_the_four` |
| 300 objects at most 0.2 ms a tick | met on average: the chooser **0.037 to 0.039 ms** with 20 of 300 within reach and the view turning, the worst single tick of seven runs 0.12 ms (other programs at 26 to 38 %). Before the review's changes 0.032 to 0.033 ms at 7 %, and one single tick of 0.45 ms, over the target. The flow itself 0.0025 ms as before | `choosing_among_three_hundred_things_costs_less_than_a_fifth_of_a_millisecond` |

**With keys and gamepad:** the proof is played with keys, a synthetic pad and synthetic touch. **A real gamepad was not tried,** nor was the game played by hand: nobody has moved it with a mouse yet.

## Leaving sooner

Slice 2c had made a push free later than the driver did. Ticks from the start of the step until free; the push comes 6 ticks into it, while stepping in or sitting down 40:

| A new push | 1c's driver | 2c | now | first person, 2c / now |
|---|---|---|---|---|
| while the hand is on its way to the chair | 7 | 80 | **7** | not noted / **7** |
| while the chair comes out | 66 | 62 | 62 | 57 / 57 |
| while stepping in | 97 | 41 | 41 | 41 / 41 |
| while sitting down, tick 40 of the step | 213 | 254 | **114** (108 to 151 over every moment of the step; on the table 70 to 113) | 225 / **79** |

- **The hand on its way** has changed nothing yet, so it comes back at once and the character is free. Tried in every third tick of the reach to the chair, the drawer and the door: no joint moves more than **1.12 times** its clip's largest step (limit 1.5), and the chair stays pushed in, the drawer and the door closed.
- **Sitting down** ends where it is and the body goes up again from there: `Sitting_Exit` begins part way, as low as they are. Tried every five ticks, on the chair and on the table: **0.90 times** at most, the chair stands out afterwards as after any sitting. The latest push takes longest, 151 ticks, since the whole way up is left.
- **Not shortened: the chair as it comes out** (62 ticks). It is in the hand and half way; stopping it there would leave it in a pose that is no state, and turning it back would take as long.

`leaving_at_any_moment_shows_no_jump_and_leaves_the_thing_right` tries all of this.

## After the review

- **A thing inside furniture** (a drawer whose middle is in the desk around it, no `focus` point) could be opened by `use` and never by the player. When the focus is hidden, the ray now goes to the points hands go to.
- **Grey lines are not marked** any more: `expect actor marked is sit` passed at the edge with the cup, where no press sits down.
- **Presses with no use** go to scripts: `InteractNext` beside a thing with one line, `Interact` while getting up.
- **A push while sitting down with the exit blocked just then** was dropped; it is kept and tried once more when the character sits.
- **The middle of a thing without `focus`** follows its parts; it was measured once.
- **Somebody in a chair that comes out by itself**, found by a random run, is no fault of the chair's: it waits for people as the door's leaf does. Both go by where the other was, so who walks at a moving part is in it for one tick, and then the part waits and the walker backs off.
  Tried on purpose, 96 walks at the chair from 12 sides: 12 times, 19.9 mm at most. The random runs now allow that for every moving part in every seed, not for one seed, and only while the part moves.

Six of these changes were taken back one at a time; the new cases noticed each.

## The pictures

By `engine_player --headless --interaction-proof --capture <file> --capture-ui --capture-size <size>`, at 1280x720 and at a phone's 1640x720, with the input a person would give.

| | |
|---|---|
| `chair.jpg`, `chair_phone.jpg` | two lines beside the chair, the second marked with Tab |
| `drawer.jpg` | the outline round the chest, one line |
| `cup.jpg` | the edge with the cup: grey, with the reason, and the answer to a press below it |
| `seat.jpg` | seated, nothing else near: the way out at the bottom |
| `first.jpg` | through one's own eyes |

**Right:** everything is on the screen and can be read; `the_list_of_what_can_be_done_fits_on_every_screen` lays four long lines and the way out into six sizes from 200x120 to 3840x2160 with the thing in every corner.

**Mended after looking:** the small hint lines were too thin at 720 lines; the answer to a press ran under the list's plate; the proof's first person showed the shooter's score, targets and clock.

**Wrong, still:** the list covers part of the character when the thing is right before it. The table's edges have no mesh of their own, so they are chosen without an outline. The letters are ImGui's own bitmap font.

## Broken on purpose

Nine parts of the chooser, one at a time, then `interaction_tests` and the headless case with the script: the target's advantage, the ray, the order of equal scores, the way out counted among the four, haste, `suspend`, one reason resuming all, the press left to scripts, the mark not kept. **All nine were noticed.**

# Slice 2e: touch

2026-12-29, the same PC and build. **Nobody has touched a phone for this:** fingers are given to the code the phone runs, with times and places, and the pictures are the PC's of what the phone's code draws. The Android part is built, without a warning, and was not run.

| Target of the row | Measured | Test |
|---|---|---|
| A finger on the stick is not dropped when buttons change | 60 frames in which the buttons change every time: the thumb walks on in each, and a finger on JUMP holds it without pressing it again | `fingers_that_are_down_keep_what_they_do_while_the_buttons_change` |
| No action is shown twice | 0 to 4 lines, with and without a way out and scripts, on two layouts of which one names `InteractNext`: every line on one button, the way out on its own, `Interact` and `InteractNext` never beside them | `no_action_is_shown_twice` |
| A tap and a look are never taken for each other at the limits | 200 ms and 10.0 dp is a tap; 201 ms or 10.25 dp is a look, and so is a finger that went out and came back. 713 pairs of time and way round the limits: always one of the two, never both. A look loses nothing of what was kept back | `a_tap_and_a_look_are_told_apart_at_the_limits`, `what_a_look_was_kept_back_is_not_lost` |
| Buttons cover neither each other nor the stick nor the fixed controls, at 1640x720 | all five at their full 116 x 44 dp on the proof, both templates with controls (Blank, Third Person), the shooter, a layout of six buttons and one with the stick on the right; also clear at 1600x720, 2400x1080, 1920x1080 and 1280x720, where they may be smaller | `context_buttons_cover_neither_each_other_nor_anything_else` |

**Cost** among 300 things, seven runs on the Ryzen 7 5800X, 5 to 8 % of it in use by others; the phone's time was not measured:

| A tick of the chooser | Mean, ms | Worst, ms |
|---|---|---|
| without a tap | 0.036 to 0.039 | 0.45 |
| with a tap that hits nothing, which looks at every thing | 0.130 to 0.137 | not recorded |
| with a tap that begins the way to a thing 3 to 9 m off (6 of them) | 0.059 to 0.061 | with the next row |
| with a tap that shows the buttons of a thing 3 to 9 m off (14) | 0.298 to 0.313 | 3.86 |
| while these buttons are kept | 0.019 to 0.020 | 1.69 |

What costs is finding the way there, once for each line, and most where there is none. So a tap in a crowded room can take one tick of 4 ms on this PC. The kept buttons of a thing out of reach are asked for again every 15 ticks: asked every tick they took 0.25 ms in the mean, and the tap 0.58 ms and 7.5 at worst.

**The pictures,** by `engine_player --headless --capture <file> --capture-touch --capture-size 1640x720`:

| | |
|---|---|
| `touch_chair.jpg` | two lines, two buttons; the ring marks the chair |
| `touch_tap.jpg` | the chair tapped from where the game begins: its buttons, though the table's edge is nearer |
| `touch_cup.jpg` | the edge with the cup: grey with its reason, and the answer to a finger on it |
| `touch_seat.jpg` | the way out, always in this place |
| `touch_third_person.jpg`, `touch_shooter.jpg` | the fullest case, four lines and the way out, over the Third Person template's and the shooter's fixed buttons. Both are scratch copies with an object put in for the picture: the projects themselves have none |

**Seen in them:** nothing overlaps, and every text is inside its button. The shooter's ammunition count runs under FIRE and JUMP, as it did before this slice. The four lines fill two columns in the shooter and Third Person, and the second reaches to 0.7 of the width: a full list hides that much of the picture.

**Broken on purpose:** fourteen parts, one at a time (the tap's way and time, the look kept back, the fixed and the pause button in the layout, `Interact` beside the lines, a finger pressing what comes under it, a line pressed as long as a finger stays, walls, several lines, the kept target, the drawn camera, the wrong line, haste). **All fourteen were noticed.**

**After a review** (its findings were played as input files on the proof before and after):

- The second of a double tap on "Stop" was a tap on what is behind the button and opened the door. The place of a button that has gone is now a dead button for 0.3 s, and the chooser takes no tap for 15 ticks after a press.
- A thing tapped while the thumb was on the stick lost its buttons after 0.3 m, under 0.2 s. Walking past the chair at full speed it now keeps them until it leaves the picture, 1 s later; at 0.4 of the stick for 2.9 s.
- A short touch in the stick's drawn circle was a tap; it is none now. On the rest of the stick's side it still is.
- A tap goes out from the camera of the tick in which the finger came down, not of the one in which it lifted.

Nine parts of these broken on purpose, nine noticed.
