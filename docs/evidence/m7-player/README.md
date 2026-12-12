# Milestone 7, slice 3: the standalone player

Release build of the `milestone-7` working tree after slice 2 (`39e299e`) with slice 3's changes, 2026-11-07, in
`build-ux-windows-msvc-release`. Both presets pass 646 of 646 CTest entries with the same files.

## Real input

`Tests/RealInput/milestone7_player.ps1` ran `engine_player.exe` on a copy of the Physics Shooter's folder
(`--project`), with its settings and logs in a folder of the run's own (`--user-dir`), using the real mouse and keyboard.
Its check lines are in `real_input_results.txt`: 18 of 18. Each check reads the player's `--game-log`, its
`settings.ini` or its log, or a frame it read back from the GPU.

| Image | What it shows |
|---|---|
| `m7_s3_01_start_screen.jpg` | The start screen: the game's name over its scene, waiting at its first tick, Play, Settings and Quit, the keys and the version |
| `m7_s3_02_playing.jpg` | Playing, through the glass barrier: Static Target 1 destroyed, +100, the HUD the editor's Play also draws |
| `m7_s3_03_paused.jpg` | Esc: the pause menu over the stopped game, the HUD behind it |
| `m7_s3_04_settings.jpg` | Settings, from the pause menu, before the changes |
| `m7_s3_05_fullscreen.jpg` | Fullscreen at the screen's own 3840x2160, after 1280x720, invert Y and sensitivity 0.5 were set: the frame as the GPU drew it (F12 with `--capture-dir`), scaled to 1920x1080 |
| `m7_s3_06_started_again.jpg` | The second run, opening at 1280x720 with the settings it was left with |

The first run of the script (17 of 17) took its fullscreen picture from the screen, as for the others, and it showed the
window's last frame before fullscreen in a corner of a black screen. A fullscreen OpenGL window that covers its monitor
is shown without the desktop's compositor, which a screen capture reads from; the GPU's own frame, read back in the
player, was whole. The script now checks that frame: its size, and that it is drawn outside the old window's corner.

## Also on this build

- The editor, after the HUD, the game's input and the run logs moved into `Engine/Player`: `--smoke` passed,
  `--render-test` 75 of 75, the vault's real-input run (`milestone6_shooter.ps1`) 14 of 14, and Milestone 5's
  (`shooter_acceptance.ps1`) 26 of 26, each on its first attempt.
- Timed runs of the player on the sample's folder (`--perf-run`, nobody at the controls, not focused): the first frame
  0.95 s after start; 60 frames a second at 1600x900 with vsync on (p99 18.9 ms); 572 at 1280x720 with it off.
