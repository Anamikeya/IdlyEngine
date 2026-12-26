# Milestone 12 plan: district-scale levels

Branch `milestone-12`, worktree `D:\AI\GameEngine-Integration`, from `milestone-11`'s tip `7469abc` (Milestone 11 is
not merged into `main` yet; that merge waits for the user's approval).
**Status: section 11 says what is done.** The audit below was made at `7469abc`, before any engine code was changed.
Nothing is merged or pushed. Section 7 lists the decisions that are the user's; each has a recommended option.

## Why and the target

We are building a real, data-driven Mumbai for Last Man Standing. The continuous open-world city will be built in
Unreal. This engine makes **district levels**: one neighbourhood block a few hundred metres across, dense with buildings
and street clutter, with a horde moving through its streets. The pre-launch games ship on these levels, on Windows and
Android. The city is generated in Houdini and arrives as a list of placements (which mesh, where, with what rotation and
scale). Today the engine cannot take such a list in, and it cannot draw or edit a district of that size at speed.
Streaming a continuous world is not part of this milestone.

The target, as the brief sets it:
- a generated district of **300 m x 300 m with 20,000 placed pieces drawn from about 200 meshes**, and **500 horde
  agents** alive in its streets;
- **60 frames a second at 1080p**, Release build, on this PC;
- editing that scene stays responsive: **one live gizmo step under 4 ms**;
- on the phone, the same district measured and a budget (pieces, agents, frame rate) proposed for the user to choose.

**This PC** (every PC number in this plan; `docs/evidence/m12-audit/baseline/hardware.txt`):
- **CPU:** AMD Ryzen 7 5800X, 8 cores and 16 threads.
- **GPU:** NVIDIA GeForce RTX 3080 10 GB, driver 576.28, OpenGL 4.5 as Filament reports it.
- **Other:** 128 GiB RAM, Windows 10 Pro 22H2 (19045). The display is 3840x2160 at 59 Hz.

**The phone:** Xiaomi 24116RNC1I, Adreno 611, Android 16, screen 720x1640 (`docs/evidence/m11-phone/phone_checks.txt`).
The evidence records the GPU only; the chip (SoC) is **not known**: it is read with `adb shell getprop ro.soc.model`
once the phone is paired, and every phone number then carries it. It was **not connected** during the audit
(`adb devices -l` listed nothing), so no phone number in this plan was measured for Milestone 12.

In the tables and the text, "5800X / 3080" beside a number means it was measured on this PC with the GPU drawing,
"5800X / -" means no GPU was involved, and "phone (Adreno 611)" means the phone. A target carries the platform it is
judged on. A number with no tag is a count or a size, not a time.

## 1. Audit: what is there now

The audit was made on 2026-12-17 by four read-only passes over the code and the existing Release binaries in
`build-m8-windows-msvc-release/bin`. No CMake build was run and no engine code was changed. The four write-ups, their
scripts and their raw logs are in `docs/evidence/m12-audit/`:
- `baseline.md` (with `baseline/`);
- `renderer.md` (with `renderer_perf/` and `vertex_texture_proof/`);
- `scale_costs.md` (with `scale_costs/`);
- `physics_horde_axes.md` (with `physics_horde_axes/`).

The labels used below:
- **Measured:** a program was run for the audit, and its output is in those folders.
- **Read:** taken from the code at the cited file and line.
- **Reasoned:** inferred, not run.
- **From memory:** not checked in this audit (Houdini facts, published figures).

No window or dialog was shown in any run. Editor runs used `--hidden`. Player captures used `--headless --capture`, whose
window is created hidden.

### 1.1 The baseline (measured)

**The generator.** `tools/district/generate_district.py` (new, untracked; it is committed with this plan if the user
allows, else in slice 0) writes a whole project:

```
python -I tools/district/generate_district.py --pieces N --seed S --out <project folder> [--kinds 200]
```

- **Layout:** a 300 m x 300 m district centred on the origin, with 6 x 6 blocks of 38 m and 12 m streets. The middle
  6 m of every street is meant to be kept clear, but the kerbside "cars" can reach into it: a car's centre is half a
  block plus 0.3 to 2.7 m out, and a car is up to 2.4 m wide (`generate_district.py:121-123, 84-86`). In the
  20,000-piece district (seed 1), 1,203 cars (1,012 on inner streets) cut into the lane by up to 0.84 m, so at least
  about 4.3 m stays clear (measured by the fact-check, `plan_factcheck.md` 2). The other three categories never enter a
  lane. Slice 0 clamps the offset so the full 6 m is clear.
- **Pieces:** N root entities. Each has a built-in cube `MESH` (one colour per kind) and a static box `COLLIDER`.
- **Kinds:** 200 kinds in four categories: buildings 4-16 m wide and 6-45 m tall, walls, pavement clutter, and kerbside
  "cars".
- **Other entities:** a ground slab, a sun with shadows, a game-rules entity, and the Milestone 11 kinematic player with
  its camera.
- **Deterministic:** the same arguments give the same bytes.

What it does not cover yet: there is no art (every piece is the built-in cube, so the "200 meshes" are not exercised),
and there is no horde. Slice 0 adds both.

**Editor Play.** Command: `engine_editor --hidden --perf-run 20`. The hidden window's viewport was **1221x742, not
1080p** (no switch sets it). Vsync stays at the driver's setting.

**Deviation from the brief:** the brief asks for the baseline at 1080p. This table is the **pre-change baseline at
1221x742**, because 1080p without showing a window needs slice 0's hidden 1920x1080 perf run (an engine change). Slice
0 repeats the entity-form baseline at 1080p before any other change; the instance form is measured in slice 2b.

| Pieces | fps mean | CPU frame ms | GPU frame ms (Filament) | update ms | UI + snapshot ms | render submit ms | physics step ms / tick | ticks in 20 s (1,200 due) | on |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 1,000 | 60.0 (vsync cap) | 13.76 | 15.28 | 0.23 | 3.90 | 1.09 | 0.48 | 1,201 | 5800X / 3080 |
| 5,000 | 28.5 | 35.04 | 7.98 | 7.67 | 22.40 | 5.86 | 2.87 | 1,182 | 5800X / 3080 |
| 10,000 | 10.5 | 95.62 | 16.07 | 36.15 | 48.96 | 18.77 | 5.79 | 965 | 5800X / 3080 |
| 20,000 | **5.2** | **192.13** | 19.29 | 74.08 | 97.76 | 103.45 | 11.76 | **365** | 5800X / 3080 |

How to read the columns (read: `Engine/Player/src/run_logs.cpp:80-100`):
- **fps and CPU frame skip the first 11 drawn frames after Play** (`run_logs.cpp:89`, `if (frames++ > 10)`). The
  update, UI + snapshot and render submit means are totals over **all** loops or frames, start included
  (`run_logs.cpp:84-85`). So at 10,000 and 20,000 pieces the three split columns include the Play-start stall, and do
  not add up to the CPU frame (74 + 98 + 103 = 275 ms against 192 ms at 20,000).
- **The Play-start stall** (derived from the log, not timed directly): at 20,000 pieces the first counted frame ends
  8.37 s into the 20.1 s run (`frames_over_100ms_at_s`), so the first 11 frames after Play took about **8.2 s**; about
  2.6 s at 10,000 and 0.9 s at 5,000 (5800X / 3080, `plan_factcheck.md` 1). Slice 0 records it as its own number.
- "render submit 103.45 ms" at 20,000 is not a per-frame cost: the slowest counted frame's render was 20.95 ms.
- "365 ticks in 20 s" at 20,000 includes about 8 s of Play start.
- At 1,000 pieces, update and UI are per loop (3,485 loops for 1,203 drawn frames), not per frame.
- **The 1,000 row is capped by vsync** (exactly 60.0 fps): it shows the cap, not headroom. Slice 0 reruns it with vsync
  off.

The GPU column is not reliable in a hidden window. The renderer pass measured 14.4 ms "GPU" for an empty scene, so the
figure includes waiting for the swap (reasoned). It still shows the GPU is not the limit: the CPU frame reached 192 ms
while the GPU frame stayed at 8-19 ms.

**Headless player.** Wall time per process, median of 3. Each headless tick also builds the render frame
(`Engine/Player/src/headless.cpp:249`).

| Pieces | per tick ms | state JSON bytes per line | on |
|---:|---:|---:|---|
| 1,000 | 2.04 | 202,234 | 5800X / - |
| 5,000 | 13.43 | 1,012,042 | 5800X / - |
| 10,000 | 25.03 | 2,022,970 | 5800X / - |
| 20,000 | **51.02** (16.7 is the 60 Hz budget) | 4,067,976 | 5800X / - |

**Editing, saving and loading.** These are MCP round trips on the hidden editor, median. "One editing frame" is
`editor_status`, which is one editor frame with nothing playing.

| Pieces | one editing frame ms | `entity_set` (one undo step) ms | `undo` ms | `scene_save` ms | `scene_open` ms | on |
|---:|---:|---:|---:|---:|---:|---|
| 1,000 | 11.7 | 12.2 | 15.9 | 33.2 | 36.5 | 5800X / 3080 |
| 5,000 | 59.2 | 63.1 | 83.5 | 163.1 | 186.5 | 5800X / 3080 |
| 10,000 | 121.3 | 130.6 | 169.0 | 328.9 | 381.4 | 5800X / 3080 |
| 20,000 | **263.4** | 274.5 | 366.4 | 691.9 | 810.9 | 5800X / 3080 |

A gizmo step cannot show faster than one editor frame. So today, at 20,000 pieces, a live step is seen about **260 ms**
after it happens (5800X / 3080, reasoned from the measured frame time).

**Scene files.** Saved by the engine, a scene is about **394 bytes per piece**, so 20,000 pieces make 7,888,106 bytes
(measured). The reader refused files over 64 MiB when this was measured (256 MiB since fix F3: `max_scene_file_bytes` in
`Scene.hpp`, the writer refusing the same) and scenes over 100,000 entities
(`Scene.hpp:283`).

**Not measured in the baseline:**
- 1080p: the windowed player would show a window.
- 200 different meshes and 500 agents: the placeholder has neither.
- A gizmo step at sizes other than 10,000: there is no harness for that without a build.
- Quick Open, MCP `scene_entities` paging and picking at 20,000 pieces, and the Asset Browser with about 200 models:
  **not measured** (1.4 rows 15-18 are reasoned). Slice 0 measures them on the hidden editor over MCP before slice 1a
  changes anything, and those numbers are the baseline for slice 1a's bounds.
- The phone: not connected.

### 1.2 How meshes reach Filament, and Filament's instancing (`renderer.md`)

**Today's path (read).** Every frame, the editor (`EditorSession.cpp:1301-1381`) and the player
(`player_game.cpp:258-310`) each:
1. take a full `Scene::snapshot()`;
2. build a `MeshBinding` per mesh entity (`frame_parts.cpp:25-134`);
3. validate it and copy it into the frame (`RenderSnapshot.cpp:78-192`);
4. run `DesktopRenderer::sync_objects` (`DesktopRenderer.cpp:892-967`): a `std::map` find, a parameter compare per
   part, and a `setTransform` per object.

Every step is linear in the number of mesh entities, every frame, whether anything moved or not.

What Filament receives:
- **one renderable per entity** and **one draw per mesh part**;
- **one `MaterialInstance` per part per entity** (`:917`). Measured: 20,001 material instances at 20,000 cubes;
- **no batching and no instancing for scene meshes.** Filament's automatic instancing is off (nothing calls
  `setAutomaticInstancingEnabled`). It would not help as things are: it only merges primitives that share a
  `MaterialInstance`.
- **Only horde crowds (Milestone 9) are instanced** (`DesktopRenderer.cpp:812-891`).

At 10,000 renderables or more, Filament reports that its OpenGL handle arena is full (measured). At 20,000 it also
reports its command arena at 86-111 % (measured). Both arena limits are Filament defaults
(`resources/filament/CMakeLists.txt:108-120`); we pass no `Engine::Config`.

**Pinned Filament (read).** `4e2df5e2` (`cmake/DependencyLock.cmake:12`). There is no `v1.80.0` tag in the checkout:
`git describe` gives `rc/1.80.0-cut-6-g4e2df5e24`, six commits on main after the 1.80.0 release cut. Our build turns
on only the OpenGL backend (`cmake/GameEngineSceneRenderer.cmake:21-23`); that is our setting, not a limit of the
pinned Filament. Its instancing:

| Way | Instances per renderable | Per-instance data | Source |
|---|---|---|---|
| `Builder::instances(n)` | **32,767**, silently clamped | none from Filament; the material reads `getInstanceIndex()` and fetches its own data (as `crowd.mat` does) | `RenderableManager.cpp:74, 488-489` |
| `Builder::instances(n, InstanceBuffer*)` | **64** (`CONFIG_MAX_INSTANCES`) | one local `mat4f` each | `EngineEnums.h:167-177`; `RenderableManager.cpp:494-495` |
| Automatic instancing | identical primitives sharing one `MaterialInstance` | none | `Engine.h:934-954` |

Further facts:
- **The count can change without a rebuild.** `setInstanceCount(instance, n)` (`RenderableManager.cpp:1196-1219`) draws
  only the first n instances, so visible instances packed first can be drawn alone.
- **One box per renderable for culling.** "All instances are culled using the same bounding box"
  (`RenderableManager.h:618-619`). One renderable for the whole district would always be drawn in full. Grouping by area
  (tiles) is what makes Filament's frustum culling useful.
- **No per-instance picking.** `View::pick` returns a renderable and a depth only. The editor already picks on the CPU
  (`EditorSession::pick`, `:1573-1582`), so instance picking is ours to write.
- **The instance count is per renderable, not per primitive** (`RenderableManager.h:950`,
  `setInstanceCount(Instance, size_t)`). Levels of detail stored as separate primitives of one renderable would all be
  drawn for every instance, so each level that is drawn needs its own renderable.

**Replacing or forking Filament** (a question in the research notes): not proposed. Nothing in this milestone needs a
change inside Filament: manual instancing, `setInstanceCount`, vertex-stage textures and the arena sizes (through
`Engine::Config` and CMake options) are all reachable from our side, and `resources` stays read-only (reasoned from the
read facts above).

### 1.3 Sampling a texture in the vertex stage (`renderer.md` 3)

**Yes on this PC; not proved on the phone.**

- **Read.** A material's samplers are visible to both stages whenever it has a vertex block
  (`libs/filamat/src/MaterialBuilder.cpp:652-677`). Feature levels 1 and 2 allow 16 vertex samplers
  (`DriverEnums.h:129-139`). Filament's per-renderable layout takes up to 3 of them (`DescriptorSets.cpp:93-95`), which
  leaves 13.
- **Measured, compile.** `docs/evidence/m12-audit/vertex_texture_proof/vertex_texture.mat` samples one texture with
  `textureLod` and another with `texelFetch` in `materialVertex`. The build's `matc.exe` compiles it for desktop
  (GLSL 4.10, exit 0) and for mobile (ESSL 3.00, exit 0). The printed vertex shaders contain the reads
  (`matc_proof.txt`).
- **Measured, run on this PC.** The engine already samples three textures in a vertex shader: `crowd.mat:30-50`. A
  headless capture of the horde arena at tick 1500 (`horde_arena_tick1500.png`) shows the 46 agents beyond the
  48-agent skinned budget drawn posed from their vertex animation texture.
- **Phone.** `crowd.filamat` is in all three APKs, and the phone loads them. But no crowd was ever drawn there, and
  drivers compile shaders on first draw. A phone proof needs the phone paired and either a pixel read-back device test or
  the horde arena played past 48 agents (slice 9).

### 1.4 Where cost grows with entity count (`scale_costs.md`)

**The brief's "32 ms per edit step at 10,000 entities" is stale.**
- It comes from `Tests/Editor/editor_ux_tests.cpp:843-866` (added 2026-10-30).
- Since `f06fbd7` (2026-11-06), moves, renames and component sets are committed in place and do not copy the scene.
- The same test today gives **3.5-5.3 ms** (5800X / -, measured twice, `scale_costs/live_drag_rerun_output.txt` and
  `baseline/live_drag_10000.txt`). Almost all of that is `dirty()`.

Still true:
- `dirty()` compares the whole scene.
- Create, delete, duplicate, reparent, replace, **undo, redo and Esc on a drag** still copy the whole scene.
- The Hierarchy draws every row.

Measured at 20,000 placed pieces (a name, a MESH with model and material refs, a static BODY, one box COLLIDER), all on
5800X / -:

| # | Site | Where | When it runs | at 20,000 |
|---|---|---|---|---|
| 1 | `dirty()`: snapshot plus compare | `EditorSession.cpp:424-430` | every new revision, so every drag frame | 21.9 ms |
| 2 | Whole-scene bus path (create, delete, duplicate, reparent, replace) | `CommandBus.cpp:221-344` | each batch | 126 ms (one create), 119 ms (one delete) |
| 3 | Undo and redo, even of one move | `CommandBus.cpp:432-466` | each | 78 ms |
| 4 | Esc on a drag | `CommandBus.cpp:181-204` | each | 76 ms |
| 5 | Bulk create in batches of 256 commands (`CommandBus.hpp:149`) | #2, N/256 times | an import | **4.97 s**, O(N²) |
| 6 | Load: read plus `ReplaceScene` | `Serialization.cpp:434-705` | each open | 349 + 147 ms |
| 7 | Save: write | `Serialization.cpp:297-432` | each save | 441 ms |
| 8 | `Scene::snapshot()`, about 30 callers | `Scene.cpp:364-375` | each call | 13.2 ms |
| 9 | Physics bridge: `sync_entry` calls `inspect` on every body | `scene_physics.cpp:767-769, 475` | every editor frame and every tick | 12.2 ms |
| 10 | Frame extract: snapshot + `scene_parts` + `extract_frame` | `frame_parts.cpp:25`, `RenderSnapshot.cpp:78` | every frame | 12.3 + 9.5 + 7.0 ms |
| 11 | Hierarchy: a snapshot per frame plus every row, with no clipper | `HierarchyPanel.cpp:258-310` | every frame | 13.2 + 7.3 ms |
| 12 | Viewport markers and horde guides: a snapshot each | `ViewportPanel.cpp:528-551`, `EditorSession.cpp:2019` | every frame | 13.2 ms each |
| 13 | Collider outlines, on by default | `ViewportPanel.cpp:510-526` | every frame | not measured (about 240,000 lines, reasoned) |
| 14 | Selection kept as a vector, with linear `contains` | `Selection.hpp:30, 38-45` | per lookup | 22 ms to select all |
| 15 | Quick Open: snapshot, items, rank, rows, no clipper | `WorkflowPanels.cpp:33-110` | every frame while open | over 20 ms (reasoned) |
| 16 | MCP `scene_entities`: a snapshot per page | `RemoteTools.cpp:605-626` | each page | about 15 ms a page (reasoned) |
| 17 | Picking | `EditorSession.cpp:707-723` | each click | O(N), small (reasoned) |
| 18 | Asset Browser | `AssetPanel.cpp:399-590` | every frame | grows with assets, not pieces (a few hundred rows) |

In a gizmo drag at 20,000 pieces, the parts that were timed (rows 1, 9, 10, 11) add up to **about 83.4 ms of CPU per
editor frame** (5800X / -). Rows 12's markers and horde guides (13.2 ms each) were not timed: each is one snapshot,
reasoned from row 8. With them the sum is about 110 ms. Both exclude the renderer's own per-object work. The whole
editing frame measured about 263 ms (1.1, 5800X / 3080).

Two other measured costs, both 5800X / -:
- **Static bodies cost on every tick.** A headless tick of a static 20,000-box district takes 54.9 ms in the
  scale-costs scene. About 12 ms of its 16 ms play tick is the physics bridge reading records, not Box3D stepping
  (row 9's 12.2 ms is the `play_bench`'s second `sync` call alone, on entities with MESH, BODY and COLLIDER; 1.5's
  16.74 ms is a different method on a different scene; neither was profiled further).
- **The state JSON** at 20,000 entities is 3.18 to 4.07 MB per line, because it lists every named entity
  (`headless.cpp:120-139`).

### 1.5 Box3D with thousands of static colliders (`physics_horde_axes.md` 1)

**Box3D itself copes (measured, 5800X / -).** The pinned version is `f36d061b` (`DependencyLock.cmake:6`), with one
worker thread (`physics_world.h:19`).

| Static box pieces | 1,000 | 20,000 |
|---|---:|---:|
| Create bodies and shapes | 2.45 ms | 57.5 ms |
| Box3D heap per piece | 1,617 B | 1,798 B |
| Step, nothing moving | 0.0002 ms | 0.0002 ms |
| Step, 100 crates awake | 0.053 ms | 0.063 ms |
| Ray, 50 m | 0.57 µs | 1.20 µs |
| Mover query (`b3World_CollideMover`, 1.8 m capsule) | 0.68 µs | 7.15 µs |
| Mover query (`b3World_CastMover`, 0.1 m) | 0.62 µs | 9.09 µs |

Static proxies are not rebuilt per step (`broad_phase.c:621-628`).

**The engine's bridge is the problem.** This is the same cause as 1.4 #9, measured another way: 16.74 ms per tick at
20,000 static colliders, a headless tick with colliders (29.22 ms) against without (12.48 ms)
(`physics_horde_axes.md:105-113`, 5800X / -). 1.4 #9's 12.2 ms is the `sync_entry` call alone in another scene. Load
adds 425 ms, of which Box3D's creation is 58 ms (5800X / -).

**Mesh and hull colliders (read and measured, 5800X / -):**
- **Nothing is cooked at import.** Triangles are read at sync time. Mesh colliders share one built Box3D mesh per model
  and local pose (`physics_world.cpp:317-347`), built at Play start and also in the editor's edit-mode physics world.
- **Build cost per model.** `b3CreateMesh` takes 3.3 ms for 4,800 triangles and 34 ms for 49,152. So about 200 models
  of 5,000 triangles each would cost about 0.7 s and 40 MB at every Play start (reasoned).
- **Mesh shapes are slow to query.** With 20,000 mesh pieces (4,800 triangles each), `b3World_CollideMover` takes
  58.45 µs, against 7.15 µs for boxes; `b3World_CastMover` takes 25.11 µs against 9.09 µs.
- **Hulls are not shared.** Each hull collider runs quickhull itself (`physics_world.cpp:802-818`): 52 ms (24 points)
  to 393 ms (486 points) for 20,000. Box3D then de-duplicates the results by content.
- **Destroying mesh bodies is quadratic.** `release_unused_meshes` (`physics_world.cpp:305-315, 585-597`) takes
  **537 ms** for 20,000 mesh bodies destroyed one by one.

### 1.6 How horde agents find their way today (`physics_horde_axes.md` 2)

Read from the code:
- **The level.** `parse_horde` (`game.cpp:866-899`) builds it once at Play start.
  - Walls are the ground footprints of **box colliders only** (`footprints`, `:833-863`; other shapes skipped at
    `:843`), on entities without a dynamic body.
  - The level's bounds are the union of box footprints plus 1 m. With no box collider at all, they fall back to a
    60 m x 60 m square (`:891-893`).
  - **Mesh or hull pieces are not seen.** The horde would walk through such buildings.
- **The grid.** Cells are 0.5 m (`horde.h:83`). `set_level` tests every wall against every cell (`horde.cpp:63-87`).
- **The field.** A full-grid Dijkstra toward the nearest target (`:134-183`), rebuilt **every 0.2 s** whether or not a
  target moved (`horde.h:84`).
- **Agents.** Each heads for its lowest neighbouring cell. A 1 m spatial hash pushes overlapping agents apart by
  position; there is no velocity-based avoidance. Walls are resolved per axis.
- **Determinism.** One thread, a seeded xorshift, ties broken by index. The cap is 4,096 agents (`horde.h:88`).

Also read: walls are only footprints that span 0.4 to 2.0 m in height (`game.cpp:888`), and nothing is built at all
without a `horde_spawner` (`:873-875`).

Measured on 5800X / - in a 300 m street grid (604 x 604 cells), with walls made as `parse_horde` makes them:

| Case | target | build the level | one field rebuild | step mean | worst step |
|---|---|---:|---:|---:|---:|
| 20,000 walls, 500 agents | centre | **2,466 ms** | 10.0 ms | 0.94 ms | 12.3 ms |
| 20,000 walls, 500 agents | far corner | 2,461 ms | 8.3 ms | 0.80 ms | 11.2 ms |
| 20,000 walls, 4,096 agents | far corner | 2,464 ms | 10.5 ms | 1.32 ms | 12.0 ms |
| No walls, 500 agents | centre | 0.5 ms | 24.5 ms | 2.10 ms | 31.2 ms |

- **Per agent, the cost is already flat:** about 0.15 µs per agent per step, from the two far-corner rows:
  (1.32 - 0.80) ms / 3,596 agents (5800X / -).
- **The problems:**
  - the level build (2.5 s at 20,000 walls, 5800X / -);
  - the full-grid rebuild spike every 0.2 s (8-25 ms on 5800X / -, longer than a 16.7 ms frame on open ground);
  - walls and bounds come from box colliders only;
  - avoidance by push alone: of 2,000 agents, 4 were stalled after 60 s (chasing, slower than 0.15 m/s and more than
    5 m from the target, as `horde_bench.cpp:88` counts them; that they were stuck in the crowd is an interpretation).

### 1.7 Axes, handedness and units against Houdini (`physics_horde_axes.md` 3)

Read from the code, and checked numerically by `euler_check.py`:

| | Engine | Source |
|---|---|---|
| Up | +Y; gravity (0, -9.81, 0) | `physics_world.h:14`, `character_mover.h:7` |
| Handedness | right-handed (`glm::perspectiveRH_NO`), cameras look down -Z | `RenderSnapshot.cpp:100-104`, `horde.h:138` |
| Units | metres, seconds, kilograms | `horde.h:45`, `types.h:214` |
| Rotation | quaternion stored x y z w | `Scene.hpp:23-26` |
| Local matrix | T*R*S, column vectors | `Scene.cpp:272-281` |
| Euler XYZ (Details panel, Lua, MCP) | R = Rz*Ry*Rx | glm `type_quat.inl:207-216`, `InspectorPanel.cpp:27-31` |
| Model import | glTF node transforms baked in; no axis conversion | `gltf_importer.cpp:566, 657` |
| Mirrored scale | allowed on transforms; refused on mesh colliders | `Scene.cpp:259`, `scene_physics.cpp:189-191` |

Houdini's defaults are Y up, right-handed, metres, `orient` as x y z w, and scale-rotate-translate (from memory).
**No conversion is needed** if that is right. Because quaternion order and pivots decide whether every import is right,
slice 5 does not rely on memory: it needs a real Houdini export sample from the user (or the user's written
confirmation of these conventions), and a test imports a placement with a known 90° rotation about Y and checks the
world matrix.

The placement format must still:
- state its unit, because a scene set up in centimetres for Unreal is 100 times too large;
- carry quaternions only;
- expect pivots folded into positions by the exporter;
- refuse a mirrored scale on pieces with mesh collision.

Unreal's axes (Z up, left-handed, centimetres) must not leak in.

### 1.8 What the audit says about the targets

- **20,000 pieces at 60 fps at 1080p on this PC: reachable by reasoning, not shown.**
  - Today it is 5.2 fps at 1221x742, and the CPU is the limit (1.1, 5800X / 3080).
  - After slice 1 removes whole-scene copies from the frame, and slice 2 takes pieces out of the per-entity paths, a
    district becomes a few hundred entities plus instance data.
  - **How many renderables that makes is not "a few thousand" by default.** Counted on the generated 20,000-piece
    district (seed 1, `docs/evidence/m12-audit/renderable_count/`, measured): with 32 m tiles there are **11,591**
    (kind, tile) pairs, at most 11 and on average 1.7 instances each; with three levels of detail that could be about
    34,800 renderables, more than the 10,000 at which Filament's handle arena was already full (1.2), and 20,000 draws
    cost 103 ms of submit in a frame that included Play start (1.1). With 64 m tiles there are 4,875 pairs. So tiles are
    sized per set by instance count, not fixed at 32 m (2.1), and the count is printed and bounded (criterion 7).
  - 500 agents cost about 1 ms a tick to simulate (1.6, 5800X / -). M9 drew 952 crowd agents at 2.8 ms CPU and 4.5 ms
    GPU (`MILESTONE_9_REPORT.md:36`, 5800X / 3080, measured with the editor window minimized).
  - What is not known is the GPU cost of the real art (200 meshes of unknown triangle counts), with three shadow
    cascades redrawing every caster. That is what slice 3 (levels of detail) and the checkpoint after it are for.
  - I am not lowering this target.
- **"One live gizmo step under 4 ms": reachable as the brief words it, but a frame target is also needed.**
  - The bus step is already **0.0023 ms** at 20,000 (measured, 5800X / -). **Today's step at 20,000**
    (`update_drag` + `dirty()`) is about **21.9 ms**, almost all `dirty()` (1.4 row 1, 5800X / -). With `dirty()` made
    incremental, the step should be well under 4 ms at 20,000 (reasoned).
  - But the user only sees the step when the editor draws its next frame, which takes 263 ms today at 20,000
    (5800X / 3080).
  - So the plan keeps the 4 ms step target as written, and **proposes a second target** for the editor's frame during a
    drag (decision 8). That is a new target, not a lowered one.
- **1080p cannot be measured today without showing a window.**
  - The editor's hidden viewport is 1221x742, and the windowed player shows its window.
  - Slice 0 adds a hidden 1920x1080 perf run to the player (decision 9).
- **What "60 frames a second" means is a reading, not the brief's words.** A mean of 60 fps can hide many frames over
  16.7 ms. Decision 10 puts the reading to the user (recommended: p95 frame time at or under 16.7 ms and mean at or
  over 60 fps).
- **If the target is missed** at the checkpoint after slice 3, or after slice 6 with the horde on its new path, the
  plan does not lower it quietly: the miss is reported with its numbers and another target is proposed to the user
  (brief: "say so in the plan and propose another").
- **The phone:** see 1.9.

### 1.9 The phone

**Deviation from the brief.** The brief asks for the district to be measured on the phone and a budget proposed in this
plan. **Neither was measured:** the phone was not paired during the audit. The district cannot be measured there without
an engine change either (a `district_apk` target in `Engine/Android/CMakeLists.txt`, slice 9). So the budget options
below are reasoned, and the user is asked (section 7, "What needs you") to pair the phone **before approving**, so
that the existing APKs (`physics_shooter_apk`, `third_person_apk`, `dead_signal_apk`; no code change) can be played on
it and their Play frame rate, the chip (`getprop ro.soc.model`) and the CPU cores recorded as a reference. The district
itself is measured in slice 9.

What is known:
- **Milestone 11:** all three games drew their title screens at 59.8-59.9 fps on the phone (Adreno 611) at 1640x720.
  Play frame rate was never recorded.
- **No horde has been drawn in a game on the phone.** On the phone, `horde_tests` passed 8/8 and `gameplay_tests` 71/71,
  horde-arena cases included (`docs/evidence/m11-phone/device_tests.txt:86, 88`), so the simulation runs there. What
  has never run is a horde drawn in a game: Milestone 9 deferred it, and the "Left for later" list of
  `MILESTONE_11_PLAN.md` (section 9) still has it.
- **Vertex-texture crowds are not proved there either** (1.3).
- **The chip is not known.** The evidence names the GPU only (Adreno 611). Which chip and CPU cores carry it is read from
  the phone once paired; the CPU estimate below is from memory and may be wrong in either direction.

**Budget options** (reasoned, provisional; decision 6, the user chooses after it is measured), all at the phone's own
1640x720, on phone (Adreno 611), with one shadow cascade of 1024, the coarsest level of detail one step earlier, and
16 skinned agents instead of 48:

| Option | Pieces (same 200 meshes) | Agents | Frame rate |
|---|---:|---:|---:|
| A, safe | 3,000 | 100 | 30 fps |
| **B, recommended provisional** | **6,000** | **150** | **30 fps** |
| C, smooth | 3,000 | 100 | 60 fps |

The reasoning:
- **CPU.** Today's PC runs 5,000 entity pieces at 28.5 fps, CPU-bound (5800X / 3080, 1221x742). After slices 1-2 the
  per-piece CPU cost is mostly gone, and what is left grows with tiles in view.
- **Phone CPU.** Its big cores are taken as roughly a quarter to a fifth of a 5800X core for single-threaded work (from
  memory, not measured; the chip is unknown, see above).
- **Phone GPU.** It has far less fill rate and bandwidth than the RTX 3080 (roughly a twentieth, from memory).
  Thirty frames a second leaves twice the frame time for both; option C halves it again.
- **Agents.** The horde costs about 0.15 µs per agent on 5800X / -, so 150 agents are small even at a fifth of the speed.
  The budget is drawing them: skinned agents are the expensive ones.

**How it will be measured** (slice 9):
- a `district_apk` packs a generated district at 2,000, 6,000, 10,000 and 20,000 pieces with a horde;
- the APK starts a fixed camera tour that needs no touch, because the phone refuses adb input
  (`phone_checks.txt:14`);
- the Android host's existing 10-second fps line in logcat (`android_main.cpp:333-338`) gives the frame rate, and a new
  line adds update, build and render milliseconds, as Dead Signal's line does;
- the user taps to install. The results go in `docs/evidence/m12-phone/`, and the budget is then put to the user.

## 2. Design

### 2.1 Instance sets (slice 2; decision 1)

**Recommended: an `INSTANCES` component on an entity that also has a `MESH`.**
- The entity's `MESH` (built-in shape or model, colour or material, material slots) is drawn at every placement in the
  set, instead of once at the entity.
- Placements are relative to the entity's transform. One set holds one mesh.
- An imported district is one parent entity ("District: <file>") with one child set per mesh: about 200 entities, not
  20,000.

In the `.scene` file, a new record plus one line per instance:

```
INSTANCES <id> <collide none|box|hull|mesh> <shadows 0|1> <count>
I <px py pz> <qx qy qz qw> <sx sy sz>                  count lines, written at full precision like ENTITY
```

- **Limits:** 65,536 instances per set and 200,000 per scene. A scene stays under the scene file limit (64 MiB when
  this was written, 256 MiB since fix F3) at about 200 bytes per instance line (reasoned).
- **Checks:** the reader checks the count, quaternions whose squared norm is within 1e-6 of 1 (as `ENTITY`,
  `Scene.cpp:255-258`), and positive scale when `collide mesh` is set.
- **How it is counted.** `INSTANCES` counts as **one** record in the `COMPONENTS` count; its `I` lines are part of that
  record and are not counted. So the reader's limit on records (`Serialization.cpp:472-479`, components per entity
  times entities) is not reached by instance lines, and the new reader's per-entity cap rises by one (at most one
  `INSTANCES` per entity).
- **No `INSTANCES` record, no change.** A scene without one is written byte for byte as before, with the version kept at
  8 (decision 2). An older engine refuses a file that has one, naming the record (`Serialization.cpp:495-497`,
  "Unsupported component kind 'INSTANCES'"). That holds only because the `I` lines are not counted: if they were, an
  older reader would first refuse with "Too many component records", without the name.
- **Instance identity.** An instance is addressed by its index in the set; the `I` lines carry no id. The rules:
  - `RemoveInstances` compacts the set: each later index moves down by the number of removed indices before it.
    `AddInstances` appends. `SetInstanceTransforms` never moves an index.
  - The editor's selection and hide state (view state in `*.scene.editor`) are remapped by every command that moves
    indices, inside the same step, and by its undo and redo.
  - Each set has an `instance_revision` that changes when indices move. MCP `instances_get` returns it, and
    `instances_set` refuses a call made with a stale revision, so a client's cached indices never land on other
    instances.
  - `editor_instances_tests` and `remote_tests` cover remove, undo, redo, hide and a stale MCP call.

Commands (`Engine/Commands`) go through the in-place path, so undo stores only the instances that changed:
- `AddInstances{set, transforms}`, `RemoveInstances{set, indices}` and `SetInstanceTransforms{set, indices,
  transforms}`;
- `SetComponent` for the set's own fields.

A whole import is one transaction (2.5).

In the editor:
- **Pick.** A CPU ray against each set's tile boxes, then the instance boxes in hit tiles.
- **Select.** Clicking an instance selects it as `(entity, instance index)` (the selection gains an optional instance
  part). Details shows its transform, and the gizmo moves it through `SetInstanceTransforms`.
- **Delete, duplicate and Alt-drag** work on instances inside their set.
- **Hide.** Hiding is view state, as hiding an entity is (`*.scene.editor`), keyed by set and index, and remapped as
  above.
- **Hierarchy.** The set shows as one row ("Building_07: 412 instances"). It never lists instances.
- **Convert.** "Break out to entity" and "Gather into set" convert between the two forms (cut list 2).

Elsewhere:
- **MCP.** `entity_get` returns a set's count and bounds. New `instances_get` (paged) and `instances_set` tools edit
  placements. Each call is one undo step.
- **Packs.** Nothing new. The scene is cooked as now, and the `MESH`'s model and material refs are followed as now.
- **Headless JSON and Lua.** Instances are not entities, so they are not listed. Old scenes give the same JSON. No Lua
  binding changes in this milestone.

Renderer (`Engine/Renderer`):
- **Tiles, sized per set by instance count.** A fixed 32 m grid gives 11,591 (set, tile) pairs on the generated
  district with an average of 1.7 instances each (1.8, measured with kinds standing in for meshes), which is no
  instancing at all. So:
  - a set is split on the ground only as far as each tile keeps at least 64 instances (a set of fewer than 128 is one
    tile);
  - a tile never holds more than 32,767 instances (`instances(n)` clamps silently above that, 1.2): a denser tile is
    split, so a 65,536-instance set is at least two tiles;
  - each (set, tile, level of detail **in use**) is one Filament renderable, with a tight tile box. Levels cannot share
    one renderable: the instance count is per renderable (1.2);
  - culling inside a tile is per instance on the CPU: the visible instances of a tile are packed first and
    `setInstanceCount` draws only them, so a large tile box does not mean drawing everything in it;
  - **renderable budget: at most 4,000** at 20,000 pieces from 200 meshes (reasoned: under half of the 10,000 at which
    the handle arena was full). The generator prints the expected count for its district, the renderer reports the
    live count and draws in the perf log, and criterion 7 records both on the tour.
- **Material.** A new `pbr_instanced` material (opaque, masked and transparent variants from `pbr.mat`, compiled for
  desktop and mobile) reads each instance's matrix from an RGBA32F texture by `getInstanceIndex()`, as `crowd.mat`
  does.
- **One `MaterialInstance` per (set, part).**
- **As built (slice 2b, section 11):** each tile is **two** renderables, one for the camera and one for shadow maps, so a
  `MaterialInstance` is per part and renderable, and with levels of detail a tile takes two a level in use.
- **When the texture is written.** Only when placements change, or when the levels chosen change. Visible instances of
  a tile are packed first, and `setInstanceCount` draws only them.
- **Frame cost.** `scene_parts` and `extract_frame` hand a set over as one binding with a revision number. They do not
  hand over 20,000 objects.

### 2.2 Large scenes (slice 1)

This follows the order `scale_costs.md` recommends, least risky first:
1. **`dirty()` per changed entity.**
   - A saved copy is kept per entity on its first change after a save, with a count of entities that differ.
   - `dirty()` becomes O(1), and each change costs O(changed). It stays content-based: moving something back, or undoing
     to the saved state, reads clean.
2. **Reads without snapshots.**
   - `Scene::for_each` and narrow queries (`ids`, `children_of`, `find_by_name`, `with<Component>`).
   - Per-frame lists cached per `structure_revision()`: hierarchy rows, markers, horde guides, the frame's mesh bindings,
     and Quick Open items.
   - `ImGuiListClipper` for the Hierarchy (measured 0.038 ms at any size against 7.3 ms, 5800X / -), Quick Open and the
     Asset Browser's list.
   - A hash set beside `SelectionSet`'s ordered vector.
   - `reconcile` checks existence, not full records.
   - MCP `scene_entities` skips to its cursor without copying records. Its cursor keeps today's meaning, so the contract
     does not change.
   - Lua `find` and `children` use an index.
   - Collider outlines over 2,000 colliders are drawn only for the selection and within 50 m of the camera.
3. **Physics sync per changed entry.**
   - `sync_entry` uses `parent_of` instead of `inspect`.
   - Static entries are checked only when the scene reports that their world transform changed.
   - `release_unused_meshes` counts users per mesh (this is shared with slice 4).
   - `TransformHistory` records only what the tick's commits touched.
4. **An incremental structural commit** for create, delete, duplicate, reparent, undo, redo and abort.
   - `Scene::commit_structure(added, removed, changed)` stages and checks only what a batch touches.
   - Undo, redo and abort replay `History::deltas` through it.
   - A bulk `CreateEntities` command, or a cap above 256 for one batch, makes an import a single O(N log N) commit.
   - The open transaction's deltas are indexed by id.
   - `ReplaceScene` stays a whole-scene commit.
   - The whole-scene path is kept as the reference behind a test switch.
5. **Faster read and write** (cut list 6).
   - The file is read once and parsed from a `string_view` with `from_chars`, with the same tokens, checks and error
     texts.
   - Numbers are written with `to_chars` at 17 significant digits, only after a test proves the bytes equal the
     `iostream` writer's for every `.scene` in the repository. "Equal" means equal to what the old writer outputs,
     not to the files as committed: the writer prints doubles at 17 significant digits (`Serialization.cpp:303-304`),
     while the generators write Python `repr` (`Samples/PhysicsShooter/tools/generate_project.py:30`), so
     `physics_shooter.scene`'s 99 tokens of `0.65` are written back as `0.65000000000000002` (computed). The references
     are the old writer's outputs, made with the `7469abc` binaries in slice 0 and stored in `m12-baseline/`.

Undo keeps its shape (`History{name, deltas}`, one step per transaction). Transactions keep `begin`, `end` and `abort`.
Saves keep ID order and values.

### 2.3 Levels of detail (slice 3; decision 3)

- **Where levels are made.** The model importer makes them (`Engine/Assets/src/gltf_importer.cpp`), as extra index
  ranges in the same vertex buffers, so no new vertex data is added.
- **Settings, opt-in.** In `.meta`: `lod.count` (**default 1**, no levels), `lod.ratio` (default 0.5) and `lod.error`
  (default 0.01). Levels are made only for models whose `.meta` asks for them: the district generator writes
  `lod.count 3` for its models, and the placement import (2.5) can set it for the meshes it names. The shooter, Third
  Person and Dead Signal models are unchanged: **no existing `.meta` is rewritten and no capture reference is
  re-recorded**, and their phone load time does not grow.
- **The simplifier.** `meshopt_simplify` with locked borders, from meshoptimizer 0.18 (decision 3).
- **When.** Packs hold source models: the cook copies the model as it is (`cook.cpp:212-216`), and it is imported on
  first use by `AssetDatabase::load_mesh` (`asset_database.cpp:511-515`, reached through `game_content.cpp:83`). So
  levels are made at load, on the phone too. The load cost is measured in slice 3. A cooked mesh cache is out of scope.
- **Switching.** The renderer picks a level per instance by projected screen height: thresholds per level, 10 %
  hysteresis, and a per-platform bias. Shadow casters use the same level or a coarser one.
- **Drawing only.** Ticks, collision, the headless state and replays read no level. Tests prove the JSON is identical
  with levels on and off.

### 2.4 Collision for placed pieces (slice 4)

- **One static Box3D body per (set, tile),** with one shape per instance. The world scale is baked into each shape, as
  `build` does for entities now.
- **The set's `collide` field picks the shape:**
  - `box`: the model's bounds, turned and scaled. This is the default for imports (cheap and exact enough for
    buildings).
  - `hull`: built once per (model, scale) and cached. Box3D then shares the result.
  - `mesh`: one Box3D mesh per model, as now, with mirrored scale refused.
  - `none`.
- **Changes are cheap.** A change to one instance rebuilds only its tile's body. Static tiles are never visited by the
  per-tick sync (2.2 item 3).
- **The horde reads the same shapes** for its walls and bounds (2.6), so there is one source of truth for what blocks.
- Entity colliders work as now. Mesh and hull colliders on entities gain the hull cache and the per-mesh user count.

### 2.5 Placement import (slice 5; decision 5)

A plain text file `.placements` (UTF-8, LF or CRLF, `#` comments), easy to write from a Houdini Python SOP:

```
ENGINE_PLACEMENTS 1
unit m                                                   # m or cm; cm multiplies positions by 0.01
mesh b01  "Meshes/Buildings/b01.glb" collide box         # name, model path under Assets/, collide box|hull|mesh|none
mesh lamp "Meshes/Street/lamp.glb"   collide hull
# place <mesh name> <px py pz> <qx qy qz qw> <sx sy sz>    Y up, right-handed, quaternion x y z w
place b01  12.5 0 -40.25   0 0.7071068 0 0.7071068   1 1 1
place lamp 18 0 -33        0 0 0 1                   1 1 1
```

- **What is checked.** Every line, before anything changes:
  - a known keyword and the right number of tokens;
  - a known mesh name, and a mesh path that exists in the project's asset database (by path; ids from the `.meta`);
  - finite numbers;
  - quaternions within 1e-4 of unit length, normalized on import;
  - positive scale for `collide mesh`;
  - limits of 1,024 meshes, 200,000 placements and the scene file limit (`max_scene_file_bytes`, 256 MiB since fix F3).
- **A bad line** is refused with its line number and reason ("line 1207: scale must be positive for collide mesh"), and
  the scene does not change.
- **What an import makes.** One transaction, so **one undo step** named "Import Placements <file>". It creates a parent
  entity and one instance set per mesh, or, with "as entities", one entity per placement (for small files and tests).
- **Three ways in, all through the same `EditorSession` function:**
  - **Editor:** File > Import Placements.
  - **MCP:** `placements_import {path, parent?, as_entities?}`.
  - **Command line:** `engine_editor --project <p> --scene <s> --import-placements <file> [--save]`, which runs with no
    window, like `--package`.
- **For the exporter.** `docs/HOUDINI_EXPORT.md` gives a short guide and a sample Python SOP.

### 2.6 Horde navigation (slice 6; decision 4)

**Recommended: flow-field tiles with ORCA avoidance, opt-in per scene,** so that the horde arena and every existing
scene keep today's code path and their JSON byte for byte.

- **Opt-in.** A new `horde_navigation` behavior on one entity turns it on and holds its settings:
  `BEHAVIOR <id> horde_navigation 3 tile 16 cell 0.5 avoidance 1`. Without it, `parse_horde` runs exactly as now.
- **The level.**
  - Footprints come from every non-dynamic collider (box, hull and mesh shapes on entities, and instance sets), using
    the shapes of slice 4.
  - A turned box is rasterized as a turned rectangle over only the cells it covers, O(covered cells).
  - The bounds are the district's footprint union, or the `horde_navigation` entity's own `area_x` / `area_z`.
  - Target: under 200 ms for 20,000 pieces, against 2,466 ms today (5800X / -).
  - Target for the field: no navigation step over 2 ms (5800X / -), against 12.3 ms today with walls and 31.2 ms on open
    ground.
- **The field.**
  - Tiles of 16 x 16 cells (8 m), with portals on tile edges. A 300 m district is about 38 x 38 tiles.
  - A tile-level search toward each target runs only when a target changes tile.
  - Cell fields are built only for tiles that hold agents, and cached until the portal path changes.
  - Rebuilds are spread across ticks with a fixed per-tick budget, so there is no 0.2 s spike.
- **Avoidance.** ORCA (van den Berg et al.) over the existing 1 m hash, with at most 10 neighbours, using only
  arithmetic and `sqrt`. Today's push stays as the fallback, and it is the cut-list version (cut list 3).
- **Determinism.**
  - Fixed iteration order (tiles by index, agents by index) and fixed tie-breaks.
  - No `std::unordered_map` iteration.
  - No threads.
  - The same floating-point flags as `Engine/Horde` today (contraction off on clang).
  - Checked by running twice and comparing the JSON, and by the fuzzer's replays.

### 2.7 Input fuzzing (slice 7)

`tools/fuzz/fuzz_headless.py` (Python, run with `-I`):
- **What it writes.** From a seed, it writes a random but valid `--input` file using the project's own actions and axes
  (read from `Game.project`, or the shooter's fixed set). It holds, presses, looks and moves axes in bursts.
- **What it runs.** `engine_player --headless <project> --ticks T --input <file> --state <json> --state-every 30`.
- **A run is flagged when** (fields as the headless state writes them, `Engine/Player/src/headless.cpp:205-219`):
  - the exit code is not 0, or stderr has text;
  - `script_error_count` is above 0;
  - `issue_count` is above 0 (`headless.cpp:211`), or `content_problems` is not empty;
  - `physics_error` is not empty (`headless.cpp:219`): this is the physics error the brief names;
  - a `null` appears where a number is expected: the JSON writer turns a non-finite number into `null`
    (`Engine/Remote/src/json_writer.cpp:49`), so a non-finite value never shows as a number;
  - the player's world position leaves the level's bounds, or falls below the ground. The bounds are not guessed: the
    district generator writes its district rectangle into the project (`tools/district/district.json`, slice 0), and
    with a `horde_navigation` entity its `area_x` / `area_z` are used;
  - with a horde: an agent's position is inside a wall cell, or an agent has not moved for 10 s while it had a path.
    **Both** checks need agent positions, which the state does not have today (it has `horde`, `horde_alive`,
    `horde_kills` and counters only, `headless.cpp:54-56, 66`). They need a small, opt-in `--state-horde` addition,
    off by default so today's JSON is unchanged.
- **What a failure keeps.** Its input file and seed, under `fuzz_out/<seed>/`. The tool replays each failure once to
  prove it repeats exactly.
- **On the generated district**, it runs at least 200 seeds of 3,600 ticks. What it found goes in the report.
- **CTest.** A short case, `fuzz_tests.district_smoke` (5 seeds of 600 ticks, label `fuzz`), keeps the tool working.
  This makes Python a **new test-time requirement**: no existing test calls Python (`Tests/CMakeLists.txt`,
  `cmake/GameEngineTesting.cmake`). The case is registered through `find_package(Python3 COMPONENTS Interpreter)`;
  without Python it is not registered and CMake prints that it was skipped, so a machine without Python still builds
  and passes. It is marked `RUN_SERIAL`.

### 2.8 Occlusion culling (slice 8, optional; decision 7)

This is done only if the criterion of decision 7 holds after slices 2 and 3.
- A 256x128 software depth buffer is filled each frame from the boxes of the nearest large occluders (building
  instances flagged by size).
- Each tile box is tested, then each instance box in the tiles that pass, before packing and `setInstanceCount`.
- It runs on the CPU only, so it is the same code on both platforms.

## 3. Slices

**Changed on 2026-12-26:** the user postponed slices 5 (placement import) and 7 (input fuzzing) until after this milestone, and
the checkpoint decided against slice 8 on the PC (section 11).

Each slice is one commit on `milestone-12` (slices 1 and 2 are split into lettered commits). Each is built in
`build-m8-windows-msvc-release` with no warnings, with its tests and the full suite passing, and with section 11 of this
plan updated. The rules in section 5 are checked by every slice.

| # | Slice | Main files | New or extended tests | Evidence | Done when |
|---|---|---|---|---|---|
| 0 | **Measuring.** Generator committed and extended (`--mode entities\|instances`, `--horde N`, `--models <folder>` for 200 generated box-and-gable models with materials, a fixed camera tour, the kerbside lane clamp, `district.json` with the district rectangle, the expected renderable count printed); a hidden 1920x1080 perf run for the player (`--perf-run` with `--hidden`); a split of `EditorSession::frame` time and the Play-start time in the perf log; the reference JSON of the three games and the old writer's output of every repo `.scene` at `7469abc` recorded; Quick Open, `scene_entities`, picking and the Asset Browser timed before slice 1a | `tools/district/`, `Engine/Player/src/main.cpp`, `run_logs.cpp`, `EditorSession.cpp` | `editor_ux_tests.live_drag_cost_on_twenty_thousand_pieces` (new, prints only; the 10,000 case unchanged); `player_tests` for the hidden perf run | `m12-baseline/` | Entity-form baseline at 1080p for 1,000-20,000 pieces on 5800X / 3080, with vsync off (the 1,000 row uncapped); Play-start time recorded |
| 1a | `dirty()` per entity; snapshot-free reads, caches, clippers, selection hash set, outline limit | `Engine/Scene`, `Engine/Editor/src/*`, `Selection.hpp`, `RemoteTools.cpp`, `script_world.cpp` | `editor_ux_tests` (dirty after edit, undo to saved, save, load), hierarchy `RowAt.<n>` order, selection change counts, `remote_tests` paging unchanged | `m12-scale/` | At 20,000 entities, all 5800X / -: edit step asserted < 4 ms; Hierarchy draw ≤ 1 ms; Quick Open frame ≤ 2 ms; one MCP `scene_entities` page ≤ 2 ms; one pick ≤ 2 ms; every existing test passes |
| 1b | Physics sync per changed entry; `TransformHistory` per touched entity; per-mesh user count | `scene_physics.cpp`, `physics_world.cpp`, `transform_history.cpp` | `physics_scene_tests` (moved parent, reparent, scale marks entries), interpolation tests unchanged | `m12-scale/` | Headless JSON of the three games identical; static 20,000-box tick < 2 ms of physics (5800X / -; criterion 10) |
| 1c | Incremental structural commit, undo, redo, abort; bulk create; indexed merge | `CommandBus.cpp/.hpp`, `Scene.cpp` | `CoreTests.cpp` `in_place_matches_whole_scene` extended to every structural command, undo, redo, abort and mixed batches (same errors, operation index, receipts, revisions, world matrices to the bit) | `m12-scale/` | At 20,000 entities, all 5800X / -: import one step under 1 s; undo or redo of one move under 2 ms; one create, delete, duplicate, reparent and Esc on a drag each under 2 ms (today 76-126 ms) |
| 1d | Faster read and write (cut list 6) | `Serialization.cpp` | old-vs-new writer bytes over every `.scene` in the repo; every reader refusal kept | `m12-scale/` | Open and save at 20,000 within criterion 10 |
| 2a | Instance sets: component, record, commands, MCP tools | `Scene.hpp`, `Serialization.cpp`, `Engine/Commands`, `RemoteTools.cpp`, `docs/lua/` unchanged | `engine_core_tests` (round trip, limits, refusals, old scenes byte-identical), command undo of add, remove, set; `remote_tests`, `editor_remote_tests` | `m12-instances/` | Round trip and undo exact |
| 2b | Instanced tiles in the renderer; `pbr_instanced` | `DesktopRenderer.cpp`, `materials/pbr_instanced.mat`, `cmake/GameEngineSceneRenderer.cmake`, `frame_parts.cpp`, `RenderSnapshot.cpp` | `engine_renderer_tests` (hidden capture: instance set equals the same pieces as entities, pixel compare), `play_parity_tests` | `m12-instances/` | 20,000 pieces drawn with no Filament arena warning and at most 4,000 renderables; the instance-form baseline at 1080p for 1,000-20,000 pieces recorded (5800X / 3080) |
| 2c | Editor: pick, select, move, duplicate, delete, hide instances | `EditorSession.cpp`, `ViewportPanel.cpp`, `HierarchyPanel.cpp`, `InspectorPanel.cpp` | `editor_instances_tests` (new, headless) | `m12-instances/` | Each action one undo step |
| 3 | Levels of detail: meshoptimizer target, importer levels, renderer switching | `cmake/GameEngineDependencies.cmake`, `gltf_importer.cpp`, `importers.cpp` (`.meta`), `DesktopRenderer.cpp` | `asset_tests` (levels made, deterministic, error bound), `engine_renderer_tests` (level chosen by size, hysteresis), `headless_tests` (JSON identical with levels on and off) | `m12-lod/` | Triangles drawn on the tour drop at least 3 times (5800X / 3080); no visible pop: hidden captures one frame before and after each level switch at a threshold differ by a mean of at most 2/255 per channel, with at most 0.5 % of pixels differing by more than 16/255 |
| — | **Checkpoint, drawing only**: measure 20,000 pieces from 200 meshes at 1080p on the tour, no horde (the horde is still on today's path, 1.6, and slice 4's tile bodies do not exist yet); decide slice 8 by decision 7's criterion | — | — | `m12-checkpoint/` | Numbers recorded (5800X / 3080) and the go or no-go stated; if the drawing alone misses decision 10's target, that is reported and another target proposed |
| 4 | Collision for instance sets; hull cache | `scene_physics.cpp`, `physics_world.cpp` | `physics_scene_tests` (tile bodies, one-instance change, `collide` kinds), `character_mover_tests` (blocked by an instance), `gameplay_tests` (player stopped) | `m12-collision/` | The player cannot walk into a building on the district; Play start at 20,000 < 300 ms (5800X / -; criterion 10) |
| 5 | **Postponed.** Placement import: parser, editor command, MCP tool, CLI switch, Houdini guide | `Engine/Assets/src/placements.cpp` (new), `EditorSession.cpp`, `RemoteTools.cpp`, `Main.cpp`, `EditorCommands.cpp`, `docs/HOUDINI_EXPORT.md` | `asset_tests` (every refusal with its line), `editor_import_tests` (new: one undo step, scene unchanged on a bad line), `remote_tests`, a CLI case with no window | `m12-import/` | 20,000 placements in one undo step under 1 s (5800X / -); a placement with a 90° rotation about Y lands with the expected world matrix; checked against a real Houdini export sample or the user's confirmation of its conventions |
| 6 | Horde navigation: opt-in tiles, rasterized footprints, ORCA | `Engine/Horde/src/horde.cpp`, new `flow_tiles.cpp`, `orca.cpp`, `game.cpp` (`parse_horde`) | `horde_tests` (tiles agree with the full-grid field on small levels, no agent in a wall, flat cost per agent, determinism), `gameplay_tests` (opt-in only) | `m12-nav/` | 500 agents reach the player (criterion 16's definition); the horde arena's JSON identical; then the **full target re-judged**: 20,000 pieces, 200 meshes, 500 agents at 1080p on the tour (5800X / 3080), and a miss reported with another target proposed |
| 7 | **Postponed.** Input fuzzing | `tools/fuzz/`, `Engine/Player/src/headless.cpp` (opt-in `--state-horde`) | `fuzz_tests.district_smoke`, `headless_tests` (state unchanged without the switch) | `m12-fuzz/` | 200 seeds on the district; failures replay; findings reported and fixed or listed |
| 8 | **Not built (checkpoint).** Occlusion culling (optional) | `Engine/Renderer/src/occlusion.cpp` (new) | `engine_renderer_tests` (hidden behind a wall not drawn; nothing visible culled, capture compare) | `m12-occlusion/` | Criterion of decision 7 met, or slice skipped with numbers |
| 9 | Docs, phone, builds, report | `docs/EDITOR_GUIDE.md`, `MCP.md`, `architecture/006-scene-format.md`, `PLAYER.md`, `HOUDINI_EXPORT.md`, `SCRIPTING.md` only if bindings change, `Engine/Android/CMakeLists.txt` (`district_apk`), `docs/MILESTONE_12_REPORT.md` | full suite; Android build; device tests if paired | `m12-phone/`, `m12-builds/` | `MILESTONE_12_REPORT.md` written in the brief's shape: verdict; what was built by slice and commit; decisions the user took; the acceptance table with a result and an `m12-*` evidence folder for each criterion; deviations (at least the two in 1.1 and 1.9); what was not verified and why; known issues; decisions left for the user; build and test results; with measured, reasoned and not checked said plainly |

## 4. Tests

| Area | Tests |
|---|---|
| `dirty()` per entity: edit, move back, undo to saved, save, load, Play and Stop | `editor_ux_tests`, `editor_workflow_tests` |
| Incremental commit against the whole-scene reference: every command, mixed batches, undo, redo, abort, errors and operation index, receipts, `next_id`, revisions | `engine_core_tests` (`in_place_matches_whole_scene` extended) |
| Byte-identical saves: every `.scene` in the repo read and written, compared with **the old writer's output** for it (made with the `7469abc` binaries in slice 0 and stored in `m12-baseline/`; not the committed files, which hold Python `repr` numbers the writer prints at 17 digits, 2.2 item 5); old and new writers equal | `engine_core_tests` (new `repo_scenes_round_trip_byte_for_byte`) |
| Hierarchy with a clipper: `RowAt.<n>` in tree order, reveal the selection, keyboard navigation | `editor_ux_tests`, `Tests/RealInput/editor_ux_phase1.ps1` (rerun, unchanged) |
| Edit step at 20,000 pieces under 4 ms (assert) | `editor_ux_tests` (new case) |
| `INSTANCES` record: round trip, limits, refusals, older version refuses by name | `engine_core_tests` |
| Instance commands and their undo; MCP `instances_get` and `instances_set` | `engine_core_tests`, `remote_tests`, `editor_remote_tests` |
| Instanced drawing equals entity drawing (hidden capture compare); tiles culled | `engine_renderer_tests`, `play_parity_tests` |
| Levels of detail: generation, determinism, selection by size, headless JSON identical with them on and off | `asset_tests`, `engine_renderer_tests`, `headless_tests` |
| Collision of instance sets; hull cache; incremental mesh release | `physics_scene_tests`, `character_mover_tests`, `gameplay_tests` |
| Placement file: every refusal with its line, units, limits; one undo step; CLI with no window | `asset_tests`, `editor_import_tests` (new), `remote_tests` |
| Navigation: tile field against full grid, walls, flat cost, avoidance, determinism twice | `horde_tests`, `gameplay_tests` |
| The three games' headless JSON unchanged (stored reference at `7469abc`) | `headless_tests` (new `reference_json_unchanged` for the Physics Shooter, horde arena and Third Person) |
| Fuzzer works and replays | `fuzz_tests` (new, label `fuzz`) |
| Dead Signal | `dead_signal_tests`, `dead_signal_apk` build |
| Everything before this milestone | unchanged; none removed or weakened |

No test opens a visible window or a dialog. Captures use the hidden-window path, and each test uses its own temporary
folder. GNS tests stay in the working build folder.

Every case that asserts a time is marked `RUN_SERIAL`, so other tests under `ctest -j 8` do not load the machine while
it runs; it asserts the target itself, takes the median of several repeats, and prints its numbers into the evidence
folder.

## 5. Rules that do not bend, and how each is held

- **No test removed or weakened.** The CTest list at `7469abc` is saved in `m12-baseline/`, and each slice's list is
  compared with it.
- **Zero warnings** on the Windows and Android builds. Build logs go in `m12-builds/`.
- **Old scenes save byte for byte.**
  - The new `repo_scenes_round_trip_byte_for_byte` test covers this, against the old writer's output (section 4).
  - The scene version stays 8 (decision 2). New records appear only in scenes that use them.
  - If decision 2 goes to version 9, versions 1-8 still read, and scenes without the new features still write as 8.
- **The headless JSON of the Physics Shooter, the horde arena and Third Person is unchanged** by every slice.
  - Reference files are made at `7469abc` with fixed input and tick counts, and stored.
  - A test compares their SHA-256 hashes.
  - New JSON fields are opt-in switches only.
  - New navigation is opt-in by behavior.
- **Determinism.** The district with 500 agents is run twice with the same input and compared. The fuzzer replays every
  failure.
- **Dead Signal** builds for Windows and Android, and `dead_signal_tests` pass.
- **No new third-party dependency** without the user's approval (decision 3). Nothing is added to
  `D:\AI\GameEngine\resources`.
- **No merge into `main` and no push.**

## 6. Risks

- **The incremental commit (slice 1c)** is the riskiest change. The bus's error codes, operation index, receipts and
  revisions must match the whole-scene path exactly. The reference path stays in the tests.
- **`structure_revision()` and caches.** Stale caches would draw or list the wrong things. Every cache is keyed on a
  revision, and the tests compare cached output with a fresh one.
- **Hierarchy with a clipper** changes what is marked for real-input scripts (only visible rows are marked, as today).
  `editor_ux_phase1.ps1` is rerun.
- **The GPU cost of real art is unknown.** The district uses generated models, not Houdini output. The checkpoint after
  slice 3 decides slice 8, and the GPU numbers come from the hidden player perf run, whose GPU timing may include waiting
  for the swap (1.1). Frame time is what is judged.
- **The number of Filament renderables.** Fixed 32 m tiles would make about 11,600 (set, tile) pairs on the generated
  district, up to about 34,800 renderables with three levels (1.8), past the 10,000 at which Filament's handle arena is
  full. Tiles sized by instance count and a budget of 4,000 bound it (2.1). **Trigger for raising Filament's arena
  sizes:** if slice 2b still prints an arena warning within that budget, the sizes are raised through
  `cmake/GameEngineSceneRenderer.cmake` and `Engine::Config`, with `resources` untouched, and the change is recorded.
- **Levels made at load** on the phone add load time. This is measured in slice 3. A cooked cache is left for later.
- **Instance data upload.** A full repack writes 20,000 x 64 bytes = 1.3 MB. It happens only when choices change, but a
  camera sweeping across level thresholds could repack every frame. A per-tile budget and hysteresis bound it.
- **Shadows.** Three cascades redraw casters per cascade. Tiles keep culling useful. On the phone, one cascade.
- **Navigation equivalence.** The tile field is not the same as today's full grid. That is why it is opt-in and the
  horde arena keeps the old path.
- **ORCA in dense crowds** can deadlock symmetric agents. Today's push stays as the fallback.
- **The phone.** It is unpaired, and its chip is not known. No horde has been drawn in a game on Android (the horde's
  tests pass there), and vertex-texture crowds are not proved there. All of it is reported as not verified unless the
  user pairs the phone.
- **Python at test time.** `fuzz_tests` needs Python; without it the case is not registered (2.7).
- **Real input is on a shared desktop.** Hierarchy and gizmo checks use `InputDriver.psm1` with its idle and focus
  guards. If a run stops, it is retried later.
- **Scope.** Nine slices, two of them large (1 and 2). Slice 8 is optional. The cut list says what goes first.

## 7. Decisions for the user

1. **How many copies of one mesh appear in the scene.**
   - **Recommended:** an `INSTANCES` component on an entity with a `MESH`, with placements stored in the `.scene` as one
     line each (2.1). Undo, transactions, MCP and packs all work as for any component, and a district is about 200
     entities.
   - Alternative A: an instance-set **asset** (`.instances` file) referenced by the entity. Scene files stay small and a
     set can be shared by scenes. But edits to placements are asset edits: undo, transactions and "one import is one
     undo step" then need an asset-side history, and packs gain a new asset type.
   - Alternative B: **one entity per piece**, with the renderer batching entities that share a mesh. There is no new
     record, but per-entity cost (records, bodies, selection, JSON) stays: slice 1 must then carry the whole 20,000
     target, and 4 MB state lines stay.
2. **The scene version.**
   - **Recommended:** keep **version 8** and add `INSTANCES` (and its `I` lines) as Milestone 10's mesh and hull shapes
     and Milestone 11's `ANIMGRAPH` were added. Files without it are unchanged, and an older reader refuses one with it,
     by name.
   - Alternative: **version 9** for every saved scene. Then a Milestone 11 engine refuses all Milestone 12 scenes,
     including old ones once re-saved, and old scenes stop saving byte for byte unless 8 is kept for them.
3. **The simplifier for levels of detail.**
   - **Recommended:** **meshoptimizer 0.18** (`MESHOPTIMIZER_VERSION 180`, `src/meshoptimizer.h:15`; MIT `LICENSE`,
     Copyright (c) 2016-2022 Arseny Kapoulkine), the copy that already comes with the pinned Filament at
     `D:\AI\GameEngine\resources\filament\third_party\meshoptimizer`.
     - **We link Filament's existing `meshoptimizer` target**; we do not make a second one. Filament defines it
       unconditionally (`resources/filament/CMakeLists.txt:982`, `add_subdirectory(${EXTERNAL}/meshoptimizer/tnt)`;
       `tnt/CMakeLists.txt:14` declares version 0.18), and Filament's own `gltfio_core`, `geometry` and `filameshio`
       link it. In the working build it is configured but not built today
       (`build-m8-windows-msvc-release/Engine/Editor/filament/third_party/meshoptimizer/tnt/` has no library). A second
       target over the same sources would need another name and could give duplicate symbols.
     - On Windows and Android the engine's asset library links that target. Slice 3 checks the zero-warning rule
       against it (its sources are compiled with Filament's flags, not ours) and records the result in `m12-builds/`.
     - No download and nothing added to `resources`. It is still a new library in the engine, and its version is tied
       to Filament's pin.
     - It has `meshopt_simplify` with `meshopt_SimplifyLockBorder`, but no attribute-aware simplification (normals and
       UVs are not weighed).
   - Alternative A: a **newer meshoptimizer release** fetched into `resources/meshoptimizer` and pinned in
     `DependencyLock.cmake`. That needs your approval for the download and for writing into `resources`. It gains
     attribute-aware simplification (from memory).
   - Alternative B: **write the simplifier ourselves** (Garland-Heckbert edge collapse with quadrics, about 1,000-1,500
     lines with tests). There is no dependency, but there is about one more slice of work, and quality risk on seams and
     UVs.
4. **Horde navigation.**
   - **Recommended:** **flow-field tiles with ORCA avoidance, opt-in** by a `horde_navigation` behavior, with walls from
     every collider shape and instance set, rasterized (2.6). It is deterministic, its per-agent cost stays flat, and it
     has no spike.
   - Alternative A: keep **today's full grid** but rasterize walls, rebuild only when a target changes cell, and spread
     the rebuild over ticks. This is smaller and keeps one path, but its field cost grows with district area.
   - Alternative B: **a navmesh** (Recast and Detour). It is a new dependency and has per-agent path cost. Not
     recommended.
   - Alternative C: **Continuum Crowds.** Too heavy for 500 agents on a phone (reasoned, not measured: it solves a
     dynamic potential field over the whole grid per group every update, where today's single static field already
     costs 8-25 ms per rebuild on 5800X / -).
5. **The placement file format.**
   - **Recommended:** the text format of 2.5 (`ENGINE_PLACEMENTS 1`: `unit`, `mesh` lines with a `collide` kind,
     `place` lines with quaternions x y z w). It reads like `.scene`, shows the line number on errors, and can be
     written from a Houdini Python SOP in about 20 lines. Imports make instance sets; "as entities" is an option.
     `collide` defaults to `box`.
   - Alternative A: **CSV** with a header row. Houdini can export it without code, but per-mesh settings would need a
     second file.
   - Alternative B: **JSON.** Familiar, but larger, slower to parse at 20,000 lines, and not like the engine's other
     formats.
6. **The phone budget.** This plan **deviates from the brief here**: the district was not measured on the phone,
   because the phone was not paired and the district APK needs an engine change (1.9).
   - **Recommended:** pair the phone before approving, so the existing APKs are played and the chip recorded (no code
     change); then measure the district in slice 9 at 2,000, 6,000, 10,000 and 20,000 pieces with a horde, and choose.
     Until then the **provisional** budget is option **B: 6,000 pieces, 150 agents, 30 fps** at 1640x720, with one
     shadow cascade and 16 skinned agents (1.9).
   - Alternatives to choose from now, both provisional too: option **A, 3,000 pieces, 100 agents, 30 fps** (safe), or
     option **C, 3,000 pieces, 100 agents, 60 fps** (smooth, fewer pieces).
   - This needs you to **pair the phone and tap to install**. Without that, the phone budget stays provisional and is
     reported as not measured.
7. **Occlusion culling: when it is built.**
   - **Recommended criterion:** after slices 2 and 3, at the checkpoint, measure the 20,000-piece district from 200
     meshes at 1080p on the tour, drawing only (5800X / 3080, hidden 1920x1080 perf run). **Go** only if both of these
     hold:
     - the drawing misses decision 10's target, or the phone's provisional budget is missed on the phone (the brief's
       condition);
     - an instrumented count shows that at least 30 % of drawn instances on the tour are fully hidden behind nearer
       building boxes. **This second condition is ours, not the brief's:** it stops building a cull that cannot pay.
   - Otherwise **no-go**, recorded with its numbers. If the target is missed and the second condition fails, the miss is
     reported as a miss with its numbers, and another target is proposed to the user; it is not lowered quietly.
   - The full target (with 500 agents on the new navigation) is judged again after slice 6.
   - Alternative: build it regardless (more work, more risk of popping), or never in this milestone.
8. **What "responsive editing" is measured by.**
   - **Recommended:** keep the brief's **live gizmo step under 4 ms** as written. It is measured as `update_drag` plus
     `dirty()` at 20,000 pieces in a test that asserts it (5800X / -). Today that step is about 21.9 ms (1.8). The step
     leaves out the next frame's physics sync and the per-frame caches' invalidation; those are in the frame target
     below.
   - Also add an **editor frame target during a drag**, **required** under this option:
     - mean CPU frame at or under **16.7 ms** for the 20,000-piece district in instance sets;
     - at or under **33 ms** for 20,000 separate entities (reasoned from slice 1's expected savings, not yet measured).
     - Both are measured with `--perf-run` during a scripted drag, 5800X / 3080.
   - This is a target the brief did not set, added because the 4 ms step alone is not what a user sees (1.8).
   - Alternative: the 4 ms step alone (criterion 9 then dropped).
9. **How 1080p is measured.**
   - **Recommended:** a hidden 1920x1080 player perf run (slice 0), which never shows a window, for every number in the
     report. Optionally, you start one shown run yourself at the end, to confirm, while you are at the PC.
   - Alternative: agents run the shown player. That takes the screen and focus while you work, so it is not
     recommended.
10. **What "60 frames a second" means.** The brief says "60 frames a second"; a mean can hide many slow frames, so how
    it is judged is a reading that is yours to choose.
    - **Recommended:** over 60 s of the fixed tour with vsync off, 1920x1080, 5800X / 3080: **p95 frame time at or under
      16.7 ms and mean at or over 60 fps**, all 3,600 ticks run; p99 and the worst frame recorded.
    - Alternative A: mean at or over 60 fps only (p95 and p99 recorded). Easier to meet; slow frames are allowed.
    - Alternative B: p99 at or under 16.7 ms. Strictest; one hitch per 100 frames fails it.

**What needs you before or during the milestone:**
- Approve the plan and decisions 1-10.
- **Pair the phone** before approving if you can (1.9, decision 6), and tap to install on it in slice 9.
- **A Houdini export sample**, or your confirmation of the conventions in 1.7, before slice 5.
- The generator `tools/district/`, this plan and its audit evidence are committed on `milestone-12` (local, not
  pushed), so the baseline's source cannot be lost before slice 0. Say if you want them out.
- **Python at test time** for `fuzz_tests` (2.7): agree that the case is skipped where Python is missing.
- Optionally, one shown 1080p run at the end while you are at the PC (decision 9).

## 8. Acceptance

**Changed on 2026-12-26 with slices 5 and 7 postponed by the user:** criteria 15 and 17 are not judged in this milestone, nor are the
fuzzing parts of 5 and 14, nor the Houdini export guide of 20. The report lists them as postponed, not as met.

All PC numbers are on 5800X / 3080, from the Release build in `build-m8-windows-msvc-release`.

| # | Criterion | How it is measured |
|---|---|---|
| 1 | The Windows build (working folder) and the Android build finish with no warnings | build logs in `m12-builds/` |
| 2 | Every existing test passes; none removed or weakened | full `ctest`; test list compared with `7469abc`; logs and lists in `m12-builds/` |
| 3 | Scenes without the new features save byte for byte as before | `repo_scenes_round_trip_byte_for_byte` over every `.scene` in the repo, against the old writer's outputs in `m12-baseline/`; run log in `m12-scale/` |
| 4 | The headless JSON of the Physics Shooter, horde arena and Third Person is unchanged after every slice | `headless_tests.reference_json_unchanged` against references made at `7469abc` (`m12-baseline/`); per-slice runs in `m12-builds/` |
| 5 | A run is deterministic: the district with 500 agents, the same input, the same JSON twice; every fuzz failure replays | `headless_tests`, `fuzz_tests`; `m12-nav/`, `m12-fuzz/` |
| 6 | Dead Signal builds (Windows, APK) and passes its tests | `dead_signal_tests`, `dead_signal_apk`; `m12-builds/` |
| 7 | **20,000 pieces from 200 meshes and 500 agents at 60 fps at 1080p** (5800X / 3080), with slices 1-6 in (and 8 if built): decision 10's reading, recommended p95 frame time at or under 16.7 ms and mean at or over 60 fps, vsync off, over 60 s of the fixed tour, all 3,600 ticks run; p99, the worst frame, the live renderable count (at most 4,000) and draws recorded | hidden 1920x1080 player perf run; `m12-checkpoint/` (drawing only, after slice 3) and `m12-nav/` (full target, after slice 6) |
| 8 | **One live gizmo step under 4 ms** at 20,000 pieces, both as entities and as an instance set (5800X / -). The step is `update_drag` + `dirty()`; it leaves out the next frame's physics sync and cache invalidation, which criterion 9 covers | `editor_ux_tests` new case, asserted, `RUN_SERIAL`; printed numbers in `m12-scale/` |
| 9 | Editor frame during a drag (required under decision 8's recommended option): mean CPU frame at or under 16.7 ms (instance sets), at or under 33 ms (entities), 5800X / 3080 | editor `--perf-run` with a scripted drag, hidden; `m12-scale/` |
| 10 | Large scenes at 20,000 entities, all 5800X / -: open at or under 250 ms and save at or under 200 ms (today measured 349 + 147 = 496 ms to load and 441 ms to save, `scale_costs.md` rows 6-7; about 548 and 429 ms of own work reasoned from MCP round trips, `baseline.md:117`); undo of one move at or under 2 ms (today 78 ms); one create, delete, duplicate, reparent and Esc on a drag each under 2 ms (today 76-126 ms); static 20,000-box tick under 2 ms of physics (today 12.2-16.7 ms); Play start under 300 ms (today 327 ms for entities, `scale_costs.md` row 22) | judged from the printed numbers in `m12-scale/` and `m12-collision/` (`scale_bench`-style cases that print, plus MCP round trips) |
| 11 | Undo, transactions and redo behave exactly as now | extended `in_place_matches_whole_scene`; existing editor tests; run log in `m12-scale/` |
| 12 | Instances can be picked, selected, moved, duplicated, deleted and hidden; each action one undo step; indices remapped after a delete; sets survive a save, a load and a pack | `editor_instances_tests`, `engine_core_tests`, `package_tests`; `m12-instances/` |
| 13 | Levels of detail are made at import (opt-in by `.meta`) and switched by screen size with no visible pop (slice 3's pixel bound); the headless JSON is identical with them on and off | `asset_tests`, `engine_renderer_tests`, `headless_tests`; triangle counts and threshold captures on the tour in `m12-lod/` |
| 14 | The player and the horde are stopped by placed buildings | `gameplay_tests`, `horde_tests`; fuzzing finds no player outside the level and no agent inside a wall; `m12-collision/`, `m12-fuzz/` |
| 15 | 20,000 placements import as one undo step in under 1 s (5800X / -); a bad line is refused with its line number and nothing changes; the same through the editor, MCP and the command line | `editor_import_tests`, `remote_tests`, CLI case; `m12-import/` |
| 16 | **500 agents reach the player through the streets**: at a fixed seed, at least 95 % within 60 s of spawning, and no agent stalled (chasing, slower than 0.15 m/s, more than 5 m from the target) for over 10 s; **no navigation step over 2 ms** (5800X / -); per-agent step cost from 500 to 4,000 agents within 20 %; level build under 200 ms at 20,000 pieces (5800X / -) | `horde_tests`, district runs in `m12-nav/` |
| 17 | The fuzzer runs at least 200 seeds on the district; each failure keeps its input and replays; what it found is reported | `m12-fuzz/` |
| 18 | The vertex-stage texture proof is recorded (done in the audit on this PC); on the phone, a crowd drawn if paired | `docs/evidence/m12-audit/vertex_texture_proof/`, `m12-phone/` |
| 19 | The district measured on the phone (chip named) and a budget put to the user (if paired; otherwise reported as pending, a deviation) | `m12-phone/` |
| 20 | Docs: editor guide, MCP, scene format, player, Houdini export guide; scripting only if bindings changed | the files listed in slice 9; `git diff --stat` of `docs/` in `m12-builds/` |

## 9. Cut list, in order

If time runs short, these go first. Each item names the criterion it would fail or weaken; none of them is a brief item
except where said.
1. **Slice 8, occlusion culling.** Optional in the brief; no criterion fails.
2. **"Break out to entity" and "Gather into set".** Pick, select, move, duplicate, delete and **hide** stay (the brief
   names hiding, and criterion 12 needs it). No criterion fails.
3. **ORCA avoidance.** The tile field stays, with today's push between agents. The brief expects reciprocal avoidance:
   cutting it is a deviation, and criterion 16's "no agent stalled" may fail.
4. **`hull` collision for instance sets.** `box`, `mesh` and `none` stay. No criterion fails.
5. **Level-of-detail refinements:** a separate shadow level and per-platform bias. Plain switching by size stays.
   Criterion 7 may be harder to meet; criterion 13 holds.
6. **Slice 1d, faster read and write**, if criterion 10 is otherwise close. The open and save numbers are then reported
   as missed (criterion 10 fails on those two numbers).
7. **Quick Open caching and MCP `scene_entities` skipping.** The Hierarchy and Asset Browser clippers stay (the brief
   asks for clipped lists). Slice 1a's Quick Open and `scene_entities` bounds would then be reported as missed.
8. **The automated `district_apk` tour.** The phone is then measured by hand on a packed district, if paired.
   Criterion 19 still holds if the user plays the tour.

(Slices 5 and 7 were postponed by the user on 2026-12-26.)

Not cut when this was approved: slices 1a-1c, 2a-2c, 3, 4, 5, the tile field of 6, the fuzzer of 7, and 9, **except the parts named above**
(items 2, 5 and 7 take parts of 2c, 3 and 1a).

## 10. Out of scope

As the brief lists:
- streaming;
- merged distant geometry;
- large-world coordinates;
- traffic and terrain;
- any node editor;
- GPU-driven culling, mesh shaders and virtual geometry;
- instanced or tiered horde drawing (the existing Milestone 9 crowd path is used as it is);
- wounds and dismemberment;
- upscaling.

Also left out:
- a cooked mesh cache (levels are made at load);
- Lua bindings for instance sets;
- per-instance material overrides;
- the horde over the network;
- coverage in the headless state, and a bug-report MCP tool (from the research notes);
- raising Filament's arena sizes as planned work (it is a risk with a trigger in section 6, not a slice).

## 11. Progress

Before slice 0, the limits found while planning were fixed on this branch (F1 to F5 and `afa0733`;
`docs/evidence/m12-limits/`).

**Slice 0, measuring: done** (2026-12-22, on `afa0733`; `docs/evidence/m12-baseline/`, its `BASELINE.md` first). It changes
nothing a game does: it measures.
- **Generator** (`tools/district/`): `--mode instances`, `--horde`, `--models`, `--tour`, `district.json`, the renderables to
  expect printed. Cars keep out of the 6 m lanes, checked for every piece as it is written.
- **Hidden 1080p run:** `engine_player --hidden --perf-run` draws at 1920x1080 with vsync off in a window never shown or
  focused.
  `--perf-ticks 3600` ends it after the whole tour instead of a time, so slow and fast builds draw the same way. A timed
  run starts the scene anew at Play, so its first frames are timed too.
- **Perf log:** p95; the counted frames' time by part; `EditorSession::frame` and the player's frame split; the start of
  Play; the editor's panels. `engine_editor --perf-run --perf-edit [--perf-drag <entity>]` measures editing, which
  criterion 9 needs.
- **References:** the JSON of the three games and the writer's output of all 11 `.scene` files, with
  `headless_tests.reference_json_unchanged` and `repo_scenes_round_trip_byte_for_byte` comparing them from now on. They
  were made at `afa0733`, not `7469abc`; how far the two are known to be equal is in `references.txt`.
- **Baseline at 1080p, vsync off, entity form (5800X / 3080), fps standing and on the tour:** 1,000 pieces 390 and 406;
  5,000 64 and 71; 10,000 23 and 22; 20,000 7.9 and 7.6. From 200 models on the tour 6.6, and with 500 agents too **6.5
  (p95 170 ms against criterion 7's 16.7)**. At 20,000 pieces the tour's 3,600 ticks take 95 to 112 s and not 60, so
  criterion 7's "all 3,600 ticks" is missed as well.
- **Start of Play (5800X / 3080, player):** 12, 90, 155 and 309 ms at the four sizes to start the run; 18, 125, 249 and
  542 ms until its first frame; 47, 300, 763 and 1,797 ms until frame times count.
- **Before slice 1a, at 20,000 pieces:** an editing frame 255 ms (5800X / 3080), Quick Open 25.7 ms a frame, a
  `scene_entities` page 267 ms a round trip, a pick 0.75 ms, the Asset Browser with 200 models 0.15 ms, a live drag step 12.7
  to 13.1 ms (5800X / -).
- **Builds and tests** (`docs/evidence/m12-builds/slice0/`): Windows and Android, all of the engine's code compiled again, 0
  warnings; 1,043 of 1,043 tests; the references recorded again are identical.

Found while measuring, for the slices they touch:
- Slice 1a's bound for a pick (at most 2 ms) is met already.
- Criterion 9: the CPU frame leaves out the window title's `dirty()` (18 ms a drag frame at 20,000). Count
  `title_ms_mean` with it.
- Slice 2b: with 200 kinds nearly every set has under 128 pieces, so it is one tile as large as the district, and culling
  by tile box does little; the per-instance culling has to.
- Slice 2b: Filament's handle arena is full from 10,000 renderables once a run has started anew (the editor's Play, the
  player's timed run), not only at 20,000. The render pass arena is full on the tour at 20,000, and the command arena
  reaches 169 % with models.
- The GPU's time in the target scene is 37.6 ms by Filament's count, so the CPU is not the only thing in the way.

**Slice 1a, the editor's reads: done** (2026-12-22, on `045f11f`; `docs/evidence/m12-scale/slice1a/`). Undo, transactions,
selection order and saves are as before.
- **`dirty()`** keeps the entities that differ from the save, told by the `CommandBus` of each commit, undo, redo and
  abort. A test runs 1,500 random edits and compares it with a comparison of whole scenes.
- **Reads without snapshots:** `Scene::view`, `for_each`, `ids`, `find_by_name`, `with<>`. The frame's meshes, the markers,
  horde guides, Hierarchy rows and Quick Open names are kept until the scene's structure changes, or the asset folder's
  content where they name it; tests compare kept frames with fresh ones after changes to the scene and to the assets
  (rescan, reload, material draft, trim).
- **Hierarchy** (`HierarchyRows`), Quick Open and the Asset Browser's list draw the rows in sight. Closed rows are remembered
  by entity. Selecting something in the viewport opens the folders it is filed in as well as what is above it. A hidden
  editor is checked from the top and scrolled to row 2,000 (a rename there).
- **Collider outlines:** over 2,000 colliders, those within 50 m of the camera and the selection's; the viewport says so.
- **Lua `find`** uses an index from its second search after a change; **`scene_entities`** reads only its page.

| Target at 20,000 entities | Before | Now | Where |
|---|---|---|---|
| Edit step, `update_drag` and `dirty()`, < 4 ms | 12.7 to 13.1 | **0.002 ms** (asserted) | 5800X / - |
| Hierarchy draw, <= 1 ms | 65.5 | **0.12 ms** | 5800X / 3080, hidden editor |
| Quick Open frame, <= 2 ms | 25.7 | **0.02 ms** at rest; **1.7 ms** to rank for the slowest letter typed over a district's names, 0.5 to read the names (both asserted) | 5800X / 3080; ranking 5800X / - |
| One `scene_entities` page, <= 2 ms | not measured alone | **0.7 ms**; by name 1.4, by component 0.9 (asserted) | 5800X / - |
| One pick, <= 2 ms | 0.75 | **0.74 ms** (asserted); 0.74 to 0.90 in the editor | 5800X / -; 5800X / 3080 |

- An editing frame at 20,000 fell from 255 to **48 ms**, a drag frame from 269 to 49, with 200 models from 297 to 62
  (5800X / 3080). What is left in it: physics sync 12.3 ms, extract 6.1, submitting 19.4, for slices 1b on.
- **Beyond the means:** a frame after a change other than a move makes the Hierarchy's rows again, 1.3 ms on top of the draw
  (5800X / -), so that one frame is over 1 ms.
- **Quick Open over 2 ms:** when all 20,000 names begin with what is typed ("building_" over nothing but buildings), the
  slowest letter takes **3.6 ms** to rank (median; printed, not asserted; 5800X / -). On a district's mix of names single
  letters took up to 1.9 ms (2.5 in an earlier run). A typed letter's frame was not timed as a whole: ranking and drawing add to about 1.7 ms.
- An `undo` over MCP takes 164 ms a round trip (359 before) and `entity_set` 47 (274 before); why undo costs more was not
  looked into.
- **Builds and tests** (`docs/evidence/m12-builds/slice1a/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,063 of 1,063 tests, slice 0's 1,043 among them; the reference JSON is identical.
- **Not done:** `Tests/RealInput/editor_ux_phase1.ps1` was not rerun (it needs the mouse and an idle desktop), so arrow
  keys, clicks and drags in the clipped lists are not checked with real input, nor are Quick Open and the Asset Browser's
  list scrolled. To be run when the desktop is idle. The APKs were built, not run.

**Slice 1b, a tick costs what moved: done** (2026-12-22, on `c225ffb`; `docs/evidence/m12-scale/slice1b/`). The headless JSON
of the three games is identical, and that of three districts too (5,000 and 20,000 pieces, 20,000 with 500 agents).
- **`Scene::watch`:** a reader's own list of what commits did to transforms: world transforms that changed, or local ones with
  what they were. Every commit path tells it; slice 1c's new ones have to as well.
- **Physics sync** looks only at bodies whose entity or a parent moved, whose components changed, or that it marked itself, in
  ID order as before. That holds for every kind of body, not only static ones as 2.2 asked. After a structural change it
  compares components without a snapshot and checks every dynamic body's place in the hierarchy.
- **`TransformHistory`** takes from the watch what the tick's commits moved, with where it was. The interpolation tests are
  unchanged.
- **Meshes** count the shapes that use them, so destroying a body looks at its own shapes only.
- Tests compare the bridge with one made afresh along 600 steps of random edits, twice: paused, with undo, redo and
  aborted drags, and while simulating, with swept, stopped and placed kinematic bodies, published poses, and mesh and hull
  colliders. The history is compared with whole scenes over 300 ticks. Six parts of the sync and of the mesh count, each
  broken on purpose, make tests fail (`m12-builds/slice1b/README.txt`).

| At 20,000 entities | Before | Now | Where |
|---|---|---|---|
| Static tick, physics, < 2 ms (criterion 10) | 12.4 | **0.006 ms** in the player (0.57 at most), 0.0003 in the test (asserted) | 5800X / 3080; 5800X / - |
| The same with 100 crates awake and a box moved | 10.7 | 0.15 ms (asserted < 2) | 5800X / - |
| Physics in a tick after a rename | 28 to 33 | 1.5 to 4.3 ms (asserted < 15) | 5800X / - |
| Physics in a tick after a body came or went | 28 to 30 | **5.1 to 5.5 ms** (asserted < 15) | 5800X / - |
| 20,000 mesh bodies destroyed one by one | 400 (537 in the audit's own bench) | 4.6 to 5.1 ms (asserted < 100) | 5800X / - |
| Gameplay part of a tick, `TransformHistory` in it | 3.1 | 0.02 ms | 5800X / 3080 |
| Physics in an editing frame; in a drag's | 12.7; 12.5 | 0.001; 0.008 ms | 5800X / 3080 |
| A headless tick, all of it, no state written | 46.6 | 30.3 ms | 5800X / - |

- **A tick after a structural change can take over 2 ms.** Every component is compared once in it, so a script that creates, deletes,
  renames or changes a component every tick pays the times above every tick. The target is for a static tick, which meets it.
  The loose bound in the test only keeps the old cost from coming back.
- **Frames (5800X / 3080):** standing 7.7 to 19.8 fps; the target scene's tour (200 models, 500 agents) 6.6 to **14.7 fps**, p95
  169 to 82 ms, and its 3,600 ticks now take 60.7 s, not 110.5; an editing frame 48 to 36 ms, a drag's 49 to 37; Play in the editor
  9.2 to 29.6 fps. What is left is building the frame (snapshot, parts, extract) and submitting it, for slice 2 on.
- **The start of Play** is about as before (266 against 291 ms in the player, single runs). The first sync still builds
  20,000 bodies in 66 ms (5800X / -).
- **F4's open question stays open:** the first Play frame's cost beyond a steady one is 164, 656 and 1,932 ms at 20,000,
  50,000 and 98,000 pieces, against 163, 686 and 2,043 before (5800X / 3080). This slice does not touch its cause.
- **Seen on the way, older than this slice, not changed:** a kinematic body whose scale changes in the tick after it was swept
  is built anew with the sweep's velocity, coasts one tick past its place and stays off by that until it moves again
  (`ScenePhysics::Impl::build`, `keep_velocity`). The simulating test above lets sweeps stop before it changes a scale.
- **Test discovery:** `SERIAL_CASES` with more than one case was refused (`DiscoverTests.cmake`); fixed.
- **Builds and tests** (`docs/evidence/m12-builds/slice1b/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,074 of 1,074 tests, slice 1a's 1,063 among them. The APKs were built, not run.

**Slice 1c, a change costs what it changes: done** (2026-12-22, on `7ece0ae`; `docs/evidence/m12-scale/slice1c/`). Undo
steps, transactions, receipts, errors, saves and the headless JSON are as before.
- **`Scene::commit_structure`** commits entities that come, go or take another parent, with any other change beside them: it
  checks and writes what the batch names, what lies under it and the lists of children it touches. Create, delete, duplicate,
  reparent and mixed batches run through it, and so do undo, redo and Esc. Only `ReplaceScene` still commits the whole scene.
- **`CreateEntities`**, a command (the 20th): many entities, one command, one commit, one undo step. `Scene::next_id()` is
  public, so an import can name its parents. A refused one is named by its place in the list. Batches still hold at most 256
  commands. No MCP tool makes many yet; slice 5's import will use it.
- **An open transaction** finds an entity's earlier change by its ID instead of looking through all.
- **Undo or redo of a move no longer counts as a change of the scene's structure**, so what is kept between frames stays
  kept, as after the move itself. This is the one difference to be seen from outside, and it was wanted.
- **Delete Selection** deletes in batches of 256 instead of one at a time, in the same single step.
- **Checked** against the whole-scene way (`CommandBus::commit_whole_scenes`, for tests): four runs of 2,500 random steps with
  mixed batches, hundreds of them refused, undo, redo, transactions ended and taken back, and changes from a second bus;
  scenes, world matrices to the bit, children, receipts, errors with their operation, revisions, the listener and the watches.
  And against the code of `7ece0ae` itself, 60,378 steps, 1,453 of them with a `ReplaceScene`: identical
  (`slice1c/tools/compare_trace.py`, `slice1c/trace.txt`). `transform_watch`, the random `dirty()` comparison and both random
  physics comparisons now go through every new path. 18 parts broken on purpose, one at a time, each make a test fail
  (`slice1c/tools/break_on_purpose.py`, `m12-builds/slice1c/broken_on_purpose.txt`).
- **From the review:** tests for a scene replaced in the middle of a batch, whose code had only been compared with itself, and
  for deleting 256, 257 and 600 selected objects; the trace with `ReplaceScene`, and scripts that repeat it and the breakages;
  the MCP runs made again under equal load; decision record 001 and `docs/testing/README.md` brought up to date.

| Target at 20,000 entities (5800X / -) | Before | Now |
|---|---|---|
| Import as one step, < 1 s | 4,970 ms | **103 to 104 ms** (asserted); undone in 23 to 24, redone in 62 to 65 |
| Undo or redo of one move, < 2 ms | 62 to 64 (undo) | **0.003 / 0.002 ms** (asserted) |
| One create / delete / duplicate / reparent, each < 2 ms | 102 to 123 / 104 to 110 / 104 to 123 / 102 to 112 | **0.03 / 0.02 / 0.10 / 0.08 ms** (asserted); the worst single one 1.0 |
| Esc on a drag, < 2 ms | 76 (audit) | **0.004 ms** (asserted) |

"Now" is through `EditorSession`, the highest of three runs' medians of 41 with all 20,000 at the root; "before" is the
whole-scene way in the same test, once each in three runs, but for the audit's rows (the import and Esc).
- **An MCP undo** of a move takes a round trip of 37 ms, as `entity_set` does; 105 and 109 before (medians of 11). Undos back
  to back, as slice 1a took its 164: 128 before (101 to 147), now 36 and 37 (medians of 15). Two runs of each editor in
  turns, other programs using 8 to 12 % of the CPU (5800X / 3080). It had cost more for two reasons: it copied the scene
  (about 70 ms), and it made the next frame build its lists again (about 28 ms).
- **What is left:** that second cost stays where the structure did change (create, delete, reparent, a name, a component, their
  undo and redo). The edit takes a frame's 36 to 38 ms, but the frame after it 63 to 65: it copies all records again (13.6 ms),
  makes the mesh bindings (5.4 more) and compares every component in physics (4.6); with the Hierarchy's rows (1.3, slice 1a)
  about 3 ms were not attributed. For slice 2 on.
- **Builds and tests** (`docs/evidence/m12-builds/slice1c/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,076 of 1,076 tests on that build, slice 1b's 1,074 among them. `creation_and_flecs` counts 20 commands
  instead of 19. The APKs were built, not run.

**Slice 1d, reading and writing scenes: done** (2026-12-25, on `8037806`; `docs/evidence/m12-scale/slice1d/`). The bytes of a
saved scene, what is read and every refusal are as before, but for the words of a refusal on a stream that throws while it is
read, which the engine never makes (`slice1d/README.txt`).
- **Writer:** numbers go through `std::to_chars` at 17 digits into memory, whole ones as integers. The 256 MiB limit is as F3
  made it.
- **Reader:** 64 KiB of the stream at a time, tokens looked at where they lie, instead of the whole file as one `string_view`
  (2.2): it needs no memory for the file, and refuses a file that is not a scene without reading it all. Numbers still go
  through `std::from_chars`; short decimals take one exact division, which gives the same value. Nothing depends on the locale.
- **The whole-scene check** (`matrices` in `Scene.cpp`) uses places in the scene instead of maps, and `ReplaceScene` no longer
  copies and checks the scene once more than it has to. This goes beyond the `Serialization.cpp` of section 3: with only the
  reader and writer changed, opening took 226 ms, and 254 to 256 turned and scaled, over the target (`timed_tests.txt`).
- **Checked** against the code of `8037806` itself, 156,597 results: every `.scene` in the repository, 4,000 random scenes with
  every component and numbers of any bits (2,547 valid and written; the refusals of the other 1,453 match), 150,000 damaged
  texts and files around 256 MiB: identical, messages included (`slice1d/trace.txt`); slice 1c's trace of commits is
  identical too. In `engine_core_tests`: numbers against an `ostream` and against `from_chars`, scenes read in pieces, cut short, from a breaking stream and under a locale with a comma, and the words
  of the reader's refusals. 17 parts broken on purpose each make a test fail.

| Criterion 10 at 20,000 entities (5800X / -) | Before | Now |
|---|---|---|
| Open, <= 250 ms: the audit's pieces | 566 to 572 | **185 to 188 ms** (asserted) |
| Open: turned and scaled, numbers of 17 digits | 751 to 752 | **211 to 215 ms** (asserted) |
| Save, <= 200 ms: the audit's pieces | 459 to 466 | **53 to 55 ms** (asserted) |
| Save: turned and scaled | 502 to 505 | **68 to 69 ms** (asserted) |

Medians of 9, before in three runs and now in six, through `EditorSession` with the file. Of the open, reading takes 58 ms (85
turned), the `ReplaceScene` about 115. The test asserts one round of them; a miss fails.
- **Three earlier runs missed**, not counted above (nor is the one that passed beside them, 189 and 218 ms): opens of 298 and 355 ms with the final engine code, and of 411 ms before
  the last change to `ReplaceScene`. In those rounds every part was slower, including the scene copy, which this slice does not
  touch; cause not identified, other load suspected. The test can fail that way again, and prints the copy's time to tell.
- **Over MCP** (5800X / 3080) `scene_open` takes a round trip of 187 ms and `scene_save` 94 on the generated district, up to a
  frame of 36 ms in each. The editor before this slice was not measured this way again.
- **Not verified:** how the phone's `from_chars` reads subnormal numbers. The reader used it before too, so nothing changes; the
  new test leaves subnormals out of reading back where the library refuses them.
- **Builds and tests** (`docs/evidence/m12-builds/slice1d/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,077 of 1,077 tests, slice 1c's 1,076 among them; the reference JSON is identical. The APKs were built, not run.

**Slice 2a, instance sets as data: done** (2026-12-25, on `72661ee`; `docs/evidence/m12-instances/slice2a/`). A set can be saved,
opened, edited and undone, and reached over MCP. It is **not drawn yet**: until slice 2b the mesh shows once, at the entity.
- **Format** as 2.1 has it, version 8. The counts (65,536 a set, 200,000 a scene) are refused from the record's first line,
  before a placement is read, and memory grows with the lines, not from the count. A set of 0 is allowed: `RemoveInstances`
  can leave one, and MCP makes one.
- **Placements lie in shared blocks** of at most 128 (`InstanceList`), which records, snapshots, Play and undo steps share.
  An undo step keeps both versions of the blocks its edit touched, not only the instances themselves: about 20 KB for
  one instance, instead of 10 MB for two copies of a full set, plus the table of blocks (8 to 12 KB, reasoned).
- **Commands:** `SetInstances` (2.1's `SetComponent`), `AddInstances`, `RemoveInstances`, `SetInstanceTransforms`; all in
  place. An edit of a set changes `structure_revision`, as any component does, and tells no `TransformWatch`.
- **`instance_revision`** is the scene's (`Scene::instance_revision`), not saved. It is new whenever an index that an instance
  had under it may mean another or none: a removal, its redo, undo of an addition, undo of a removal, other
  placements put in the set's place (undone and redone too). It **stays** when an addition is redone and when the removal that
  emptied a set is undone, so slice 2c must remap selection and hide from the change itself, not by watching the revision.
- **An instance that would overflow in the world is refused**, as an entity in its place is ("Instance 3: World transform
  overflow"), also when the set or what is above it moves, so slice 2b gets finite matrices only.
- **MCP:** `instances_get` and `instances_set` (33 tools), `COMPONENT Instance Set` for the set's own fields. Arguments that are
  objects inside a list are now checked member by member against the schema, which `instances_set` needed.
- **Left for later slices:** the Inspector has no section for a set, and the remap of selection and hide is slice 2c's.

| Target: round trip and undo exact | Measured (5800X / -) |
|---|---|
| Round trip | **exact**: 200,000 generated instances in 200 sets, and every collision kind and block edge in `format_v8_instances` |
| Undo and redo | **exact**: 600 single edits of a set of 65,536, and random batches against whole-scene commits |
| One edit of a set of 65,536, medians | 0.013 to 0.018 ms, undo and redo 0.002 to 0.004 |
| 200 edits kept in the history | 3.6 to 6.0 MB more in the process |
| 200,000 instances (16.2 MB) | read 74 ms, checked and committed 0.9, written 115 |

- **Old scenes are as they were:** slice 1d's trace against `72661ee` gives the same 156,597 lines but 33, which are damaged texts
  naming an `INSTANCES` record; the reference JSON is identical. Milestone 10's player refuses a scene with a set:
  "Unsupported component kind 'INSTANCES'". 25 parts broken on purpose each make a test fail.
- **Builds and tests** (`docs/evidence/m12-builds/slice2a/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,080 of 1,080 tests, slice 1d's 1,077 among them. `creation_and_flecs` counts 24 commands instead of 20, and
  `remote_tests` 33 tools instead of 31. The APKs were built, not run.

**Slice 2b, instance sets drawn: done** (2026-12-25, on `e3f9391`; `docs/evidence/m12-instances/slice2b/`). A set's mesh is drawn at
each placement, in the editor and the player; the editor's viewport cannot yet pick or edit one (slice 2c).
- **Tiles as 2.1 has them, but the culling is one placement at a time.** With 200 kinds nearly every set is one tile as wide
  as the district, as slice 0 warned, so each frame the CPU lists the placements in view, tile by tile, into one small texture.
  On the tour at 20,000, 28 % of them are drawn (5,601 of 20,000, a mean). A large set has at most 64 tiles (plus one of mirrored placements).
- **Two renderables a tile, not one:** one for the camera, one for shadow maps with its own list of what can shade the
  view. The colour pass then never draws casters behind the camera. A `MaterialInstance` a part and renderable follows from it.
  **For slice 3:** a level in use therefore adds two renderables a tile, so the 4,000 are reached at 2,000 divided by the
  levels in use, in tiles (667 tiles with three).
- **Ambient occlusion's depth pass drew the shadow renderables too** (it culls as shadows do), a second time what is in view.
  Opaque parts' shadows are now drawn with the blended material, which that pass skips: on the tour of 20,000
  pieces of 200 models **242 fps became 278**, with ambient occlusion off 333 and 331 (5800X / 3080, two runs each).
  **Cut-out parts still pay it:** their shadows need the masked material's alpha test. With ambient occlusion off nobody does.
- **`Scene::watch` is not used.** A set's placements are shared blocks, so "the same list" is one comparison, and its matrix
  another. An unchanged set in an unchanged view writes nothing to the GPU (tested); a moved view writes the lists once.
- **Pictures:** a set looks as the same pieces do as entities: cubes, models, normal maps, cut-outs, mirrored and stretched, sun,
  point and spot shadows, outlines. They differ in as many pixels as two pictures of the same entities do, and in ambient
  occlusion as entities moved by a few millionths do (`picture_noise.txt`), so the test allows for that, not for equality.
- **Not as an entity:** a skinned model stands at rest; a blended set has no depth pass before its colour
  (`docs/architecture/007-materials-lighting-gameplay.md`).
- **Arena sizes were not raised:** no instance run, nor the hidden editor's Play, said anything of an arena. The **entity** form
  still fills them from 10,000 pieces, as before.

| Target | Measured (5800X / 3080) |
|---|---|
| 20,000 pieces, no arena warning | **none**, in ten player runs and two of the editor |
| At most 4,000 renderables | **402** (200 kinds). Two a set at least, so more than about 2,000 sets would pass 4,000 |
| The instance-form baseline at 1080p | recorded, below |

Mean fps, hidden player, 1920x1080, vsync off, one build; CPU and GPU are ms a frame of the instance form:

| | Entities | Instances | CPU | GPU | p95 ms |
|---|---|---|---|---|---|
| Tour, 1,000 cubes | 523 | 567 | 0.9 | 1.1 | 3.1 |
| Tour, 5,000 | 91 | 484 | 1.2 | 1.3 | 3.3 |
| Tour, 10,000 | 43 | 441 | 1.5 | 1.2 | 4.0 |
| Tour, 20,000 | 20.8 | 384 | 1.9 | 1.3 | 4.6 |
| Tour, 20,000 of 200 models | 16.7 | 279 | 2.5 | 2.6 | 6.5 |
| The same and 500 agents | 15.1 | 138 | 5.7 | 5.6 | 12.0 (p99 41.8) |
| Standing, 1,000 / 5,000 / 10,000 / 20,000 | 485 / 88 / 42 / 19.8 | 557 / 485 / 466 / 395 | 0.8 to 1.0 | 1.2 to 1.9 | 3.0 to 4.6 |

- **The p99 of 41.8 ms with 500 agents is the simulation, not the drawing:** the slowest frame spent 35.9 ms in the update and
  6.1 ms in drawing, the CPU's p99 is 40.2 ms, and without agents the p99 is 7.3 ms (5800X / 3080). The likely cause is the
  horde rebuilding its flow field every 0.2 s, 24.5 ms on ground without walls (measured in the audit; that this is the cause is reasoned). **For slice 6.**
- **What an edit costs the drawing thread in the next frame** (5800X / 3080, median of 9, printed by `what_edits_of_large_sets_cost`):

| | Set of 20,000 | Set of 65,000 | Set of 100, of 200 sets |
|---|---|---|---|
| One placement moved | 0.4 ms | 0.9 ms | 0.1 to 0.4 ms |
| One added or removed | 4.4 / 4.2 ms | 14.8 / 15.0 ms | 1.4 / 1.3 ms |
| Selected or deselected | 0.8 ms | 1.2 ms | 1.3 ms |

  **For slice 2c:** adding or removing cuts the set into tiles anew and rewrites every set's lists, so painting one placement a
  frame into a full set takes most of a 60 fps frame; collect a stroke's pieces, or append without a new cut. A set is also
  cut anew once a quarter of it (at least 64) has moved since the last cut, so a long drag in a small set does it now and then.
- **The two forms do not simulate the same:** nothing collides with a set's pieces until slice 4, so the instance form has 2
  bodies where the entity form has 20,002. Measure again then.
- **Tests:** `instanced_drawing_tests` (new, 11 cases, a window never shown), 5 cases in `engine_renderer_tests`, one in
  `play_parity_tests`. Six parts broken on purpose each fail at least one. `editor_package_tests` counts 22 files, not 18: four materials more.
- **Found in review, for the phone:** the materials' `base` had no precision, so the mobile vertex shader declared it `mediump`, 16
  bits on some GPUs: beyond some 16,000 casting placements pieces could stand wrongly. It is `highp` now (the generated shader was read).
- **Not checked:** drawing on the phone, which was not connected. The materials compile for mobile and the APKs build.
- **Builds and tests** (`docs/evidence/m12-builds/slice2b/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,092 of 1,092 tests, slice 2a's 1,080 among them; the reference JSON is identical.

**Slice 2c, instances in the editor: done** (2026-12-25, on `2f94581`; `docs/evidence/m12-instances/slice2c/`). A click selects one
instance, Ctrl+click adds or takes one (of a wholly selected set it takes the set away), the Hierarchy's row ("Building_07: 412 instances") the whole set. Gizmo, Alt+drag, `V`, `End`, `F`,
duplicate, copy, delete and hide work on selected instances, across sets and together with entities; each edit is one undo step.
- **Selection:** the set's entity is in the selection either way, so panels show it; `SelectionSet::wholly()` tells the two apart, and
  what acts on entities asks for that. A set whose last selected instance goes is deselected, never selected wholly.
- **Indices follow the commands** (2a's warning): `EditorSession` reads from each batch what it does to a set's numbering, files that
  with the undo step, and applies it on do, undo, redo and a transaction given up. What was hidden of a removed instance is kept
  with the step, so it comes back hidden. 400 random edits agree with the placements themselves.
- **Hide is a view state,** no undo step, as for entities. `<scene>.editor` keeps it by the **saved** scene's numbering
  (`HIDDENINSTANCES`): with unsaved removals the indices would name others in the scene on disk. An older editor ignores a view file
  with that record and says so. Play shows everything and leaves the marks alone; a run that renumbered a set drops that set's selection,
  and one that ends in another level all of them. Unhide All and Show also clear the marks kept with the open scene's undo and redo steps.
- **Rays** test the placements through the tiles 2b cuts, and hit what entities in their place would. A model is hit by its box, as before.
- **Drawn:** hidden instances are out of the camera's and the shadows' lists; selected ones have mask renderables of their own, one for each
  tile with some and one for the primary. The game's sets have no marks and draw as before.
- **Inspector:** "Instance Set" (the set's fields, its count, Show for hidden ones, Remove, Add Component) and, first, "Instance": the
  selected placements of every selected set together, one command a set (`selected_placements`, `merge_instance_edits`).
- **Convert, 2.1's and the cut list's 2, is in:** `Edit.BreakOutInstances` and `Edit.GatherInstances`. Gathering refuses what an instance would
  lose (children, other components, another look or collider). A set that casts no shadows gives entities that do: they have no such field.
- **Refused:** a turn that would shear an instance under a stretched set, as for entities; Group and Move to Root for instances.
- **For measuring:** `--perf-drag-instance <index>` and `--select-instance <index>`. MCP's `editor_status` adds `selected_instances`.

| Target | Measured (5800X / 3080) |
|---|---|
| 8: gizmo step under 4 ms, asserted (5800X / -) | **0.012 ms** in one set of 20,000, **0.009** in 200 sets of 100 (medians of 101, the dirty check in it) |
| 9: mean CPU frame during a drag at most 16.7 ms | **1.7 ms** (200 sets of cubes), **2.5** (200 models), **1.5** to **1.6** (one set of 20,000), three runs each; p99 at most 4.1. Idle 1.4, 2.2, 1.0. Taken after the review |
| 12: each action one undo step, indices right after a delete, sets survive save, load and pack | **holds** (`editor_instances_tests`, `package_tests`) |

- **Picks** take 0.25 ms at 200 sets (median; the first after a load 2.2 ms at most, to cut the tiles), 0.3 to 0.4 in the hidden editor.
- **Still 2b's cost:** adding or removing an instance cuts its set anew, 4.7 and 4.3 ms in the next frame for 20,000, about 14 for 65,000
  (median). Duplicating while painting has to collect a stroke, as 2b says.
- **After the review:** seven points, all valid, all fixed. Undoing an *addition* that was saved is a renumbering too (the view file could hide
  another placement, or lose one); unhidden instances came back hidden by undo or redo; an edit of one set in Play dropped the selection of
  all, also in a restarted run; the Inspector's Instance edited only the last set's; Ctrl+click on a piece of a whole set left only that
  piece selected; `selected_instances` and `camera_focus`'s restore had no test; a paragraph split a list in document 007.
- **Tests:** `editor_instances_tests` (new, 30 cases, one serial), one case each in `instanced_drawing_tests`, `package_tests`,
  `editor_script_tests` and `editor_remote_tests`, marks in `engine_renderer_tests`. Twenty-six parts broken on purpose each fail at least one.
- **Not checked:** real mouse and keys. The panels were only seen in two screenshots of the hidden editor, with instances of several sets selected not at all. A real-input script should cover: click
  and Ctrl+click on instances, a click between them, the row's click and its context menu with an instance selected; a gizmo drag, Alt+drag,
  Esc, a typed distance and `V`; `Ctrl+D`, `Delete`, `H`, `Ctrl+H`, `Ctrl+C`/`Ctrl+V`, `F`, `End` and `Ctrl+Z` after each; the Inspector's
  Instance fields (one undo step a drag), Select whole set, Show, Remove and Add Component; both Edit menu commands.
  `--game-log` has `instances=` and `primary_instance=` for it.
- **Builds and tests** (`docs/evidence/m12-builds/slice2c/`): Windows and Android, all of the engine's code compiled again,
  0 warnings; 1,126 of 1,126 tests, slice 2b's 1,092 among them; the reference JSON is identical. The APKs were built, not run.

**Slice 3, levels of detail: done, its triangle target met only for what the camera sees** (2026-12-26, on `3cf26ba`;
`docs/evidence/m12-lod/`). A model whose `.meta` sets `lod.count` gets coarser index lists over its own vertices when it is
imported; entities and instance sets are drawn in them by size on the screen, shadows and outlines in the same one.
- **meshoptimizer** is Filament's target (`gameengine_link_meshoptimizer`), nothing fetched. It is in the player now, so its licence is in the
  packages' notices. On Windows its own `/W4` after Filament's `/W0` made `cl` warn (D9025); the target's options are set right in our build.
- **The error is measured,** not meshoptimizer's figure, which is a mean: on the models tried a vertex was from a quarter of it to 1.8
  times it away. No vertex of the model is further from a level than `lod.error`; a level that breaks it is made again, tighter.
- **Vertices that differ only in their normals count as one,** or a flat-shaded model could not be simplified (Third Person's rock got
  no level). Those with other texture coordinates do not: that would smear textures.
- **A level is drawn once it strays by at most 4 pixels, never above 667 pixels in size,** 10 % hysteresis on the way to a coarser one, bias 2 on Android
  (`LevelsOfDetail.hpp`). The error knows nothing of shading, hence the 667: with 800 one of the 200 models' switches went over the pop bound (0.54 %).
- **Sets:** a renderable for each tile, pass and level, in Filament's scene only while it lists something. Sets with a blended part, crowds and thumbnails
  stay in full detail. The outline of a single selected placement follows its level. Placements keep their levels, and so their hysteresis, when the set is cut anew.
- **A level that would never be drawn is not uploaded:** one that strays as much as the next, coarser one (or, like it, less than the least error) comes in at the same
  size and is always passed over. On the district that is every middle level: 46 of the 200 models get two levels, with equal errors in all 46. So `lod.count 3`
  gives **one switch a model** there, for its buildings straight from 1,282 to 86 triangles; three levels in use were tried only on the test ball.
- **`lod.*` changed in a `.meta`** now also raises the asset's revision at a scan, or a renderer would have kept the old mesh.
- **`--perf-log`** counts triangles, before Filament's own culling of whole renderables: `object_`, `instance_` and `instance_shadow_triangles_mean`, with `_full_mean` and `level_switches`.
- **The generator** asks for `lod.count 3`, `lod.ratio 0.25`, `lod.error 0.05` for its models; `--lod-count 1` gives the district without levels.

| Target | Measured (5800X / 3080, 20,000 pieces of 200 models, the whole tour) |
|---|---|
| Triangles drop at least 3 times | **camera: 3.3 times** (2.7 to 0.8 million a frame), met. **With shadows: 2.65 to 2.95, missed.** Shadow casters alone drop 2.1 times (0.64 to 0.31). 2.95 counts each caster once; but the sun draws 3 shadow maps at the default quality, and were every caster in all three it would be 2.65 (reasoned from the counts). As entities, all of the scene: 3.3 (9.13 to 2.76) |
| No visible pop: mean at most 2/255, at most 0.5 % of pixels over 16/255 | **1.13/255 and 0.38 %** at worst, met, over 412 switches: each of the 200 models' and a test ball's, coarser and finer, 2 mm of camera travel between the two captures at 640x360 |
| Levels are deterministic, the headless JSON identical with them on and off | **holds** (all six reference cases with levels on every model; the tour at three ticks) |
| At most 4,000 renderables | **596** (402 without levels) |

- **Why not 3 for the shadows:** casters stand close to the camera, so they keep finer levels. And the street models stop at about 60 % of their triangles: each
  wheel triangle has texture coordinates of its own, which pins its corners. Reasoned from their level counts: they are nearly half of what the camera still draws.
- **For the checkpoint: the levels do not make this district faster.** As sets the GPU went from 2.6 to 2.0 ms, but the draws from 798 to 1,039 and the CPU's
  frame from 2.5 to 2.8 ms: 279 and 276 fps without levels, 264 and 263 with (runs 4 and 5, both pairs undisturbed; runs 1 to 3 were not). As entities the GPU's
  time is the same within the noise (33.1 and 30.3 ms; 30.7 and 32.4, 31.4 and 27.3 in earlier series), so 20,000 draws, not triangles, seem to fill it (reasoned). The models have 454 triangles on average;
  what levels are worth for real art is not known until some is there.
- **Load:** the 200 models import in 101 ms instead of 23 (5800X, all in a row, one thread; the most for one model 1.2 ms); a ball of 131,000 triangles
  takes 0.14 s for two levels, 800 slanting bars of 28,800 triangles 0.09 s for one. As first written the bars took 2.4 s and 955 MB (the review's measurement of a like model):
  each triangle was listed in every cell of a grid its box touched. It is a tree of boxes now, whose size goes by the number of triangles. Index data grows by 0.4 MB. Where a phone's time would be is not measured.
- **Seen in the captures:** where the generated buildings stand in each other, the relief of one shows through the other in full detail and not in a level.
  Three ticks of the tour against full detail: mean at most 1.05/255, at most 0.88 % of pixels over 16.
- **Edits:** adding one placement to a set of 20,000 with levels takes 5.2 ms, without 4.7 (5800X, `edits_of_large_sets.txt`).
- **Tests:** 20 new: 11 in `asset_tests`, 8 in `instanced_drawing_tests`, 1 in `headless_tests`; and 4 in `engine_renderer_tests`, one CTest test as a whole.
  Twenty parts broken on purpose each fail at least one; three failed none at first (an entity that keeps its geometry, the size of a moved placement,
  the choice of normals), and the cases were made to see them. Six more after the review do too. Two of the district's models, those whose switches change the picture most,
  are fixtures, so every test run checks the pop bound on them; the other 198 only by hand (`GAMEENGINE_TEST_MODELS`). A change of the generator's settings does not reach the
  fixtures. A build without Filament was made too: its `asset_tests` check that models load without levels, with one warning.
- **Not checked:** the phone: neither the bias of 2, the drawing nor the load there. The pop bound was not taken between two frames of the tour itself, where the
  camera's own movement would hide it.
- **Builds and tests** (`docs/evidence/m12-builds/slice3/`): Windows and Android, all of the engine's code compiled again and meshoptimizer by itself, 0 warnings;
  1,146 of 1,146 tests, slice 2c's 1,126 among them; the reference JSON is identical. The APKs were built, not run. Of ten earlier full runs six failed one to three cases,
  timed ones in code this slice does not touch (20,000 pieces in the editor, 1,000 agents of a horde, the hidden timed run), while other programs kept the PC busy.

**Checkpoint, drawing only: done** (2026-12-26, on `fc5acb8`; `docs/evidence/m12-checkpoint/`). 20,000 pieces of 200 models as instance
sets, no horde, pieces without collision, the whole tour at 1080p (5800X / 3080), from slice 3's two undisturbed pairs of runs:
- **Without levels:** 279 and 276 fps, p95 6.5 and 6.6 ms. **With levels:** 264 and 263 fps, p95 7.3 ms both times. Decision 10's
  target (p95 at or under 16.7 ms, mean at or over 60) is met by the drawing alone.
- **Slice 8, occlusion culling: no-go on the PC.** Decision 7 needs a missed target first. How many instances are hidden was not
  counted. The phone was not connected; if it misses its budget, the question is open again there.

**Postponed by the user on 2026-12-26:** slice 5 (placement import) and slice 7 (input fuzzing). What is left: slice 4, slice 6 with the
full target judged again, and slice 9.

**Slice 4, collision for instance sets: done** (2026-12-26, on `08802c1`; `docs/evidence/m12-collision/`). The placements of a set collide as its
`collide` says, for characters, falling bodies, rays, script queries and the horde's walls, in the editor's world and in Play.
- **A tile is a block of the placement list,** at most 128 by index, not a square of the ground as 2.4 reads. Box3D's tree holds every shape by
  itself, so which body carries it matters little to a query (a bench: many pieces a body are as fast as one, or a little faster). Blocks are shared and
  never change, so a sync compares pointers: an edit builds its blocks anew, one for one instance, and a set nothing happened to is not looked at in a tick.
- **`mesh` takes a body a piece:** Box3D's mesh shapes have no place of their own. One built mesh a model, as planned.
- **`hull` is made once a model** and Box3D places it by a transform with the scale, so not once a scale. Entity colliders have the hull cache: one a
  (model, pose, scale), the last 1,024 kept, refusals too. The reference runs are identical.
- **Scales below 0.01** Box3D raises to 0.01, for placed hulls and for meshes: a model in millimetres collided ten times too large (found by the review; for an
  entity's `mesh` collider so since Milestone 10). Such a scale now goes into the points in steps of 1/64, so pieces of many small scales still share a few shapes.
  A mesh scaled to a millionth or less is refused, as a hull was.
- **A model's mesh outlives the rebuilding of its bodies** (found by the review): it was freed with a set's last body and made anew in the same sync, 45 ms a frame of
  a drag for a model of 49,000 triangles; 0.009 ms now.
- **`box` takes the model's bounds,** which a skinned model has too; hull and mesh refuse one, as for entities. Built-in meshes collide as Break Out gives them:
  one function (`instance_collider`) says it for both. Friction and filter are a default collider's; a set has no fields for them.
- **A piece that cannot collide leaves the others,** and is named with the reason. A mirrored `mesh` piece, a stretched ball and a sheared piece are refused.
  So is the whole set on or under a body that moves.
- **Moves of a whole set:** in a still world the bodies follow when something asks that world; in a running one the set is built anew, which wakes what slept on it.
  A game that moves a set of 20,000 every tick pays 50 ms a tick by box, 49 by hull, 38 by mesh (measured on a model of 8 triangles; 5800X / -).
- **The horde** takes the box round every piece that collides, whatever its kind (`instance_bounds`), as it takes entities' box colliders. An arch or
  terrain as `mesh` is therefore a block to it.
- **Queries** give the set's entity, not the instance; `ignore` with a set leaves out all of its pieces.

| Target | Measured (5800X / 3080) |
|---|---|
| The player cannot walk into a building on the district | **holds**: headless, it stops where it does with entities, to 0.3 mm, by box, hull and mesh; with `none` it walks through |
| 10: Play start at 20,000 under 300 ms (5800X / -) | **Holds on the generated district** (200 models of 454 triangles on average): **58 to 61 ms** by box, **73 to 74** by hull, **115 to 117** by mesh, three runs each; 2.4 to 2.7 without collision, 254 to 261 as entities. **Missed by `mesh` with models of 5,538 triangles on average: 889 to 892 ms** (box 60 to 61, hull 110 to 111) |
| 14: player and horde stopped by placed buildings | **holds** (`gameplay_tests`, `character_mover_tests`); in the test the horde's agents walk exactly as among entities |
| A set with nothing changed costs a tick nothing | **0.0003 ms** a tick of the bridge at 20,000 (median of 101; 5800X / -); after an edit of one piece 0.29 to 0.30 (three runs) |

- **The tour against the checkpoint:** without levels 278 and 277 fps, p95 6.5 and 6.6 ms (checkpoint 279 and 276, 6.5 and 6.6); with levels 262 and 261, p95 7.4 (264 and
  263, 7.3). The same build without collision gives 280 and 277, 264 and 262: collision does not show beyond the spread of the runs.
- **Two costs found by measuring, both gone:** the player and the editor asked for the number of bodies every frame through `diagnostics()`, for which Box3D goes
  through every hull it holds, about 1 ms a frame (`body_count()` now); and dragging a set of 20,000 in the editor took 29.7 ms a frame.
- **Play start by `mesh` with larger models:** Box3D makes each model's mesh at every start, about 4 ms for 5,500 triangles, one after another. Making them on several
  threads or keeping them between starts would be the ways out (reasoned); neither is done. `box` and `hull` do not need it.
- **Criterion 9 again, with collision** (mean CPU frame at most 16.7 ms wanted): **by box** 6.7 ms (a set of 100, and of 20,000), 7.4 and 7.2 (one instance of each).
  **By hull** 15.3 and 16.0 (a set of 100, one instance of it), **by mesh** 15.7 and 16.3: met with little room, and p95 is 16.6 to 18.6; of a set of 20,000 not measured.
  Slice 2c, before collision, had 1.5 to 2.5: the rest is the outlines of the pieces' colliders, shown by default; with colliders hidden the box set of 20,000
  takes 1.5. A selected set's hulls and meshes are outlined edge by edge, 12 to 13 ms of those frames; physics is about 0.5 at most.
- **Untouched, an older bug:** a kinematic body whose scale changes in the tick after it was swept is built anew with the sweep's velocity
  (`ScenePhysics::Impl::build`, `keep_velocity`). Sets are static, so this slice did not need it.
- **Tests:** 18 new: 14 in `physics_scene_tests` (`instance_collision_tests.cpp`; one of them 160 rounds of random edits still and 160 running, against a bridge
  made afresh; one serial), one each in `character_mover_tests`, `gameplay_tests`, `runtime_tests` and `editor_instances_tests`. Nineteen parts were broken on
  purpose; eighteen failed a test, and the case for the other (a new model at a freed one's address) was extended until it did.
  The review's two fixes were undone too, one at a time, and each failed its test.
- **Not checked:** the phone; the outlines and the messages in the editor's panels were not looked at, only what the session gives them.
- **Builds and tests** (`docs/evidence/m12-builds/slice4/`): Windows and Android, all of the engine's code compiled again, 0 warnings;
  1,164 of 1,164 tests, slice 3's 1,146 among them; the reference JSON is identical. The APKs were built, not run.

**Slice 6, horde navigation: done; the full target is met** (2026-12-26, on `1e9bcf9`; `docs/evidence/m12-nav/`). A `horde_navigation` behavior on one
entity gives the scene's horde a flow field in tiles, walls by their own outlines, and avoidance. Without it nothing changes.
- **Profiled first:** on the tour the horde's worst step was 13.2 ms, 12.9 of it the rebuild of the whole flow field. The player's `--perf-log` now has
  `horde_step_ms_*` and `horde_navigation_ms_*`.
- **The field:** tiles of 16 x 16 cells with portals of at most 4 cells; the ways between a tile's portals are measured once, a search runs over them, and
  only tiles with agents get a field. A step may look at 16,000 edges and make 24 fields: work is counted, never timed. Until a search ends the last
  one's ways stand. A target's own tile is made anew at once, so agents beside it always go to where it is.
- **Against 2.6:** a search also runs when a target moves inside its tile, at most every 0.2 s; else the distances round it grow stale. A tile whose
  distances only grew or shrank together keeps its field (29,558 of 31,979 in the bench). Nothing is searched in one go at Play start: agents
  wait for the first search, 145 steps on open ground of 1,024 m square; on the district it ends within a few steps (reasoned from its 9,164 nodes).
- **Ways in tiles are longer** than the whole field's, by 0.5 to 0.8 % on average on the district and 12.5 % at most; there is one exactly where the whole field has one.
- **The level:** `ScenePhysics::ground_outlines` gives the outline of every solid collider that no force moves, as physics built it. A box or hull blocks with all of its
  outline if any of it is 0.4 to 2 m above the ground; a mesh with each triangle's part between the two, so an arch is walked through. Triggers and moving capsules do not block.
  A door that moves later blocks where it stood at the start. A wall blocks every cell it touches, so no size of `cell` lets agents through a thin one, but large ones
  close narrow gaps (under about 1.1 m at 0.5, under 4 to 4.5 m at 2). Ground closed off all round, such as the inside of a closed model that collides by mesh, is blocked too, unless
  the player, a target or a spawner starts on it. The limit of 1,024 m square stays; the 700 m one (F4) does not apply.
- **Avoidance** is ORCA with at most 10 neighbours, looking 0.3 s ahead, and none within 3 m of a target: agents that make room for each other never close in on a player.
  `avoidance 0` leaves the push alone.
- **Several `horde_navigation`,** values out of range, and an area that leaves out a spawner or the player are setup issues.

| Target | Measured (5800X / 3080 for frames, 5800X / - for the rest) |
|---|---|
| 7: 20,000 pieces of 200 models, 500 agents, collision, 1080p, the whole tour: p95 at most 16.7 ms, mean at least 60 fps | **met: 173, 171 and 170 fps, p95 10.5, 10.6 and 10.5 ms**; p99 11.1, worst 52.1 to 55.6; 654 renderables at most, 1,037 draws. Without the behavior 164 and 163 fps, p95 10.9, p99 17.5. (Before the review 136 to 137 fps with the same p95: the GPU's mean frame was slower then, not the horde.) |
| 16: no navigation step over 2 ms | **met: 0.26 to 0.31 ms** at worst on the tour (whole field 12.4 and 16.0), 0.28 with a target that runs, 0.46 on open ground of 1,024 m square |
| 16: 95 % reach the player within 60 s | **missed as worded: 17.6 %** attack within 60 s from where the generated district puts them, and **50.4 %** with a player who stands and kills nobody (96.0 % came within 5 m). From 15 to 55 m of street away and each killed at its first attack 100 % do, in nine seeds, 95 % by 48 to 49 s. Another wording is proposed below |
| 16: nobody stalled over 10 s | **met: 0.8 s** at the longest; 5.1 s with a player who stands and is never rid of them |
| 16: cost of an agent from 500 to 4,000 within 20 % | **met with avoidance: +15 %** (0.194 to 0.223 us), +16 to +17 in the test. **Missed with `avoidance 0`: +21 %** (0.107 to 0.130 us), +19 to +20 in the test, and +20 to +29 in runs before the review |
| 16: level under 200 ms at 20,000 pieces | **met by box and hull: 77 to 79 ms** for all of `Game::create`. **By mesh 127 with a model of 8 triangles, but missed with the district's models (454 triangles): about 400 ms** (reasoned, not measured alone: Play start 515 to 518 against 115 to 117 without a horde) |
| 10 again: Play start under 300 ms | with the horde: box 109 to 110, hull 125 to 127; **mesh 515 to 518, missed** |
| 5: the district with 500 agents twice | **the same**: the JSON of 3,600 ticks by box, hull and mesh and without the behavior; and, as the JSON does not say where agents are, sums over all their places in two runs of the bench |
| 14: no agent inside a wall | **none** in any run of the bench or the tests |

- **Why criterion 16's 95 % is missed:** agents walk 1.1 to 1.6 m/s, so within 60 s they come 66 to 96 m; the generated district's horde stands up to 325 m of street away, and there 18 %
  attack within 60 s (whole field: 18 %) and all within 300 s. And 500 agents have no room within reach of one player. The 100 % is for agents 15 to 55 m of street away, each killed at
  its first attack. With a player who stands and kills nobody 50 % got to attack in 60 s (whole field 41 %) and 96 % came within 5 m (whole field 99 %).
- **Proposed to the user for criterion 16, not decided:** "of 500 agents that start 15 to 55 m of street from the player and fall when they attack, 95 % attack within 60 s; from
  anywhere on the district, all within 300 s" (met: 100 % and 100 %); and with `avoidance 0` a cost of an agent within 30 % from 500 to 4,000 agents.
- **For pieces that collide by mesh** a target to propose: 600 ms of Play start at 20,000 pieces of 454 triangles, or `box` and `hull` for what a horde walks round. It has
  4.5 million triangles in the band; joining a model's flat ones once would be the way to less (reasoned, not done).
- **One slow frame in most runs with levels of detail on and a horde** (44 to 56 ms, with and without the behavior; none in the run by mesh): its update took 0.6 ms with the behavior, the rest is
  building and drawing the frame. Not there with levels off (14.5), nor without a horde (slice 4: 8.6 and 11.2). Its cause was not looked for.
- **The review found nine points; all were taken.** Behaviour: agents walked through closed walls when `cell` was over about 0.6 m; a tile the target had stepped into and out of
  again could go on leading to it; with a target over 16 cells from open ground no agent ever moved; closed `mesh` models were hollow, and what spawned inside stayed there.
  Records and tests: the two misses of criterion 16 above are now called that; the same game twice, every agent's place compared, is a test; three tests check more.
- **Known:** a spawner put inside a closed `mesh` model keeps that ground open, and its agents there.
- **Tests:** 27 new: 19 in `horde_tests` (`horde_navigation_tests.cpp`; three timed, run alone), 6 in `gameplay_tests` (one timed), 2 in `physics_scene_tests` (one timed); the
  perf log's case in `player_tests` checks the new lines. Thirty-three parts broken on purpose each fail at least one; five failed none at first, and tests were added or extended.
- **Not checked:** the phone; how avoidance looks, which nobody has watched; agents on slopes or on two floors, which the horde does not know.
- **Builds and tests** (`docs/evidence/m12-builds/slice6/`): Windows and Android, all of the engine's code compiled again, 0 warnings;
  1,191 of 1,191 tests, slice 4's 1,164 among them; the reference JSON is identical. The APKs were built, not run.

**Slice 9, docs, `district_apk`, builds and the report: done, nothing on the phone** (2026-12-26, on `efe9a48`; `docs/evidence/m12-phone/`,
`docs/evidence/m12-builds/slice9/`). The report is `docs/MILESTONE_12_REPORT.md`.
- **`district_apk`** is built with every Android build. Its project is made in the build folder by `tools/district/phone_district.py`: districts of 2,000,
  6,000, 10,000 and 20,000 pieces with the same 200 models, 150 agents with `horde_navigation`, the tour. Nothing generated is in git.
- **For measuring without touches,** which the phone refuses from adb: the intent extras `autopilot` (presses Play, keeps the screen on), `scene` and `skinned`, and a
  log line every 10 s with the frame rate, where a frame's time went, the ticks run and what was drawn (`docs/PLAYER.md`).
- **Not measured: every phone number.** `adb devices` listed nothing, and nothing was done to connect one. The steps are in `m12-phone/README.txt`. Criteria 18
  (its phone part) and 19 stay open; the provisional budget stays decision 6's option B.
- **Checked on the PC:** the pack out of the final `District.apk`, headless, each scene 1,800 ticks twice: the same JSON, no error, no issue.
- **Docs:** `ENGINE_FEATURES.md`, `testing/README.md` (its counts were Milestone 7's to 12's, mixed), `PLAYER.md` and `EDITOR_GUIDE.md` (levels of detail) brought
  up to date. In `MCP.md`, `architecture/006`, `007` and `SCRIPTING.md` what the milestone changed was read again and needed nothing. `HOUDINI_EXPORT.md` is postponed with slice 5.
- **Found while checking the logs for the report:** criterion 9's 33 ms for a drag among 20,000 separate entities was missed in slice 1b (36.7 ms) and not called so there;
  the slow frame of slice 6 is in two of three short runs by mesh as well (52 and 57 ms), so mesh does not avoid it.
- **The review found nine points; all were taken.** The phone steps repeated the default as if it were the budget's setting, and left out the CPU cores, the older
  APKs and the device tests; the log line wrote "GPU 0.0 ms" where the driver says nothing (now "GPU time not known"); three places in the docs still had Milestone 7's 9
  materials and 17 files (14 and 22); the horde's level build by mesh is reasoned, and called so now. Found with it: Play start by mesh with a horde is 515 to 518 ms
  in the kept logs; the 527 written in slice 6 is in none of them.
- **Tests:** none new; the row asks for the full suite, and the changed code runs only on a device. The device tests were not run.
- **Builds and tests:** Windows and Android, all of the engine's code compiled again, 0 warnings; 1,191 of 1,191 tests, slice 6's own and all 979 of Milestone 11
  among them; the reference JSON is identical. No fresh Windows build folder was made. The four APKs were built, not run.
