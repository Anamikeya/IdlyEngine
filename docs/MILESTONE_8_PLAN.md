# Milestone 8 plan: a 4-player zombie game on Android phones

Branch `milestone-8`, worktree `D:\AI\GameEngine-Integration`, created from `milestone-7` at `66d53c6` (Milestone 7 is
done but not yet merged or pushed; this branch carries it). **Status: approved 2026-11-14** (the recommended option on every question in section 6).
**Closed 2026-12-12 with slices 0-4 done and slices 5-6 deferred** (the phone was not reachable); see
`docs/MILESTONE_8_REPORT.md`. Do not merge into `main` or push without the user's approval.

Decisions so far (2026-11-14): four phones on the same Wi-Fi, one hosting; real networking through Valve's
GameNetworkingSockets; protobuf (and abseil, if needed) and BoringSSL may be fetched into `resources`.

Goal: **Dead Signal**, an original top-down wave-survival game for one to four players, made with the engine and
shipped as an Android APK. One phone hosts and three join over Wi-Fi. Survivors move with a left thumb-stick and aim
and fire with a right one; zombies come in waves, chase the nearest survivor and knock them down; a teammate standing
by a downed survivor for three seconds gets them back up. The run ends when everyone is down; the score is the wave
reached and the zombies killed. The same game builds for Windows, so a PC can join a phone's game.

## 1. Audit

### The phone

| Check | Result |
|---|---|
| Device | Xiaomi Redmi A4 5G (`24116RNC1I`), connected over wireless debugging at `192.168.29.10` |
| System | Android 16, API 36, `arm64-v8a` only |
| Chip, GPU | Snapdragon 4s Gen 2 (`SM4635`), Adreno 611: OpenGL ES 3.2, Vulkan 1.3 |
| Screen, memory | 720 x 1640 at 320 dpi; 3.5 GB RAM |

A low-end phone: the plan budgets for it (section 5).

### This PC

| Tool | State |
|---|---|
| Android SDK | `C:\Users\user\AppData\Local\Android\Sdk`: platforms up to android-36.1, build-tools 36.1.0 (`aapt2`, `zipalign`, `apksigner`), cmake 3.31.5 / 4.1.1 |
| NDK | 29.0.14033849 (and older), with `native_app_glue` |
| JDK | 17.0.10 (for `apksigner`); a debug keystore exists in `%USERPROFILE%\.android` |
| Emulator | `Pixel_9a`, Android 36, **x86_64**, 2 GB |
| Gradle | not installed, and not needed: the APK is a `NativeActivity` with no Java code, assembled with the SDK's own tools |

### The engine

| Area | State after Milestone 7 | What Android needs |
|---|---|---|
| Platform | Windows only. The player (`Engine/Player`, `main.cpp` 561 lines) opens a GLFW window, reads GLFW input, draws its UI with ImGui's GLFW backend | A platform layer: the window or surface, input, the app's lifecycle, files |
| Renderer | `DesktopRenderer` (`Engine/Renderer/src/desktop`, 1,248 lines) on Filament's OpenGL backend through `WglPlatform`; Filament is built from source by `Engine/Editor/CMakeLists.txt`; nine materials compiled by `matc` for desktop | Filament's OpenGL ES backend on an `ANativeWindow`, materials compiled for mobile, and the renderer built without the editor |
| Content | One `.pak` read through `ContentSource` from a file | The pack read from the APK's assets |
| Runtime | `PlaySession` runs a game: scene, physics (Box3D), gameplay, Lua scripts, animation (ozz), particles | Unchanged, run on the host only |
| Networking | `ConnectionManager` (handshake, peers, send to one or all) over `ITransport`; a loopback transport (41 tests); `gns_transport.cpp` compile-checked only, `GAMEENGINE_WITH_GNS=OFF` | GNS built for Windows and Android, plus replication: inputs up, snapshots down |
| Art | The sample's CC0 Quaternius mannequin with 45 animations, Poly Haven textures | Enough: survivors and zombies are the mannequin with different materials. No new art |

### What gets fetched (approved 2026-11-14)

| Library | Version | Why |
|---|---|---|
| protobuf | **v21.12**, pinned commit | GNS's wire messages. 21.12 is the last release that does not pull in Abseil, so abseil is **not** fetched. `protoc` is built for Windows; `libprotobuf` (lite where GNS allows) for Windows and Android |
| BoringSSL | pinned commit | GNS's AES and SHA-256 on ARM (its libsodium option is x86 only). Built with CMake and the NDK; Windows keeps GNS's BCrypt |
| GNS's `vjson` submodule | as GNS pins it | Only if the build needs it; ICE (P2P across the internet) is off, so `webrtc` and GNS's abseil are not needed |

Each goes into `D:\AI\GameEngine\resources` and into `cmake/DependencyLock.cmake` with its URL and commit. Nothing
else is downloaded; asking first if that changes.

## 2. Architecture

```text
Engine/Platform (new)   App, Window, input events, lifecycle, file paths. Backends: GLFW (Windows), Android
                        (NativeActivity + native_app_glue + AAssetManager)
Engine/Renderer         DesktopRenderer becomes SceneRenderer, built outside Engine/Editor; Filament platform
                        chosen per backend: WGL on Windows, EGL/OpenGL ES on Android. Materials compiled for both
Engine/Networking       GNS on; LAN discovery (UDP broadcast beacon); Replication: input commands, world
                        snapshots, interpolation
Games/DeadSignal (new)  The game: project, scene, Lua rules (waves, zombies, revives), touch HUD, lobby
Player                  Runs Dead Signal on Windows and Android: menu, lobby, play, results
Tools                   cmake/android: preset, toolchain, host tools (matc, resgen, protoc) from the Windows build,
                        APK assembly (aapt2, zipalign, apksigner)
```

**D1. A platform layer, not `#ifdef`s in the player.** `Engine/Platform` gives the player one interface for the window,
input (keys, mouse, touches, gamepads), lifecycle (pause, resume, surface lost and found) and where files are.
GLFW stays behind it on Windows; Android uses `native_app_glue`. The editor keeps using GLFW directly.

**D2. Filament on OpenGL ES.** The phone's GL ES 3.2 driver is the closer match to the desktop GL path we already test;
Vulkan on an Adreno 611 adds risk for no gain at this size. Filament's EGL platform draws to the `ANativeWindow`; the
swap chain is destroyed when Android takes the surface away and made again when it comes back. `matc` compiles every
material for `desktop` and `mobile`.

**D3. The host simulates, the others draw.** The host phone runs the `PlaySession`: physics, zombies, Lua rules,
damage. Every phone, the host included, sends its input (move and aim sticks, fire) 30 times a second. The host sends
a snapshot 20 times a second: each survivor's and zombie's position, facing, animation and health, bullets fired, the
wave, the score. Clients draw 100 ms behind, interpolating between snapshots, and predict only their own survivor's
movement so the stick feels immediate. Unreliable for snapshots and inputs; reliable for joins, deaths, waves and the
end of the run. The host is the authority; a client cannot change the score.

**D4. Finding the game.** The host broadcasts a small UDP beacon on the Wi-Fi (game name, version, players, port) once a
second; the Join screen lists what it hears. An address can also be typed, for networks that block broadcast and for
the emulator, which sits behind its own NAT.

**D5. The APK has no Java.** `AndroidManifest.xml` declares a `NativeActivity` (`hasCode="false"`), landscape,
`INTERNET` and `CHANGE_WIFI_MULTICAST_STATE` (for the beacon). The game library `libdeadsignal.so` and `libc++_shared.so`
go in `lib/arm64-v8a`; the pack and Filament materials in `assets/`, stored uncompressed so they are read in place.
Signed with the debug keystore for now; a release key is the user's to make later.

**D6. The game in Lua, on the engine's systems.** Waves, zombie spawning and chasing, damage, downs and revives are Lua
scripts on `ScriptWorld`, using physics queries; the C++ side adds
only what scripts cannot reach yet (named player slots, the network input as script input). Zombies use simple
steering around walls rather than a navmesh.

**D7. Touch controls in the HUD.** Two floating thumb-sticks (where the thumb lands is the stick's centre), fire by
pushing the right stick past half way, a revive prompt, and the pause button. Gamepads work too, through the platform's
input. Text and buttons scale with the screen's density.

## 3. Slices

| Slice | What | Done when |
|---|---|---|
| 0 | Dependencies: protobuf 21.12 and BoringSSL fetched and pinned; GNS built on Windows (`GAMEENGINE_WITH_GNS=ON`); the GNS transport tested over real UDP on `127.0.0.1` | Existing tests plus GNS transport tests pass on Windows |
| 1 | Android toolchain: a `android-arm64` preset; Filament, Box3D, ozz, Lua, GNS, the engine libraries cross-compiled; host tools from the Windows build | `engine_*` libraries build for arm64 with no warnings; a test executable runs on the phone with `adb shell` |
| 2 | Platform layer and the renderer on Android: `Engine/Platform`; the renderer out of `Engine/Editor`; EGL; mobile materials; a minimal APK that draws the shooter's arena and survives pause, resume and rotation | The APK installs and draws on the phone; Windows player and editor unchanged (all tests, real-input runs) |
| 3 | Replication: discovery beacon, input commands, snapshots, interpolation, own-survivor prediction; tested with 4 headless clients on one PC through real GNS | Tests: joins, leaves, packet loss and lag simulated (GNS's fake-lag settings), late join |
| 4 | Dead Signal: arena scene, survivors and zombies, Lua rules, waves, downs and revives, score; touch HUD, menu, lobby, results | Playable alone on the phone; 4-player run on the PC (Windows player plus 3 headless bot clients) |
| 5 | Four players on real devices: the phone hosting with the emulator and two Windows players joining, then the reverse; performance on the phone | Report numbers below; the run recorded |
| 6 | Fresh builds, the APK from an empty folder, `docs/MILESTONE_8_REPORT.md` | Acceptance met |

## 4. Tests

- Unit: snapshot encoding and decoding, input commands, interpolation, the beacon's format, the Lua rules (wave
  timing, revive timer, end of run) run headless.
- Networking: GNS transport over UDP on `127.0.0.1`; four clients join, play scripted inputs for 60 s with 5% loss and
  100 ms lag simulated, and every client's view matches the host's within one snapshot.
- Android: the engine's pure tests (Core, ECS, Assets, Networking, Gameplay, Scripting) cross-compiled and run on the
  phone through `adb shell`; the APK started with `adb shell am start`, its log read with `logcat`, screenshots with
  `adb exec-out screencap`.
- Real input on the phone: driven with `adb shell input` (taps and swipes for the sticks); it does not touch this PC's
  mouse or keyboard. Real input on Windows stays with `InputDriver.psm1` and its guards.
- Everything that passes now still passes on Windows.

## 5. Risks

| Risk | Plan |
|---|---|
| Filament's Android build from Windows (its CMake expects host tools from a host build) | Point it at the Windows build's `matc`, `resgen`, `cmgen` through `IMPORT_EXECUTABLES_DIR`, as the editor build already does for itself |
| The phone is slow: Adreno 611, 3.5 GB | Target 30 fps at 720p first, 60 if it holds. Shadows from one light, no SSAO or bloom by default, lower IBL, textures at half size in the Android pack, at most 40 zombies alive |
| Thermal throttling on long runs | Measure fps over 10 minutes, not one |
| Wi-Fi broadcast blocked (some routers, guest networks) | Typed address on the Join screen |
| The emulator is x86_64 and behind NAT | Build an x86_64 APK too; the emulator joins by address, it cannot host |
| Only one real phone here | Four players are the phone, the emulator and two Windows players; a run with four real phones is left for the user |
| GNS with protobuf 21.12 and BoringSSL | Build GNS on Windows first (slice 0); if BoringSSL's API is short of something GNS needs, report it before changing course |
| Lua and physics cost on the host | Profile on the phone in slice 4; the host has the most work, so the strongest phone should host |

## 6. Decisions for the user

1. **The game.** The design above (top-down, twin-stick, waves, revives, about 10-minute runs) and the name
   *Dead Signal*. Recommended as written.
2. **Graphics backend.** OpenGL ES (recommended, D2) or Vulkan.
3. **Frame-rate target.** 30 fps guaranteed, 60 when it holds (recommended), or 60 with lower quality.
4. **Who can host.** Any phone (recommended), or a PC as a dedicated host as well.
5. **Signing.** The debug keystore for now (recommended); a release key and Play Store packaging are a later step.

## 7. Acceptance

- `Dead Signal.apk` built from an empty folder with one command, installed on the Redmi A4 5G, and played.
- Four players in one game: the phone and three others, over GNS on Wi-Fi; join, play to a game over, see the same
  results.
- A survivor downed and revived, a wave cleared, a run lost, on the phone with real touch input.
- Phone performance reported: frame rate over 10 minutes, start-up time, APK size, network bandwidth per player.
- Pause and resume (home button, screen off), rotation, and a client leaving and rejoining handled.
- Every existing Windows test, smoke and real-input run still passes.

## 8. Progress

### Slice 0: dependencies and GNS on Windows (done, 914f6df)

protobuf v21.12 and BoringSSL locked and fetched; GNS built from source, six tests over real UDP on 127.0.0.1.

### Slice 1: the engine on Android (done, 6ec9d7d)

NDK 29 cross build (arm64-v8a, API 29); every test program run on the phone: 382/382
(`docs/evidence/m8-android/device_tests_slice1.txt`).

### Slice 2: the renderer and an APK (done)

- The scene renderer moved into `cmake/GameEngineSceneRenderer.cmake`, shared by the editor and Android; Filament
  cross-built with the host build's tools, materials compiled for mobile.
- `Engine/Android`: a NativeActivity (`libgame.so`), touch sticks, the HUD and menus; APKs assembled without Gradle
  (`cmake/scripts/build_apk.ps1`).
- `PhysicsShooter.apk` (33.2 MB) installed over wireless debugging on the Redmi (HyperOS, Android 16, Adreno 611):
  OpenGL ES 3.2, 1640x720, first frame 6.1 s after a cold start; going to the home screen pauses the game and coming
  back rebuilds the renderer in the same process (`docs/evidence/m8-android/slice2_*.png`).
- Windows: 671/671 tests after the move.
- Touch controls: a floating move stick on the left (sprint at the rim), drag to look on the right, Fire (which also
  aims while it slides), Jump, Reload and Use buttons, all multi-touch; tried on the phone by the user and working.
  (HyperOS refuses `adb shell input` unless "USB debugging (Security settings)" is on, so they cannot be driven from
  the PC.)
- Not yet measured on the phone: frame rate.

### Slice 3: replication (done)

- `engine/net/replication.h`: `ReplicationServer` and `ReplicationClient` on `ConnectionManager`. Player slots (the
  host's own player is a local slot), a join with the game's name and version (others are turned away), a reliable
  roster, a full game turns the fifth player away. Inputs at the tick rate, unreliable, each message repeating the
  last four; the host takes one per tick per player and holds the last one through a gap, with a bounded queue.
  Snapshots at 20 a second, unreliable, each with that client's input ack; `unacknowledged_inputs()` is what a client
  replays to predict its own player (the game does that in slice 4, with its own movement). Game messages from
  `first_game_message_type`, both ways.
- `SnapshotBuffer`: the host's clock estimated from the earliest arrivals, the view drawn 100 ms behind it,
  interpolated (yaw the short way round, animation time along the clip), late snapshots filling gaps.
- `engine/net/lan_beacon.h`: the beacon's format, `BeaconSender` (broadcast) and `BeaconListener` (several on one
  machine), plain UDP sockets on Windows and Android.
- Tests: 14 on the loopback (formats, malformed input, interpolation, slots, full game, wrong version, inputs through
  30% loss, the held input, game messages, snapshots, the beacon over UDP) and a four-player run over GNS with 5% loss
  and 100 ms lag each way, one late join and one leave. 60 s: every client's view within 11 mm of the host's
  simulation, at most 8 ticks (270 ms) behind it, 286 bytes a snapshot
  (`docs/evidence/m8-android/replication_slice3.txt`). The same tests pass on the phone. Windows: 685/685.
- Not yet tried: a beacon between two devices on the Wi-Fi (slice 5).

### Slice 4: Dead Signal (done)

- `Games/DeadSignal`: the game, the same code on Windows and Android.
  - `sim`: the host's simulation at 30 ticks a second. Waves that grow with the wave and the player count, walkers and
    runners, zombies that steer round walls, downs and 3 s revives, a cleared wave revives everyone, the run lost
    when all are down; a compact game state in each snapshot.
  - `arena_from_scene`: walls, cover, starts and spawns read from `arena.scene` by entity name, so the arena is
    edited in the editor like any scene.
  - `net`: `Session` (solo, host with the beacon, join by beacon or address); clients predict their own survivor
    with the same movement code. `Bot` for tests and filling games.
  - `game`: `ArenaView` draws the scene and the characters as copies of the scene's "Look" models, posed from each
    snapshot's clip and time, with tracers, flashes and blood as particles; `App` has the title, join, address,
    lobby, HUD, pause and results screens.
  - `tools/generate_project.py` writes the project (`Games/DeadSignal/project`) from the shooter's CC0 assets.
- **Changed from the plan:** the rules are C++ in the simulation, not Lua. Clients run the same movement code to
  predict their survivor, and the tests run the rules headless without a script VM.
- **Touch controls changed from D7**, at the user's request after trying them:
  - a floating move stick on the left;
  - aiming without firing anywhere else on the right;
  - a fixed FIRE button: held alone it turns to the nearest zombie in sight, and a thumb sliding on it aims.
- **Phone graphics:** the scene drawn at 60% of the window, no MSAA (FXAA only), low shadows to 30 m; the UI stays at
  full size. In waves this went from 18.5 to 55-57 fps. The phone is bound by the pixels its GPU fills.
- **Results:**
  - 16 game tests, on Windows and on the phone;
  - a four-player run on Windows (the game's window and three bot clients over UDP) at 60 fps;
  - played alone on the phone by the user at 53-55 fps;
  - Windows 701/701 (`docs/evidence/m8-android/slice4_*`).
- **Left for slice 5:**
  - the navigation bar can't be hidden from the game's thread (Android throws), so the fire button sits clear of it;
  - a beacon between devices;
  - 10-minute frame rate and heat on the phone.
