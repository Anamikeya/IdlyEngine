# Milestone 14, slice 8: interactions with 300 objects, and everything that waits for the phone

8a, 2026-12-30. The PC part is measured. **The phone was not connected,** so no line of the table below has been measured, and
`tools/phone_run.py` has never spoken to a real phone: only to the made-up one of its tests. 8b runs it.

| | |
|---|---|
| `tools/phone_run.py` | Every line of the table on the phone, in one go, stopped and taken up again as one likes |
| `tools/test_phone_run.py`, `tools/fake_phone.py` | 23 tests of it, against a phone that is not there, and of its reading against what the real one logged in slice 0 |
| `tools/measure_pc.py`, `logs/pc/` | The timed runs below; `tools/clocks.patch` has the clocks that some of them were built with |

## Interactions with 300 objects, on the PC

`tools/room/generate_full_room.py --objects 300 --interactive` writes `interactive_300.scene`: the full room with a file and a key for each of its 300 objects, 60 pieces of furniture to put things on and to mark, 240 things to
take. Somebody walks round for ever, takes, carries, puts down and marks, with 8 things in reach before them on average (5 to 12 in most ticks, 19 at most). `Tests/interactive.test` in the project checks that all of that happens.

Ryzen 7 5800X, RTX 3080, Release, hidden player at 1080p, 3,600 ticks, other programs at 7 to 8 % of the processor, 5 runs. Budget of 2.11: at most 0.2 ms a tick.

| | Runs |
|---|---|
| Choosing and doing, mean of a tick | 0.117 to 0.119 ms |
| Clips, palms and feet for it, mean | 0.017 to 0.018 ms |
| **Together, mean** | **0.134 to 0.136 ms: within 0.2** |
| **Ticks over 0.2 ms** | **1,317 to 1,413 of 3,600, 37 to 39 %** |
| Ticks over 1 ms | 2 |
| The longest | 1.27 to 1.66 ms choosing and doing, 0.54 to 0.66 ms the figures |

So the budget is met as a mean over all ticks, as every slice has reported it, and **not in the ticks that look for something to use,** which are 1,600 of the 3,600. In the others somebody is busy and next to nothing is asked.

Where the time goes, from three runs of a player with clocks built in (`logs/pc/clocks_now_*`; `clocks_now_*_parts.txt` has the parts), one after the other with the three "before" below, 7 to 14 % load. Means of a tick:

| | |
|---|---|
| A tick that looks for a target, choosing alone | **0.232 to 0.244 ms** |
| of it: where each of the 300 things is | 0.120 to 0.129 ms, a little over half |
| of it: whether what is chosen can be begun, which asks for a place to stand | 0.082 to 0.084 ms |
| A tick in which the body does something | 0.015 to 0.017 ms |

Asking only the things near by where they are would take most of the first part away; that is a change of its own and was not made.

**Mended on the way:** with something in the hand before furniture with room on it, "is there room?" was asked anew every tick, 0.35 ms each time on average and up to 1.4; only the answer "no" was kept for 10 ticks. Now both are. A press asks
at once as before, and if it is refused the line says why at once. The same player asking every tick (`clocks_before_*`) against as it is now:

| | Asked every tick | Now |
|---|---|---|
| Choosing and doing, mean of a tick | 0.135 to 0.140 ms | 0.117 to 0.124 ms |
| A tick that looks for a target | 0.272 to 0.281 ms | 0.232 to 0.244 ms |
| Ticks over 1 ms | 17 in each run | 2 or 3 |

## Before the phone

1. The apps are built (`build-m8-android-arm64/apk/`), **the full room under the District's package** (`GAMEENGINE_FULL_ROOM_PACKAGE=com.gameengine.district`, set in that build folder on 2026-12-30), so that it goes over an app
   that is there already. After a change build them again: `cmd /c "tools\android.cmd cmake --build build-m8-android-arm64 > android.log 2>&1"`. The script looks into each APK and refuses one of another name.
2. The person pairs or plugs in the phone, unlocks it, leaves it on its home screen, plugged in, and keeps the screen on.
3. `python -I docs/evidence/m14-phone/tools/phone_run.py --check` says whether it is ready and which of our apps are on it. It starts nothing.

**Which installs need a tap:** `Room.apk` is new (`com.gameengine.room`), so the phone asks. `FullRoom.apk`, `District.apk` and `PhysicsShooter.apk` update apps that were on the phone on 2026-12-27; if one is gone, it asks for that too.
An install that is refused or not answered in five minutes is tried once more, after the lines that do not need it, and then stays pending.

## The run

```
python -I docs/evidence/m14-phone/tools/phone_run.py
```

It goes down the table, writes each result into `results.json` and into this file, and the logs and pictures into `logs/`. Its waits add up to about 45 minutes, and the device tests come on top. It **stops** when another app comes to the front, the
phone is locked, unplugged from adb or 45 C warm; started again it goes on with the first line that is not done. `--only tour_1 tour_2` takes lines again, `--list` shows them.

**An APK built again** since its install (its SHA-256 is in `results.json`) is installed again by the next start, and every line that needs that app is open again, with what a person said of it and the device tests. The results until then stay in `logs/results_before_*.json`.

`largest_room` goes by all fifteen runs of loading, pictures, tour, memory and interactions. Of what missed with 300 objects it makes one run in 275, 250, 225, 200 and 100 until one holds. For interactions there is no smaller room in the app; it says so.
A line of these taken again opens it again. Textures count as kept twice, and `memory` as missed, when more than 20 MiB stay decoded in main memory: the PC has 9 with this room, and 1,089 when they are kept. The 20 are this script's, not the plan's.

It presses no key, changes no setting, removes no app, starts and stops only `com.gameengine.*`, and takes a picture only with our game in front before and after. What adb calls the phone (its serial number or address) is taken out of all it writes.
Logs of a stopped line name another app only as "another app".

Afterwards, by a person:

- **Look** at the lines that say "to look at", and say so: `--say still_textures met "bumps lit from the upper left, as on the PC"`. In `still_textures_before.png`, in the panel on the left and every other one with studs, the stud
  at the top left stands out, lit at the upper left, and its neighbour is a dent: the only check of ASTC's normal maps. The PC's pictures are in `../m14-textures/pictures/`. The phone draws at 0.6 and has its buttons over it.
- **Play** Room on the phone, everything in the table of the plan's 3.4, with the buttons and by tapping on things: `--say person_room ...`, `person_buttons`, `person_looks`. What only a thumb can tell: whether 200 ms and 10 dp part a tap from a look
  well, whether the first movement feels late, whether the buttons lie well.
- The full room's name goes back with `cmake -B build-m8-android-arm64 -DGAMEENGINE_FULL_ROOM_PACKAGE=com.gameengine.fullroom` (through `tools\android.cmd`), if anybody wants both apps.

The memory test (`fill_memory`) is not in the run: slice 0 measured it three times.

## Results

"met" and "missed" are the script's, by the limit beside them; "measured" has no limit.

<!-- results: written by tools/phone_run.py -->
| Line | What | Limit | For | Result | Measured |
|---|---|---|---|---|---|
| `install_full_room` | The full room, over the District's app | - | 3.5 | pending |  |
| `install_physics_shooter` | Physics Shooter | - | 3.5 | pending |  |
| `install_room` | Room, new: needs the person's tap | - | slice 7 | pending |  |
| `loading_1` | From the start to the full room, and back after another app, run 1 | game in 10 s, no picture over 500 ms | 2.11, 6c | pending |  |
| `loading_2` | From the start to the full room, and back after another app, run 2 | game in 10 s, no picture over 500 ms | 2.11, 6c | pending |  |
| `loading_3` | From the start to the full room, and back after another app, run 3 | game in 10 s, no picture over 500 ms | 2.11, 6c | pending |  |
| `loading_bar` | The bar while it loads | it moves | 2.11, 6c | pending |  |
| `loading_shooter` | The Physics Shooter's loading, uncompressed | none set | 6c | pending |  |
| `pictures_1` | One whole picture, 300 objects, run 1 | 12.7 ms | 2.11, criterion 13 | pending |  |
| `pictures_2` | One whole picture, 300 objects, run 2 | 12.7 ms | 2.11, criterion 13 | pending |  |
| `pictures_3` | One whole picture, 300 objects, run 3 | 12.7 ms | 2.11, criterion 13 | pending |  |
| `tour_1` | Frame rate, two laps, run 1 | mean 59 fps, none under 57, 600 ticks each | 2.11, criterion 13 | pending |  |
| `tour_2` | Frame rate, two laps, run 2 | mean 59 fps, none under 57, 600 ticks each | 2.11, criterion 13 | pending |  |
| `tour_3` | Frame rate, two laps, run 3 | mean 59 fps, none under 57, 600 ticks each | 2.11, criterion 13 | pending |  |
| `memory_1` | Memory, and after another app, run 1 | textures 250 MiB, all 900 MiB, back within 5 %, decoded 20 MiB | 2.11, criteria 12, 14 | pending |  |
| `memory_2` | Memory, and after another app, run 2 | textures 250 MiB, all 900 MiB, back within 5 %, decoded 20 MiB | 2.11, criteria 12, 14 | pending |  |
| `memory_3` | Memory, and after another app, run 3 | textures 250 MiB, all 900 MiB, back within 5 %, decoded 20 MiB | 2.11, criteria 12, 14 | pending |  |
| `still_room` | The full room as before after another app | looks the same | criterion 14, 6b | pending |  |
| `still_textures` | Colours, masks and normal maps in ASTC | as on the PC, and the same after another app | criterion 14, 6b | pending |  |
| `interactions_1` | Interactions with 300 objects, run 1 | 1 ms a tick | 2.11, criterion 13 | pending |  |
| `interactions_2` | Interactions with 300 objects, run 2 | 1 ms a tick | 2.11, criterion 13 | pending |  |
| `interactions_3` | Interactions with 300 objects, run 3 | 1 ms a tick | 2.11, criterion 13 | pending |  |
| `largest_room` | The largest room that holds, if 300 miss | - | criterion 13 | pending |  |
| `room_plays` | Room starts, runs and comes back | - | criterion 1, 14, slice 7 | pending |  |
| `device_tests` | The test programs on the phone | none fails | row 8 | pending |  |
| `person_room` | A person does all of 3.4's table in Room | every line works | criterion 1 | pending |  |
| `person_buttons` | Choosing with the buttons and by tapping; a tap or a look | as meant | criterion 6, 2e | pending |  |
| `person_looks` | Sitting, the drawer and the folder look right | the person's word | criterion 2 | pending |  |
| `restore_district` | The District back in its place | - | - | pending |  |
<!-- end of results -->
