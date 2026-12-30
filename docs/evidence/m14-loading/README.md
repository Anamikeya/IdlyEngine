# Loading in steps (Milestone 14, slice 6c)

2026-12-30, Ryzen 7 5800X (8 cores, 16 threads), RTX 3080 (driver 576.28), Release build, 1920x1080 in a hidden window, vsync off. Other programs took
6 to 19 % of the processor, measured before each run. **The phone was not connected** at the start, in the middle or at the end.

| File | What it is |
|---|---|
| `logs/pc_<game>.txt` | 30 runs of each game on the slice's final code: every picture's time while loading, and what the load was made of |
| `logs/first_series/` | The same before the review's changes, for all but `models_only` |
| `logs/pc_before.txt` | The player from before the slice: the time to its first picture, during which the window showed nothing |
| `logs/swap_parts.txt` | One loading picture taken apart, in 90 runs |
| `pictures/player_full_room_1920x1080.png` | What the player itself showed of the full room, kept by a hidden run with `--capture-dir` |
| `pictures/loading_*.png` | The loading screen at a PC's size and at the phone's, drawn by the test `the_loading_screen_is_drawn_at_a_pcs_size_and_a_phones` (`GAMEENGINE_TEST_LOADING_PICTURES` names a folder). The letters are ImGui's small font here, enlarged, and the scale is the test's own; the hosts have a smooth one, as in the picture above |
| `tools/measure_pc.py` | Makes `logs/pc_<game>.txt` and the table below |

The full room is slice 0's, 300 objects and 900 textures of 1024 (`tools/room/generate_full_room.py --objects 300 --compressed`), packaged with `--textures none` and `--textures bc`.
The Physics Shooter and Third Person are played from their folders. `models_only` is a made-up scene with no material, effect or object file: a camera and four copies of the
Physics Shooter's `WaterBottle.glb`.

## How long a picture stands

A picture's time is until the next one is given to the driver. The loading screen's pictures and the game's first ten are counted.

| Game | Runs | First picture, ms | The game's first, ms | Longest picture, ms: median, most | Runs with one over 100 ms | Before the slice, nothing until, ms |
|---|---|---|---|---|---|---|
| Full room | 30 | 500 | 3180 | 69, **219** | **1** | 2723 (5 runs) |
| Full room, compressed | 30 | 496 | 1818 | 50, **187** | **1** | 1666 (5 runs) |
| Physics Shooter | 30 | 443 | 912 | **159, 164** | **30** | |
| Third Person | 30 | 439 | 561 | 43, 73 | 0 | |
| Models only | 30 | 442 | 1259 | **178, 198** | **30** | |

Times to a picture are medians, from the start of the program.

- **The target, no frame over 100 ms while the full room loads, was met in 58 of 60 runs and missed in two,** by one picture each, of 219 and 187 ms. The first series had one of its 60 over, with 239 ms, and one of
  Third Person's 30, with 195 ms. Together 3 of 120 full-room runs.
- **What those pictures are is not proven.** What is measured: the driver takes 100 to 280 ms over one `SwapBuffers` of a new window, nearly always the first, before anything is on the screen, where it is inside
  "First picture" above. In `swap_parts.txt` two of 90 runs had it at a later picture instead, the 26th and the 44th: 101 and 113 ms, all of it in the swap. And in all 240 runs of the first four games, both series, exactly
  four had their first picture early, after 244 to 315 ms instead of about 440 to 500: the four with the long picture. So it looks like the same wait at another moment. What does not fit without a guess: none of the four was
  taken apart, and the player's own line puts two of them (239 and 187 ms) inside the step that gives assets to the GPU, not in the drawing. That step waits for the driver's thread, so a swap queued there
  would show in it; that is reasoned, not measured. The other two (219 and 195 ms) were outside the steps, whose longest were 60 and 41 ms.
- An earlier series on unfinished code, and 80 runs with a surface's shader compiled before the first picture, which did not seem to help, were looked at while the slice was made. Their logs were not kept, so nothing here rests on them.
- Whether a window that is shown has it too was not tried, as no test may show one.
- **A scene that names no material was loaded in one go until the review found it:** one picture of 666 ms for `models_only`'s like (the reviewer's run, no log kept). Now every bottle is a step of its own, about 160 ms each,
  and the longest picture is the bottles' textures going to the GPU after the run started. `a_scene_without_materials_is_loaded_in_steps_too` (`runtime_tests`) holds it.
- **Physics Shooter misses 100 ms in every run,** by one asset: `models/WaterBottle.glb`, whose five PNGs of 2048 are decoded in one go, about 160 ms. An asset is the smallest step there is. Packed with
  `textures compressed` a model's images are not decoded, as the compressed room shows, where the longest asset takes 1 ms; the Physics Shooter was not measured so. The row's target is about the full room only.
- **The full room takes 0.15 s (compressed) to 0.46 s longer** than all at once (0.16 to 0.31 in the first series), for the pictures between and for waiting on the driver, so that a step's time is known.

## The mannequin's clips

Counted by `the_mannequins_clips_take_five_mebibytes_less_once_they_are_built` (`runtime_tests`): the keys as read, 5,905,816 bytes, go once the clips are built; the built clips take 3,059,614 bytes, and
6,045,534 before. Together **8.48 MiB less** (the target: at least 5). A clip on another skeleton, asked for after the keys went, reads the model again.

## The phone: pending, not connected

`FullRoom.apk` is built with this slice. Steps 1 and 4 of `docs/evidence/m14-textures/README.md`, "The phone", put it on and take it off again. In between, with the phone awake and unlocked:

```
adb logcat -c
adb shell am start -n com.gameengine.district/android.app.NativeActivity --es autopilot 1
adb logcat -d -s GameEngine
```

- `First picture after ...` has the time to the loading screen, to the game's first picture, the longest picture and how many were over 100 and 500 ms.
- `Loaded room_300.scene in ...` has the longest step, what it did, and the asset that took longest.
- Then the Home key by hand, and the app again: a second `Loaded ... in ...` line, of putting the room on the card again.

| Line of 2.11 | Budget | Measured |
|---|---|---|
| From Play to playing | at most 10 s, with a bar that moves | pending: phone not connected |
| The longest stop | 500 ms | pending: phone not connected |
| Back after Home | none set | pending: phone not connected |
