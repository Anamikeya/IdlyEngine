# Milestone 7, slice 4: Package Project

Release build of the `milestone-7` working tree after slice 3 (`26cae01`) with slice 4's changes, 2026-11-07, in
`build-ux-windows-msvc-release`. Both presets pass 658 of 658 CTest entries with the same files.

## Real input

`Tests/RealInput/milestone7_package.ps1` opened a copy of the Physics Shooter in the Release editor and packaged it from
**File > Package Project...** into `%TEMP%\engine-m7-package\Shipped\Physics Shooter`, outside the repository and the
build, using the real mouse and keyboard. Then it ran the packaged game from that folder, with no switch saying where its
pack, materials or runtime are. Its check lines are in `real_input_results.txt`: 14 of 14. Each check reads the editor's
or the game's `--game-log`, the files in the folder, or the running game's process.

| Image | What it shows |
|---|---|
| `m7_s4_01_dialog.jpg` | The Package Project dialog: the game and its start scene, the folder typed in, and that it will be made |
| `m7_s4_02_packaged.jpg` | Packaged: the toast and the Message Log with its 17 files, 30.2 MB in 0.3 s, and the 19 assets the game does not use left out |
| `m7_s4_03_again.jpg` | Opened again: the folder remembered, and the package there known, whose files are replaced while anything else is left alone |
| `m7_s4_04_refused.jpg` | A folder with someone's file in it: refused, saying why, with Package disabled |
| `m7_s4_05_packaged_game.jpg` | `Physics Shooter.exe` run from the package folder: its start screen |
| `m7_s4_06_packaged_playing.jpg` | Playing it, the enemy walking behind the glass |

`shipped_PACKAGE_MANIFEST.txt` is the package's manifest: the 16 other files, their sizes and SHA-256. The folder holds
17 files, 31,702,981 bytes: the player 7.1 MB, the pack 23.3 MB, the four runtime DLLs 1.0 MB, the nine materials 0.3 MB
and the notices. The second package wrote the same bytes, and the pack is byte for byte the one the CI build's command
line made from the same project earlier the same day (SHA-256 `bcc843be...a1ce1d`): the cook does not depend on the build.

The packaged game loaded `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`, `MSVCP140.dll` and `MSVCP140_2.dll` from its own
folder, as the process's module list shows, not from the system's copies; its log names the pack beside it.

## Also on this build

- `engine_editor --smoke` passed.
- `engine.editor.package_command_line` packages the sample with `engine_editor --package`, packages it again over the
  first with the same manifest and pack, and is refused for a folder with someone's file in it, in both presets.
- One full Release run of the suite had `asset_tests.names_resolve_from_other_threads_while_the_index_changes` (Milestone
  5) fail: it was the last of 658 to finish, beside seven others, and ran into its 10 s cap. It passed five times out of
  five alone (75 to 440 ms), and in the next full run (1.6 s). It times threads against each other and slows under load;
  nothing in this slice touches the code it tests.
- The script ran once on an earlier build of this slice, 14 of 14, before the last changes: a pasted folder's quotes
  taken off, the refusal ending in a full stop, a package counted as cancelled only when Cancel stopped it, and the
  folders above a new package folder taken away again by Cancel. These images are from the final build.
