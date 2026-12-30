# Compressed textures (Milestone 14): packing them (slice 6a), and below drawing them (slice 6b)

2026-12-30, Ryzen 7 5800X (8 cores, 16 threads), RTX 3080 (not used), Release build. The processor's load by other programs,
five seconds before each run, is beside the numbers (syncthing alone takes one core). Everything here is measured unless it says worked out.

| File | What it is |
|---|---|
| `errors.csv` | 9 CC0 pictures (three materials: copper tiles, gold, cotton; a colour, a normal and a mask each) of Filament's `third_party/textures`, made 1024 wide, in every format, decoded again and compared with the original |
| `full_room.txt` | The full room of slice 0 (300 objects, 900 textures, 377 million texels with mips) packed for phones, twice, and for PCs |
| `games.txt` | The three games packed as they are, for phones and for PCs, with the same tool |
| `packs.txt` | The three games' packs without the line, from the editor before slice 6a, with it and with slice 6b: SHA-256 |
| `captures.txt` | Slice 6b: captures before and after the slice, and compressed against uncompressed, in numbers |
| `pictures/`, `logs/pc/`, `tools/` | Slice 6b: compared pictures, timed runs, and the scripts that measure the PC and the phone and compare pictures |

Again, from the build's `bin` folder:

```
python -I tools/room/generate_full_room.py --out <scratch> --objects 300
.\texture_cook_report.exe --pack <scratch> <scratch>\room.pak astc
.\texture_cook_report.exe --errors <folder of *_Color.png, *_Normal.png, ...> 1024
```

`engine_editor --package` gives the same pack since slice 6b, when the project has the line `textures compressed`.

## Error by block size

The mean over the pictures of each kind in `errors.csv`: of the absolute error in steps of 255, and of a normal's angle.

| Used as | Format | Pictures | Mean error of 255 | dB | Degrees |
|---|---|---|---|---|---|
| color | astc4x4 | 3 | 0.85 | 51.4 |  |
| color | astc6x6 | 3 | 1.65 | 44.3 |  |
| color | astc8x8 | 3 | 2.31 | 40.1 |  |
| color | bc1 | 3 | 2.42 | 39.2 |  |
| normal | astc4x4 | 3 | 2.66 | 36.6 | 2.45 |
| normal | astc5x5 | 3 | 5.45 | 29.7 | 5.01 |
| normal | astc8x8 | 3 | 10.34 | 23.8 | 9.61 |
| normal | bc5 | 3 | 2.57 | 36.8 | 2.41 |
| mask | astc4x4 | 3 | 1.41 | 41.6 |  |
| mask | astc6x6 | 3 | 3.46 | 34.4 |  |
| mask | astc8x8 | 3 | 4.99 | 31.0 |  |
| mask | bc1 | 3 | 3.74 | 31.4 |  |

A mask is what a game has: occlusion, roughness and metal in the red, green and blue of one picture. Three different pictures in one are held much worse than
one alone. The first version of this table had them one by one and said 1.52 of 255 at 6x6, which no game would see.

The numbers of the lab (`docs/evidence/m14-astc/sizes.csv`) come out again where the picture is the same: metal's normals at 5x5 30.19 dB and 5.12
degrees, cotton's colour at 6x6 33.79 dB, the masks of metal and cotton 29.72 and 29.18 dB at 6x6 and 36.43 and 37.63 dB at 4x4. ASTC is decoded by the
Android Open Source Project's decoder, not the encoder's own. Other programs took 9 % of the processor.

## The full room

| | First packing | Again, from the cache | Blocks | Pack | Load before |
|---|---|---|---|---|---|
| ASTC, medium | **145 s** | 1.1 s | **194.0 MiB** | 201.9 MiB | 7 % |
| BC | 3.9 s | | **260.0 MiB** | 268.0 MiB | 8 % |
| as they are | 0.6 s | | | 126.9 MiB (PNG) | |

- The sizes are those the plan worked out (194 and 260 MiB). Both ASTC packs are the same bytes.
- **The time is twice the 72 s the lab worked out from its materials.** The room's pictures are made up of streaks, which are harder than
  wood or metal: one of its colours goes through at 2.6 million texels a second where the gold's goes at 6.7 (below). Two earlier runs took 147 and 153 s; their logs were not kept.
- The plan of the first run took 11 s, of the others 0.9 s: it was the first to read the 1501 files just written.
- Packs get larger than with PNG and JPEG files, since blocks have a fixed size: the Physics Shooter 26.7 MiB for 22.2, Dead Signal
  16.0 for 13.6. What gets smaller is the memory of the game that runs.

## Which processor the encoder is built for

Sixteen copies of one picture at once, one thread each, only the encoder timed; load 14 %. Millions of texels a second:

| Picture, block | SSE2 | SSE4.1 and POPCNT | AVX2 |
|---|---|---|---|
| room, colour, 6x6 | 2.06 | 2.63 | 2.65 |
| gold, colour, 6x6 | 5.32 | 6.73 | 7.69 |
| room, normal, 5x5 | 1.84 | 2.53 | 2.79 |
| gold, normal, 5x5 | 1.96 | 2.49 | 2.73 |

All three wrote the same bytes for all four (compared by a sum over the blocks). SSE4.1 is used: AVX2 is 1 to 14 % faster, and would shut out processors
that the editor runs on today. One run each, so small differences say nothing. The program that measured this
was a throwaway and its output was not kept: only this table is left.

## The games' packs without the line

`engine_editor --package` before and after the slice, with `--textures astc` or `bc`: the same bytes, SHA-256 as in
`docs/evidence/m14-baseline/references.txt` (`packs.txt`; Physics Shooter `c44ea6de...`, Third Person `63d4ab49...`, Dead Signal `e5ea92b1...`).
A copy of the Physics Shooter with the line `textures compressed` was packaged with the warning, and the player played its pack for 120 ticks (`--headless`, so nothing was drawn).

## Cancelling

A normal map of 900 x 900 made by one thread (3.8 s) and one of 2048 x 2048 made by all (2.5 s), stopped at two fifths of that: over 2 and 5 ms later. Before it
was mended the level in work was finished first, 1.2 and 0.9 s there and more for larger ones. `stopping_does_not_wait_for_a_picture_to_be_done` prints these.

## Not measured

An encoder on a processor other than this one.

# Drawing them (slice 6b)

2026-12-30, the same PC (Ryzen 7 5800X, RTX 3080, driver 576.28), Release. **The phone was not connected**, at the start, in the middle or at the
end: its lines are pending, below. This PC's card reads no ASTC, so **no ASTC texture has been drawn by the engine yet**.

## The full room on the PC

300 objects, 900 textures, all in use. 1920x1080, hidden player, three runs of each kind in turn (`logs/pc/`), other programs at 7 to 13 % of the processor.

| | As they are | BC | |
|---|---|---|---|
| Textures on the graphics card | 1,440.0 MiB | **260.0 MiB** | 2.10 worked out 260: met |
| Decoded in main memory (all kinds) | 1,089.1 MiB | 9.1 MiB | |
| Most main memory the player used | 2,108 to 2,166 MiB | 211 to 215 MiB | |
| Start to first picture | 2.67 to 2.86 s | 1.66 to 1.69 s | |
| Whole picture at tick 300 | 1.48 to 1.55 ms | 1.45 to 1.46 ms | |
| Whole picture at tick 900 | 1.22 to 1.33 ms | 1.22 to 1.23 ms | |
| Whole picture at tick 1800 | 1.69 to 1.82 ms | 1.69 to 1.70 ms | |

The first round of the uncompressed kind was the slowest and had the most load beside it; in the other two there is no difference in the time of a picture.
For phones the same room's files are 203,403,120 bytes, **194.0 MiB** (2.10: 194). That is what will be uploaded, worked out from the pack and not seen on a phone.

## What it looks like

Headless captures, 1024x576, of the same project packed with `--textures none` and `bc` (`captures.txt`). Two captures of one pack do not differ in any pixel, so all of this is the compression.

| Picture | Mean, of 255 | Most | Worst 8x8 block |
|---|---|---|---|
| Room, tick 60 | 0.30 | 28 | 5.02 |
| Room, tick 900 | 0.23 | 21 | 2.25 |
| Room, tick 1800 | 0.35 | 27 | 4.53 |
| Room from a camera that stands still | 0.34 | 41 | 4.44 |
| Four panels with strong normal maps, close by | 0.24 | 48 | 4.30 |
| Physics Shooter, tick 30 | 0.83 | 73 | 3.86 |
| Physics Shooter, tick 300 | 0.82 | 73 | 3.86 |

`room_900.png` and `shooter_300.png` show two of these views at 1280x720, the uncompressed picture on the left; `still_textures_pc.png` and `still_room_pc.png` are BC at 1640x720. By eye they are the same; three times enlarged, the shooter's grey floor has a faint speckle of colour, which is BC1.
The state the runs end with is the same.

A wall with one texture in each slot (`compressed_pictures_look_like_the_originals_in_every_slot`, which writes these numbers): mean of 255, and in brackets how far
the wall without the texture is away.

| Slot | Compressed | Without |
|---|---|---|
| The same picture drawn twice (the renderer's dither) | 0.46 | |
| Colour, BC1 | 1.30 | 81.2 |
| Normal, BC5 | 0.60 | 13.7 |
| Normal, held as a phone has it (x in red, y in alpha; here in BC3) | 0.84 | 13.7 |
| Normal, at another `normal_scale` | 0.55 | 4.9 |
| Mask, BC1 | 0.64 | 15.0 |
| Cut-out, BC3 | 1.03 | 60.5 |
| Glass, BC3 | 0.71 | 51.7 |
| One picture as colour and as normal | 1.61 | 50.8 |

`normals.png`: from the top a normal map in BC5, one held as on a phone, and one picture as colour and normal. The bumps turn the same way and the light falls on the
same side. BC5 cannot be told from the original. BC3's normals have small dents at the edges of light, and the third wall's strong slopes of colour show BC1's blocks.
The test's texture is small and seen from near, so its blocks are larger than a game's. `others.png`: mask, cut-out, glass; the mask's blocks can be seen faintly.

Without compressed textures nothing changed: seven captures (Physics Shooter at two ticks, its lighting scene and horde arena, Third Person, the full room at two ticks)
by slice 1c's player with its own materials and by this slice's, 0 of 589,824 pixels different in each, and the same state (`captures.txt`). The three games' packs still have
slice 0's SHA-256, with `astc` and `bc` (`packs.txt`).

`why_a_game_cannot_start_is_on_the_screen` draws on the PC what a phone shows for a pack of the wrong chip. On a phone it has not been seen.

## Again, on the PC

```
python -I tools/room/generate_full_room.py --out <scratch>\room --objects 300 --compressed
.\engine_editor.exe --package <scratch>\room <scratch>\none --textures none --config-dir <scratch>\cfg        (and bc)
python -I docs/evidence/m14-textures/tools/measure_pc.py <bin>\engine_player.exe "<scratch>\none\Full Room.pak" "<scratch>\bc\Full Room.pak"
```

The captures (`--checks` in the first line above adds the two still scenes; for the Physics Shooter a copy of its project with the line `textures compressed`, packaged twice):

```
python -I docs/evidence/m14-textures/tools/compare_pictures.py --captures <player> "<scratch>\none\Full Room.pak" <player> "<scratch>\bc\Full Room.pak" <scratch>\c room_300.scene@60 still_textures.scene@300
python -I docs/evidence/m14-textures/tools/compare_pictures.py --captures <older player> Samples/PhysicsShooter <player> Samples/PhysicsShooter <scratch>\c physics_shooter.scene@300
```

## The phone: pending, not connected

`FullRoom.apk` is built (237 MB, its textures at full size in ASTC). `tools/measure_phone.py` has not been run against a phone yet; the parts it takes from slice 0's script have.
With the phone paired, awake, unlocked and on its home screen:

1. Build the room under the name of an app that is already installed, so that no tap is needed, and put it over that app (`adb` is in `%LOCALAPPDATA%\Android\Sdk\platform-tools`):
   ```
   cmd /c "tools\android.cmd cmake -B build-m8-android-arm64 -DGAMEENGINE_FULL_ROOM_PACKAGE=com.gameengine.district"
   cmd /c "tools\android.cmd cmake --build build-m8-android-arm64 --target full_room_apk > android.log 2>&1"
   adb install -r build-m8-android-arm64\apk\FullRoom.apk
   ```
   The Physics Shooter's app must be installed too: it takes the window away, as Home does, without a key being pressed.
2. `python -I docs/evidence/m14-textures/tools/measure_phone.py district` (or one part: `pictures`, `tour`, `memory`, `home`). Logs and pictures go to `logs/phone/`.
3. Look at the pictures in `logs/phone/`. `still_textures_before.png` beside `pictures/still_textures_pc.png`: in the panel on the left and in every other one with studs, the stud at
   the top left stands out, with its light at the upper left, and its neighbour is a dent, lit at the lower right. This is the only check of ASTC's normal maps.
   `still_room_before.png` beside `pictures/still_room_pc.png` is the full room. The phone draws at 0.6 of the size and its buttons over it, so it is softer. Then `_after.png` of each: nothing
   in these scenes moves and the sun casts no shadow on either machine, so before and after must be the same (the script says how far they are apart).
4. Put the District back: `adb install -r build-m8-android-arm64\apk\District.apk`, and configure again with `-DGAMEENGINE_FULL_ROOM_PACKAGE=com.gameengine.fullroom`.

| Line of 2.11, 300 objects, scale 0.6, no shadows | Budget | Read it in | Measured |
|---|---|---|---|
| Frame rate, three tours, the last after ten minutes (`room_300_warm`) | mean 59 fps or more, no 10 s under 57, 600 ticks each | `room_300_tour_*` | pending |
| Whole picture | 12.7 ms at most | `room_300_pictures_*`, `whole` | pending |
| Textures | 250 MiB at most; 194 within 5 % for the slice | `memory:` lines | pending (194.0 worked out) |
| All memory, TOTAL PSS | 900 MiB at most | `room_300_memory_*` | pending |
| After another app and back | looks as before, memory within 5 % | `room_300_memory_*`, `still_*.png` | pending |
| Play to playing | 10 s at most, no stop over 500 ms | times in the logs, `slowest frame` | pending (loading in steps is slice 6c) |
| Interactions, 300 objects | 1 ms at most | nothing yet: this room has no object that can be used, and no app of ours has one. Slice 7's `room_apk` is the first; a scene of 300 such objects and the way to read their time are still to be made | pending |
