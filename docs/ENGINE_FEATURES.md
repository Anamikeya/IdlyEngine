# Engine features and reports

One overview of the whole engine: what it does, area by area, which milestone each part came in, what every
milestone report says, and what is still open. Details live in the documents linked here; this file only collects
them. Numbers are copied from the reports, not measured again.

## 1. What the engine is, and where it stands

An agent-first C++20 game engine for Windows (MSVC) and Android (arm64). Filament draws, Box3D simulates, flecs holds
the entities, ozz-animation poses skeletons, Lua 5.4 through sol2 runs game scripts, ImGui makes the editor. A
standalone player runs packaged games; GameNetworkingSockets (GNS) carries LAN multiplayer. All content is plain
text (scenes, materials, effects, animation graphs, project settings), so scripts and AI agents can read and write
it, and a running editor can be driven over MCP.

Status on 2026-12-27:

- Milestone 13 (what scripts cost, a script checker, a step debugger) is done on branch `milestone-13`, not merged:
  [MILESTONE_13_REPORT.md](MILESTONE_13_REPORT.md). Next: 14 interactions, 15 story, 16 one very detailed house.
- Milestone 12 (district-scale levels) is done, but for two slices the user postponed:
  placement import (5) and input fuzzing (7). Merged into `main` with Milestone 11 on 2026-12-26 (`3c14c61`). What was met and what was
  missed is in [MILESTONE_12_REPORT.md](MILESTONE_12_REPORT.md).
- Milestone 11 (the animation graph, the shooter's player on `CharacterMover`, drawing between ticks, touch
  controls for a game's own input) is done and merged.
- Latest totals: Windows CTest 1,399/1,399 in the working build `build-m8-windows-msvc-release` (GNS tests included);
  Android build 0 warnings. The last device tests on the phone (Xiaomi 24116RNC1I) are Milestone 13's: 781 passed, 0 failed.
- The user played Milestone 11's games on the phone by hand on 2026-12-16 ("played it works"); synthetic phone input was
  refused by the phone, so nothing past the title screens was checked by script there.

## 2. Features by area

The milestone in brackets is the one that added the feature. "UX" is the editor UX work on `feature/ui-ux`
(between Milestones 4 and 5, merged as `4e88193`).

### Rendering (`Engine/Renderer`)

- Filament OpenGL viewport inside ImGui docking; `RenderSnapshot` handed to the renderer; Filament types kept in
  `Engine/Renderer/src/desktop` [M2].
- Per-object surfaces, built-in cube, UV sphere and plane meshes, `lit.mat`, scene lights mirrored into Filament,
  editor default lights only while a scene has none [M3].
- Resource registry (`ResourceRegistry`) mapping asset id and revision to mesh and texture handles; GPU upload on
  first draw with mipmaps and sRGB; missing assets drawn as a magenta cube [M3].
- DPI scaling of the editor UI [M3].
- `pbr.mat` per blend mode, part materials, shadows (PCF; directional, spot, point), IBL through
  `IBLPrefilterContext`, EV100 exposure, tone mapping, AO, bloom, MSAA, FXAA, material preview [M4].
- Skinned drawing with `setBones`, posed bounds [M5]; silhouette selection outline drawn by the renderer [M5].
- `particle.mat` batches for CPU particles [M5].
- Vsync through a subclass of Filament's WGL platform (`set_vsync`) [M7].
- Scene renderer moved out of the editor (`cmake/GameEngineSceneRenderer.cmake`); OpenGL ES with EGL on Android;
  materials compiled for mobile [M8].
- Horde crowds: one instanced crowd per spawner posed from vertex animation textures (`crowd.mat`), nearest 48
  agents skinned [M9].
- Instance sets: tiles of 64 and more placements, two renderables each, culled one placement at a time for the camera and
  for shadows (`pbr_instanced.mat`, `InstanceTiles.hpp`); 20,000 pieces of 200 kinds are 402 renderables. The perf logs
  have `renderables_peak` and the `instance_*` lines [M12].
- Levels of detail for models that ask for them (`lod.count` in the `.meta`): chosen by size on the screen for entities and
  instance sets, shadows and outlines in the same one (`LevelsOfDetail.hpp`: at most 4 pixels of error, 10 % hysteresis, a
  bias of 2 on Android) [M12]. On the generated district they save triangles, not time: the frame got slightly slower.
- 20,000 pieces of 200 models with 500 agents at 1920x1080: 170 to 173 fps, p95 10.5 to 10.6 ms on the generated tour
  (Ryzen 7 5800X / RTX 3080) [M12].
- Render interpolation: frames drawn between a tick's two states (`transform_history.h`) for entities, debris and
  the camera [M10]; skinned poses (`blend_poses`, `AnimationSystem::drawn_pose`), ragdolls, horde agents and
  particle emitters, through `PlaySession::frame_view()` [M11]. A frame works out what moved and everything under it
  once, down from the topmost that moved, so its cost is what moves, at any depth (engine limits fix F1).
- Filament's command stream is handed over in parts while a frame is built (at 1 MiB of bones and new renderables):
  no count of animated characters aborts, frames get slower instead (2,400 Mannequins about 12 fps, 16,000 under 1 fps
  with Filament's handle arena full). Frames that keep needing 4 or more hand-overs are reported once as a renderer
  issue; the perf logs have `command_stream_flushes_peak` and `_total`. 750-820 Mannequins used to abort the editor
  (engine limits fix F1).
- Release builds turn off Filament's check, on every material instance destroyed, that no renderable still uses it
  (it read every renderable each time): replacing every renderable of a big scene, as entering and leaving Play do,
  took 6 s at 20,000 objects and 108 s at 100,000 (engine limits fix F4).
- Not present: render modes Wireframe and Unlit, decals, more than one directional shadow caster, secondary UV sets.

### Physics (`Engine/Physics`)

- `engine::physics` on Box3D with `scene_physics.h` (`ScenePhysics`, the scene bridge) [M2, reworked M3].
- Physics authored in the scene: `RigidBodyComponent`, up to 64 colliders (sphere, box, capsule) with local
  center and rotation, density, friction, restitution, sensor, events; `ScenePhysics::sync` reads the scene [M3].
- Fixed step of 1/60 s in Play; collider debug overlay colored by category [M3].
- Raycast (`ScenePhysics::raycast`), impulse at a point, collision filters, rotation lock, hit and sensor events
  [M4].
- Joints in `PhysicsWorld`, ragdolls built from the skin with handoff from the pose, bone hits, debris capped at 64
  [M5].
- Physics mirrors components only when the scene's structure revision moves [M6], and follows only the entities that
  moved (`Scene::watch`), so static bodies cost a tick nothing [M12].
- `PhysicsWorld::cast_sphere` [M10]; mesh (static) and hull (static or dynamic) colliders from a model [M10].
- Instance sets collide, by each model's box, hull or mesh, or not at all: one static body for a block of at most 128
  placements (by mesh one a piece), and an edit builds only its blocks anew. Queries give the set's entity, not the placement [M12].
- Hulls are kept by model, pose and scale, the last 1,024 of them [M12].
- `ScenePhysics::place` for respawns [M11].

### ECS and scene (`Engine/ECS`, `Engine/Scene`, `Engine/Core`)

- `engine::ecs::World`, an owner-thread wrapper over flecs; `EntityRecord` components mirrored into flecs [M2, M3].
- Components: mesh renderer, camera, light [M3]; rigid body and colliders [M3]; environment, behaviors, material
  slots [M4]; emitter, animator, attach to bone, ragdoll [M5]; script [M6]; animation graph on an animator [M11];
  instance set [M12]; interactive object: an object file, a key unique in the scene, start states and links [M14].
- Instance sets: an entity's mesh placed up to 65,536 times (200,000 a scene) without an entity each, addressed by index;
  copies and undo steps share the placements that did not change. Drawn instanced, and only what is in view or shadows it;
  edited in the viewport one placement at a time; they collide [M12].
- Selection held as flecs tags `SelectedTag` and `PrimarySelectedTag`, never saved or undone [M5].
- The `.scene` text format: version 1 [M2], 2-5 [M3], 6 [M4], 7 [M5], 8 [M6]; every older version still loads.
  `ANIMGRAPH` records came in M11, `INSTANCES` records in M12 and `INTERACT` records in M14 without a version bump; scenes
  without a graph, an instance set or an interactive object save byte-identical.
  Documented in `docs/architecture/006-scene-format.md`.
- A scene of 20,000 entities opens in 185 to 215 ms and saves in 53 to 69 (medians; Ryzen 7 5800X), a third of the time before
  and less [M12].
- `Scene::view`, `for_each`, `ids` read without a snapshot; `Scene::watch` tells a reader which transforms commits moved [M12].

### Commands and undo (`Engine/Commands`)

- Typed `CommandBus` for every scene change, with undo and redo [M2].
- Typed component commands (`SetMesh`, `SetCamera`, `SetLight`, `SetRigidBody`, `SetColliders`,
  `DuplicateEntity`...) [M3]; `SetEnvironment`, `SetBehaviors` [M4]; `component.script.set` (19 commands) [M6].
- Transactions (begin, end, abort, `ScopedTransaction`), live gizmo drags as one undo step, Undo History panel [UX].
- Batches that keep every entity and parent run in place instead of copying the scene [M6].
- Creating, deleting, duplicating, reparenting, undo, redo and taking a transaction back also commit only what they change;
  only `ReplaceScene` commits the whole scene [M12].
- `CreateEntities` (20 commands): many entities as one command, one commit and one undo step [M12].
- `SetInstances`, `AddInstances`, `RemoveInstances` and `SetInstanceTransforms` (24 commands) edit instance sets in place; an
  undo step holds the blocks of at most 128 placements it changed, not the set [M12].
- `SetInteract` (25 commands); a duplicated interactive object gets the next free key in the same step [M14].
- `CommandBus::clear_history` [M11].
- Entity ids are never reused; the next id only grows.

### Assets and formats (`Engine/Assets`)

- Asset database with `.meta` ids, import that copies under a free name and writes a `.meta` [M3].
- GLB through cgltf (static meshes, node transforms baked, parts as sub-meshes), PNG and JPEG through stb_image;
  Draco, WebP, external buffers and `.gltf` refused with a reason [M3].
- `.hdr` images, five texture maps in the right color spaces, tangents, background import (`prepare_import`,
  `commit_import`) [M4]. Accepted types: `.glb`, `.obj`, `.png`, `.jpg`, `.tga`, `.ppm`, `.hdr`, up to 64 MB.
- `.material` assets [M4]; `.effect` assets [M5]; skeletons, skin weights and clips from GLB; clip events in
  `.meta` files [M5].
- Package names `/Game/...` through a thread-safe `VirtualFileSystem`, redirectors left by rename and move, Fix Up
  Redirectors [M5].
- Script assets (`.lua`) [M6].
- Content sources and content packs: one file with an index and SHA-256 of every file; a pack refuses writes [M7].
- Levels of detail made at import with meshoptimizer 0.18 (the copy in Filament), opt-in by `lod.count`, `lod.ratio` and
  `lod.error` in a model's `.meta`; no vertex of the model strays further from a level than `lod.error` [M12].
- `.animgraph` assets: parser, writer and checks (`Engine/Assets/src/animgraph.cpp`), errors naming their line,
  cooked into packs [M11].
- `.object` assets: what a kind of thing is and what can be done with it; reader, writer and checks
  (`Engine/Assets/src/object_file.cpp`), errors naming their line, `based_on` another file, cooked into packs with what they
  use. Nothing plays them yet [M14].

### Animation and the animation graph (`Engine/Animation`)

- ozz-animation 0.17 in the build [M5].
- Animator component (clip, speed, loop, crossfades, a layered additive flinch), Attach To Bone, two-bone IK, clip
  events, Animation panel, bone overlay [M5].
- An action layer over clips and graphs: whole body and upper body, mirrored clips, palms on grips that move, and a check
  whether an arm reaches (`character_rig.h`); C++ only, nothing in a scene or script uses it yet [M14].
- Ragdoll component (falls on death, on demand or never; swing, twist, joint friction) [M5].
- `Entity:play(clip, blend, loop)` gained its loop argument [M10].
- `.animgraph` graphs in `AnimationSystem`: a fade stack of up to three states with no pop on an interrupted fade,
  1D blend spaces with one synced phase, parameters, triggers, transitions checked in file order, clip events from
  the reported clip only [M11].
- Character feed: `speed`, `vertical_speed`, `grounded`, `air_time` reach the graph in the same tick [M11].
- Lua `set_param`, `trigger`, `param`, `anim_state`; animators in headless state JSON and MCP `game_state` [M11].
- Editing graphs in the Script Editor with colouring and live checks; a Graph block in the Animation panel [M11].
- Animation cost 0.011 ms a tick with the Third Person graph (0.008 ms with the M10 script) [M11].

### Effects (`Engine/Effects`)

- CPU particles from `.effect` assets, emitters in scenes, Effect Editor, edit-mode preview [M5].
- Shooter effects: impact sparks, muzzle flash, footstep and crate dust, glass shards [M5].
- Horde spawn, hit and death effect templates [M9].
- Emitters follow drawn (interpolated) entities [M11].
- Visual only: no lighting, shadows or soft edges on particles.

### Hordes (`Engine/Horde`)

- Agents stored as arrays, 8-way flow field around walls, separation, spawners (points, area, rate, limit, total),
  attacks, hits, deaths, events, deterministic from a seed [M9].
- `horde_spawner` and `horde_target` behaviors; Lua `engine.horde` [M9].
- Drawing: nearest 48 skinned, the rest as crowds from vertex animation textures baked at Play start;
  `--horde-skinned` switch; Window > Horde panel; spawner areas drawn while editing [M9].
- 1,000 agents: 0.33 ms a simulation step [M9].
- Horde agents interpolated between ticks by id; new, teleported or clip-changed agents snap [M11].
- Not networked; knows only static box colliders seen from above, unless a scene has `horde_navigation`.
- The level is the extent of the static box colliders within 64 m (`horde_level_reach`) of the spawners, targets and
  player and of every collider joined to those through others that touch or overlap (a tiled floor is one level), not
  of every collider in the scene. A level over 700 m square is a setup issue (1,000 agents: 15 ms a tick at 700 m,
  32 ms at 1,000 m); one over 1,024 m square is also cut round the horde (engine limits fix F4).
- `horde_navigation` on one entity, for large levels, opt-in (Milestone 12, slice 6): the flow field in tiles of `tile` cells
  (16; 8 to 32) of `cell` metres (0.5), searched a little each step and made only where agents stand, so no step waits for
  the whole level; walls from the outline of every solid collider that no force moves, instance sets included, turned as it is, and of a mesh
  only what stands 0.4 to 2 m above the ground, so an arch is walked through; `avoidance 1` (ORCA) has agents steer clear of each other;
  `area_x` and `area_z` bound the level round the entity. `cell` is 0.25 to 2: a wall blocks every cell it touches, so larger ones never let
  agents through a thin wall, but they close gaps narrower than about `cell` + the larger of `cell` and 0.6 m (1.1 m at 0.5, 4 m at 2). Ground that walls close off
  all round (the inside of a closed model that collides by mesh, a shut room) is blocked too, unless the player, a target or a spawner starts on it; a spawner
  put inside such a model keeps its agents there. Still one flat ground: no slopes, stairs or floors above each
  other, and what moves after Play starts (a door) keeps the place it started in. Without the behavior a scene runs as before.
  20,000 pieces that collide by mesh add about 0.4 s to Play start (models of 454 triangles; 5800X); by box or hull about 0.05 s.

### Gameplay, input and touch (`Engine/Gameplay`)

- `InputMap`, `Game` with player, weapon, health, targets, movers, impact damage, bonus zones, pickups, rules and a
  plain `HudState`, all driven by `BEHAVIOR` records [M4].
- Enemies that patrol, flinch and fall as ragdolls [M5].
- Interact action on E [M6]; with interactive objects near, the engine chooses one, outlines it in the project's `highlight` colour and lists what can be
  done with it and the way out, by keys or gamepad, on a phone by a button for each and a tap on the thing; the press is then not the scripts' ([PLAYER.md](PLAYER.md), "Using things") [M14].
- Named input in `Game.project`: `input_action` and `input_axis` lines with key, mouse and pad bindings, dead zones,
  scale and inversion; projects without lines keep the shooter's fixed keys [M10].
- Gamepads through GLFW; the last device touched drives [M10].
- Shoulder action on Q [M10].
- Kinematic player on a `CharacterMover` in the player behavior, seven new mover keys; the sample player, the
  Physics Shooter and Horde templates and the shooter APK switched to it; the dynamic path stays [M11].
- Touch: `TouchFingers` out of the Android host into `touch_fingers.h`; `ScreenTouch` and `Device::Screen` in
  `InputMap`; `touch_controls.h` with `touch_stick`, `touch_look` and `touch_button` lines in `Game.project`
  (engine release 11), a layout made from the bindings when there are none, the shooter's layout kept; a stick on
  Move actions (`touch_stick <side> actions`); `InputMap::screen_retake` (a thumb on the stick takes input back
  from keys or a pad) [M11].

### Character mover and third-person camera

- `CharacterMover` and the `character_mover` behavior: kinematic capsule on Box3D's mover queries, steps, slope
  limit and sliding, ground snap, jump with coyote time and buffer, air control, turning, pushing with a capped
  force, riding platforms and lifts [M10]. `teleport` and turn off [M11]. Slopes exactly at the limit walkable
  (limit taken 1e-5 lower) [M11].
- Characters held and guided (`Game::hold_character`, `step_character`, `walk_character_to`, `release_character`), both
  kinds alike, let go only where they fit (`ScenePhysics::character_fits`); a posture's height for both cameras, a cone
  for the first-person look [M14].
- Lua `engine.character` [M10], `engine.game.controlled()` [M14].
- Interactive objects from scripts: `engine.interact` (`use`, `can`, `cancel`, `current`, `target`, `held`, `find`, `suspend`, `resume`), `Entity:object_state` and
  `set_object_state`, and the callbacks `on_interact` and `on_object_state`; the checker knows keys, actions, states and values. How to make one from nothing: [INTERACTIONS.md](INTERACTIONS.md) [M14].
- `ThirdPersonCamera` and the `third_person_camera` behavior: orbit with pitch limits, shoulder swap, smoothed
  pivot, sphere-swept spring arm, drift round behind [M10]. `set_angles`, `set_distance` (capped at 1000 m),
  `Game::set_third_person_target`, Lua `engine.camera` (14 functions, degrees) [M11].

### Scripting (`Engine/Scripting`)

- Lua 5.4.9 compiled as C++ with a fixed string hash seed, sol2 3.5.0, ImGuiColorTextEdit [M6].
- One Lua state per session, sandbox (no `io`, `os`, `debug`, `package`, bytecode), budget of 10 million
  instructions (about 40 ms) that `pcall` cannot swallow, 256 MB memory, `require` through the virtual file system
  [M6]. Work outside the instructions counts against it (pattern matching and the other library loops, long strings
  made and compared, many values moved, `load`, `collectgarbage`); all calls of a tick share 20 million, with the
  instances a spent tick skipped going first the next [M12 fix F2].
- Script classes with typed properties (number, boolean, text, Vec3, Color, Entity, Asset), callbacks (`start`,
  `tick`, `late_tick`, hits, triggers, damage, death, clip events, `on_stop`) inside the fixed tick [M6].
- Script Editor, hot reload in Play keeping state, Open in External Editor, Message Log links to lines [M6].
- Shooter's Mover, Pickup and BonusZone as scripts, equal to the C++ behaviors to the bit; scripted vault [M6].
- `engine.game.load_scene` [M7].
- `docs/lua/engine.lua` LuaLS stubs and `script_stub_tests`; `script_error=` lines in game logs;
  `engine.input.down`, `pressed` and `axis`; `engine.character` [M10].
- Animation graph calls and `engine.camera` [M11].
- Reference: [SCRIPTING.md](SCRIPTING.md).

### Editor (`Engine/Editor`)

- ImGui docking editor: toolbar, hierarchy, inspector, viewport, asset browser, console; picking, move, rotate and
  scale gizmos, orbit, pan, zoom, focus, save and load [M2].
- New Scene, unsaved-changes prompt, Play mode on an isolated runtime scene with Pause and Step, hierarchy tree
  with drag-reparent and duplicate, component sections in the Inspector, Create menu, asset import by path or drop,
  `--project` [M3]. The Scene Hierarchy draws a parent chain of any depth (`TreeWalk.hpp`, no recursion; it
  overflowed the stack at about 600 before engine limits fix F1).
- Material Editor and Lighting panels, behaviors in the Inspector, HUD, cursor capture, `--sample`, `--scene`,
  `--game-log`, `--perf-log`, `--render-test` [M4].
- Editor UX [UX]: commands with chords and a keymap file, Keyboard Shortcuts panel, generated
  `EDITOR_SHORTCUTS.md`, multi-selection, fly and orbit navigation, bookmarks, orthographic views, snapping, Details
  panel from property tables with multi-edit, Outliner folders, Asset Browser grid and thumbnails, layouts, Alt+P
  Play, Alt+S Simulate, F8 eject, command palette, quick open, Console with variables, toasts, Message Log, typed
  values during gizmo drags.
- Effect Editor, Animation panel, Ragdoll controls, `--perf-run`, Open Scene opens the scene's own project [M5].
- Script Editor beside the Asset Browser; Details fields for every script property type with defaults and reset;
  New Script, copy, paste and rename keeping links [M6].
- Edit > Project Settings, File > Package Project, `--package` [M7].
- Compressing textures when packing (`textures compressed`, `--textures astc|bc|none`, `texture.*` in a `.meta`): ASTC for phones, BC1, BC3
  and BC5 for PCs, every mip made, the pictures inside models too, each packed once, with a cache. The player draws
  them, reads them again after Android's Home, keeps none in main memory, and says when a pack is for the other kind of chip [M14].
- Asset Browser > Scenes with open, set as start scene, duplicate, rename, delete to the Recycle Bin; Project
  Browser launcher with templates and recent projects; Window > Horde; `--run` [M9].
- `--mcp`, `--mcp-dir`, `--hidden`, Edit > Allow MCP Control; Play start screen titled with the project name [M10].
- `--project` alone opens `Game.project`'s start scene with an empty Undo History
  (`EditorSession::open_startup_scene`) [M11].
- Instance sets: a click selects one placement, the Hierarchy's row the whole set; gizmo, copies, delete, hide, Break Out
  Instances and Gather into Instance Set, each edit one undo step [M12]. Not tried with a real mouse and keyboard yet.
- Large scenes: Hierarchy, Quick Open and the Asset Browser's list draw the rows in sight; collider outlines over 2,000 are
  drawn near the camera and for the selection. An edit, undo or redo costs what it changes [M12].
- `--perf-edit`, `--perf-drag`, `--perf-drag-instance` measure editing with the window hidden [M12].
- `EditorSession` runs without a window, so editor behaviour is tested headless.
- Guide: [EDITOR_GUIDE.md](EDITOR_GUIDE.md); shortcuts: [EDITOR_SHORTCUTS.md](EDITOR_SHORTCUTS.md).

### Player and packaging (`Engine/Runtime`, `Engine/Player`, `Engine/Package`)

- `PlaySession` (a running game) shared by the editor's Play and the player; `Game.project` settings [M7].
- `engine_player.exe`: start screen, pause menu, settings (resolution, fullscreen, vsync, sensitivity, invert Y),
  win and lose screens, logs in `%LOCALAPPDATA%\<Game>` [M7].
- Cooking: every reference from packaged scenes followed, redirectors resolved, byte-for-byte reproducible pack
  [M7].
- Package Project: `<Game>.exe`, `<Game>.pak`, nine materials, four VC runtime DLLs, `THIRD_PARTY_NOTICES.txt`,
  `PACKAGE_MANIFEST.txt`; shipped game 17 files, 30.2 MB [M7]. Since the instanced materials a package has 14 materials and
  22 files [M12].
- `engine_player --hidden --perf-run` draws at 1920x1080 in a window never shown; `--perf-ticks` ends it after so many ticks
  [M12].
- Editor Play and player identical tick for tick (`play_parity_tests`) [M7].
- A `credits` file in `Game.project` carried into the notices; `--capture-dir` for the GPU's frame; `scene=` in the
  game logs [M7].
- `Game.project` gains `engine` and `template`; a project from a newer engine is refused [M9].
- Headless player: `--headless` with `--scene`, `--ticks`, `--input`, `--state`, `--state-every`, `--capture`;
  deterministic JSON [M10]; touch and stick statements, animators in the JSON [M11].
- Script tests: `--test` plays a project's `Tests/*.test` files (a scene, input, what must then be true) and says what
  failed; `tests_run` over MCP ([SCRIPT_TESTS.md](SCRIPT_TESTS.md)) [M14].
- Reference: [PLAYER.md](PLAYER.md).

### Networking and Dead Signal (`Engine/Networking`, `Games/DeadSignal`)

- Byte streams, transports (loopback, and a GNS transport compile-checked only), connection manager [M2; 41
  networking tests then].
- GNS built from source with protobuf v21.12 and BoringSSL, `GAMEENGINE_WITH_GNS=ON` [M8].
- `ReplicationServer` and `ReplicationClient`: player slots, inputs at the tick rate, snapshots at 20 a second,
  interpolation 100 ms behind, own-player prediction; leave and late join; the LAN beacon [M8].
- Host and client share one snapshot limit, `max_snapshot_entities` (11,396: what one 256 KiB message always holds
  with ids below 16,384); the host refuses a larger snapshot, one that does not fit (larger ids, a game blob) or a game
  blob over 16 KiB, sends nothing and warns, so no client is disconnected by it (it was 1,024 on the client; engine
  limits fix F4). It also warns when the transport cannot send a snapshot to a player (its message size; over GNS its
  send rate and buffer, reached first at about 560 entities). Warnings go to `on_warning`, by default stderr.
  Interpolating a client's snapshots looks entities up by id, not by a pass over the older snapshot.
- Dead Signal: 1-4 player zombie game with waves, walkers and runners, downs and revives, bots, solo, host and
  join, title, lobby, HUD, pause and results screens; rules in C++ [M8].
- GNS listen sockets bind a configured address; tests listen on 127.0.0.1 [M10]. GNS clients connecting to
  loopback bind loopback through a patched copy of GNS's socket thread (`cmake/thirdparty/gns_loopback`) [M11].
- `engine::online_services`: identity interface, `NullOnlineService` only [M2].

### Android (`Engine/Android`)

- `android-arm64` preset, NDK 29 cross build of every engine library with host tools from the Windows build [M8].
- NativeActivity with no Java, touch sticks and buttons, pause and resume rebuilding the renderer, APKs assembled
  without Gradle (`cmake/scripts/build_apk.ps1`), landscape only [M8].
- `phone_host` settings: scene at 60% of the window, no MSAA, low shadows to 30 m [M8]; a game changes them with a
  `phone_graphics` line in `Game.project` [M13].
- Android host on the game's own input map; `third_person_apk` [M11]; `room_apk` [M14].
- `district_apk` packs generated districts of 2,000 to 20,000 pieces, for measuring (`tools/district/phone_district.py`);
  the intent extras `autopilot`, `scene` and `skinned`, and a logcat line every 10 s with where a frame's time went
  ([PLAYER.md](PLAYER.md)) [M12]. It starts with 6,000 pieces, 16 agents skinned, no shadows and half resolution: 32.2 to 32.6 fps in
  one-minute runs, 32.1 to 32.6 in every minute of 12 [M13].
- APKs today: ThirdPerson 19.2 MB, PhysicsShooter 35.0 MB, DeadSignal 29.7 MB, District 26.2 MB [M12].
- On the phone: Third Person, the shooter and Dead Signal's menu at about 59.8-59.9 fps [M11]; the first two again [M13].
- Signed with the debug keystore only.

### Remote control for AI agents (`Engine/Remote`)

- JSON writer and strict reader, PNG encoding, JSON-RPC 2.0, a table of 41 MCP tools with input schemas [M10; the two for instance sets M12;
  `script_profile`, `scripts_check` and the four `debug_*` M13; `tests_run` and `guide` M14].
- `engine_mcp.exe` relay: stdio to the editor's named pipe `\\.\pipe\GameEngine.Editor.<pid>`, current user only,
  no remote clients, one client; discovery files in `%LOCALAPPDATA%\GameEngine\mcp` [M10].
- `guide`: how to build with the engine, by topic, word, Lua function or tool, from text built in; no editor needed [M14].
- Tools for the editor, scene, assets, scripts, Play and the view; each change to the scene or a material one undo step
  `MCP: <what>`, files written none; changes wait up to 2 s while the user is busy [M10].
- Graphs through `script_read`, `script_check` (with `missing_clips`), `script_write`, `asset_assign`; elevated
  editor message [M11].
- Claude Code built a platform, ramp and door and won Third Person through MCP (M10 on 2026-12-14, again in M11).
- Root `CLAUDE.md`, `tools/msvc.cmd` and `tools/android.cmd` for agents [M10].
- Reference: [MCP.md](MCP.md).

### Templates and samples

- `Samples/PhysicsShooter`: first-person arena with targets, domino chain, bonus zone, crates, generated by
  `tools/generate_project.py`; CC0 textures, sky and Water Bottle [M4]; three enemies on the Quaternius mannequin,
  12 targets [M5]; scripted vault [M6]; stress scenes [M5, M6]; horde arena [M9]; kinematic player [M11].
- `Templates/`: Blank, Physics Shooter, Horde [M9]; Third Person with its own level, scripts, `.mcp.json`,
  `README.md` and recorded walk `Tests/walk_to_goal.txt` [M10], driven by `Animation/Character.animgraph` [M11];
  Room, a house of one room of things to use, with 12 script tests [M14].
- Every new project gets `AGENTS.md`, `CLAUDE.md`, `EngineApi/engine.lua`, `.luarc.json` and `.mcp.json` from
  `Templates/Starter`, with the paths of the engine that made it; `project_template_tests` runs the guide's commands [M14].
- `Games/DeadSignal` [M8].

### Testing and real input (`Tests/`)

- Every case its own CTest test `<program>.<case>`, labels per area; `Tests/Framework` macros.
- Test count by milestone: 132 (M2), 146 (M3), 207 (M4), 555 (M5), 616 (M6), 665 (M7), 701 (M8), 730 (M9),
  871-875 (M10), 979 (M11), 1,191 (M12). No test was removed.
- The headless JSON of the games and the writer's output of every `.scene` are compared with references, byte for byte
  (`docs/evidence/m12-baseline/`) [M12]. `tools/district/generate_district.py` makes large scenes to measure [M12].
- `--smoke` GPU run and `--render-test` readback checks (39 in M4, 75 from M5).
- Real input through `Tests/RealInput/InputDriver.psm1`: waits for an idle desktop, stops on focus loss or cursor
  movement, and since M10 checks the window under the cursor. Scripts include `shooter_acceptance.ps1` (26 steps),
  `editor_workflow.ps1`, `editor_ux_phase1-5`, `milestone5_*`, `milestone6_*`, `milestone7_*`, `milestone9_scenes.ps1`,
  `milestone9_launcher.ps1`, `milestone10.ps1`, `milestone11.ps1`.
- Performance scripts in `Tests/Performance` (milestones 5, 6, 7).
- Device tests on the phone through `cmake/scripts/run_android_tests.ps1`.

## 3. Reports

### Milestone 2: integration audit

[MILESTONE_2_INTEGRATION_AUDIT.md](MILESTONE_2_INTEGRATION_AUDIT.md). Audit and repair of the merged Codex (editor)
and Claude (physics, assets) Milestone 2 work so it configures, builds, tests and runs with MSVC.

- Delivered: ten build problems traced to their causes, eight fixed in CMake and CI (configure recursion, the
  standalone re-configure guard, poisoned install prefix, Filament Debug link mismatch, missing `enable_testing()`,
  duplicate GLFW, CI not fetching Filament), non-MSVC compilers skipping the editor with a message, Strawberry GCC
  documented; Filament checked against the dependency lock; one display defect fixed (hierarchy indentation, #11).
  Editor features verified: viewport, picking, gizmos, undo and redo, camera, Inspector, reparent, save and load,
  `--smoke`.
- Results: Debug build 882/882 steps; CTest 132/132 (133/133 with GPU tests); Release and CI presets from fresh
  folders 132/132; real-input sweep passed. Verdict PASS locally.
- Not done: hosted CI never run; GNS, Linux and sanitizers not covered; miniaudio and Tracy pinned but not used;
  build folder must share a drive with the resources; two ImGui builds; ImGui not DPI-scaled.

### Milestone 3: functional 3D editor

[MILESTONE_3_REPORT.md](MILESTONE_3_REPORT.md) (plan: [MILESTONE_3_PLAN.md](MILESTONE_3_PLAN.md)). Components,
tree hierarchy and duplication, scene-owned physics with Play mode, GLB/PNG/JPEG import, versioned scene format.
Merged into `main` 2026-10-30.

- Delivered: slices S1-S6 (New Scene and Play mode; mesh, camera and light components; hierarchy tree; rigid
  bodies and colliders; asset import and the resource registry; DPI scaling); scene format version 5.
- Results: 146/146 on both presets from fresh folders; 13-step real-input acceptance passed; GPU smoke readbacks
  checked.
- Not done: several Inspector controls never clicked with real input; hosted CI; no shadows or IBL yet; skinned
  models in bind pose; import blocks the UI; drag does not reorder; no multi-selection.

### Milestone 4: PBR, lighting and the Physics Shooter

[MILESTONE_4_REPORT.md](MILESTONE_4_REPORT.md). Materials, shadows and IBL, and a data-driven shooter on Box3D
raycasts. Merged into `main` as `8d12a03`.

- Delivered: scene format 6, `.material` assets and Material Editor, shadows, IBL, post effects, raycasts and
  filters, the Gameplay module, Lighting panel, `Samples/PhysicsShooter` with CC0 assets, real-input driver with
  focus checks.
- Results: 207/207 on both presets, `--render-test` 39/39; real-input gameplay 16/16 and authoring 19/19; frame
  mean 16.68 ms, physics 0.28 ms a step; 11 defects fixed.
- Not done: no person played; several panel controls not clicked; an early driver may have sent input to a
  browser; no audio, decals or render interpolation; one directional shadow caster.

### Editor UX (not a numbered milestone)

[EDITOR_UX_PLAN.md](EDITOR_UX_PLAN.md). Unreal-style shortcuts, viewport navigation, panels and workflow in five
phases, merged as `4e88193`.

- Delivered: phases 1-5 (commands and keymap, camera navigation and snapping, Details and Outliner and Asset
  Browser, Play/Simulate/eject with palette and console, toasts and Message Log); `EDITOR_GUIDE.md` added
  2026-11-02.
- Results: built on both presets with the 207 baseline kept; per-phase real-input checklists; one drag step about
  32 ms at 10,000 entities.
- Not done: separate OS windows (approved as a follow-up, still waiting); many controls not driven with real input;
  hierarchy and browser draw every row; no `r.vsync` then (vsync came in M7).

### Milestone 5: characters and effects

[MILESTONE_5_REPORT.md](MILESTONE_5_REPORT.md). Skeletal animation, ragdolls, particles, enemies in the shooter,
package names, redirectors and a selection outline. Merged and pushed 2026-11-06.

- Delivered: ozz-animation, `.effect` particles, skinned models, Animator and IK, ragdolls and debris, three
  enemies, `--perf-run`, `/Game` package names, redirectors and Fix Up, silhouette outline.
- Results: 555/555 on both presets, `--render-test` 75/75; real input 26/26 shooter plus effects, animation,
  ragdoll and asset-path scripts; sample at 60 fps, stress scene 60 fps with 10 enemies and about 5,000 particles.
- Not done: an unexplained slow frame 25-31 s after the editor starts on the sample; headroom above 60 fps not
  measured (vsync on a 59 Hz display); colliders display decision left to the user; foot IK
  does not probe the ground; enemies do not attack; ragdolls cannot blend back.

### Milestone 6: Lua scripting

[MILESTONE_6_REPORT.md](MILESTONE_6_REPORT.md). Game behaviour in Lua, edited in the editor, run in the fixed tick
with hot reload. Merged and pushed 2026-11-06 (`0f378c0`).

- Delivered: Lua runtime and sandbox, script assets and component (scene format 8), the engine API, Script Editor,
  hot reload, scripted shooter behaviors equal to C++, command bus and physics no longer copying the scene.
- Results: 616/616 on both presets; real input 14/14, 15/15 and 26/26; 502 scripts cost 1.78-1.84 ms a tick.
- Not done: slowest 1% of frames spend 2.9-4.1 ms in scripts (target 2 ms); three planned API parts not built
  (enable/disable entity, joint positions, look direction); the editor's own frame grows with the scene; M5 slow
  frame still there; no step debugger.

### Milestone 7: the player and packaging

[MILESTONE_7_REPORT.md](MILESTONE_7_REPORT.md). A project packages into a folder that runs on its own as
`<Game>.exe` with a checked content pack. Merged into `main` with M8 and M9 (`2cc7074`).

- Delivered: `PlaySession`, `Game.project`, content packs, cooking, `engine_player.exe`, Package Project,
  `engine.game.load_scene`, play parity tests, vsync.
- Results: 665/665 on both presets; five real-input scripts all passed first attempt; package 30.2 MB; first frame
  median 798 ms; 60 fps with vsync, 571-581 fps without; editor crash on close (present since 2026-10-30) fixed.
- Not done: no other PC or clean Windows; unsigned; frame pacing with vsync not investigated; a scene named in a
  variable is not cooked; nothing carries over a scene load; no installer.

### Milestone 8: Android and Dead Signal

[MILESTONE_8_REPORT.md](MILESTONE_8_REPORT.md). A 1-4 player zombie game on Windows and Android over GNS, with
the engine ported to Android. Slices 0-4 done; slices 5 and 6 closed as deferred. Merged into `main` with M7 and M9
(`2cc7074`).

- Delivered: GNS with protobuf and BoringSSL, the Android cross build, OpenGL ES renderer, NativeActivity host,
  replication with prediction, LAN beacon, Dead Signal, phone settings.
- Results: 701/701 on Windows; Android 0 warnings; 382/382 test cases on the phone (slice 1); replication within
  11 mm under 5% loss and 100 ms lag; Dead Signal played on the phone at 53-55 fps; four players on one PC at 60 fps.
- Not done: four devices over Wi-Fi; revive on the phone; ten-minute run; phone hosting with others joining;
  beacon between devices; APK from an empty folder at the end; release signing.

### Milestone 9: projects, templates and hordes

[MILESTONE_9_REPORT.md](MILESTONE_9_REPORT.md). Projects separate from the engine, made from templates through a
launcher; double-click scene opening; a horde system. Slices 0-4 and 6 done, slice 5 deferred. Merged and pushed
(`2cc7074`).

- Delivered: Asset Browser > Scenes, `Templates/`, Project Browser, `Engine/Horde`, crowd drawing with vertex
  animation textures, horde effects, Horde template.
- Results: 730/730 on the working build (729/730 on a fresh build, the Milestone 5 timing test falling short under
  load); Android built with no warnings; real input 9/9 and 7/7; 1,000 agents 0.33 ms a step, 2.8 ms CPU and 4.5 ms
  GPU a frame with 48 skinned.
- Not done: slice 5 (hordes over the network and on the phone); 1,000 agents with a visible editor window; no
  navmesh, slopes or stairs for the horde; crowds never culled.

### Milestone 10: agent toolkit and third-person core

[MILESTONE_10_REPORT.md](MILESTONE_10_REPORT.md) (plan: [MILESTONE_10_PLAN.md](MILESTONE_10_PLAN.md)). MCP bridge,
headless player, character mover, orbit camera, named input, Third Person template. Merged and pushed
(`85fef1e`).

- Delivered: `CLAUDE.md` and build wrappers, Lua stubs, headless player, `Engine/Remote` and `engine_mcp.exe`,
  31 tools, `CharacterMover`, render interpolation, `ThirdPersonCamera`, named input and gamepads, mesh and hull
  colliders, Third Person template.
- Results: 871/871 from a fresh folder, 875/875 after fixes; Android 0 warnings; real input 12/12; a scripted MCP
  client and later Claude Code (58 turns, 52 tool calls) built a door and won Third Person.
- Not done: no real gamepad; nothing on the phone; Third Person not walked with real keys at close (real input checked
  the mouse orbit only); the 2 s busy wait not tried against a real drag; Claude Code set up with `--mcp-config`, not
  as `MCP.md` says.

### Milestone 11: animation graph, kinematic shooter, interpolation, touch

[MILESTONE_11_REPORT.md](MILESTONE_11_REPORT.md) (plan: [MILESTONE_11_PLAN.md](MILESTONE_11_PLAN.md)). Closed
2026-12-14; phone checks 2026-12-16. Merged into `main` 2026-12-26.

- Delivered: GNS loopback binding, `.animgraph` assets and the graph runtime, `ANIMGRAPH` records, character feed,
  Third Person on its graph, kinematic shooter player, interpolation of poses, ragdolls, hordes and emitters,
  `engine.camera`, startup scene from `--project`, touch controls from `Game.project`, `third_person_apk`.
- Results: 979/979 (+104); Android 0 warnings; `milestone11.ps1` 17/17 with a real-key walk to the goal;
  `shooter_acceptance.ps1` 26/26; real 3.52 s drag answered busy at 2.05 s; Claude Code changed the graph through
  MCP and won; phone device tests 598 passed, 2 failed; all three games about 59.8-59.9 fps on the phone.
- Not done: touch controls in play on the phone (synthetic input refused); Dead Signal twin sticks on the shared
  touch code; 144 Hz drawing; firewall from a fresh folder; no real gamepad; Claude Code again set up with
  `--mcp-config`, not as `MCP.md` says; other real-input scripts not rerun.

### Milestone 12: district-scale levels

[MILESTONE_12_REPORT.md](MILESTONE_12_REPORT.md) (plan: [MILESTONE_12_PLAN.md](MILESTONE_12_PLAN.md)). Closed 2026-12-26 with
slices 5 and 7 postponed by the user and slice 8 not needed. Merged into `main` the same day.

- Delivered: scenes whose edits, ticks, opens and saves cost what changes; instance sets (data, drawing, editing, collision);
  levels of detail; horde navigation in tiles with avoidance; hidden 1080p measuring; `district_apk`. Before them, fixes for
  limits found while planning (F1 to F5).
- Results: 1,191/1,191; Windows and Android 0 warnings; 20,000 pieces of 200 models with 500 agents at 1080p 170 to 173 fps
  (6.5 before); a gizmo step 0.012 ms at most (Ryzen 7 5800X / RTX 3080).
- Not done or missed: placement import and fuzzing; the first phone budget; the triangle target with shadows, Play start by mesh with
  large models or a horde, 95 % of a horde arriving within 60 s, a dragged frame at 20,000 separate entities; no real input.

### Milestone 13: tools for scripts

[MILESTONE_13_REPORT.md](MILESTONE_13_REPORT.md) (plan: [MILESTONE_13_PLAN.md](MILESTONE_13_PLAN.md)). Done 2026-12-27, not merged.

- Delivered: what each script costs (panel, `script_profile`); a checker of scripts before Play (Script Editor, `scripts_check`, Package Project); a step
  debugger (Script Debugger panel, `debug_*` over MCP); scripts can no longer hang or crash the engine through `__gc`; a game's own phone graphics.
- Results: 1,399/1,399; Windows and Android 0 warnings; 781/781 on the phone, after four tests were corrected; real input 23/23; Third Person and the shooter there as fast as before.
- Not done or missed: some controls never clicked with a real mouse (Package Project's dialog, Script Performance's rows and columns, a finding's link in the Message Log, four of the debugger's); one panel frame in 72,094 over its 0.5 ms; no debugger in coroutines or in the player.

## 4. Open items across the engine

From the Milestone 11 report unless marked; Milestone 12's own are in [its report](MILESTONE_12_REPORT.md), "Known issues" and
"Decisions left for the user".

Decisions waiting for the user:

- Push `milestone-13` and merge it (M13).
- Whether the dynamic player should report its unused mover keys.
- Whether the 1e-5 slope tolerance should apply to every character.
- The shooter's touch stick: analog (now, 0.15 dead zone, `engine.input.held("MoveForward")` false on the phone) or
  digital.
- Bumping the Third Person template's `Game.project` from `engine 10` to 11.
- Phone and gamepad follow-ups: turning on Xiaomi's "USB debugging (Security settings)" for recorded touch checks,
  fixing Dead Signal's menu hint, a pad if one turns up.
- MCP extras (packaging through MCP, MCP resources and prompts, other machines, a headless editor) were left for
  later by decision 7 of the M11 plan.
- The colliders display drawing through models (open since M5).
- Separate OS windows for editor panels (UX follow-up).

Known issues:

- Poses on arm64 differ from the PC's by up to 1.9e-4: ozz uses SSE estimates on the PC and its portable maths there [M13].
- Dead Signal's menu hint covers part of Quit on a 720 px high screen.
- Pose blending in model space shortens a bone about 0.4% at 10 degrees a tick.
- The orbit camera is drawn from the tick's yaw, up to about two ticks behind the mouse.
- `play` during a crossfade still pops on animators without a graph.
- The kinematic player is not one of `Game`'s characters: `engine.character` cannot steer it, and the third-person
  camera never takes it as its default target.
- MCP `entity_set` SCRIPT blocks do not take graphs.
- Claude Code run 1 in M11 lost its editor; cause not confirmed.
- Three older real-input scripts write results with BOM and CRLF; screenshots show the temp folder's path;
  real-input evidence is about 44 MB.
- From M10: ids not reused after undo; the pad is read only while the game holds the mouse; the toolbar scene field
  does not follow a redone New Scene; `command_run` view toggles save the user's view settings; no Project Browser
  picture for Third Person; an elevated editor is unreachable by a non-elevated relay.
- From M5-M7: the editor's slow frame about 27 s into Play is unexplained; occasional double-interval frames with
  vsync; a scene named in a variable is not cooked; nothing carries over a scene load.
- From M8-M9: hordes are not networked and Dead Signal keeps its own 40 skinned zombies; four phones over Wi-Fi never
  tried; APK signed with the debug key.

Never checked anywhere:

- Hosted CI (`.github/workflows/ci.yml`), Linux (`linux-gcc-debug`), other PCs and GPUs, a clean Windows without
  Visual Studio.
- A real gamepad; touch controls in play on a phone; a 144 Hz display.
- Firewall prompts from a fresh build folder since the GNS loopback patch.

## 5. Other documents and evidence

Reference documents:

- [PLAYER.md](PLAYER.md): the player, input bindings, touch controls, switches, headless mode, the package folder.
- [SCRIPTING.md](SCRIPTING.md): Lua scripts, properties, the `engine` API, sandbox, determinism; stubs in
  [lua/engine.lua](lua/engine.lua).
- [MCP.md](MCP.md): the relay, discovery, every tool, the component text format, safety rules.
- [EDITOR_GUIDE.md](EDITOR_GUIDE.md): using the editor from start to packaging.
- [EDITOR_SHORTCUTS.md](EDITOR_SHORTCUTS.md): generated by `engine_editor.exe --dump-shortcuts`.
- [EDITOR_UX_PLAN.md](EDITOR_UX_PLAN.md) and [UNREAL_UX_REFERENCE.md](UNREAL_UX_REFERENCE.md): the editor UX plan and
  the Unreal reference it drew on.
- [testing/README.md](testing/README.md): how the tests are organised and run.
- [build/building.md](build/building.md), [build/dependencies.md](build/dependencies.md): building and the pinned
  dependencies.
- Milestone plans: [4](MILESTONE_4_PLAN.md), [5](MILESTONE_5_PLAN.md), [6](MILESTONE_6_PLAN.md),
  [7](MILESTONE_7_PLAN.md), [8](MILESTONE_8_PLAN.md), [9](MILESTONE_9_PLAN.md), [10](MILESTONE_10_PLAN.md),
  [11](MILESTONE_11_PLAN.md), [12](MILESTONE_12_PLAN.md), [13](MILESTONE_13_PLAN.md) (and [3](MILESTONE_3_PLAN.md) above).
- `integration/`: Milestone 2 integration notes and contracts (`m2-integration-report.md` describes the old API).
- `drafts/EDITOR_MCP_PLAN_DRAFT.md`: an early draft of the MCP plan.

Architecture decisions (`architecture/`):

- [001-core-milestone.md](architecture/001-core-milestone.md),
  [002-claude-integration.md](architecture/002-claude-integration.md),
  [003-build-and-verification.md](architecture/003-build-and-verification.md),
  [004-render-snapshot-milestone.md](architecture/004-render-snapshot-milestone.md),
  [005-editor-m2.md](architecture/005-editor-m2.md)
- [006-scene-format.md](architecture/006-scene-format.md): `.scene` and `.animgraph` formats
- [007-materials-lighting-gameplay.md](architecture/007-materials-lighting-gameplay.md)
- [008-editor-ux.md](architecture/008-editor-ux.md)
- [009-package-names-and-outline.md](architecture/009-package-names-and-outline.md)
- [010-scripting.md](architecture/010-scripting.md)

Evidence folders (`evidence/`):

| Milestone | Folders |
|---|---|
| M4 | `m4` |
| Editor UX | `ux-phase1` ... `ux-phase5` |
| Other | `polish` (editor before and after pictures, Dead Signal wave banner) |
| M5 | `m5-effects`, `m5-skinning`, `m5-animation`, `m5-ragdoll`, `m5-shooter`, `m5-performance`, `m5-asset-paths` |
| M6 | `m6-scripts`, `m6-shooter`, `m6-performance` |
| M7 | `m7-player`, `m7-package`, `m7-shipped`, `m7-performance` |
| M8 | `m8-android` |
| M9 | `m9-scenes`, `m9-launcher`, `m9-horde` |
| M10 | `m10-builds`, `m10-mcp`, `m10-realinput`, `m10-firewall` |
| M11 | `m11-builds`, `m11-animgraph`, `m11-shooter`, `m11-interp`, `m11-touch`, `m11-mcp`, `m11-realinput`, `m11-firewall`, `m11-phone` |
| M12 | `m12-audit`, `m12-limits`, `m12-baseline`, `m12-scale`, `m12-instances`, `m12-lod`, `m12-checkpoint`, `m12-collision`, `m12-nav`, `m12-phone`, `m12-builds` |
| M13 | `m13-baseline`, `m13-gc`, `m13-profile`, `m13-check`, `m13-agent`, `m13-debug`, `m13-phone`, `m13-realinput`, `m13-builds` |
