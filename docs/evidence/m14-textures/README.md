# Compressing textures when packing (Milestone 14, slice 6a)

2026-12-30, Ryzen 7 5800X (8 cores, 16 threads), RTX 3080 (not used), Release build. The processor's load by other programs,
five seconds before each run, is beside the numbers (syncthing alone takes one core). Everything here is measured unless it says worked out.

| File | What it is |
|---|---|
| `errors.csv` | 9 CC0 pictures (three materials: copper tiles, gold, cotton; a colour, a normal and a mask each) of Filament's `third_party/textures`, made 1024 wide, in every format, decoded again and compared with the original |
| `full_room.txt` | The full room of slice 0 (300 objects, 900 textures, 377 million texels with mips) packed for phones, twice, and for PCs |
| `games.txt` | The three games packed as they are, for phones and for PCs, with the same tool |
| `packs.txt` | The three games' packs without the line, from the editor before the slice and with it: SHA-256 |

Again, from the build's `bin` folder:

```
python -I tools/room/generate_full_room.py --out <scratch> --objects 300
.\texture_cook_report.exe --pack <scratch> <scratch>\room.pak astc
.\texture_cook_report.exe --errors <folder of *_Color.png, *_Normal.png, ...> 1024
```

`texture_cook_report` packs compressed textures though no player draws them yet, which `engine_editor --package` does not.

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

What it looks like in the engine and what it saves on the phone (slice 6b); an encoder on a processor other than this one.
