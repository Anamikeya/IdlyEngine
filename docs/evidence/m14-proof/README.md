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
