# Milestone 14: the proof

Made in slice 1c with a driver in C++; since slice 2c the same room runs on object files (`Samples/InteractionProof/Assets/objects`), with a door, a hall, a light switch, two lamps and a cup. The numbers and pictures below are 1c's;
those of today, beside the old ones, are in `docs/evidence/m14-parts/`.

## Try it

In PowerShell:

```powershell
cd D:\AI\GameEngine-Integration\build-m8-windows-msvc-release\bin
.\engine_player.exe --interaction-proof
```

A window opens and you stand in a room with a table and a chair, a chest with one drawer, a lamp, and a door in the right wall with a light switch beside it. There is no menu and nothing to set up. What you can use is outlined in orange, and a short list beside it says what can be done; the marked
line has the key in front. In the middle of an action the list says what is being done and how to stop.

| Key | Gamepad | |
|---|---|---|
| W A S D | left stick | walk |
| Mouse | right stick | look round |
| Shift | press the left stick | walk faster |
| E | Y | do the marked line: sit down (the chair is pulled out first), sit on the table, open or close the drawer or the door, turn the light on or off, take the folder, read it once it is in the hand. Seated: stand up. While reading: the next page, and after the last stop |
| Tab | left shoulder button | mark the next line, when there is more than one: pull the chair out or push it in without sitting down. While reading: the page back |
| G | X | put down what is in the hand, on the place you look at. While reading: stop |
| V | Back | the other view: from outside, or through your own eyes. Also while seated |
| Q | right shoulder button | the camera over the other shoulder (from outside only) |
| Esc | none | pause, settings, quit |

About ten minutes, in this order: walk to the switch, E; to the door, E, and go through; turn round and shut it from the hall, E, and come back. Then the chair, E; look about seated; E or a step to get up; Tab and E to push the chair in.
Walk to a free edge of the table, E; the edge with the cup is grey and says that something is in the way. Go to the chest, E and E again. Then V, and all of it once more.

**The folder** lies on the sideboard, the long low one at the wall behind the table (slice 3a). Walk up to it, E: it is in your left hand and goes everywhere with you. Then:

1. To the chest, E: the drawer opens with the other hand. G: the folder goes into it. Tab marks "Close the drawer", E shuts it; the folder is gone from the list. Open it again and take it out.
2. To the table, G: it lies where you look. Sit down with it (E), G puts it on the table before you, E takes it again; E once more, with nothing to take, stands up.
3. Sit on the table's free edge with it; go through the door with it.
4. V, and the same through your own eyes: the folder is low on the left, and goes where you look.

**To read it** (slice 3b), three short pages:

1. Standing: take the folder, and the list says "Read the folder", at the sideboard at once and else where nothing is outlined: E. It comes up before the chest in both hands, opens, and the first page is large on the screen. E turns on, Tab turns back, E after the last page or G stops at any time. To walk away with W closes it too; if you are already walking when you press E, you walk on and read. A second press in haste does nothing.
2. Seated: with the folder in the hand sit down at the table (E), Tab until "Read the folder" is marked, E. G stops reading and you are still seated; the next E stands up.
3. The other view (V) while you hold it: the same through your own eyes, with the folder low before you. On a phone the page stands between the stick and the buttons "Next page", "Page back" and "Stop reading".

With the folder in the left hand the right one turns the light on and off, its finger on the switch.
G where there is nothing to put it on does nothing. What to look at: whether the arm swings as you walk, whether the folder goes through the table, the chair or your legs, and how it gets over the drawer's front. Pictures: `docs/evidence/m14-hands/`.

**Leaving.** Press E again, or let go of W and press it anew. On the way to something, and until the hand has arrived, you stop at once and nothing has changed. Once the hand has the chair, the drawer or the door, that is finished
first: about a second for the chair, longer for the door, which takes 2 s to turn. While you sit down you get up again from where you are. A second E within a quarter of a second does nothing, so a double press does not stop what it began.

`proof_hints.jpg` is 1c's first picture with its hints, `docs/evidence/m14-parts/room.jpg` today's room.

# Slice 1c: the proof with its driver in C++

## What was measured

2026-12-27 and, after the review, 2026-12-28, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. Distances, angles and ticks (1/60 s) from `interaction_proof_tests`, which plays plans with keys, pad or touch and no window, so neither the processor nor its load changes them.
`measured.txt` holds what the tests print.

| Target of the gate | Measured | Test |
|---|---|---|
| Feet within 1 cm and 1 degree of the held point, from three starting places, one with the chair pushed in | **0.000 mm and 0.0000 degrees** over 12 starts (the chair pushed in and pulled out, the drawer, three edges of the table). That is the held point, which the driver sets, so it says little; the posed **ankles are 0.462 mm and 0.0000 degrees** at most from where the clip has them on that point | `feet_stand_on_the_held_point_from_three_places` |
| The palm within 2 cm of the grip while it touches, also as the drawer moves, with 1 and 3 ticks a frame | **5.5 mm at most,** opening the drawer, by either hand; with 3 ticks a frame 5.5 (right) and 1.3 (left), each the worst of three runs a tick apart; 0.000 mm closing it, for the chair and for taking the folder | `the_palm_stays_on_its_grip_while_things_move` |
| The same drawer with a folder in the left hand, opened by the right | **5.5 mm at most,** by the right hand. The folder goes **5.5 mm** at most into any furniture (a chair's post, walking past it), 0.0 mm in first person, and stays 115 mm from the bones of the legs | the same and `the_folder_goes_through_nothing` |
| No joint further in a tick, in the world, than 1.5 times the clips' largest step beside the body's own turn and step | **1.32 times at most for legs, 1.29 for the rest;** every action below | `no_joint_jumps_in_any_action` |
| E pressed while W is held, by keys, pad and touch: goes through and is not left at once | **held by all three:** still seated after 255 ticks with the push on; a new push gets up | `use_pressed_while_walking_goes_through` |
| The same input twice gives the same state, with and without frames | **the same bytes** in 5 runs, in third person (2,583 ticks) and in first (2,370): 1 and 3 ticks a frame, with and without drawn frames | `the_same_input_gives_the_same_state` |

Times the largest step, by action, without the folder / with it:

| | Arms, body, head | Legs |
|---|---|---|
| Pull the chair out and sit down | 1.24 / 1.25 | 0.96 / 0.96 |
| Get up | 1.20 / 1.20 | 0.77 / 0.77 |
| Push the chair in | 0.86 / 1.02 | 1.08 / 1.32 |
| Sit on the table | 1.29 / 1.27 | 1.23 / 1.28 |
| Open the drawer | 1.00 / 1.20 | 0.84 / 1.06 |
| Close the drawer | 0.98 / 0.94 | 0.76 / 1.13 |
| Take the folder, put it back | 0.83, 0.55 | 0.77, 1.24 |

What each is held to: sitting down to `Sitting_Enter`'s 30.3 mm, getting up to `Sitting_Exit`'s 35.3, an action with a reach to `PickUp_Table`'s 85.9, but legs never to that: a step the driver makes is held to a walking leg's 57.1 mm (`Walk_Loop`), and
the way there to 67.0, a tenth of the jog mixed in. Measured so, the first version missed the target: a shin moved 119.9 mm, 1.83 times. Long steps take longer now.

**Legs and furniture** (`legs_go_through_neither_chair_nor_table`): shins, feet and, at the table, thighs with their thickness against every part of the chair and the table, in and out again, from seven starts. At least **26 mm** of air. Before the review a shin went up to 65 mm into the seat while
stepping in, and 53 mm into the chair's front leg while shuffling forward. Now they walk on past the seat's corner, turn before they step in, and shuffle with the feet first.

Also held: every action can be left (`sitting_down_can_be_left_all_the_way`: free 7 ticks after a push while the hand takes the chair, 66 while it comes out, 97 between chair and table, 213 while sitting down; in first person 7, 60, 86 and 205), there is a hint at every moment, and getting up asks for room and takes the free side; the other view keeps the seat, the drawer and the folder; the engine's turn of the first-person view is drawn evenly at 41, 60 and 144 frames a second with
a trembling mouse (169 degrees a second at most and 0.0 backwards. It was 370 with 34 backwards before `TransformHistory` was mended). A held player with a weapon neither fires nor reloads (`gameplay_tests`).

**What a check had missed.** The first folder check asked the scene where the folder is; for a thing in a hand that leaves the hand out, so it measured a place on the floor and always said 0.0 mm. Measured in the hand the folder was 35 mm in the sideboard and 19 mm in the table's edge. Both are mended.
In first person the driver read the view from the scene, which holds a look only after a frame: it asks the game now (`Game::player_view`).

**Not the same:** pressing V in a frame of several ticks drops that frame's other ticks, as loading a scene always has. So the comparison above starts after the view was changed.

## What was looked at

Stills every 0.12 to 0.55 s, by `proof_stills.exe` in a window that is never shown: `proof_folder.jpg`, `proof_drawer.jpg`, `proof_sit_down.jpg`, `proof_step_in.jpg` (the legs passing the chair), `proof_get_up.jpg`, `proof_table.jpg`, `proof_table_folder.jpg` (the folder over the table's edge), each from two sides, one row per side, time from left to right,
and `proof_first_person_a.jpg` (drawer), `_b` (chair, sitting down) and `_c` (getting up, table). They are JPEG copies of the PNG sheets. Nobody has seen it move yet: that is the user's part.

**Right:** the hand is on the rail and the handle for the whole pull and push. The hips are on the seat and on the table's edge. The thighs clear the table and the shins the chair, going in and coming out. Feet stand while the body moves over them, and the heel comes up where the leg gets too short.
The folder stays in the hand walking, at the drawer and seated beside the chair, and is lifted over the table's edge. In first person it lies on the table while you sit. The camera is in nothing.

**Wrong, still:**

1. **Fingers do not close,** neither on the handle, the rail nor the folder. The fingers of `PickUp_Table` stay half open over the handle.
2. **Stepping up looks heavy.** There are no clips for turning on the spot or stepping back or sideways, so the driver places the feet itself while the idle clip goes on above: knees well bent, a wide stance, stiff hips. Pulling the chair and the drawer has this too.
3. **The arm with the folder is stiff** (in 1c; since 3a it swings with the walk, `docs/evidence/m14-hands/`). It is held at one place beside the leg and does not swing. Lifting the folder over the table's edge puts the elbow high out to the side. Seated, the open hand lies flat against the folder and holds nothing.
4. **Sitting on the table** is `Sitting_Enter` lifted by 28.5 cm: the feet leave the floor at an even pace, without a push from the hands.
5. **The chair slides** under a seated person, moved by nobody's hands.
6. **First person has no body and no hands** (plan 2.6): handle, drawer and chair move by themselves, and the folder is a flat red shape in the lower left corner, hard to know for a folder, with a shadow but no person. Sitting down it floats to the table by itself.
7. **It is slow.** From E to seated at the table takes 6.7 s with the chair pushed in: 0.8 s stepping up to it, 1.3 s for the hand and the pull, 2.4 s round it and in, 2.2 s sitting down and shuffling forward. The drawer takes 1.9 s to open, 1.0 of it stepping up.
8. **The room is a box** without a ceiling, and who sits on the table's right edge looks at a bare wall.

**Clips used,** all from the Physics Shooter's mannequin (CC0, already in the repository): `Idle_Loop`, `Walk_Loop`, `Jog_Fwd_Loop` (a tenth of it mixed into walking at 1.5 m/s, a third with Shift), `PickUp_Table` (as it is for the left hand and mirrored for the right), `Sitting_Enter`, `Sitting_Idle_Loop`, `Sitting_Exit`. `Interact` was left out because it points its finger.
**Missing:** sitting down on and getting off a table, pulling and pushing a drawer and a chair, scooting a chair while seated, turning on the spot, stepping back and sideways, carrying something at the side, hands that close.

## Where it stands beside the plan

- The slice's tests are a program of their own, `interaction_proof_tests`, in `Tests/Player`, not in `play_parity_tests`: since slice 2c it tests the object files.
- Changing the view loads the other scene of the project, since a character with a drawn body and a player without one are two kinds of entity (2.6). What was open, pulled out, held or sat on goes along.
- Slice 1b's times hold: the hand sets out 0.25 s before the touch and takes 0.2 s back.

**Broken on purpose:** see `logs/broken_on_purpose_1c.txt`. Builds, the full suite and the packs: `logs/*_1c.txt`.

---

# Milestone 14, slice 1b: the action layer

2026-12-27, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. Distances, angles and ticks (1/60 s) come from tests with no
window on the repository's mannequin and its 46 clips, so neither the processor nor its load changes them. `measured.txt` is what the tests
and `action_stills` print; `logs/` holds the full suite, the builds, the packs and what was broken on purpose.

| Target of row 1b | Measured | Test (`animation_tests`) |
|---|---|---|
| A mirrored clip mirrors every joint within 1 mm | 0.0014 mm at most, 46 clips at 9 times each; a point of the skin 10 cm from its joint 0.0001 mm | `every_clip_of_the_mannequin_is_mirrored_within_a_millimetre` |
| The palm within 2 cm of the grip while it touches | 15.95 mm at most over the 1,918 grips the check allows, of 4,284 tried: both hands, 3 clips, 0.2 to 1.6 m high, 0.1 to 0.95 m off, scale 1 and 1.5. It is that far only where the arm is straight. In a finer search next to the check's limit, 18.21 mm at most in 461 more | `a_palm_goes_onto_its_grip_at_every_height_and_the_check_says_where_it_cannot` |
| The same while the drawer moves, with 1 and with 3 ticks a frame | under 0.01 mm over 0.3 m while the character steps back and turns; the poses are the same bit for bit with no frames, 1 and 3 ticks a frame | `a_hand_follows_a_grip_that_moves_and_a_body_that_moves_whatever_the_frames`; in a running game `runtime_tests.a_reaching_hand_is_posed_from_where_its_character_is_in_the_tick` |
| The same drawer by the right hand, mirrored | the same | `a_drawer_opened_by_either_hand_has_no_pop` |
| No joint further in a tick than 1.5 times the clips' largest step beside the body's own, over whole actions with a pull of 0.3 m | see "No pop" below: held by both standing clips, 1.42 times at most, **with the hand 0.25 s on its way and 0.2 s back. With the plan's 0.15 s it is missed:** 1.64 (left) and 1.93 times (right). **The crouch misses it** as written | the same and `other_grips_are_taken_and_let_go_without_a_pop` |
| The same input twice gives the same poses | bit for bit | `actions_and_reaches_are_the_same_bit_for_bit_every_time` |
| With no action layer everything as before | the exact-pose test holds, both tables, untouched; after an action has ended the poses are bit for bit those of a character that never had one | `an_action_ends_by_itself_and_leaves_the_animator_as_if_it_had_never_played` |

**No pop, by clip.** Every grip is one the check allows, taken 0.25 s before the clip touches, by both hands; the fastest joint in the world less the body's own step.

| Clip | Grips (high, off, metres) | Inside the clip | At most, left | Right |
|---|---|---|---|---|
| `PickUp_Table`, touches at 0.28 s | 1.0 and 0.70; 0.8 and 0.35, 0.55; 1.0 and 0.35, 0.50, 0.75 | 85.9 mm | 110.4 mm, 1.28 times | 119.4 mm, 1.39 times |
| `Interact`, at 0.83 s | 1.2 and 0.35, 0.50, 0.57; 1.5 and 0.35, 0.50 | 66.6 mm | 66.6 mm, 1.00 | 66.6 mm, 1.00 |
| `Interact`, the hand sent out as the clip begins | the same | 66.6 mm | 82.7 mm, 1.24 | 94.2 mm, 1.42 |
| `Crouch_Idle_Loop` faded in and out in 0.2 s | 0.45 and 0.30, 0.40, 0.45 | 2.3 mm | 90.2 mm, **38 times** | 94.4 mm, **40 times** |

The crouch cannot hold the limit as it is written: the clip is an idle that hardly moves, and going down is a fade. The same fade with no hand reaching moves a joint 67.7 mm
(left) and 83.9 mm (mirrored) a tick, and the drawer's clip would allow 128.9. The test holds the crouch to that and to 1.5 times its own bare fade. A real clip for going down would be better.

**A limit just missed, in a case made to be bad:** actions that interrupt each other every 2 to 6 ticks, on both slots, move a joint up to 131.9 mm in a tick,
1.54 times the clips' largest step (1.5 is 128.9). Nothing jumps: it is a fade of 0.2 s between far poses on top of a clip that moves.
`actions_that_interrupt_each_other_do_not_pop` holds it under 1.6 times, so that it gets no worse, and under the clips' step and such a fade's together.

**Two calls in one tick.** A reach changed or let go again before any pose showed it goes on from where the hand was last posed: bit for bit as if only the last call had been made, with and without a
frame between them; the hand moves 63.4 mm a tick at most. Until the review it jumped 428 mm, towards the feet (`a_reach_changed_again_in_its_own_tick_goes_on_from_where_the_hand_is`).

**What `reach_tolerance` (15 mm) rests on.** For a grip that turns the hand the check says a miss at most 0.31 mm too small. For a hand turned as its clip has it, up to 9.68 mm too small where it expects
next to none; next to the limit, where it matters, 3.51 mm in 461 grips, and the palm then ends 18.21 mm off at most (`a_grip_the_check_only_just_allows_is_still_held_within_two_centimetres`).
So 2 cm is held, with 2 mm to spare, not 4.

| Else | Measured |
|---|---|
| The elbow's axis, which the plan would not have assumed | the elbow opens about -X of the forearm's joint on both sides: the mean of 515 left and 503 right poses is 0.7 and 0.8 degrees off. One pose alone is up to 52 (left) and 76 (right) degrees off, because the clips turn the forearm; so a bent arm uses its own plane and only a straight one the axis |
| Where the lean of `PickUp_Table` is | in the hips: 14.1 degrees of the 14.4 seen at the first spine joint. A mask from `upper_body` upwards on the joints' own turns would lose it |
| Drawer of section 1.2 | arm 0.547 m; handle at 1.0 m, feet 0.70 m off: 0.462 m, reached; at 0.65 m: 0.727 m, 18 cm short; crouched 0.5 m from it: 0.469 m, reached |
| Cost for a character and tick | walking 2.1 to 2.2 us, with an upper body action 3.6 to 3.7, and a hand on a grip 6.9 to 7.0 (three times the median of 21 runs, 16 characters, load 21 to 29 %) |

## The pictures, and what looks wrong

`action_stills.exe <folder>` draws them in a window that is never shown. Top row from the side, bottom row from the front. Red is
the grip, blue the front's lower edge. `heights.png`: 0.45 (crouched), 0.80, 1.00, 1.20 and 1.50 m. `distances.png`: a grip at 1.0 m, 0.35, 0.50, 0.75 and
0.95 m off, and 0.3 m to the other side. `mirrored.png`: `PickUp_Table` and its mirror, bare and on a grip. `turns_and_slots.png`: the hand as the clip has it, the upper body alone,
the grip rolled by 90 degrees each way, and seated. `crouched.png`: the crouch from the inside and from above, for five grips.

Good: the elbow hangs down and a little out at 0.80 to 1.2 m and seated, shoulders are whole, the mirror image is one.

Wrong, for 1c and later to know:

1. **`Interact` points.** Its index finger is straight, so on a handle at 1.2 or 1.5 m it sticks some 7 cm through the front. Right for a switch, wrong for a handle.
2. **Fingers do not close on anything.** They are the clip's: a fist in `PickUp_Table`, an open hand crouched. No finger knows the grip's shape.
3. **The straight arm.** At the end of its reach (0.80 m high and 0.60 off; 0.3 m aside) the arm is a rod with a sharply bent wrist (58 and 62 degrees). Too far, the palm hangs 13 cm short: neither shoulder nor body helps.
   The check refuses the second, not the first. It looks best with the elbow bent 45 to 80 degrees, so places to stand should be chosen for that.
4. **Near grips.** At 0.35 m the elbow (118 degrees) stands out to the side and the wrist is bent 76 degrees: cramped. The check allows it.
5. **High grips.** At 1.5 m the forearm goes steeply up and the wrist bends down by 54 degrees.
6. **Rolled grips** turn at the wrist alone; a forearm would turn with it.
7. **Crouched, the forearm goes through the raised knee.** `heights.png` hides it; `crouched.png` shows it. At 0.45 m high and 0.45 off the forearm's bone passes 6.8 cm from the leg's, less than the two limbs are thick.
   Nothing keeps an arm out of a leg, and the check does not know legs. A grip 0.35 m to the hand's own side goes round the knee (19 cm), one 0.65 m high over it (11 cm). So 1c should stand a crouched character with the grip outside the raised knee.

The wrist's bend in the clips themselves is 14 degrees in the middle, 40 at the 95th of a hundred and 83 at most.

These are stills. How the movement looks nobody has seen yet; that is slice 1c.

**Unchanged:** `headless_tests.reference_json_unchanged`, the reference scenes, Third Person's recorded walk, and the three packs byte for byte (`logs/packs.txt`).

**Broken on purpose:** 10 parts of the code, one at a time. Nine were noticed at once; the tenth, a grip too near for the elbow, got its test then (`logs/broken_on_purpose.txt`). The new cases of the review failed on the code before its fixes (the end of that file).
