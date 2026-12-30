# Milestone 14, slice 0b: compressed textures in the lab

Copied from the lab (`AI_Filament`, branch `astc-textures`, commit `7a6d951`, not pushed), whose README "Compressed textures" has the whole report, how it was made and what was not. The PC's own sheets stay there.

**The sheets** were drawn on 2026-12-29 by the phone's own graphics card (Redmi A4 5G, Adreno 611, Android 16), each beside the same picture with uncompressed textures:
[wood](wood.jpg), [fabric](fabric.jpg), [fabric with its steep normals](fabric_steep.jpg), [metal](metal.jpg), [book](book.jpg).

| File | What it holds |
|---|---|
| `phone-differences.csv`, `pc-differences.csv` | how far each drawn picture is from the uncompressed one (root of the mean square, 0 to 1) |
| `against-the-pc.csv` | how far the phone's pictures are from the PC's |
| `sizes.csv` | bytes and error of every map in every format |
| `encoding-times.txt` | how fast each encoder is, with the load beside it (Ryzen 7 5800X) |
| `phone.txt` | the phone's graphics driver |

**What it says**

- The phone reads ASTC with blocks of 4x4, 5x5, 6x6 and 8x8.
- Colour and masks at 6x6 are good enough for all four materials near by. Enlarged, patterned cotton shows a slight tint where its colours meet, in the room too; 5x5 a little less.
- Normals at 5x5 are good for wood, leather and gentle cotton. They change the sparkle of rough, shiny metal; 4x4 changes it much less.
- 8x8 only for what is plain, dark and never near: never for pale or patterned cloth, or for lettering.
- The phone's errors agree with the PC's within 1.4 steps of 255.
- Arm's encoder at medium would take 72 s for the full room with 16 threads, basis_universal at effort 1 383 s (worked out from their speeds; not timed on equal terms). Both lie in `resources` already.

**Decided** by the user on 2026-12-29 (decision 6): colour and masks 6x6, normals 5x5, and normals 4x4 for shiny metal and things held close.
