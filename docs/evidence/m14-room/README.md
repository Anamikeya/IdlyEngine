# Milestone 14, slice 7: the room

`Templates/Room`, a house of one room to play. How to start and play it: `Templates/Room/Project/README.md`. The PC's numbers are from a
Ryzen 7 5800X with an RTX 3080; they are lengths out of a run by ticks, so neither the hardware nor the load changes them. Nothing here was
seen on a phone.

## The round of plan 3.4, and what it leaves out

`whole_round.plan` is the round as orders (go here, press this) with an `expect` after each step. `proof_stills --record <project>
docs/evidence/m14-room/whole_round.plan <file>` plays it and writes the keys and the mouse tick by tick; those are
`Templates/Room/Project/Tests/whole_round.test`, 60 seconds, played with every full test run. `other_ways.plan` has the rest of 3.4's table: the door
shut and opened from inside and from the garden, with nothing in the hands and with the folder; the chair pulled out and pushed in for itself; the
locked drawer; the light off and on with either hand; the folder put down standing, read standing, and taken out of the drawer.
Both are played with keys, a gamepad and touch by `project_template_tests` (`the_whole_round_goes_through_by_every_device_with_nothing_in_the_body`,
`what_the_round_leaves_out_fits_the_body_too`), and measured after every tick. This is what these two plans gave. From other places
people walk other ways: see "Not met".

| The worst in an action or seated, round / the rest | Keys | Gamepad | Touch | The tests' limit |
|---|---|---|---|---|
| Palm off its grip, at a touch | 3.7 / 4.7 mm | 3.7 / 4.7 | 3.7 / 4.7 | 5 mm |
| A standing foot off the floor | 5.0 / 5.0 mm | 5.1 / 5.1 | 5.0 / 5.0 | 15 mm |
| Any foot sunk in the floor, on its way too | 21.0 / 21.0 mm | 20.9 / 20.9 | 20.9 / 20.9 | 25 mm |
| An arm, a leg or the trunk in a thing | 5.2 / 6.8 mm | 5.2 / 4.6 | 5.2 / 4.6 | 10 mm |
| The folder in legs or trunk of who holds it | never | never | never | 10 mm |
| The folder in a thing | never | never | never | never |
| The folder's longest way in one tick (anywhere) | 110 / 106 mm | 115 / 96 | 105 / 111 | 150 mm |

The 21 mm is the walk's own foot in the first tick of a step up, before it is put flat. The 6.8 mm is a foot at the pushed-in chair while the folder is put down; the
5.2 mm the right upper arm at the chair's back. Legs and trunk are measured as capsules a little thinner than they are drawn; the arms are not measured against the folder they hold.
A foot flat on the doorstep counts as in the floor beside the one it stands on, because its capsule is round; there, and only there, that is left out.

**Not met, and outside those limits: walking about.** The tests print it and hold it to nothing.
- **Arms.** The body keeps 0.30 m from things, and the walk's elbows swing wider. Along a wall, past the chair or past the open door an arm goes in, up to all of
  a forearm and an upper arm (28.9 and 33.8 mm is as deep as the measure goes). A body of 0.34 m still had a forearm in the wall and could not take the folder any more; with
  0.38 m door, table and folder could not be used. The way to a thing is a walk too: from close beside the hinge (2.1, 1.55) to shut the door from inside, the right forearm went 9.9 mm into the wall. That was
  the only one of 14 such walks, from 10 places with and without the folder. (In 8 more runs the door was not what the list offered, and nothing was shut.)
- **Feet.** A foot goes up to 19 mm through the floor in the walk clip, and up to 56 mm for some ticks when somebody stops: the walk fades into standing over 0.2 s, and half way
  between a bent leg in the air and a straight one the foot is under the floor. Third Person has the same body and clips and fades in the same way; nothing was changed.
- **The folder.** It was in something for 1 tick (touch, tick 1746 of the round), and up to 24 mm in the left thigh as it swung past the open door (keys, the rest).

## What was found and mended while fitting

- **The door** swept through the arm and the shoulder of whoever pulled it, from every fixed place. They now step back while they pull: the stand point is on a part without a mesh ("Step") that moves with the opening.
- **Seated**, the free arm swung back through the chair, and the reaching one came up through the table. The hands now stay in the lap, and a hand that takes a thing comes down on it (`Engine/Runtime/src/interaction_figures.cpp`; drawing only).
- **The folder jumped 22 cm into the hand** when it lay far from who stood: its `reach 0.9` let them stand where the arm does not get. It is 0.6 now, and they walk round the table when it is nearer from there. The engine's own limit for
  a standing `take` that says nothing, 0.8, is too long for the Mannequin as well (11 cm short); `Samples/InteractionProof`'s folder has 0.9. Neither was changed here.
- **At the start** nobody could take the folder standing after that, for the chair was in the way. It lies beside the chair now (`the_folder_is_taken_from_where_it_first_lies_past_the_chair`, 1.3 mm).
- **The doorway was too narrow for a walk's elbows.** With 0.96 m between the wall and the open door a forearm went 13.8 to 28.9 mm into the wall on the way to shut the door from inside, more with
  the folder in that hand. The door is 1.06 m now, and who uses it from inside stands 4 cm nearer to it.
- **Shutting the door from the garden with the folder in the left hand** put the right forearm through the door's end (28.9 mm). They stand further to the side now, where either hand gets to it.

## Pictures

Drawn hidden by `proof_stills`, a row for each side.
- With the final values: `door_open` (from the garden), `door_inside` and `door_inside_folder` (shut, below it opened again), `door_close_outside` (with the folder), `chair_out_in`, `get_up`, `drawer_locked`,
  `switch` (right hand, the folder in the left), `put_standing`.
- From before the door was made wider, which touches nothing in them: `sit_down`, `seated_folder` (take, read, put), `take_standing`, `drawer` (opened and shut with the folder's way into it), `table_edge`,
  `no_shadows` (the lights as the phone draws them), `game_reading`.
- `game_start` and `game_phone` are the game's own view, the last with the touch controls at 1640x720. `start_screen_editor` is the editor's start screen with the game's own keys; the player's and the phone's line was not seen drawn.

## What is plain

Everything but the Mannequin and its clips is boxes in one colour each: no textures (so no `textures compressed`), no sound, fingers that do not close to a thing's shape.
