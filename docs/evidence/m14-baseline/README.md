# Milestone 14, slice 0: the numbers

Measured on 2026-12-27 with the slice's own build (Release). Each figure is measured unless it says reasoned.
PC: Ryzen 7 5800X, RTX 3080 (driver 576.28), 1920x1080, hidden window, vsync off; other programs took 7 to 10 % of the processor.
Phone: Redmi A4 5G, Snapdragon 4s Gen 2 (SM4635), Adreno 611, Android 16, 3.5 GB, screen 1640x720, on mains power, battery at 32 to 36 C, thermal status 0.

`references.txt` holds today's games to compare with, `tools/` the two scripts, `logs/` every run.

## The rooms

`tools/room/generate_full_room.py`: up to 300 different objects (100, 200 and 300; on the phone 250 and 275 too), each with a model (about 780 triangles) and three textures of its own, in a room with
one sun and its shadow, and a 60 s tour. On the PC with the sizes of the plan's 2.10; on the phone with textures four times narrower (256 and 128), as
uncompressed ones of full size would not fit.

## One picture, one way of timing

Milliseconds, the median of 15 rounds; here the middle one of three runs. "Scene" is the scene alone at 0.6 of the screen (984x432) on the phone, "whole" adds
tone mapping, FXAA and the scale-up to 1640x720. Three views of the tour; the third looks along the room and is the heaviest. Twice the pictures took
1.99 to 2.02 times as long on the phone. This is the lab's way of timing, so its numbers may be put beside these.

| Phone | scene | whole | outline adds |
|---|---|---|---|
| Third Person | 4.6 | 8.1 | 3.1 |
| 100 objects, ticks 300, 900, 1800 | 6.7, 5.8, 8.0 | 9.9, 9.2, **11.2** | 3.4, 3.3, 3.3 |
| 200 objects | 10.8, 8.1, 11.8 | 14.1, 11.6, **15.3** | 3.3, 3.2, 3.4 |
| 250 objects | 12.4, 8.5, 13.1 | 15.5, 11.8, **16.5** | 3.4, 3.2, 3.3 |
| 275 objects | 12.7, 9.3, 13.7 | 16.1, 12.5, **16.9** | 3.3, 3.2, 3.3 |
| 300 objects | 13.0, 9.2, 14.7 | 16.4, 12.6, **17.8** | 3.1, 3.3, 3.3 |
| 300 objects, no shadows | 9.6, 6.6, 10.3 | 12.5, 9.9, **13.7** | 3.1, 3.3, 3.3 |
| 300 objects, scale 0.5 | 10.7, 7.5, 11.9 | 13.0, 10.4, **14.8** | 2.3, 2.3, 2.0 |

| PC, 1920x1080 | scene | whole | outline adds |
|---|---|---|---|
| Third Person | 0.54 | 1.04 | 0.18 |
| 100 objects | 0.62, 0.55, 0.69 | 1.13, 1.05, 1.20 | 0.16, 0.16, 0.19 |
| 200 objects | 0.80, 0.65, 0.93 | 1.31, 1.16, 1.43 | 0.17, 0.17, 0.17 |
| 300 objects | 0.96, 0.73, 1.19 | 1.48, 1.23, 1.72 | 0.20, 0.18, 0.18 |

The time is from an idle graphics chip to an idle one, so it holds our processor work where that is not hidden behind the chip's.
On Windows the clock of one thread moves in steps of about 16 ms, so the `thread` figures of the PC's logs say little.

## Frame rate on the phone, one lap of 60 s after the first 10 s

| | three runs, mean fps | lowest 10 s line | ticks a line |
|---|---|---|---|
| Third Person (standing) | 59.9, 59.9, 59.9 | 59.8 | 600 |
| 100 objects | 59.9, 59.9, 59.9 | 59.8 | 600 |
| 200 objects | 59.9, 59.9, 59.9 | 59.8 | 600 |
| 250 objects | 59.6, 59.6, 59.4 | 58.2 | 600 |
| 275 objects | **58.6, 59.1, 58.7** | **53.4** | 600 |
| 300 objects | **58.6, 58.6, 58.5** | **54.2** | 600 |
| 300 objects, 11 minutes on end | 58.4 | 51.3 | 599 or more |
| 300 objects, no shadows | 59.9, 59.9, 59.9 | 59.8 | 600 |
| 300 objects, scale 0.5 | 59.9, 59.9, 59.8 | 59.8 | 600 |

- The plan's budget (mean 59, no line under 57) is **missed with 300 objects and shadows**. The slow lines are where one whole picture takes 17.8 ms.
- **The largest room that holds the budget: 250 objects**, in steps of 25: mean 59.4 to 59.6, no line under 58.2. 275 miss it (mean 58.6 to 59.1, lowest 53.4).
- Of the ways out in the plan's 2.11, no shadows and scale 0.5 each hold it with 300 objects. The third, one material instance for equal materials, was not tried: no two
  of this room's materials are equal, so it could change nothing here.
- Ten minutes of play warmed the battery by 1 C, to 36 C; the laps at the end are like those at the start.

## The freeze before the first frame

In these runs Play is pressed before anything is drawn, so the start of the graphics and that of the game fall together. From there to the first frame, read from the logs' times:

| Play to the first frame, seconds | all runs | ticks in the first 10 s line of the tours (600 is full speed) |
|---|---|---|
| an empty room (`textures_0`) | 2.1 to 2.5 | 477 to 480 |
| Third Person | 2.1 to 2.7 | 472 to 478 |
| 100 objects | 2.3 to 2.6 | 462 to 469 |
| 200 objects | 2.5 to 2.7 | 441 to 455 |
| 250 objects | 2.6 to 3.3 | 406 to 448 |
| 275 objects | 2.8 to 3.1 | 429 to 437 |
| 300 objects | 2.8 to 3.3 | 409 to 438 |
| 300 objects, no shadows | 2.7 to 3.5 | 395 to 441 |
| 300 objects, scale 0.5 | 2.8 to 3.6 | 433 to 440 |

- The ticks missing in the first line are this freeze: with 300 objects 162 ticks, 2.7 s, for a freeze of 2.8 s. After it the game runs at full speed, with single stops of 80 to 235 ms in the first line.
- The empty room has most of it, so about 2.1 s are not the objects' (starting the graphics and its shaders, reasoned); 300 objects add about a second.
- **The budget's "no stop over 500 ms" is missed today,** by Third Person and every room; its "at most 10 s from Play to playing" is met. Slice 6b's loading in steps has these numbers to beat.
- With the title screen first the freeze comes before the title (2.9 s with 300 objects, one run). What a person's own press on Play costs after it was not measured.

## Memory

| The PC's full room today | 100 | 200 | 300 |
|---|---|---|---|
| Textures on the graphics card, counted | 480 MiB | 960 MiB | **1,440 MiB**, the plan's figure |
| Decoded in main memory (textures and models), counted | 363 MiB | 726 MiB | **1,089 MiB** |
| Most main memory the program used | 875 MiB | 1,599 to 1,658 MiB | 2,107 to 2,256 MiB |
| From the program's start to its first frame, all loaded | 1.2 s | 1.9 to 2.0 s | 2.6 to 2.7 s |

The load times leave out the first run of each size, made before Windows had the files in memory: 7.2 s (100, the very first), 3.8 s (200), 4.5 s (300).
In the 300 objects' tour the longest frame was 54 to 61 ms and none was over 100 ms.

The phone, with the small textures (`dumpsys meminfo`, MiB):

| | TOTAL PSS | Graphics |
|---|---|---|
| **The tool checked:** the same room without and with four 2048 textures | 131, 273 | 28, 114 |
| 300 objects, title screen | 405 to 449 | 217 |
| after Play, then each minute to the fifth | 402, 399 to 401 | 219 |
| in the background | 161, and 101 swapped out | 0 |
| back in front | 401 | 219 |

- Four textures raise the graphics line by 86 MiB, 21.5 each: the plan asked for about 21, so `dumpsys` can be used.
- Our own count for the 300 objects is 119 MiB: 90 textures, 10 meshes, 7 targets, 13 the rest. The driver's lines say 183 and 19. So the driver adds much for
  many small things. With large textures it adds hardly any (above).
- **Memory test: 1.2 GiB can be held.** Three runs, each to 1,220 or 1,228 MiB in steps of 100 with the last one smaller, held for a minute at 60 fps and given back. `TOTAL PSS` was
  1,217 to 1,233 MiB while held (about 40 of them moved out, compressed). Android gave no warning and did not close the app; at least 274 MiB were still available. By `dumpsys` the first run was at 1,233, 5 MiB over the 1,228 the user had allowed, as it counts
  a little more than the app does; since then the extra takes 1,220 at most.
- An earlier version of the test (`phone_fill_1200`) counted shared pages in full and stopped at 1,020 of 1,200.
- When another app came over it during the test (`phone_fill_window_lost`), the 600 MiB taken so far were given back at once.

## Compressed textures

- Phone: ASTC yes, ETC2 yes, BC1 and BC3 yes, BC5 yes, BC7 yes.
- PC: ASTC no, ETC2 yes, BC1 and BC3 yes, BC5 yes, **BC7 no**. Filament looks for one extension name that this driver does not list; the card can do it (reasoned). The plan does not use BC7.

## How the phone was measured

- `full_room_apk` as an app of its own (`com.gameengine.fullroom`) was tried once: the phone refused it (`INSTALL_FAILED_USER_RESTRICTED`), as nobody tapped. So the rooms were
  built with `-DGAMEENGINE_FULL_ROOM_PACKAGE=com.gameengine.district` and put over the District, and the District's own APK was put back at the end.
- "In the background" was made by starting another of our games over it, not with the Home button, as no key was pressed on the phone.
- `phone_room_200_pictures_2` was started again, as its first try ended at once: the script took the home screen, still named while the app started, for another app. The script waits 10 s now.
- `phone_fill_1220_2` was run again, as the next script had started too early and closed the app during its first try.
- The PC's `pictures` logs were made before the timing freed what it draws into, so their `gpu_target_bytes` are 32 MiB too high; the `tour` logs have the game's own.
- On the PC the first series stopped at once on a mistake in the script's `Game.project`; nothing of it was used.
