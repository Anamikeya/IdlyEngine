# Milestone 14, slice 3a: hands

2026-12-29, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. Distances and ticks (1/60 s) come from tests without a window, so neither the processor nor its load changes them. `measured.txt` is what the tests print.
How it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Hands". To try it: `docs/evidence/m14-proof/README.md`.

| Target of row 3a | Measured | Test |
|---|---|---|
| The folder from table to drawer to hand to table, standing | done, in the rules' own room and in the proof with keys alone, third and first person | `the_folder_goes_from_table_to_drawer_to_hand_to_table_standing`; `room.test`, "The folder goes into the drawer..." |
| And seated | the same whole way with the hands alone, the body staying seated, in the rules' own room; in the proof, where no drawer is in reach of the chair, put on the table and taken again | `the_folder_goes_from_table_to_drawer_to_hand_to_table_seated`, `the_folder_is_taken_and_put_while_seated`; `room.test`, "Seated at the table..." |
| Shut in the drawer it moves with it to the millimetre | **0.0000 mm** from its place in it | the first case above |
| And is not offered | not offered and refused while the drawer is shut, offered again when it is open | the same, and `room.test` |
| Drawer and door opened with the folder in hand | both, with the free hand, in as many ticks as without it | `what_is_done_with_the_folder_in_the_hand_takes_as_long_as_without`, `the_palm_stays_on_its_grip_while_things_move` |
| 1c's checks with the folder | all back, below | `interaction_proof_tests` |

| Check from slice 2c's list | Limit | 1c | Now |
|---|---|---|---|
| Palm on drawer and door with the folder in the left hand | 20 mm | 5.5 mm | **0.000 mm** |
| Palm on the folder, all the while it is held | 20 mm | not measured | **0.037 mm**; 1.128 mm in one frame of a put into the drawer |
| Joints with the folder, times the clips' largest step | 1.5 | 1.32 | **1.37** (opening the drawer) |
| Folder inside any furniture, third person | 10 mm | 5.5 mm | **0.0 mm** over 2,346, 1,129 and 1,682 ticks (all the way round, into the drawer, through the door and back) |
| The same, first person | 10 mm | 0.0 mm | **0.0 mm** over 1,966 and 1,047 ticks; **6.8 mm** into the open door's edge over 1,459 |
| Folder from the bones of a leg | over 70 mm | 115 mm | **92.2 mm** (before the chest, near a wall); 155.6 mm else |
| Legs and chair, "chair in, with the folder" | none inside | 26 mm of air | 12.8 mm of air, as without the folder since 2c |
| Change of view with it in the hand, ways out, hints, same input same state | as in 1c | passed | passed |

**One grip straight to another** (`a_hand_goes_from_one_grip_straight_to_the_next`): the second is asked for as soon as the put is done, which is 38 ticks after the hand let go of the first: a joint moves 1.08 times the clips' largest step at most. With the put cut short in the tick of its touch there is no tick between, and it is 1.33 times (limit 1.5). The palm is 0.00 mm off at the touch both times.

**Furniture** here is every solid part of the proof's two rooms: the walls, floors and lamps, the door with its handles, the cup, the chest with its sides, table, chair and sideboard.

**A put never drops a thing.** 400 ways to end a take or a put (each kind of end in each step) leave the folder in a hand, where it was, on its spot or on the floor beside its holder; never inside anything. Death is the game's: the holder's health is taken and the rules remove them.
What is a child of the table or of the drawer is in the way like anything else (`a_put_finds_room_beside_what_is_part_of_the_furniture`).
A holder who dies, falls down, is destroyed or removed leaves it on the floor beside them; from there it can be taken again (`headless_tests.what_is_held_is_in_the_state_and_left_behind_by_who_is_destroyed`).

**Cost,** five rounds, 300 things: choosing 0.0481 to 0.0560 ms a tick, with something in the hand and room for it 0.0502 to 0.0539 (target 0.2). 301 things in the flow, one used: 0.0025 to 0.0030. A tap that hits nothing 0.150 to 0.158 (2e: 0.130 to 0.137).

| Something in the hand, among 280 things, 140 of them to carry, and | Mean of a tick | Most in one tick |
|---|---|---|
| a table full of cups | 0.061 to 0.073 ms | 0.54 ms |
| the same, the thing 6 cm wide and the cups 10 cm apart | 0.152 to 0.157 ms | 1.75 ms |
| a free table that a fence keeps one from | 0.086 to 0.090 ms | 0.84 ms |

All means are under 0.2 ms, but only because everywhere is looked at every tenth tick: that tick itself is over it. Before the review's fixes the same cases took 16.9, 28.1 and 1.0 ms in every tick. On a phone they are not measured.
**The PC was not quiet:** 24 to 68 % in use before and 27 to 62 % after, by other programs, so the times are rather too high than too low.

**Broken on purpose:** no look for room at a put, the removal of a holder not told, a full hand allowed to grip. Each was noticed, by 2, 3 and 1 cases. After the review also: the furniture's children left out, a thing given another parent not seen, deaths not told, the rules' removals not told, no room asked every tick. Each was noticed.

## The pictures

By `proof_stills.exe`, in a window that is never shown; time goes from left to right.

- `take.jpg`: from the sideboard, from two sides, a still every 0.2 s.
- `drawer.jpg`: the drawer opened with the folder in the other hand, then the folder put in. The wrist goes over the front.
- `seated.jpg`: just after the folder is put on the table, taken again, and getting up with it.
- `first_person.jpg`: taken, carried to the chest and put in. There are no arms, as 2.6 says.
- `by_a_wall.jpg`: along the hall's wall with the folder before the chest, a still every 0.15 s.
- `walk_before.jpg`, `walk_after.jpg`: the arm with the folder. "Before" is today's program with the arm held at one place beside the leg, which is how 1c did it, not a picture of 1c. "After", the hand keeps the walking clip's own swing.

**Better than 1c:** the arm swings with the steps. **Still to be seen:** the open fingers lie on the folder and do not close round it (no clip for it); lifting it over an edge raises the elbow to the side, most when seated; in first person it is a red board without a hand. Seen in stills only, on the PC: how it moves is for the user to judge.

---

# Slice 3b: reading and remembering

2026-12-30, the same PC and build. Distances and ticks come from tests without a window; `measured.txt`, from "slice 3b" on, is what they print. How it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Reading" and "Remembering".

| Target of row 3b | Measured | Test |
|---|---|---|
| A page is read on a 1640x720 capture | **yes,** standing and seated, looked at: `page_phone_standing.jpg`, `page_phone_seated.jpg`. The sheet is clear of the stick, the buttons and the pause button | `a_page_fits_on_every_screen_and_leaves_the_phones_buttons_free` |
| By keys, gamepad and touch | the pages turned and the reading stopped by each, standing and seated; stopped early with a second press 5 and 10 ticks later, they sit or stand as before and still hold it | `the_folder_is_read_standing_and_seated_by_every_device`, `a_double_press_that_stops_the_reading_does_nothing_more` |
| First stop reading, then get up | by a press, `PutDown` and a push to walk | `a_reader_on_a_chair_stops_reading_first_and_then_gets_up`, `two_stays_end_by_every_way_out`; `room.test` |
| Remember, new run, recall: the same JSON for every object | **the same text** at five moments of the proof: reading seated, reading standing, on the way to it, the folder shut in the drawer, the folder on the table with the door open and the lights on | `what_is_remembered_gives_the_same_json_in_another_run` |
| Also in the middle of an action | the rules' own room, remembered and recalled at **217 ticks** of a day's work | `remembered_in_the_middle_of_anything` |

| While it is read | Standing | Seated |
|---|---|---|
| Palms from their points on the folder (limit 20 mm) | 0.000 and 0.002 mm | 0.000 mm |
| The folder before the head, and below it | 240 to 246 mm, 220 to 227 mm | 226 to 229 mm, 206 to 209 mm |
| The page turned away from the face | 4 degrees | 3 degrees |
| The folder's fastest tick on the way (70 mm) | 42.9 mm | 49.3 mm |
| Its middle below the head's joint (the chin) on the way, at the least | 219 mm | 162 mm |
| Its highest corner below the middle of the skull, at the least | 205 mm | 164 mm |
| Any point of it from the middle of the skull, at the least | 374 mm | 197 mm |

Read on the table's edge: the page 3 degrees from the face, 25.6 mm at most in a tick, its highest corner 194 mm below the middle of the skull.

The folder on a round with reading in it: **0.0 mm** inside furniture in both views. The joints' largest step of all rounds is 1.37 times the clips' (1.5), as in 3a, and it is still the drawer's.

**The light switch** goes with the folder in the left hand: the right hand does it, the palm 0.029 mm from its point, as the left one's. `Interact` mirrored, so no new clip.

**Cost,** three rounds, 7 % of the processor in use before and after: 301 things, one used, 0.0025 to 0.0026 ms a tick; choosing among 300, 0.0464 to 0.0470; with something in the hand 0.0500 to 0.0524 (target 0.2). Again on the code after the review, with other programs at 30 to 70 % of the processor: 0.0025, 0.0462 to 0.0466 and 0.0490 to 0.0514. What drawing a page costs was not measured, nor anything on the phone.

**Broken on purpose,** each noticed: names of another scene recalled (1 case), `after` values not remembered (3), things not remembered (7), no other hand (3), the look ahead without the slide of the hand (1), a page's picture not let go (the program ends), the folder lifted high while seated (1), no pause after the reading was stopped (3), lamps without a key left as they are (1).

**What the checks and stills showed on the way.** The folder went 19.9 mm into the table's top while read seated; its place is 5 cm higher and the look ahead counts how the hand slides. Then it went up before the face on the way, as the stills showed; it went lower and further back past the table's edge. The review found that this still took it up beside the cheek (its highest corner 28 mm above the middle of the skull), which a check of its middle alone did not see. The way is now the folder's own, at the chest's height, and the check has every part of it.
The proof's test said "shut in the drawer" of a folder that lay on the table; it has both now.

Pictures, time from left to right: `read_standing.jpg`, `read_stop.jpg`, `read_seated.jpg`, `read_seated_stop.jpg` (a still every 0.1 s, from two sides; seated every 0.12), `switch_right_hand.jpg`, `page_pc.jpg` (1280x720 with keys) and `page_first_person.jpg`.

**Still to be seen:** seated, the elbow goes up behind to the shoulder's height while the folder comes and goes; the hands lie open under the folder; the letters are the engine's small UI font made large, so they have steps; the page covers the person who reads. Nobody turns a page by hand: only the text changes. Seen in stills only.
