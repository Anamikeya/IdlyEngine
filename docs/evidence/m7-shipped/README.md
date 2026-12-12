# Milestone 7, slice 6: the shipped shooter

The fresh Release build (`build-m7-windows-msvc-release`, built from an empty folder at `db8fcaa` and rebuilt at
`5277197` with the two fixes the final runs called for), 2026-11-07, with the real mouse and keyboard through
`Tests/RealInput/InputDriver.psm1` and its focus and idle guards. `Tests/RealInput/milestone7_shipped.ps1`: 14 of 14 on
its first attempt at `5277197` (`real_input_results.txt`), as at `db8fcaa` before the fixes.

**Shipped.** The sample was packaged with `engine_editor --package` (`package_output.txt`: each file, its size and
SHA-256), the folder zipped, and the zip unzipped to `%TEMP%\engine-m7-shipped\shipped\Physics Shooter`, outside the
repository and the build: 17 files, 30.2 MB, the pack 22.2 MB, the zip 20.9 MB, every file as the manifest says.

**Damaged.** A copy with the last byte of its pack changed was refused before any window opened, with what to do, and
the game ended with exit code 1 (`damaged.err.txt`, what it wrote; with its dialogs on, a message box says the same).

**Played from its folder,** started with no switch saying where its content is (the switches it got say where its
settings, log and test files go):

| Image | What it shows |
|---|---|
| `m7_s6_01_start_screen.jpg` | The shipped game's start screen |
| `m7_s6_02_gate_shut.jpg` | The vault's gate, shut, holding the player in the arena at x -16.000 |
| `m7_s6_03_gate_open.jpg` | The west wing's two targets destroyed: the gate slid 3 m into the wall |
| `m7_s6_04_prize.jpg` | E at the button inside the vault: 300 points to 600, and the clock from 1:13 to 1:33 |
| `m7_s6_05_won.jpg` | All 12 targets: won with 2,300 points and 29 seconds left (the screen counts a second begun; the results round the 28.x s left to 28) |
| `m7_s6_06_lost.jpg` | Play again (R), then the clock run out with nobody at the controls: lost, all 12 targets standing |
| `m7_s6_07_started_again.jpg` | Started again after the resolution was set to 1280x720 from the start screen's Settings: it opens at 1280x720 |

**What it loads** (`modules.txt`, from the running game's process): 70 modules, 5 from its own folder (the program and
Visual Studio's four runtime DLLs), the rest from `C:\Windows`, the NVIDIA driver's included. None from the build, the
dependency tree or Visual Studio.

**A trial before it** (on the slice-5 build of the same code) failed its loss check: four targets fell and 73 rounds were
fired during the 90 s the run waits with nobody at the controls, and the view had turned. Someone had used the mouse in
the game's window during that wait, and the guards only looked before the run's own input. A reproduction with a 6 s
clock, the fire button held as the game ended, showed nothing carried into the next game. The run now waits with
`Wait-Untouched`, which stops it should anyone use the mouse or keyboard meanwhile.

## The other real-input runs

At `5277197`, on the same build, each on its first attempt:

| File | Run | Result |
|---|---|---|
| `real_input_milestone7_package.txt` | `milestone7_package.ps1` (slice 4): **File > Package Project**, again over the package, someone's folder refused, the packaged game run from its folder | 14 of 14 |
| `real_input_milestone7_player.txt` | `milestone7_player.ps1` (slice 3): the player's start screen, Play, pause, every setting, fullscreen as the GPU drew it, Restart, Quit, the settings kept | 18 of 18 |
| `real_input_milestone6_shooter.txt` | `milestone6_shooter.ps1` (Milestone 6): the scripted vault in the editor's Play, won, restarted and lost; Stop gives back the scene | 14 of 14 |
| `real_input_shooter_acceptance.txt` | `shooter_acceptance.ps1` (Milestone 5): the shooter's 26 steps in the editor's Play | 26 of 26 |

At `db8fcaa`, before the fixes, the same runs found the two faults `5277197` fixes, each failing one check:
`real_input_milestone7_player_db8fcaa.txt` (17 of 18: the F12 capture in fullscreen was lost, as the frame it was
pressed in was not drawn) and `real_input_milestone6_shooter_db8fcaa.txt` (13 of 14: every check of the game passed, then
the editor crashed as it closed, exit code -1073741819, 0xC0000005). The shipped run (14 of 14), the package run (14 of
14) and Milestone 5's (26 of 26) passed there too.
