# M12 audit: physics at district scale, horde navigation, axes and units

Branch `milestone-12`, 2026-12-17. No engine code changed. Machine: AMD Ryzen 7 5800X (8 cores, 16 threads), 128 GB,
Windows 10 Pro 19045; GPU (RTX 3080) not used by anything here. All timings are Release code from
`build-m8-windows-msvc-release` (its `box3d.lib`, `engine_horde.lib`, `engine_physics.lib` linked unchanged into scratch
programs, and its `engine_player.exe --headless`). Other agents were working on this PC at the same time, so single
numbers carry some noise; headless runs are best of 2.

Proofs in `docs/evidence/m12-audit/physics_horde_axes/`: the benchmark sources (`box3d_bench.cpp`, `horde_bench.cpp`,
`physics_world_bench.cpp`), the scene generator (`gen_static_scene.py`), the build lines (`build_*.cmd`, plain `cl`
through `tools\msvc.cmd`, no CMake), and every output (`*.out.txt`).

Labels: **measured** = a number from a run above; **code** = read from the source at the cited line; **reasoned** =
inferred, not run; **from memory** = outside knowledge (Houdini) not checked in this audit.

## Summary

1. Box3D itself is not the problem. 20,000 static boxes: 58 ms to create, about 1.8 KB each, zero step cost when
   nothing moves, rays 1.2 us, mover queries 7-9 us in the densest spot (measured).
2. The engine's bridge is. `ScenePhysics::sync` visits **every** body entry **every tick**, copying the whole entity
   record (`scene.inspect`), so 20,000 static colliders cost **16.7 ms per tick** of the 16.7 ms budget (measured,
   headless). The editor does the same every drawn frame. This must be fixed before slice 4 can meet 60 fps.
3. Mesh colliders share one built Box3D mesh per model and local pose (good), built when play starts (and in the
   editor's edit-mode physics world), not at import. Destroying them
   is quadratic: 20,000 mesh-collider bodies take 537 ms to destroy one by one (measured). Hull colliders run quickhull
   once per collider (52-393 ms of quickhull for 20,000, measured); Box3D then de-duplicates identical results.
4. The horde only sees **box** colliders as walls, and takes its level bounds from box colliders; with mesh pieces it
   walks through buildings and is boxed into a 60 m square (code). Its wall grid costs 2.45 s to build for 20,000
   walls (O(cells x walls)), and its flow field is rebuilt in full every 0.2 s, an 8-25 ms spike on the tick (measured).
   Per agent it is cheap: about 0.15 us per agent per step (measured).
5. Axes: the engine is +Y up, right-handed, metres, quaternions x y z w, T*R*S, Euler "XYZ" = Rz*Ry*Rx (code, checked
   numerically). That matches Houdini's defaults (from memory), so no conversion is needed, only a stated unit and a
   rule against mirrored mesh colliders.

---

## 1. Box3D with thousands of static colliders

### Version and setup (code)

- Pinned: `box3d|https://github.com/erincatto/box3d|f36d061ba26998c87cb7dc593a4065aaa03fb7eb` (`cmake/DependencyLock.cmake:6`);
  the checkout in resources is that commit, "CMake improvements (#201)", 2026-10-20. Built single precision, SIMD on
  (`cmake/GameEngineDependencies.cmake:78-80`), `/O2`, no `/arch:AVX2` flag in the build line.
- One worker thread: `WorldConfig::worker_count = 1` (`Engine/Physics/include/engine/physics/physics_world.h:19`), passed
  to `b3WorldDef::workerCount` (`Engine/Physics/src/physics_world.cpp:470`); nothing in the engine sets it higher.
  60 Hz, 4 sub-steps (`physics_world.h:16-17`). Gravity (0, -9.81, 0) (`physics_world.h:14`).

### Broadphase for static bodies (code)

- One tree per body type (`box3d/src/broad_phase.h:24-26`). A static proxy is inserted incrementally (SAH descent with
  rotations, `dynamic_tree.c:573-587`, `b3InsertLeaf` at `:492`) and is **not** marked as moved
  (`broad_phase.c:58`: `mark = proxyType != b3_staticBody || forcePairCreation`).
- Only the dynamic and kinematic trees are rebuilt each step (`broad_phase.c:621-628`). Pair finding runs only when the
  static tree moved or the other trees need it (`broad_phase.c:653-660`), and then queries the dynamic tree against the
  static tree from seeds (`:682`). So a static city costs nothing per step except where moving things touch it.
- Limits: `B3_MAX_SHAPES = 1 << 22` = 4,194,304 shapes per world (`constants.h:136-138`); hulls at most 128 vertices,
  faces, edges (`constants.h:121-127`; the engine asks for at most 64, `physics_world.cpp:812`); a convex shape meets at
  most 512 mesh triangles at once (`constants.h:145`); engine soups at most 2,000,000 triangles and 4,000,000 points
  (`Engine/Physics/include/engine/physics/types.h:187`); 128 worlds (`constants.h:64`).

### Raw Box3D cost (measured, `box3d_bench.cpp`, `box3d_bench.out.txt`)

District: 300 m x 300 m, 6 x 6 blocks of 40 m with 10 m streets, pieces 1-8 m wide, 3-27 m tall, 30 % turned by a
random yaw, all inside blocks (at 20,000 pieces they overlap about 7 times over, so the mover numbers are a worst case).
One static body per piece, as `ScenePhysics` makes them.

| Static pieces (box hulls) | 1,000 | 5,000 | 10,000 | 20,000 |
|---|---|---|---|---|
| Create bodies + shapes | 2.45 ms | 13.7 ms | 26.6 ms | 57.5 ms (2.9 us each) |
| Box3D heap (`b3GetByteCount`) per piece | 1,617 B | 1,842 B | 1,793 B | 1,798 B |
| Step, nothing moving | 0.0002 ms | 0.0002 ms | 0.0002 ms | 0.0002 ms |
| Step, 100 crates awake, no sleep | 0.053 ms | 0.063 ms | 0.067 ms | 0.063 ms |
| Ray, 50 m horizontal at 1.5 m | 0.57 us | 0.81 us | 0.96 us | 1.20 us |
| `b3World_CollideMover` (1.8 m capsule, among pieces) | 0.68 us | 1.86 us | 3.40 us | 7.15 us |
| `b3World_CastMover` (0.1 m) | 0.62 us | 1.99 us | 3.76 us | 9.09 us |
| Destroy world | 0.38 ms | 1.26 ms | 2.39 ms | 4.55 ms |

Mover query cost follows how many pieces touch the capsule (22,227 planes for 20,000 queries at 1,000 pieces, 65,961 at
20,000), not the tree size; rays grow about as log N. The character mover makes a handful of these per tick: well
under 0.1 ms. Through the engine's `PhysicsWorld` wrapper 20,000 static boxes take 47.5 ms to create
(`physics_world_bench.out.txt`).

### How ScenePhysics creates bodies from COLLIDER records (code)

- `ScenePhysics::sync` (`Engine/Physics/src/scene_physics.cpp:700-771`). When `scene.structure_revision()` changed it
  walks `scene.snapshot()` (a full copy of every entity, `:719`; `Scene::snapshot` = `inspect` of each,
  `Engine/Scene/src/Scene.cpp:364-375`), and for each entity with a BODY or COLLIDER compares the body and collider
  vectors with what it mirrored (`:727`) and converts changed ones (`to_collider`, `:731-746`).
- Then, **on every call**, it runs `sync_entry` for every entry (`:767-768`). `sync_entry` calls `scene.inspect(id)`
  (`:475`: a full `EntityRecord` copy, name string, collider vector, behaviors, script...) and
  `scene.world_transform(id)` (`:484`), compares the matrix, and returns if unchanged (`:504-512`). Static entries are
  not skipped.
- `sync` is called once per tick (`ScenePhysics::fixed_update`, `scene_physics.cpp:866-883`), at play start
  (`Engine/Runtime/src/play_session.cpp:35-37`), and in the editor on every drawn frame outside Play
  (`EditorSession::frame` -> `sync_physics`, `Engine/Editor/src/EditorSession.cpp:1296`, `:1569-1571`).
- A body is built by `build` (`scene_physics.cpp:414-470`): one Box3D body per entity, one shape per COLLIDER
  (at most 64, `Scene.hpp:141`), with the entity's world scale baked into the shape (`scale_collider`). A box becomes a
  `b3MakeTransformedBoxHull` (`physics_world.cpp:782`).

### Measured: what the bridge costs per tick (headless player, `headless_static.out.txt`)

Scenes from `gen_static_scene.py`: N entities each with one static box COLLIDER (no BODY record, no MESH), a floor and a
camera; `--ticks 1` and `--ticks 601` timed, per-tick cost = difference / 600. The "no collider" scenes hold the same
entities without the COLLIDER line.

| Entities | per tick, with colliders | per tick, no colliders | difference (physics bridge) | load (`--ticks 1`), with / without |
|---|---|---|---|---|
| 1,000 | 0.94 ms | 0.52 ms | 0.41 ms | 108 / 92 ms |
| 5,000 | 5.55 ms | 2.84 ms | 2.71 ms | 247 / 170 ms |
| 10,000 | 13.99 ms | 7.14 ms | 6.85 ms | 401 / 289 ms |
| 20,000 | 29.22 ms | 12.48 ms | **16.74 ms** | 857 / 432 ms |

Box3D's own step for a static world is 0.0002 ms (above), and `publish` only touches moved bodies
(`scene_physics.cpp:832-851`), so the difference is `sync_entry`'s per-entry `inspect` + `world_transform` (reasoned
from the code; not profiled). About 0.84 us per collider entity per tick at 20,000. Loading 20,000 colliders adds
425 ms, of which Box3D creation is about 58 ms; the rest is the snapshot, conversion and per-entry bookkeeping
(reasoned).

The remaining 12.5 ms per tick with no colliders at 20,000 entities is not physics; `TransformHistory::begin_tick` /
`end_tick` read every entity's local transform each tick (`Engine/Runtime/src/transform_history.cpp:18-40`) and are a
likely part (reasoned, not profiled). With a MESH on each of 10,000 entities the headless tick rises again, to 24.3 ms
(`proj_10000_mesh`): also not physics. Both belong to the scale-costs audit. Peak working set: 211.9 MiB for 20,000
plain entities, 233.3 MiB with their colliders (+21.4 MiB, measured; Box3D's heap count for the same is 35 MiB, so part
of it is reserved, not touched).

### Mesh and Hull colliders: what they cost to build

Path (code):
- Not cooked at import or at packaging: nothing in `Engine/Assets` or `Engine/Package` builds collision (grep). The
  triangles come at sync time through `GeometrySource` (`scene_physics.h:56`), set by `PlaySession`
  (`play_session.cpp:35`) and the editor (`EditorSession.cpp:226`).
- `GameContent::collision_geometry` (`Engine/Runtime/src/game_content.cpp:309-326`) turns a loaded model into a
  `TriangleSoup` **once per model** (cached in `soups_` by the model data pointer, `game_content.h:127-128`).
- **Mesh**: `PhysicsWorld::Impl::mesh_for` (`physics_world.cpp:317-347`) keeps one `b3MeshData` per (soup, local pose)
  and finds it by a linear search (fine for about 200 models); every collider that uses it is a `b3CreateMeshShape`
  with its own scale (`:797`). So identical meshes **share one built shape**; the BVH build (`b3CreateMesh` with
  welding and edge identification, `:338-342`) runs once per model per world, when play starts, and again in the
  editor's own physics world. `set_geometry_source` throws all of them away and rebuilds (`scene_physics.cpp:773-783`).
  Mesh colliders only on static bodies (`:431-433`), never mirrored (`:189-191`).
- **Hull**: every collider places and scales the model's points and runs `b3CreateHull` (quickhull, at most 64
  vertices) itself (`physics_world.cpp:802-818`): no sharing of the work. Box3D then de-duplicates the result by
  content in its world hull database (`box3d/src/physics_world.c:41-60`, used from `shape.c:131-148`), so pieces of
  the same model at the same scale share memory, but not the build time.

Measured (`box3d_bench.out.txt`, `physics_world_bench.out.txt`):

| | 1,000 pieces | 20,000 pieces |
|---|---|---|
| Mesh, one shared 12-triangle model: create | 1.55 ms | 41.3 ms (2.1 us each), 1,072 B each |
| Mesh, one shared 4,800-triangle model: create | 1.44 ms + 3.2 ms one-time BVH | 41.2 ms + 3.0 ms one-time BVH |
| Hull per collider from a 24-point model | 5.65 ms (quickhull 3.8 ms) | 103 ms (quickhull 52 ms) |
| Hull per collider from a 486-point model | 24.1 ms (quickhull 22 ms) | 450 ms (quickhull 393 ms) |
| Mesh bodies destroyed one by one via `PhysicsWorld::destroy_body` | 0.9 ms | **537 ms** (27 us each) |
| Box bodies destroyed one by one | 0.1 ms | 3.3 ms |

`b3CreateMesh` alone: 4,800 triangles 3.3 ms / 191 KiB; 19,200 triangles 13 ms / 754 KiB; 49,152 triangles 34 ms /
1.9 MiB. With 200 models of about 5,000 triangles that is about 0.7 s and 40 MB at every play start (reasoned from these).

Detailed render meshes as collision are slow to query: with the 4,800-triangle model on 20,000 pieces
`b3World_CollideMover` took 58 us (93 planes each; `b3World_CastMover` 25 us against 9 us for boxes) and 100 awake crates 0.38 ms a step, against 7 us and 0.06 ms for boxes (measured). Pieces
should carry simple collision (boxes, a few hulls, or a low-poly collision mesh).

The quadratic destroy: `destroy_body` calls `release_unused_meshes` (`physics_world.cpp:585-597`, `:305-315`), which
checks every user of every built mesh with `b3Shape_IsValid`. N mesh bodies destroyed one at a time is O(N^2). This
happens on `reset_simulation` (every entry rebuilt, `scene_physics.cpp:687-697`), on a scale change of one entity
(`build` destroys first), and on removing entities (`:757-760`). World teardown is cheap (`PhysicsWorld::Impl::~Impl`, `physics_world.cpp:295-303`).

### What it means for slice 4 (reasoned)

- Skip static entries in the per-tick sync: follow only entries whose entity the command bus or a script moved (or a
  per-entity transform revision), plus kinematic and dynamic ones. Needed whether pieces are entities or instances.
- Instance sets (slice 2): one static body per set with one shape per instance, or a Box3D baked compound
  (`b3CreateCompound` / `b3CreateBakedCompoundShape`, `box3d.h:885`, `collision.h:466-472`; static bodies only,
  `shape.c:276`). Fewer bodies cuts the 1.8 KB per body and the bridge's per-entity work. Not measured.
- Make `release_unused_meshes` incremental (count users per mesh, decrement on destroy).
- Cache hull results per (model, scale), or cook collision at import into the asset cache. Not needed for boxes.
- Box3D needs no change; multi-threading (`worker_count`) is not needed for a static city.

---

## 2. Horde navigation today

### How it works (code, `Engine/Horde/src/horde.cpp`, `Engine/Horde/include/engine/horde/horde.h`)

- **Plane**: 2D on (x, z); height is ignored (`horde.h:2-3`, `Vec2` at `:22-24`).
- **Level**: built once at `Game::create` by `parse_horde` (`Engine/Gameplay/src/game.cpp:866-899`). Walls are the
  ground footprints (bounds of the 8 turned corners) of **box colliders only** (`footprints`, `game.cpp:833-863`;
  `if (c.shape != ColliderShape::Box) continue;` at `:843`) on entities without a dynamic body, kept as walls when they
  span knee to head height (`high > 0.4 && low < 2.0`, `:888`). The level's bounds are the union of all those
  footprints plus 1 m (`:885-897`); with no box collider at all the bounds fall back to 60 m x 60 m round the origin
  (`:891-893`). Not from a navmesh, not from mesh or hull colliders, not from Box3D queries.
- **Grid**: `Settings::cell = 0.5` m (`horde.h:83`). `set_level` marks a cell blocked if its centre lies within a wall
  grown by `wall_margin = 0.3` m (`horde.cpp:32`, `:63-87`), testing **every wall for every cell**: O(cells x walls).
  No grid size limit; memory is 1 byte + 4 bytes per cell.
- **Flow field**: `rebuild_flow` (`horde.cpp:134-183`) is a full-grid Dijkstra (8 neighbours, no corner cutting,
  `std::priority_queue`) from every active target, giving each cell its distance to the **nearest** target. Rebuilt
  every `flow_rebuild = 0.2` s (`horde.h:84`, `horde.cpp:440-445`) whether or not a target moved.
- **Targets**: the player and every entity with a `horde_target` behavior, re-read every tick (`game.cpp:929-956`).
- **Steering**: each chasing agent moves toward the centre of its lowest neighbouring cell (`flow_direction`,
  `horde.cpp:185-225`) at its own speed, easing velocity (`:533-535`).
- **Agents apart**: a spatial hash of 1 m cells rebuilt every step (`horde.cpp:448-462`, sized to the level at
  `:83-85`); each agent sums a position push away from overlapping neighbours in the 3 x 3 cells (`:464-486`). Not
  velocity-based: no prediction, no reciprocal avoidance.
- **Walls**: after moving, `resolve_walls` tries the move, then x only, then z only, else stays (`horde.cpp:227-234`).
- **Determinism**: one thread; xorshift32 from a fixed seed (`:54-61`, `game.cpp:895`); ties between agents on one
  spot broken by index (`:480-481`); Dijkstra ties broken by cell index through the pair ordering. Floating point is not
  contracted on clang (`CMakeLists.txt:25-30`), so phone and PC differ only where libm's `sin`, `cos`, `atan2` differ
  (yaw, spawn rings: `horde.cpp:42-45`, `:246-247`, `:293`). `stats()` holds wall-clock timings; they must stay out of
  any JSON.
- **Limits**: 4,096 agents (`horde.h:88`), a spawner's `max_alive` at most 4,096 (`game.cpp:914`). `index_of`,
  `damage`, `nearest`, `raycast` are linear in agents (`horde.cpp:342-421`); `damage_within` is O(n + hits x n).

### Measured: 500 agents in a 300 m x 300 m street grid (`horde_bench.cpp`, `horde_bench.out.txt`)

The same district as section 1, walls made as `parse_horde` makes them, level 302 m x 302 m (604 x 604 cells at
0.5 m), one target, agents spawned on the streets, 60 Hz steps.

| Case | `set_level` | one flow rebuild | step mean | step worst |
|---|---|---|---|---|
| 1,000 walls, 500 agents | 241 ms | 23.4 ms | 1.99 ms | 31.6 ms |
| 5,000 walls, 500 agents | 888 ms | 13.2 ms | 1.16 ms | 16.3 ms |
| 20,000 walls, 500 agents | **2,466 ms** | 10.0 ms | 0.94 ms | 12.3 ms |
| 20,000 walls, 500 agents, far corner target | 2,461 ms | 8.3 ms | 0.80 ms | 11.2 ms |
| 20,000 walls, 2,000 agents | 2,522 ms | 8.3 ms | 0.99 ms | 10.8 ms |
| 20,000 walls, 4,096 agents | 2,464 ms | 10.5 ms | 1.32 ms | 12.0 ms |
| 20,000 walls, cell 1.0 m (302 x 302) | 634 ms | 2.2 ms | 0.27 ms | 2.5 ms |
| no walls (open 302 m) | 0.5 ms | 24.5 ms | 2.10 ms | 31.2 ms |

- Rebuilds: 46 in 600 steps (one per 13 steps). The step mean is almost all flow rebuild; the agents themselves cost
  about (1.32 - 0.80) ms / 3,596 agents = **0.15 us per agent per step**. The worst step is the rebuild: 8-25 ms on the
  tick thread every 0.2 s, more than a 16.7 ms frame on open ground.
- Over 60 s (3,600 steps) toward a centre target: 500 agents, none unreachable, none stalled away from the target,
  120 within 3 m; 2,000 agents, 4 stalled (measured: chasing, slower than 0.15 m/s and more than 5 m from the target,
  as `horde_bench.cpp:88` counts them; that they were in the crowd round the target is an interpretation). The street grid itself has no
  dead ends for boxes; this says nothing about mesh pieces, which the horde does not see.
- Load: `set_level` 2.5 s for 20,000 walls at 0.5 m (O(cells x walls)); with mesh-collider pieces it would be 0 ms
  because they are not walls at all.

### What the horde needs to path through streets built from placed pieces (reasoned)

1. **Obstacles from what the pieces really are**: footprints from box, hull and mesh colliders (and instance sets),
   not boxes only; turned boxes as turned rectangles, not their bounds (a 45 degree box blocks twice its area today).
   A cross-section of each collider between knee and head height, rasterized only over the cells it covers, is
   O(covered cells) instead of O(cells x walls).
2. **Bounds from the district**, not from box colliders: a mesh floor gives the 60 m fallback today.
3. **Bake the blocked grid** once per level (at import or in the editor, stored with the level or computed at load
   from the colliders), not per Play from all entities.
4. **A field whose cost does not scale with district area every 0.2 s**, and no tick spike.
5. **Better local avoidance** in dense streets, still deterministic.

### Options that fit the current code (reasoned; none built)

| Option | Fits today's code | Cost | Determinism | Verdict |
|---|---|---|---|---|
| A. Keep one full grid; rasterize walls; rebuild only when a target changes cell; spread the Dijkstra over several ticks into a second buffer | Small change inside `HordeWorld` | Bounded per tick (e.g. 1-2 ms budget); a stale field for a few ticks | Same: tick-sliced, single thread | Cheapest; good fallback if B is cut |
| B. **Flow-field tiles** (Emerson, Game AI Pro 2013): tiles of e.g. 16 x 16 cells (8 m), portals on tile edges, a tile-level search to the target, integration and flow fields only for tiles that hold agents, cached per target tile | Replaces `rebuild_flow` and `flow_direction`; agents, spawners, events unchanged | Proportional to occupied tiles; a 300 m district is about 38 x 38 tiles; per-agent cost unchanged (0.15 us) | Same, if tile order and portal ties are fixed | **Recommended**: what the brief expects, flat per agent, no area-wide spike |
| C. Navmesh (Recast/Detour) + DetourCrowd | Different model (3D polygons, per-agent paths) | Path search per agent or per group; grows with agents | Detour is deterministic single-threaded, but a new dependency | Not recommended: new dependency, per-agent cost |
| D. Continuum Crowds | Grid-based, fits the grid | Solves a potential per group per step over the area: heavier than A | Deterministic | Only for a dense core; not for this milestone |

Local avoidance on top: **ORCA** (van den Berg et al. 2011) between agents found through the existing 1 m hash, about
10 nearest neighbours, a small 2D linear program per agent. Arithmetic and `sqrt` only, so deterministic on one machine
and, with `-ffp-contract=off`, across PC and phone (reasoned). Keep walls on the grid (`resolve_walls`) or give ORCA
the wall cell edges near each agent as obstacle lines. Cost from published RVO2 figures is a few microseconds per agent
(from memory), so about 1-2 ms for 500 agents: ten times today's push, still flat per agent. Keep the current push as
the fallback if ORCA does not pay for itself in the fuzzing runs (jams at corners are what it fixes).

---

## 3. Axes, handedness and units against Houdini

### The engine (code)

| | Convention | Where |
|---|---|---|
| Up | +Y | gravity (0, -9.81, 0) `physics_world.h:14`; character mover "+Y is up" `Engine/Gameplay/include/engine/gameplay/character_mover.h:7`, ground normal (0, 1, 0) `:38`; horde on (x, z) `horde.h:2` |
| Handedness | Right-handed | projection `glm::perspectiveRH_NO`, view = inverse of the camera's world (`Engine/Renderer/src/RenderSnapshot.cpp:100-104`); Filament is right-handed and its camera looks down its local -Z; the engine passes the entity's world as the camera's model matrix (`DesktopRenderer.cpp:1348`) |
| Forward | -Z for cameras; horde yaw 0 faces -Z (`horde.h:138`) | |
| Units | Metres, seconds, kilograms | gravity 9.81; horde speeds "metres a second" `horde.h:45`; collider density kg/m^3 `types.h:214`; `.effect` sizes in metres (`006-scene-format.md:143`) |
| Rotation | Quaternion stored **x y z w**, doubles | `Quaternion` `Engine/Scene/include/engine/scene/Scene.hpp:23-26`; scene file "rotation quaternion (x, y, z, w)" `docs/architecture/006-scene-format.md:24`; to Box3D as {(x,y,z), w} `physics_world.cpp:40-43` |
| Local matrix | T * R * S, column vectors (glm), column-major, translation in [12..14] | `Engine/Scene/src/Scene.cpp:272-276`; world = parent * local `:278-281`; to Filament element for element (`DesktopRenderer.cpp:92-95`) |
| Euler angles (Details panel, Lua `Quat.from_euler`, MCP) | X, Y, Z degrees composed as **qz * qy * qx** (R = Rz Ry Rx: X first, then Y, then Z, about fixed axes) | glm `qua(vec3)` `resources/glm/glm/detail/type_quat.inl:207-216` used by `InspectorPanel.cpp:27-31` and `RemoteTools.cpp:888`; the same formula in `Engine/Scripting/src/script_runtime.cpp:405-409`; checked numerically in `euler_check.py` / `euler_check.out.txt` |
| Scale | Any non-zero, negative allowed in transforms (`Scene.cpp:259`); mesh colliders refuse a mirrored world scale (`scene_physics.cpp:189-191`) | |
| Model import | glTF node world transforms are baked into the vertices (`gltf_importer.cpp:566`, `:657`), times `.meta` `mesh.scale` (default 1, `:658-659`, `importers.cpp:664-669`); no axis conversion; front faces counter-clockwise, mirrored nodes re-wound (`gltf_importer.cpp:708-712`). OBJ the same, scaled by `mesh.scale` (`importers.cpp:239`) | |

### Houdini (from memory, not checked against Houdini's docs in this audit)

- Y up, right-handed, 1 unit = 1 m by default (the scene's Unit Length preference).
- Instancing and packed primitives read point attributes: `P`; `orient` (a quaternion stored as x, y, z, w, real
  last); `pscale` (uniform) times `scale` (vector); else a frame from `N` (+Z) and `up` (+Y); `rot`, `trans`, `pivot`.
  Applied as scale, then rotate, then translate (around `pivot`).
- Transform SOP defaults: Transform Order "Scale Rot Trans", Rotate Order "Rx Ry Rz" (X applied first).
- Houdini matrices are row-vector (v * M) with translation in the last row; as 16 numbers in row order this is the
  same sequence as glm's column-major array with translation at [12..14].
- Polygon winding in Houdini is the reverse of glTF's; Houdini's glTF export reverses it, so meshes exported to glTF
  arrive correct.

### Is a conversion needed?

- **Positions**: no; metres to metres, Y up to Y up, right-handed to right-handed. Only if the Houdini scene is set up
  in centimetres (as some do for Unreal) is a factor of 0.01 needed; the format should state metres and say so.
- **Rotations**: no conversion for `orient`: copy x y z w as they are. Euler angles in Houdini's default "Rx Ry Rz"
  equal the engine's XYZ Euler (R = Rz Ry Rx), but other rotate orders exist, so the placement format should carry
  quaternions only (or name the order explicitly). `N`/`up` frames need turning into a quaternion by the exporter.
- **Scale**: `pscale * scale` per axis maps to the entity scale. Negative scale (mirrored variants) must be refused for
  pieces with mesh colliders, or those pieces given hull or box collision.
- **Pivot**: the engine's pivot is the glTF origin after baked node transforms. A Houdini `pivot` that is not zero must
  be folded into P by the exporter, and pieces exported with their transforms frozen at the origin.
- **Unreal, for the record**: Unreal is Z up, left-handed, centimetres. Placements prepared for Unreal must not be
  reused here; export from Houdini's own frame.

## What was not checked

- No profiler was run; the attribution of the per-tick cost to `sync_entry` is from the code plus the with/without
  colliders difference.
- No measurement in the editor (`EditorSession::frame` syncs every frame; the same 0.84 us per collider entity is
  expected, reasoned) and none on the phone.
- The scale cost of a structure change (one entity added makes `sync` copy the whole scene once) was not timed.
- Houdini facts are from memory; the M12 Houdini guide should be checked against a real export.
- Options B, C, D and ORCA are evaluated, not built or timed.
