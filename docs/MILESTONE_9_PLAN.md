# Milestone 9 plan: projects, a launcher, and hordes

**Status: closed 2026-12-12** with slices 0-4 and 6 done and slice 5 deferred; see `docs/MILESTONE_9_REPORT.md`.
Under way from 2026-11-23. The user said "continue with the engine" without answering section 6, so the
recommended option is taken on each: Milestone 9 first (M8's slices 5 and 6 wait for the phone), the launcher inside
the editor, vertex animation textures for far agents, Blank, Physics Shooter and Horde templates, and no new downloads
(the sample's CC0 characters). Do not merge into `main` or push without the user's approval.

**Branch:** proposed `milestone-9`, from `milestone-8` at `81817ac`. Milestone 8 is not finished: slice 5 (four
devices) and slice 6 (the report) are still to do. Section 6 asks whether to finish it first.

**What the user asked for (2026-11-19):**
- Double-click a scene to open it.
- A project maker. The engine and each project are separate things, as in Unreal Engine, and each project has its own
  scenes and content.
- A simple launcher that creates a project. The Physics Shooter is offered as a starting sample, so a new project can
  start from something that works.
- A horde system. The games are small levels with many animated NPCs, mostly zombie games. NPCs spawn with their
  animations, textures, particles and vertex animation textures.
- Plan it, build it, and test it.

## 1. Audit: what is there now

### Projects

- **A project is a folder.** It holds `Game.project` (name, version, start scene, packaged scenes, credits, window),
  an `Assets` folder and `.scene` files. The editor opens one with `--project`, from Project > Open, or as "the
  current folder" when given nothing.
- **Project > New** makes an empty folder with `Assets` and `main.scene`. It writes no `Game.project`, and copies no
  content.
- **The sample lives inside the engine's repository** (`Samples/PhysicsShooter`, 23 MB). Opening it edits the engine's
  own copy: a saved change lands in the repository.
- **There is no list of recent projects,** and nothing the editor shows before a project is open.
- **The engine and a project are already separate in code.** `EditorSession::open_project` mounts any folder, and the
  player and packaging read only `Game.project` and `Assets`. What is missing is the user-facing part: where projects
  live, how they are made, and how one is chosen.

### Scenes

- **Asset Browser > Scenes** lists the `.scene` files beside the current scene. A click copies the path into the
  toolbar's field, then Load opens it: two steps, and nothing happens on a double-click.
- **Scenes are not assets.** The catalogue indexes `Assets/`, and scenes sit at the project's root. A scene in a
  subfolder does not show at all.

### Characters and crowds

- **Skinned models:** ozz samples each animator's pose on the CPU. The renderer uploads a bone palette per object per
  frame (`setBones`). Each character is its own Filament renderable with its own material instance.
- **Dead Signal caps zombies at 40 alive** (`max_zombies_alive`). On the Redmi it ran at 55 fps with about 20 on
  screen. Past roughly 40 to 60 skinned characters, the per-character CPU sampling and bone uploads will dominate,
  on the phone first.
- **Spawning:** Lua's `spawn(original, position, rotation)` copies an entity, and Dead Signal draws its characters as
  copies of "Look" templates. There is no engine-level crowd, spawner, steering or level of detail.
- **Particles:** a CPU particle system with batches. Dead Signal adds its own tracers and blood.
- **Vertex animation textures (VAT):** none. The renderer has six Filament materials (`pbr`, `particle`, `grid`,
  `ui`, `selection_*`); a VAT material would be a seventh, compiled by the host build's `matc` like the rest.

## 2. Design

### 2.1 Engine and projects

```text
D:\AI\GameEngine-Integration\                 the engine: code, tools, build
  Templates\                                  what a new project starts from (copied, never edited in place)
    Blank\         Game.project, Assets\, main.scene, a floor, a light, a camera
    PhysicsShooter\    today's Samples\PhysicsShooter
    Horde\             a small arena with a horde, made in slice 4 (section 3)

%USERPROFILE%\Documents\GameEngine Projects\  where new projects go by default (any folder can be chosen)
  My Shooter\
    Game.project        name, version, start scene; and now "engine 9" and "template PhysicsShooter"
    Assets\  Scenes\  Saved\  (Saved: per-user layout and thumbnails, not shipped)
```

- **A new project is a copy of a template.** Its name is put in `Game.project`, and asset IDs are kept so that scene
  references still resolve. Nothing in it points back at the engine's folder.
- **`Game.project` records the engine version** that made it. Opening a project from a newer engine is refused with a
  message, and an older one is upgraded in place with a backup.
- **Scenes move to `Scenes\`** in new projects. Old projects with scenes at the root keep working: the editor looks in
  both places.
- **Recent projects** are kept in the user's settings (`%APPDATA%\GameEngine\projects.txt`): path, name, last opened.

### 2.2 The launcher (Project Browser)

The launcher is the editor itself, started with no `--project`. It shows one window before any project loads:

```text
┌ GameEngine ─────────────────────────────────────────────────────────────────┐
│  Recent projects                          │  New project                     │
│  ┌──────┐ My Shooter        2 hours ago   │  ( ) Blank                       │
│  │thumb │ D:\...\My Shooter               │  (•) Physics Shooter (sample)    │
│  └──────┘                                 │  ( ) Horde                       │
│  ┌──────┐ Zombie Test       yesterday     │  Name      [My Game          ]   │
│  │thumb │ ...                             │  Folder    [...\GameEngine Proj] │
│  └──────┘                                 │            [ Create ]            │
│  [ Open another folder... ]               │                                  │
└─────────────────────────────────────────────────────────────────────────────┘
```

- Double-click a recent project, or Create, and the editor opens on that project's start scene.
- A project's thumbnail is its last viewport capture, saved in `Saved\thumbnail.png` when the project closes.
- File > Open Project and File > New Project in the editor open the same window.
- `--project <folder>` skips the launcher, so tests and scripts work as before.

### 2.3 Scenes as things you open

- Asset Browser > Scenes lists every `.scene` in the project (root, `Scenes\` and subfolders), with the open scene
  marked.
- **A double-click opens a scene,** through the unsaved-changes prompt. Enter does the same on a selected scene.
- File > Open Scene lists the same scenes. File > Save Scene As writes into `Scenes\`.
- Right-click on a scene offers Open, Set as start scene, Rename, Duplicate and Delete. Delete goes to the Recycle Bin.

### 2.4 The horde system (`Engine/Horde`, new)

A horde is many characters that share one model, one set of clips and one material, simulated and drawn as a group,
not as entities. Entities stay for the few that need full detail.

```text
Scene (authored)                     Runtime (Engine/Horde)                     Renderer
─────────────────                    ──────────────────────                     ────────
Horde Spawner entity       ──►       HordeWorld                         ──►    near: skinned, full pose (up to N)
  look: a skinned model                agents: position, velocity, yaw,         far:  VAT instances, one draw per
  clips: walk, run, attack, die,       state, clip, clip time, health,                look and clip set, a texture
         idle, hit                     variation seed                                 per look holding every clip
  variations: tints, textures,         steering: seek a target, separate        particles: dust, hits, deaths
         scale range, speed range      (spatial hash), flow field to the
  waves / rate / max alive             nearest target round walls
  spawn points (children)              events: spawned, hit, died, reached
Horde Target component                 Lua: horde.spawn, on_died, damage,
  (players, objectives)                count, nearest, kill_all
```

- **Simulation.** Agents are plain arrays (structure of arrays), not ECS entities, so 1,000 agents update in well under
  a millisecond on the PC. Each step:
  - **Steer:** a flow field over the arena (a grid of directions towards the nearest target, rebuilt a few times a
    second) and separation from neighbours through a spatial hash.
  - **Animate:** each agent's clip follows its state (idle, walk, run, attack, hit, die), with its own time and speed,
    so a crowd is never in step.
  - **Combat:** reaching a target attacks it. Damage comes from game code or Lua, and death plays its clip, then the
    agent leaves.
- **Spawning.** A Horde Spawner entity in the scene says what to spawn, where (its child points, or a box), how many,
  how fast and how many alive at most. Each agent gets a variation from its seed: one of the look's textures or tints,
  a scale and speed within ranges, and a starting clip time. Lua can also spawn in bursts.
- **Drawing.** Two levels of detail, decided per agent each frame by distance and an on-screen budget:
  - **Near:** the existing skinned path, posed by ozz, up to a budget (24 on a phone, 64 on a PC).
  - **Far:** **vertex animation textures.** At import, each skinned model's clips are baked into one texture: one row
    per frame, one texel per vertex, position as half floats, with a second texture for normals. A new Filament
    material reads the vertex's position from the texture in the vertex shader, by clip and time, which arrive as
    per-instance data. Agents of one look are drawn as instances of one renderable, so 500 zombies are a handful of
    draw calls.
- **Particles.** The horde raises events, and the existing particle system plays the look's effects for them: dust
  where an agent spawns, blood on a hit, a burst on death.
- **Networking.** The host simulates the horde. Snapshots carry agents compactly: about 8 bytes each (quantized
  position, yaw, state, clip time), and only those that changed or that a client can see. Clients interpolate them like
  entities. Dead Signal moves onto the horde system to prove it.
- **The editor.**
  - A Horde Spawner shows its spawn area and points in the viewport.
  - Simulate runs the horde.
  - The Inspector edits looks, variations and rates.
  - A Horde panel shows agents alive, near and far counts, simulation time and draw calls.
  - "Bake VAT" on a skinned model's right-click menu bakes its clips, and import does it on its own for models a
    horde uses.

### 2.5 Targets for "a lot of NPCs"

| Where | Agents alive | Drawn with full detail | Frame rate |
|---|---|---|---|
| This PC | 1,000 | 64 | 60 fps |
| Redmi A4 (with the M8 phone settings) | 300 | 24 | 30 fps, aiming for 45 |

These are what the slices test against. If one is missed, the report gives the measured number and what limits it.

## 3. Slices

| Slice | What | Done when |
|---|---|---|
| 0 | Scenes open by double-click: every scene in the project listed, double-click and Enter, the unsaved prompt, File > Open Scene, right-click actions | Unit tests for the scene list; real input: double-click opens a scene, the prompt shows with unsaved changes |
| 1 | Engine and project apart: `Templates\` (Blank and PhysicsShooter, moved from `Samples\`); new projects copied from a template with their name set; `Game.project` gains engine and template; `Scenes\`; recent projects; old projects still open | Tests: create from each template into a temp folder, open, play, package; an old-layout project opens unchanged; all existing tests pass |
| 2 | The launcher: the Project Browser window, recent projects with thumbnails, New from a template, Open folder, `--project` skips it | Real input: create a project from the Physics Shooter template, play it, close, see it in Recent with its picture, open it again |
| 3 | `Engine/Horde` simulation: agents, flow field, separation, states and clips, spawners, variations, events, Lua API; headless | Unit tests: steering around walls, separation, waves, deaths; 1,000 agents step in under 1 ms on this PC; deterministic from a seed |
| 4 | Horde drawing and the editor: VAT baking at import, the VAT material, instanced far agents, near/far level of detail, particles on events; Horde Spawner in the editor; the Horde panel; the Horde template | Render tests: a VAT frame matches the skinned pose within a small error; 1,000 agents at 60 fps on this PC; Simulate shows a horde in the editor |
| 5 | Hordes over the network and on the phone: compact agent snapshots, Dead Signal on the horde system (zombie cap raised from 40 to 300), the phone measured | 4-player run over UDP with 300 zombies; phone frame rate with 300 alive; bandwidth per player reported |
| 6 | Fresh builds, both platforms with no warnings, `docs/MILESTONE_9_REPORT.md` with the numbers and captures | Acceptance (section 7) met or each miss explained |

## 4. Tests

- **Unit tests:**
  - the scene list;
  - project creation from each template, with names and IDs;
  - the recent list;
  - `Game.project` upgrade;
  - horde steering, separation, states, spawns, variations, determinism, events;
  - VAT baking (texture size, frame count, sampled positions match ozz);
  - agent snapshot encoding.
- **Render tests (`--render-test`):**
  - a VAT agent and a skinned one in the same pose agree within a few millimetres;
  - instances with different tints and clips;
  - level-of-detail switching without a pop in position.
- **Real input on this PC** (`InputDriver.psm1`, with its focus and idle guards):
  - double-click a scene;
  - make a project from the launcher;
  - play the Horde template.
- **On the phone:** Dead Signal with the horde, its frame rate logged every 10 s, as in M8.
- **Performance logs:**
  - agents, near and far counts;
  - simulation time and draw calls;
  - fps over 10 minutes on the PC and on the phone.
- **Everything that passes now still passes:** 701 tests on Windows, plus the device tests.

## 5. Risks

| Risk | Plan |
|---|---|
| VAT texture size: 5,000 vertices × 6 clips × 30 frames is about 900k texels a texture | Bake at 15–20 fps with linear blending between frames, cap vertices for far agents (a reduced mesh if needed), half floats; report the size per look |
| A VAT agent is not lit exactly like the skinned one (normals) | Bake normals too; render test compares the two |
| Filament instancing with per-instance data on OpenGL ES 3.0 | Filament supports instanced renderables with a per-instance buffer; if the phone's driver misbehaves, fall back to batches of up to 64 with uniforms |
| The flow field on bigger arenas | Small levels are the brief; a 0.5 m grid over 60×60 m is 14,400 cells, rebuilt in about 1 ms; cap and report |
| 300 zombies in snapshots over Wi-Fi | 8 bytes each and only visible or changed ones; measure; send far agents at a lower rate if needed |
| Moving `Samples\` breaks paths in tests, docs and real-input scripts | Keep `Samples\PhysicsShooter` as a path that still works for one milestone (the template is the source); fix references in the same slice |
| The launcher changes how the editor starts for every test | `--project`, `--sample`, `--smoke` and `--render-test` skip it, as they do today |

## 6. Decisions for the user

1. **Milestone 8 first, or straight to this?**
   - **Recommended:** start Milestone 9 now, and finish M8's slices 5 and 6 when the phone is on hand. Slice 5 of this
     plan measures the phone anyway.
   - Or finish M8 first.
2. **Where new projects go by default.**
   - **Recommended:** `Documents\GameEngine Projects\`.
   - Or a folder you name.
3. **The launcher.**
   - **Recommended:** the editor itself, started without a project, shows it.
   - Or a separate small program (`GameEngine Launcher.exe`) that starts the editor.
4. **Templates.**
   - **Recommended:** Blank, Physics Shooter and Horde.
   - Or also Dead Signal as a template.
5. **Horde targets.**
   - **Recommended:** 1,000 agents at 60 fps on this PC and 300 at 30 fps or better on the phone.
   - Or other numbers.
6. **Vertex animation textures for far agents.**
   - **Recommended:** bake them at import, which needs a new renderer material.
   - Or keep every agent skinned and cap counts lower. That is simpler, but tops out around 60 to 100 characters.
7. **Zombie models.**
   - **Recommended:** keep the Quaternius CC0 characters already in the sample.
   - Or approve fetching more CC0 zombie models and animations (for example from Quaternius or Kenney) into
     `resources`. I would list each one with its licence before fetching.

## 7. Acceptance

- A double-click on a scene opens it, asking about unsaved changes first.
- The launcher creates a project from the Physics Shooter template outside the engine's folder. The project plays,
  packages, and shows in Recent next time. The engine's own `Templates\` is unchanged by editing the project.
- A Horde Spawner placed in a scene in the editor spawns zombies with varied textures, speeds and animations that walk
  round walls to the player, attack, take hits with particles, and die.
- 1,000 agents at 60 fps on this PC, with near agents skinned and far agents drawn from vertex animation textures.
- Dead Signal with 300 zombies over the network with four players; the phone's frame rate and each player's bandwidth
  reported.
- Every existing test, smoke and real-input run still passes; Android and Windows build with no warnings.

## 8. Progress

### Slice 0: scenes open by double-click (done)

- Asset Browser > Scenes (now near the top of the sources) lists every scene in the project, in every folder, with the
  open and start scenes marked. A double-click or Enter opens one, through the unsaved-changes prompt.
- Right-click: Open, Set as start scene, Duplicate, Rename (typed in a dialog), Delete (to the Recycle Bin; the open
  and start scenes are refused). File > Scenes lists them too. `EditorSession` gains `set_start_scene`,
  `duplicate_scene`, `rename_scene` (Game.project follows) and `delete_scene`.
- **A bug found by running it, and fixed:** opening a scene wrote its path into the toolbar's field before the
  unsaved-changes prompt, so the prompt's Save would have written the open scene's changes over the scene being
  opened. File > Open Scene had the same fault. The scene to open is now kept apart, and Save writes the open scene's
  own file.
- Tests: `editor_scene_file_tests` (5); real input `Tests/RealInput/milestone9_scenes.ps1`, 9 of 9
  (`docs/evidence/m9-scenes`).

### Slice 1: the engine and projects apart (done)

- `Templates/` in the engine: `Blank` (its own small project: a floor, the sun, a sky, a camera, in `Scenes/`) and
  `PhysicsShooter` (pointing at `Samples/PhysicsShooter`, which stays where tests and scripts find it).
  `Template.txt` names each and says which folder is copied.
- `runtime::create_project_from_template` copies a template into a folder of its own, leaving out `Saved/`, build
  folders, `.git` and per-person `.scene.editor` files, keeping asset IDs, and writes the new name, the engine
  release and the template into Game.project. It refuses a folder with someone's files and names a folder cannot have.
- Game.project gains `engine` (the release that last wrote it, 9) and `template`. The editor stamps the release when
  it saves the settings, and refuses a project from a newer release.
- `RecentProjects`: `projects.txt` in the settings folder, newest first, at most 20.
- Tests: `project_template_tests` (7): every template made, opened, loaded and played; the sample unchanged by
  editing a copy; names; the release; the recent list.

### Slice 2: the launcher (done)

- Started without `--project`, `--sample` or `--scene`, the editor shows the Project Browser: recent projects with a
  picture of each (the viewport, saved to `Saved/thumbnail.ppm` when the project is left), and New project from a
  template with a name and a folder (`Documents\GameEngine Projects` by default). File > Project Browser opens it
  again. `--browser` shows it anyway; `--projects-dir` says where new projects go (for tests).
- Real input `Tests/RealInput/milestone9_launcher.ps1`, 7 of 7 (`docs/evidence/m9-launcher`): made from the Physics
  Shooter template under a typed name, played, closed, found again with its picture, opened with a double-click; the
  engine's sample unchanged (123 files compared).

### Slice 3: the horde simulation (done)

- `Engine/Horde`: `HordeWorld`, agents as arrays; a flow field (8-way Dijkstra over a 0.5 m grid, no cutting corners,
  rebuilt 5 times a second) steering round walls; separation through a spatial hash; spawners with points or an
  area, a rate, a limit alive and a total; attacks at an interval, hits that slow, deaths that play then go;
  per-agent clip and clip time, speed, scale and variation; ray, nearest and area-damage queries; events;
  deterministic from a seed.
- **In the game:** a `horde_spawner` behavior makes an entity a spawner (its children are where agents appear, or its
  own place, or an area round it; rate, limit, total, health, speeds, runners, attacks, points). Static box colliders
  become the level's walls. The player and any `horde_target` entity are chased; attacks hurt their health, and a
  horde game is lost when the player falls. A shot hits an agent nearer than what its ray met, scoring the spawner's
  points. Spawning waits for the round to start.
- **Scripts:** `engine.horde.active`, `count`, `kills`, `spawn`, `set_spawning`, `damage` and `kill_all`
  (docs/SCRIPTING.md); damage from the horde reaches `on_damage` with the cause `"horde"`.
- Tests: `horde_tests` (8; 1,000 agents step in 0.33 ms on this PC, the plan's target was under 1 ms), two in
  `gameplay_tests` (round a wall to the player, hurting them; shots and area damage scoring kills) and one in
  `script_world_tests`. Windows 724/724; Android builds with no warnings.

### Slice 4: drawing the horde (done)

- **Near agents, done:** `runtime::HordeDrawing` draws each agent as a copy of its spawner's model (the spawner needs a
  model and an Animator; it is hidden in Play), placed, turned and scaled as the agent is, posed by an animation system
  of the horde's own from its clip and clip time. Clips are found by name (idle, walk, run or jog, attack or punch, hit
  or react, death), so the sample's Mannequin works as it is. The editor's Play and the standalone player both draw it.
- **The Horde template:** `Samples/PhysicsShooter/horde_arena.scene` (written by `tools/make_horde_arena.py`): the
  shooter's arena with four spawners, a player with health, five minutes to hold out. `Templates/Horde` makes a project
  from the sample that starts on it (`start_scene` in Template.txt).
- **The HUD** counts zombies and kills, shows the player's health, and ends with "YOU SURVIVED" or "OVERRUN"; against a
  horde the time limit is a win.
- Measured with nobody at the controls (`docs/evidence/m9-horde`): 94 agents, each skinned, at 60 fps on this PC,
  7.5 ms of CPU a frame; the horde reached the player round the cover and the round ended OVERRUN.
- **Far agents, done: vertex animation textures.** The 48 agents nearest the camera are skinned as above; the rest are
  one instanced crowd per spawner (`renderer::Crowd`, material `crowd.mat`). When Play starts, each spawner's clips are
  baked once on the CPU (`runtime::bake_vertex_animation`, 20 frames a second, at most 4 s a clip) into two textures:
  every vertex's position (RGBA16F) and normal at every frame. Spawners with the same model and clips share one bake.
  Each instance reads its matrix rows, its two frames and how far between them, and a tint from a data texture, so one
  draw per material poses them all. (A Filament InstanceBuffer was tried first: it holds only 64 transforms.)
  `--horde-skinned <n>` sets the budget; tests check the half floats, the frame layout, and that a baked frame is the
  skeleton's pose at that time.
- Measured with 1,000 agents (four spawners at 250, a copy of the arena; `docs/evidence/m9-horde/crowd_1000_*`), editor
  window minimized so frames are not held to the display: 48 skinned and 952 in crowds, 2.8 ms of CPU a frame, no frame
  over 30 ms; every agent skinned, 9.4 ms of CPU a frame. Baking when Play starts removed three 100-280 ms hitches
  that baking at the first far agent caused.
- **Particles on horde events:** three behaviors name an effect template each: `horde_spawn_effect` (where an agent
  appears), `horde_hit_effect` (at `height`, sprayed away from the player) and `horde_death_effect`. The arena uses
  the crate dust and two new effects, `blood_spray` and `horde_fall`.
- **The editor:** while editing, the view draws each Horde Spawner's scatter circle round itself or its points (joined
  to it), or its area as a box; the selected one brighter, with its rate and limit. Window > Horde lists the scene's
  spawners and, in Play, each one's alive and made counts, kills, hits, attacks, the step's cost, and how many are
  skinned or in crowds, with the skinned budget and crowds to change (`docs/evidence/m9-horde/horde_*ing.png`).
  `--run <command>` runs editor commands before a `--screenshot`.
- Tests: one in `gameplay_tests` (each effect fired once per spawn, hit and death, where and which way it should be),
  and the Horde template's test checks the guides and the panel's numbers.

### Slice 5: hordes over the network and on the phone (deferred)

Deferred 2026-12-12 by the user's choice: the phone is not reachable, and the next work is third-person games. Dead
Signal keeps its own zombies (40 at most, each skinned).

### Slice 6: builds and the report (done)

`docs/MILESTONE_9_REPORT.md`.
