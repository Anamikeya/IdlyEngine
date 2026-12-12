# Milestone 8 report: Dead Signal, a 4-player zombie game on Android

Branch `milestone-8` (carried on by `milestone-9`), plan `docs/MILESTONE_8_PLAN.md`, approved 2026-11-14. Slices 0
to 4 are done. **Slices 5 and 6 are closed as deferred (2026-12-12):** the phone has not been reachable since
2026-11-15, and the user chose to wrap up Milestone 9 and move on to third-person work. The work they would have
measured is listed under "Not verified" so that it can be picked up when a phone is on hand.

## Verdict

The engine now builds and runs on Android, and Dead Signal is a working 1-4 player game on Windows and on the phone.
What the plan asked for and was not done is the measurement on real devices: four players across phones and PCs over
Wi-Fi, a beacon heard between two devices, and ten-minute frame rates and heat on the phone. Those need devices on the
same network and were not available.

## What it added

| Area | What |
|---|---|
| Dependencies | protobuf v21.12 and BoringSSL fetched and locked; GameNetworkingSockets built from source, `GAMEENGINE_WITH_GNS=ON` (slice 0, `914f6df`) |
| Android build | An `android-arm64` preset; NDK 29 cross build of Filament, Box3D, ozz, Lua, GNS and every engine library, with host tools from the Windows build (slice 1, `6ec9d7d`) |
| Renderer | The scene renderer moved out of the editor into `cmake/GameEngineSceneRenderer.cmake`; Filament on OpenGL ES with EGL; materials compiled for mobile (slice 2, `48d8342`) |
| Android app | `Engine/Android`: a NativeActivity with no Java, touch sticks and buttons, the HUD and menus, pause and resume that rebuild the renderer; APKs assembled without Gradle (`cmake/scripts/build_apk.ps1`) |
| Replication | `ReplicationServer` and `ReplicationClient`: player slots, inputs up at the tick rate, snapshots down at 20 a second, interpolation 100 ms behind, own-player prediction, the LAN beacon (slice 3, `1ced3d9`) |
| Dead Signal | `Games/DeadSignal`: waves, walkers and runners, downs and revives, solo, host and join, bots, the arena read from a scene, title, lobby, HUD, pause and results screens (slice 4, `c260b43`); then a HUD and camera that answer hits, waves and kills (`07a2c38`) |
| Phone settings | `phone_host`: the scene drawn at 60% of the window, no MSAA, low shadows to 30 m, system bars hidden from the main thread (`54ea2d5`) |

## Acceptance criteria

| Criterion | Result |
|---|---|
| `Dead Signal.apk` built from an empty folder with one command, installed and played | **Partly.** Built by the Android build and played on the Redmi A4 5G by the user (that APK was 27.8 MB, `docs/evidence/m8-android/slice4_dead_signal.txt`; today's build is 28.1 MB and has not been on the phone). An Android build from an empty folder was not repeated at the end |
| Four players in one game over GNS on Wi-Fi | **Not done on devices.** Four players over real UDP on one PC: the game's window and three bot clients, at 60 fps (`docs/evidence/m8-android/slice4_windows_four_players.png`) |
| Downed, revived, a wave cleared, a run lost, on the phone with touch | **Partly.** Played alone on the phone at 53-55 fps. A revive needs a teammate, so it was seen only on Windows with bots |
| Phone performance: 10 minutes of fps, start-up, APK size, bandwidth | **Partly.** 53-55 fps in waves (after the phone settings, from 18.5); the shooter APK's first frame 6.1 s from a cold start; 27.8 MB. Bandwidth only from the replication test's small world (four players, no zombies): 286 bytes a snapshot to three clients together, about 1.9 KB/s each; Dead Signal's own bandwidth was not measured. No ten-minute run |
| Pause and resume, rotation, a client leaving and rejoining | Pause and resume on the phone (slice 2). The app is landscape only (`sensorLandscape`: it turns between the two landscape sides; that turn was not tried). Leave and late join tested over GNS (slice 3) |
| Every existing Windows test still passes | Yes: 701/701 at the end of the milestone; Android 0 warnings (`2104928`) |

## Tests

- Every test program cross-compiled and run on the phone with `adb shell`: 382/382 (slice 1,
  `docs/evidence/m8-android/device_tests_slice1.txt`).
- Replication: 13 loopback tests and a four-player run over GNS with 5% loss and 100 ms lag each way, one late join
  and one leave; every client within 11 mm of the host and at most 8 ticks behind
  (`docs/evidence/m8-android/replication_slice3.txt`). The same tests pass on the phone.
- Dead Signal: 16 game tests on Windows and on the phone (`docs/evidence/m8-android/slice4_dead_signal.txt`).

## Deviations from the plan

- **The rules are C++, not Lua (D6).** Clients run the same movement code to predict their survivor, and the tests
  run the rules headless without a script VM.
- **Touch controls changed (D7)** at the user's request after trying them: a floating move stick, aim anywhere on the
  right, and a fixed FIRE button that turns to the nearest zombie in sight.
- **Real input on the phone** was not driven from the PC: HyperOS refuses `adb shell input` unless a security
  setting is turned on, which is the user's to change. The user played it instead.

## Not verified (slices 5 and 6, deferred)

- A game hosted on the phone with the emulator and two Windows players joining, and the reverse.
- The LAN beacon heard between two devices on the Wi-Fi.
- Frame rate and heat over ten minutes on the phone; the phone build after `54ea2d5` (its frame-rate log every ten
  seconds) was never run, because the phone was not reachable.
- An APK built from an empty folder at the end of the milestone.

## Known limitations

- Dead Signal caps zombies at 40 alive and draws each one skinned. Milestone 9's horde system was meant to replace
  that (its slice 5); that slice is deferred too, so Dead Signal does not use it yet.
- The APK is signed with the debug keystore; a release key is the user's to make.
