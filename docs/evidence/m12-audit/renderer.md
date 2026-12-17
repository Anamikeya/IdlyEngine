# Milestone 12 audit: the renderer

Date: 2026-12-17. Branch `milestone-12` (milestone-11's tip, `7469abc`). No engine code was changed.
Machine for every number below: AMD Ryzen 7 5800X (8 cores, 16 threads), 128 GB RAM, NVIDIA GeForce RTX 3080
(OpenGL 4.5.0, driver 576.28), Windows 10 Pro 19045. Phone facts come from Milestone 11's logs (Xiaomi 24116RNC1I,
Adreno 611); the phone was not used for this audit.

"Measured" means a program was run for this audit and its output is in this folder. "Read" means taken from source,
with file:line. "Reasoned" means inferred and not run.

## Summary

- **Submission today: one Filament renderable per mesh entity, one primitive (draw) per part of its mesh, one
  `MaterialInstance` per part per entity.** No batching, no instancing for scene meshes, Filament's automatic
  instancing off. Only horde crowds (Milestone 9) are instanced.
- **Measured, built-in cubes, hidden editor in Play:** at 5,000 entities 31 fps, at 10,000 15-18 fps, at 20,000
  1.4-1.75 frames a second. At 10,000 Filament's OpenGL handle arena overflows; at 20,000 its command buffer (111 %) and
  render-pass arena overflow as well. The 20,000-piece target cannot be met by drawing one renderable per piece.
- **Pinned Filament: `4e2df5e2`, the 1.80.0 release cut + 6 commits** (no `v1.80.0` tag in the checkout). `instances(n)` without an `InstanceBuffer` allows **32,767**
  instances per renderable; with an `InstanceBuffer` the cap is **64** (`CONFIG_MAX_INSTANCES`). All instances of a
  renderable share **one** bounding box for culling. There is no per-instance culling or picking in Filament.
- **Vertex-stage texture reads work.** Proved three ways: matc compiles a material that samples a `sampler2d` in
  `materialVertex` for desktop GL (GLSL 4.10) and mobile (ESSL 3.00); the engine already ships such a material
  (`crowd.mat`, three vertex samplers, `texelFetch`); and a headless capture made today shows crowd agents posed from
  their vertex animation texture on this PC. **Not proved on the phone** (see 3.4).
- **LOD:** none in Filament, none in our asset pipeline. meshoptimizer 0.18 (MIT) is already inside the pinned
  Filament tree.
- **Occlusion culling:** none in Filament (frustum culling only) and none in the engine.

## 1. How meshes reach Filament today

### 1.1 The path of one frame

Editor (`EditorSession::frame`, `Engine/Editor/src/EditorSession.cpp:1301-1381`) and player (`PlayerGame::frame`,
`Engine/Player/src/player_game.cpp:258-310`) do the same four steps every frame:

1. **`Scene::snapshot()`** (`player_game.cpp:259`, `EditorSession.cpp:1301`): a deep copy of every entity. For each
   entry of `std::map<EntityId, flecs::entity_t>` it calls `inspect(id)`, which looks the id up in the map again and
   reads 12 component kinds from flecs into `std::optional`s, names, collider and behavior vectors
   (`Engine/Scene/src/Scene.cpp:351-375`).
2. **`runtime::scene_parts`** (`Engine/Runtime/src/frame_parts.cpp:25-134`): builds a `std::map` of all entities
   by id (`:64-66`), then for each entity with a `MeshComponent` a `MeshBinding` (`:82-90`): mesh, texture and material
   references are resolved through `GameContent::resolve`, a cached `std::map` keyed by (id, path string, type)
   (`Engine/Runtime/src/game_content.cpp:67-69`), and `shown`/`outline`/`world` `std::function`s are called. The
   editor's outline callback walks up the parents through flecs and a per-frame `std::map` of parents
   (`EditorSession.cpp:1312-1327`).
3. **`renderer::extract_frame`** (`Engine/Renderer/src/RenderSnapshot.cpp:78-192`): validates each binding, inserts
   its id into a `std::set` (`:114-116`), fetches `scene.world_transform(id)` (a `std::map` find plus a flecs get,
   `Scene.cpp:376-383`), copies a `RenderObject` (with its parts vector and shared pointers) into the frame (`:157-158`)
   and finally sorts the objects by entity (`:186-187`), although they arrive already sorted from the map.
4. **`DesktopRenderer::render` -> `sync_objects`** (`Engine/Renderer/src/desktop/DesktopRenderer.cpp:892-967`):
   for each object a `std::map<Key, Object>` find (`:908`), `std::set` inserts for live keys and used meshes
   (`:902, :907`), `parameters()` for every part (a registry lookup for a material asset and texture lookups,
   `:420-450`, compared with what was last applied, `:927-943`), then `TransformManager::setTransform` (`:946`).
   Afterwards a sweep over all objects removes the ones not seen (`:949-950`).

Every one of these steps is linear (or n log n) in the number of mesh entities, every frame, whether anything moved
or not. Nothing in the path is cached between frames apart from Filament's own objects and `GameContent`'s
resolution cache.

### 1.2 What Filament gets

- **One renderable per entity.** A new key builds a `RenderableManager::Builder(gpu->parts.size())` with the mesh's
  box, shadows on, one `geometry(i, ...)` per part, and adds it to the scene (`DesktopRenderer.cpp:910-923`). The key is
  (frame scene identity, entity) (`:224, :907`). A Play session is a new scene identity (`EditorSession.cpp:1356-1357`),
  so pressing Play destroys and rebuilds every renderable (reasoned from those lines).
- **One draw per part.** Built-in cube, sphere and plane are one part (`:141-145`); a model has one part per glTF
  submesh (`:381-393`). Index buffers are `UINT` for assets and `USHORT` for built-ins (`:130, :363`).
- **One `MaterialInstance` per part per entity.** `pbr[Opaque]->createInstance()` per part (`:917`), replaced when the
  blend mode changes (`:931-937`). Three Filament materials cover all scene meshes: `pbr_opaque`, `pbr_masked`,
  `pbr_transparent`, compiled from `Engine/Renderer/materials/pbr.mat` (`cmake/GameEngineSceneRenderer.cmake:110-119`).
  Measured: `material_instances` equals the object count (20,001 at 20,000 cubes, `renderer_perf/perf_20000.txt`).
- **Transforms.** `setTransform` is called for every object every frame (`:946`), but Filament returns early when the
  matrix is bitwise identical (`filament/src/components/TransformManager.cpp:319-322`), and its scene cache only
  re-reads dirty entities (`filament/src/details/Scene.cpp:366, 406-444`). So a static piece costs our CPU loop above
  every frame, not a Filament cache update.
- **Skinned meshes** upload bones only when the pose pointer changes (`:970-984`). **Selection outlines** draw a second
  copy of each outlined renderable into a mask scene (`:583-619`).
- **Automatic instancing is off.** Nothing in `Engine/` calls `Engine::setAutomaticInstancingEnabled`; its default is
  off (`filament/include/filament/Engine.h:934-948`, `filament/src/details/Engine.h:687`). It would not help as things
  are: it merges only primitives that share geometry *and* the same `MaterialInstance` (`Engine.h:935-938`), and ours
  are all distinct.
- **No `Engine::Config`.** The engine is built with `Engine::Builder().backend(OPENGL).platform(...)` only
  (`DesktopRenderer.cpp:471, 474`), so every arena is at Filament's default (see 1.3).
- **Crowds (Milestone 9)** are the only instanced path: one renderable per crowd, `instances(capacity)` with capacity a
  power of two from 64, `culling(false)` and a +-10 km box, per-instance data in an RGBA32F texture (4 texels per
  instance, 256 texels a row) rewritten in full every frame (`DesktopRenderer.cpp:812-891`). Unused capacity is zero
  matrices, still run through the vertex shader; `setInstanceCount` is not used. Our own cap:
  `max_crowd_instances = 4096` (`Engine/Renderer/include/engine/renderer/RenderSnapshot.hpp:86`).

### 1.3 Measured cost by entity count

Method (measured): `renderer_perf/gen_boxes.py` writes a scratch project with N built-in cubes of random size and yaw
in 100 blocks over 300 m x 300 m, a ground cube, one shadow-casting sun and a camera looking over it. Each was run as
`engine_editor.exe --hidden --config-dir <scratch> --project <p> --scene <p>/district.scene --perf-run 8 --perf-log
<file>` from `build-m8-windows-msvc-release/bin`. The editor starts Play after 120 drawn frames and logs 8 s of Play.
The window is hidden (2160x1350, viewport 1221x742, not 1080p). Logs and console output are in `renderer_perf/`.
This is not the milestone's baseline (that uses its own generator and `--perf-run` with a shown window); it is only
meant to show where renderer cost goes.

| Pieces | fps | update ms | UI + snapshot ms | render submit ms | Filament messages |
|---:|---:|---:|---:|---:|---|
| 0 | 60.0 (vsync) | 0.002 | 0.35 a loop | 0.42 | none |
| 1,000 | 60.0 (vsync) | 0.06 | 3.9 a loop | 1.46 | none |
| 5,000 | 31.2 | 1.5 | 23.8 | 8.3 | none |
| 10,000 (two runs) | 15.1 / 18.0 | 6.1 / 5.0 | 48.1 / 40.1 | 32.9 / 26.5 | HandleAllocator arena full, slower system heap |
| 20,000 (two runs) | 11 / 14 frames in 8 s, i.e. 1.4 / 1.75 a second (the log's `fps_mean`: 0 / 8.7) | 17.0 / 16.0 | 86.1 / 80.5 | 626 / 481 | the above, plus RenderPass arena full and "Command Arena: High watermark 2345536 bytes (111%)" every frame |

- "UI + snapshot" is the editor's whole ImGui frame (its Hierarchy draws every row) plus `session.frame()` (steps 1-3
  above); the log does not separate them. At 0 and 1,000 pieces it is averaged over loops that did not all draw; from
  5,000 up every loop drew, so it is per frame.
- "Render submit" is `DesktopRenderer::render` on the main thread: `sync_objects` and Filament's frame preparation
  (culling, command generation); the GL calls run on Filament's own thread.
- From 5,000 to 10,000 pieces (mean of the two 10,000 runs): UI + snapshot grows by about **4.1 us a piece**, render
  submit by about **4.3 us a piece**, and render submit per piece rises from 1.7 us (5,000) to 3.0 us (10,000): it is
  worse than linear, and at 10,000 the handle arena spills (measured; the split of the cause is reasoned).
- At 20,000 the mean render time is dominated by stalls: Filament's per-frame command buffer is 2 MiB
  (`FILAMENT_MIN_COMMAND_BUFFERS_SIZE_IN_MB "2"`, `resources/filament/CMakeLists.txt:116`) and
  overflowed every frame; the mean also contains Play's rebuild of all 20,000 renderables and 20,000 material
  instances (reasoned, 1.2).
- **GPU numbers are not usable here:** `gpu_frame_ms_mean` is 14.4 ms with an empty scene, so in a hidden window it
  includes waiting for the swap (reasoned). They are left out of the table; they are in the logs.
- **"update ms" also grows** (6 ms at 10,000, 16-17 ms at 20,000) in a Play session with no game rules and nothing
  moving. That is outside the renderer and was not traced here; the scene-cost topic should look at it.
- Filament's arena sizes (read): handle arena `FILAMENT_OPENGL_HANDLE_ARENA_SIZE_IN_MB "4"`, render-pass arena 3 MiB,
  per-frame commands 2 MiB, minimum command buffer 2 MiB (`resources/filament/CMakeLists.txt:108-120`). All but the
  handle arena can be raised at run time through `Engine::Config` (`commandBufferSizeMB`, `perRenderPassArenaSizeMB`,
  `perFrameCommandsSizeMB`, `minCommandBufferSizeMB`; `filament/include/filament/Engine.h:220-294`); the handle arena
  is a Filament CMake cache value, which `cmake/GameEngineSceneRenderer.cmake:17-26` could set as it already sets
  others, without touching `resources`. Raising them only moves the wall: the fix is fewer renderables.

## 2. Filament version and instancing

### 2.1 Version

- Lock: `"filament|https://github.com/google/filament|4e2df5e24d745a332faacccd5dd10660f232e514"`
  (`cmake/DependencyLock.cmake:12`).
- `D:\AI\GameEngine\resources\filament` is at that commit (`git log -1`: 2026-10-26, "Omit redundant MOT shaders from
  material packages (#10704)"); `git describe`: `rc/1.80.0-cut-6-g4e2df5e24`; the newest header in
  `RELEASE_NOTES.md:10` is `v1.80.0`. So: **Filament 1.80.0's release cut plus 6 commits on main**; there is no
  `v1.80.0` tag in the checkout.
- Backends: OpenGL only (`FILAMENT_SUPPORTS_OPENGL ON`, Vulkan and WebGPU off,
  `cmake/GameEngineSceneRenderer.cmake:21-23`). Materials compiled with `matc -p desktop -a opengl` on Windows and
  `-p mobile -a opengl` on Android (`:88-92, :105`). On this PC at run time: GL 4.5 context, backend feature level 3,
  engine feature level 1 (console output, `renderer_perf/run_*.out`). On the phone (Milestone 11 logcat,
  `docs/evidence/m11-phone/deadsignal_logcat.txt`): "OpenGL ES 3.2", "Backend feature level: 2",
  "FEngine feature level: 1".

### 2.2 What instancing the pinned Filament gives

| Way | Instances per renderable | Per-instance data | Source |
|---|---|---|---|
| `Builder::instances(n)` | 1 to **32,767**, silently clamped | none from Filament: the material reads `getInstanceIndex()` and fetches its own data (a texture, as `crowd.mat` does) | `RenderableManager.h:614-627`; `MAX_INSTANCE_COUNT = 32767u`, `RenderableManager.cpp:74, 488-489` |
| `Builder::instances(n, InstanceBuffer*)` | 1 to **64** (`CONFIG_MAX_INSTANCES`) | one `mat4f` local transform each, relative to the renderable's transform | `RenderableManager.h:629-654`; `RenderableManager.cpp:494-495, 509-513`; `InstanceBuffer.h:48-53, 131-140`; `InstanceBuffer.cpp:107-111` |
| Automatic instancing | merges identical primitives with the same `MaterialInstance` | none | `Engine.h:934-954` |

- **The constant:** `constexpr size_t CONFIG_MAX_INSTANCES = 64;` (8 under Emscripten without WebGPU),
  `libs/filabridge/include/private/filament/EngineEnums.h:167-177`. It sizes the per-renderable uniform block:
  `PerRenderableData data[CONFIG_MAX_INSTANCES]` at 256 bytes each (`UibStructs.h:288-301`), i.e. 16 KiB, the
  minimum UBO size Filament assumes (`CONFIG_MINSPEC_UBO_SIZE = 16384`, `EngineEnums.h:165`).
  `Engine::getMaxAutomaticInstances()` returns it (`filament/src/details/Engine.h:251-253`). The generated shaders
  declare `ObjectUniforms { PerRenderableData a[CONFIG_MAX_INSTANCES]; }` with 64 (measured: `matc --print`, 3.2).
- **The count can change without rebuilding:** `RenderableManager::setInstanceCount(instance, n)`
  (`RenderableManager.h:920-950`, `RenderableManager.cpp:1196-1219`); 0 means "not drawn"; the stored count is a
  `uint16_t`. So a renderable built for N copies can draw only the first k each frame, if the visible ones are packed
  first in its data.
- **Culling:** "All instances are culled using the same bounding box" (`RenderableManager.h:618-619, 636-637`). The
  culler works on one world AABB per renderable (`filament/src/details/View.cpp:1390-1419`;
  `Scene.cpp:248-250, 293-299`). So 20,000 copies in one renderable are drawn whenever any part of the district is in
  view. Grouping copies into renderables by mesh and by area (a tile) is what makes Filament's culling useful.
- **Per-instance picking or visibility: none in Filament.** `View::pick` returns a renderable entity and depth only
  (`filament/include/filament/View.h:870-889`). It does not matter today: the editor picks on the CPU by casting a ray
  through the frame's objects (`EditorSession::pick`, `EditorSession.cpp:1573-1582`), so instance picking and hiding
  are ours to write.
- **GL 4.1 and GLES 3.0:** instancing is `gl_InstanceID` in both (measured: the printed shaders contain
  `instance_index=gl_InstanceID` for both `#version 410` and `#version 300 es`). Crowds already draw instanced on
  Windows (M9: 952 agents in crowds, `docs/MILESTONE_9_REPORT.md:36, 46`). Instanced drawing on the phone has not been
  observed (no crowd was ever on screen there, 3.4).
- **Other options seen:** `GeometryType::STATIC` / `STATIC_BOUNDS` (immutable buffers or bounds,
  `RenderableManager.h:188-192`) - a hint, not batching. `View::setFrustumCullingEnabled` and per-renderable
  `culling(bool)` (`View.h:831`, `RenderableManager.h:387-393`).

**Reasoned conclusion for the plan:** an instance set should become, per mesh part and per tile, one renderable built
with `instances(n)` (no `InstanceBuffer`), a material like `crowd.mat` that reads the instance's matrix from a texture
by `getInstanceIndex()`, a tight box per tile, and `setInstanceCount` after the CPU has chosen what to draw. 200 meshes
over, say, 100 tiles is at most a few thousand renderables instead of 20,000, and each shares one `MaterialInstance`.
The instance texture must be written when placements change, not every frame as crowds do. Picking stays a CPU ray
test against instance boxes.

## 3. Sampling a texture in the vertex stage

### 3.1 What the pinned source allows (read)

- A material's samplers are visible to **both** stages whenever the material has a vertex block: `defaultShaderStages =
  FRAGMENT | VERTEX` unless the vertex code is empty or the material is post-process
  (`libs/filamat/src/MaterialBuilder.cpp:652-677`). A parameter can also say `stages: [vertex]`
  (`libs/filament-matp/src/ParametersProcessor.cpp:210-238`).
- Sampler budget per stage: `FEATURE_LEVEL_CAPS` gives **16 vertex and 16 fragment samplers** at feature levels 1 and
  2, 31 at level 3 (`filament/backend/include/backend/DriverEnums.h:129-139`). Filament's own per-renderable layout
  takes up to **3 vertex samplers** (morph target positions, morph target tangents, bone indices and weights;
  `libs/filabridge/src/DescriptorSets.cpp:93-95`); the per-view samplers are fragment only (`:55-86`). So a material
  has 13 vertex samplers left at feature level 1 (reasoned from those counts).
- The run-time check against the device's `GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS` exists
  (`filament/src/MaterialDefinition.cpp:232-319`) but runs only under the feature flag
  `material.check_device_sampler_limits` (`MaterialDefinition.cpp:224-225`), which defaults to false
  (`libs/utils/include/private/utils/FeatureFlagManager.h:107`). OpenGL ES 3.0 requires at least 16 vertex texture
  units (from the GLES 3.0 specification, from memory; not read here).
- In a vertex shader use `textureLod` or `texelFetch` (no derivatives there). `getUV0()` is fragment-only; in
  `materialVertex` the UV is `material.uv0` (measured: the first attempt with `getUV0()` failed to compile, below).

### 3.2 Compile proof (measured)

`vertex_texture_proof/vertex_texture.mat`: feature level 1, `instanced: true`, lit; `materialVertex` reads
`offsets` with `textureLod` (filtered) and `table` with `texelFetch` (indexed by `getVertexIndex()` and
`getInstanceIndex()`), and moves the vertex by both. Compiled with the build's host tool
`build-m8-windows-msvc-release/bin/matc.exe` (Filament 1.80.0+6, material version 80). Full log:
`vertex_texture_proof/matc_proof.txt`.

| Command | Result |
|---|---|
| `matc -p desktop -a opengl -o <scratch> vertex_texture.mat` | exit 0, 66,077 bytes |
| `matc -p mobile -a opengl -o <scratch> vertex_texture.mat` | exit 0, 68,628 bytes |
| `matc -p mobile -a opengl -l 1 -o <scratch> vertex_texture.mat` | exit 0, 68,633 bytes |
| `matc -p desktop -a opengl --print ...` | 25 shader sources, all `#version 410`; 18 of them contain `textureLod(materialParams_offsets, ...)` and `texelFetch(materialParams_table, ...)`; the first of those declares `uniform sampler2D materialParams_offsets; uniform sampler2D materialParams_table;` and writes `gl_Position`: a vertex shader |
| `matc -p mobile -a opengl --print ...` | the same with `#version 300 es` and `uniform highp sampler2D` |

The first attempt used `getUV0()` in the vertex block and failed: "'getUV0' : no matching overloaded function found"
(on both platforms). matc validates the generated GLSL with glslang, so a successful build means the vertex shader is
valid GLSL 4.10 and ESSL 3.00; it does not prove a driver runs it.

### 3.3 Run-time proof on this PC (measured)

The engine already samples three textures in the vertex stage: `crowd.mat` (`Engine/Renderer/materials/crowd.mat:30-50`,
`texelFetch` of `instances`, `positions` and `normals`). Today's run:

```
build-m8-windows-msvc-release/bin/engine_player.exe --headless D:/AI/GameEngine-Integration/Samples/PhysicsShooter
  --scene horde_arena.scene --ticks 1500 --state-every 300 --state <scratch>/horde_state.json
  --capture <scratch>/horde_1500.png --user-dir <scratch>/user        exit 0
```

The state (scratch, summarised) has `horde_alive` 22, 48, 74, 94, 94 at ticks 300, 600, 900, 1200, 1500 (phase
"lost" from 1200). The player draws the 48 agents nearest the player skinned and the rest as crowds
(`Engine/Runtime/include/engine/runtime/horde_parts.h:48`, `Engine/Runtime/src/horde_parts.cpp:160-176`), so at tick
1500 46 agents went through `crowd.mat`. The capture (`vertex_texture_proof/horde_arena_tick1500.png`, drawn in a hidden
window, GL 4.5 on the RTX 3080) shows the agents at the far side of the arena standing and walking in posed shapes. If
the vertex texture reads returned nothing, every vertex of a crowd agent would collapse onto its instance's origin and
those agents would not be visible (reasoned from `crowd.mat:35-47`). A failed bake would have printed "its clips cannot
be baked" (`horde_parts.cpp:154`); the run printed only the no-camera notice. Which figures are skinned and which are
crowds cannot be told from the picture; the count comes from the state and the budget.

Earlier run-time evidence: Milestone 9 drew 952 agents in crowds at 2.8 ms CPU / 4.5 ms GPU a frame on this PC
(`docs/MILESTONE_9_REPORT.md:36, 46`; `docs/evidence/m9-horde/crowd_1000_coming.png`).

### 3.4 The phone: not proved

- `crowd.filamat` compiled for mobile is in all three APKs (measured: `unzip -l` lists
  `assets/materials/crowd.filamat`, 73,999 bytes, in `DeadSignal.apk`, `PhysicsShooter.apk` and `ThirdPerson.apk`).
  The renderer loads it at start and throws if Filament refuses it (`DesktopRenderer.cpp:491`,
  `FilamentUtilities.hpp:21-27`); on the phone all three games started and drew at 59.8-59.9 fps
  (`docs/evidence/m11-phone/phone_checks.txt`). So the package parses on the Adreno 611.
- That is not a proof: shaders are compiled by the driver when first drawn, the device sampler check is off (3.1), and
  no crowd was ever drawn on the phone (the checks stopped at the title screens; the horde needs more than 48 agents).
- **What a phone proof needs:** the phone paired, and either (a) a device test that draws one crowd instance from a
  known vertex animation texture and reads the pixels back (none exists; `engine_renderer_tests` prints no cases on
  Android, `phone_checks.txt`), or (b) the horde arena played on the phone past 48 agents, by hand (the phone refuses
  adb input) with a screenshot and the logcat. Recording `GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS` would need Filament's
  context logging, which our Release build does not print (`OpenGLContext.cpp:181-200` is inside `#ifndef NDEBUG`;
  the Milestone 11 logcat has no such line).

## 4. Level of detail

- **Filament: none.** No LOD selection in `RenderableManager`; the only "level" parameter is in `morphing(level, ...)`,
  and "only 0 can be specified" (`filament/include/filament/RenderableManager.h:577-585`). Choosing a level is the
  application's job: swap the primitive's index range or the renderable, or set instance counts per level.
- **Our pipeline: none.** No LOD, simplification or meshoptimizer use anywhere in `Engine/` (searched). The only level
  of detail is the horde's skinned-near / crowd-far split (`horde_parts.h:10, 48`). `MeshData` has one index buffer and
  submeshes as ranges of it (`DesktopRenderer.cpp:363-393`), so LODs could be extra index ranges in the same buffers.
- **meshoptimizer is already in the pinned Filament tree:** `resources/filament/third_party/meshoptimizer`, version
  0.18 (`src/meshoptimizer.h:15`, `#define MESHOPTIMIZER_VERSION 180`), MIT licence (Copyright (c) 2016-2022 Arseny
  Kapoulkine, `LICENSE`). It has `meshopt_simplify` (`meshoptimizer.h:339`, quadric error, with
  `meshopt_SimplifyLockBorder`, `:321`), `meshopt_simplifySloppy` and `meshopt_simplifyScale`. Filament adds it with
  `add_subdirectory(${EXTERNAL}/meshoptimizer/tnt)` (`resources/filament/CMakeLists.txt:982`) for gltfio, geometry and
  filameshio; our build folder has the configured target
  (`build-m8-windows-msvc-release/Engine/Editor/filament/third_party/meshoptimizer/tnt`) but no built library,
  because nothing of ours links it. Linking that target would be no new download, but it is a new library in the
  engine, so it still belongs in the plan as the user's decision. 0.18 has no attribute-aware simplification (not in
  its header); newer releases add it (from memory). glTF-Transform (pinned, JavaScript) has `simplify.ts`, a tool path
  outside the C++ build.

## 5. Occlusion culling

- **Filament: frustum culling only**, one AABB per renderable, on the main thread in one pass ("~100us for 4000
  primitives on Pixel4", `View.cpp:1413-1418`), plus a second culling pass for shadow casters per light
  (`View.cpp:805-893`). No occlusion queries in the GL backend (search for `OcclusionQuery`/`GL_ANY_SAMPLES_PASSED`
  found only WebGPU placeholders) and no Hi-Z. "Ambient occlusion" in our code is SSAO, unrelated.
- **Engine: none.** No CPU culling before submission; every mesh entity becomes a renderable each frame. Crowds are
  never culled (`culling(false)`, `DesktopRenderer.cpp:851`).
- Every scene renderable casts shadows (`:913`); with the default "medium" quality that is 3 cascades of 2048
  (`:1115-1117`), so shadow passes re-cull and redraw casters per cascade (reasoned from Filament's shadow code paths
  listed above; not measured separately).
- Reasoned for the plan: with instancing per tile, CPU occlusion (a small software depth buffer of the nearest building
  boxes) would choose per tile and per instance what to pack before `setInstanceCount`, the same hook LOD needs.

## Files

- `docs/evidence/m12-audit/renderer.md` - this report.
- `docs/evidence/m12-audit/vertex_texture_proof/vertex_texture.mat` - the proof material.
- `docs/evidence/m12-audit/vertex_texture_proof/matc_proof.txt` - matc commands, exit codes, sizes, shader excerpts.
- `docs/evidence/m12-audit/vertex_texture_proof/horde_arena_tick1500.png` - headless capture with crowd agents.
- `docs/evidence/m12-audit/renderer_perf/gen_boxes.py` - scratch scene generator used for 1.3 (`python -I gen_boxes.py <folder> <count>`).
- `docs/evidence/m12-audit/renderer_perf/perf_<n>.txt`, `perf_<n>_r2.txt` - editor perf logs; `run_<n>*.out` - console output (Filament warnings).

## Not done or not checked

- Nothing on the phone (unpaired; Milestone 11 logs only).
- No GPU timing worth quoting (hidden window).
- The cost split inside "UI + snapshot" (ImGui Hierarchy vs snapshot vs extract) was not measured; it needs a timer
  inside `EditorSession::frame` or a profiler run.
- No run with Filament's arenas raised (needs a code change to pass `Engine::Config`).
