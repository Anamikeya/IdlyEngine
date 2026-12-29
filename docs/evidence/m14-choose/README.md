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
