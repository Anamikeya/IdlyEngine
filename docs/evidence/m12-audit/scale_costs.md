# M12 audit: where cost grows with entity count

Topic "scale-costs". Branch `milestone-12` at `7469abc`, no engine code changed. Written 2026-12-17.

## How this was measured

- **Machine:** AMD Ryzen 7 5800X (8 cores), Windows 10 Pro 19045. Every number below is CPU time on this machine.
  No GPU time was measured (nothing here drew a frame).
- **Binaries:** the Release build in `build-m8-windows-msvc-release` (libraries and `bin/` of 2026-12-14 18:19-18:21).
  No commit after that touches `Engine/Scene`, `Engine/Commands`, `Engine/Editor`, `Engine/Runtime` or `Engine/Remote`
  (`git log --since="2026-12-14 18:00"` is empty for them), so the binaries match the source cited here. No CMake
  build was run.
- **Scratch benchmarks**, compiled with `cl` (the build's own flags, `/O2 /Ob2 /DNDEBUG -MD`, from `build.ninja`) and
  linked against the built `.lib` files. Sources and outputs are kept beside this file in `scale_costs/`:
  - `scale_bench.cpp`: the command bus, snapshot, dirty check, save and load at 1,000-20,000 entities
    (`scale_bench_output.txt`).
  - `sel_bench.cpp`: `SelectionSet` and per-entity scene lookups (`sel_bench_output.txt`).
  - `play_bench.cpp`: a play session on a placeholder district: one tick, the physics sync, the snapshot,
    `scene_parts` and `extract_frame` (`play_bench_output.txt`).
  - `rows_bench.cpp`: ImGui with the null backend (no window), N hierarchy-like rows, all submitted vs
    `ImGuiListClipper` (`rows_bench_output.txt`).
  - `make_district.py` and `time_headless.py`: placeholder districts (boxes on a grid: MESH cube, static BODY, one box
    COLLIDER each, plus a ground, a camera and a light) timed through `engine_player.exe --headless`
    (`headless_timing_output.txt`). This is a scratch generator for this audit only, not the milestone's generator.
- The entity used in `scale_bench` is a placed piece as M12 will have it: a name, a MESH with a model ref and a
  material ref (strings), a static BODY and one box COLLIDER. `sizeof(EntityRecord)` is **1,192 bytes**
  (`sizeof(Components)` 1,064) before its heap strings and vectors.
- **Measured** means one of the runs above produced the number. **Reasoned** means it is read from the code and
  not timed; each is marked.

## The "32 ms per edit step at 10,000 entities" figure

- Where: `docs/EDITOR_UX_PLAN.md:265` (risk 2), `:325` (Phase 1 known limits), `:368` (repeated later).
- What produced it: `Tests/Editor/editor_ux_tests.cpp:843-866`, `live_drag_cost_on_ten_thousand_entities`. It fills
  an `EditorSession` with 10,000 entities that each have a default `MeshComponent` only, selects the first, and times
  20 `update_drag` + `dirty()` pairs. It prints the number and asserts nothing. It is a normal CTest case
  (`editor_ux_tests.live_drag_cost_on_ten_thousand_entities`) and can be rerun:
  `.\editor_ux_tests.exe --run live_drag_cost_on_ten_thousand_entities` from `bin`.
- When: the test arrived in `91337e2` (2026-10-30). On 2026-11-06, `f06fbd7` ("M6 slice 6 ... changes committed in
  place") added `execute_moves` and `execute_in_place` to the bus, so a move no longer copies the scene.
- **Rerun today (measured): 5.26, 3.58, 3.60 ms** per step (`scale_costs/live_drag_rerun_output.txt`). The 32 ms is
  stale. The brief's cause ("CommandBus::execute copies the scene") is no longer true for moves, renames and component
  sets; it is still true for create, delete, duplicate, reparent, replace, undo, redo and cancelling a drag (below).
- What is left in that 3.6 ms is almost all `dirty()`, which still snapshots and compares the whole scene once per
  revision. With the heavier piece record above it is **9.6 ms at 10,000 and 21.9 ms at 20,000** (measured,
  `dirty_ms`). The test's entities carry no strings or colliders, which is why it reads lower.

## Summary

Sizes are entities (placed pieces). "20k" columns are measured unless marked (r) for reasoned.

| # | Site | Path | Cost per | Complexity | 20k |
|---|---|---|---|---|---|
| 1 | `dirty()` | `EditorSession.cpp:424-430` | each new revision (every drag frame) | O(N) copy + compare | 21.9 ms |
| 2 | Whole-scene bus path (create, delete, duplicate, reparent, replace) | `CommandBus.cpp:221-344` | each command batch | O(N log N) | 126 ms (one create), 119 ms (one delete) |
| 3 | Undo / redo | `CommandBus.cpp:432-466` | each undo | O(N log N) | 78 ms (undo of one move) |
| 4 | Cancel a drag (Esc) | `CommandBus.cpp:181-204` | each cancel | O(N log N) | 76 ms |
| 5 | Bulk create in 256-command batches (import, fill) | #2 repeated N/256 times | one import | O(N^2 / 256) | 4.97 s |
| 6 | Load (read + ReplaceScene) | `Serialization.cpp:434-705`, `EditorSession.cpp:516` | each open | O(N log N), slow constant | 349 + 147 ms |
| 7 | Save (write) | `Serialization.cpp:297-432`, `EditorSession.cpp:493` | each save | O(N) | 441 ms, 8.77 MB |
| 8 | `Scene::snapshot()` (used by ~30 callers) | `Scene.cpp:364-375` | each call | O(N log N) | 13.2 ms |
| 9 | Physics bridge sync, edit mode and play | `scene_physics.cpp:767-769`, `472-` | every editor frame and every tick | O(N log N), a full `inspect` per body | 12.2 ms |
| 10 | Frame extract: snapshot + `scene_parts` + `extract_frame` | `EditorSession.cpp:1295-`, `frame_parts.cpp:25`, `RenderSnapshot.cpp:78` | every frame | O(N log N) | 12.3 + 9.5 + 7.0 ms |
| 11 | Headless tick (no game, static boxes) | player headless | every tick | O(N) | 54.9 ms/tick |
| 12 | Hierarchy panel | `HierarchyPanel.cpp:258-310`, `99-188` | every frame | O(N) snapshot + O(N) rows, no clipper | 13.2 + 7.3 ms (+ map build (r)) |
| 13 | Viewport markers, horde guides | `ViewportPanel.cpp:528-551`, `EditorSession.cpp:2019` | every frame (markers on by default) | O(N) snapshot each | 13.2 ms each (r: one snapshot) |
| 14 | Collider outlines (on by default) | `ViewportPanel.cpp:510-526`, `scene_physics.cpp:1509` | every frame | O(N) lines | not measured (r: about 240,000 lines) |
| 15 | Selection as a vector | `Selection.hpp:30, 38-45`; `EditorSession.cpp:198, 238, 245` | per contains | O(S) per lookup, O(S^2) set | 22 ms to select all |
| 16 | Quick Open | `WorkflowPanels.cpp:33-110` | every frame while open | O(N) snapshot + items + rank + rows, no clipper | over 20 ms (r) |
| 17 | MCP `scene_entities` | `RemoteTools.cpp:605-626` | each page | O(N) per page | about 15 ms a page (r) |
| 18 | Headless / MCP `game_state` JSON | `headless.cpp:120-139`, `RemoteTools.cpp:735` | each state line | O(N) output | 3.18 MB per line |
| 19 | Picking | `EditorSession.cpp:707-723` | each click | O(N) | small (r), not a problem |
| 20 | Asset Browser | `AssetPanel.cpp:399-590` | every frame | O(assets), no clipper | not entity-bound |
| 21 | Transform propagation | `Scene.cpp:400-462` | each move | O(moved subtree) | fine |
| 22 | Play start | `play_session.cpp:24-50` | each Play | O(N log N) + body builds | 327 ms |

All of 1, 8-14 run on every editor frame at once. At 20,000 pieces the timed ones add to about 83.4 ms of CPU per
editor frame during a gizmo drag, and about 110 ms with the markers' and horde guides' 13.2 ms each, which were not
timed (one snapshot each, reasoned) (correction from `plan_factcheck.md` 6) (see "A gizmo drag, step by step"), before the renderer's own per-object work,
which was not measured.

## Measured tables

`scale_bench` (ms, best single run of two; `scale_costs/scale_bench_output.txt`):

| N | fill (N/256 batches) | snapshot | dirty | 1 move | move in drag | SetMesh | 1 create | 1 delete | undo move | write | bytes | read | ReplaceScene | cancel drag |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1,000 | 15 | 0.62 | 0.62 | 0.017 | 0.0017 | 0.009 | 4.5 | 4.1 | 2.4 | 21.9 | 429,269 | 17.4 | 5.1 | 2.7 |
| 5,000 | 290 | 3.3 | 5.6 | 0.015 | 0.0021 | 0.009 | 28.9 | 27.2 | 19.6 | 109.5 | 2,174,287 | 86.2 | 30.0 | 16.9 |
| 10,000 | 1,234 | 6.4 | 9.6 | 0.015 | 0.0022 | 0.010 | 69.3 | 66.1 | 35.0 | 217.5 | 4,351,369 | 173.1 | 64.9 | 37.4 |
| 20,000 | 4,974 | 13.2 | 21.9 | 0.018 | 0.0023 | 0.010 | 126.2 | 119.2 | 77.8 | 441.3 | 8,765,206 | 348.7 | 146.9 | 76.4 |

The same fill inside one transaction (one undo step, as an import must be) took 15 / 308 / 1,248 / 4,966 ms: the
transaction adds nothing measurable, the whole-scene copy per batch is the cost.

`play_bench` (ms per tick, mean of 120 ticks; placeholder district, no game, no scripts;
`scale_costs/play_bench_output.txt`):

| pieces | read | Play start | tick | physics sync | snapshot | scene_parts | extract_frame |
|---|---|---|---|---|---|---|---|
| 1,000 | 15.1 | 13.7 | 0.57 | 0.40 | 0.46 | 0.40 | 0.25 |
| 5,000 | 72.6 | 70.2 | 3.80 | 2.77 | 2.78 | 2.07 | 1.53 |
| 10,000 | 163.0 | 161.0 | 8.24 | 6.26 | 6.37 | 4.61 | 3.52 |
| 20,000 | 311.7 | 327.1 | 16.17 | 12.16 | 12.34 | 9.45 | 6.99 |

The tick contains one physics sync; the "physics sync" column is a second call, which costs the same because it does
the same per-entry work (the bodies are static and do not move). So at 20,000 static pieces about 12 of the 16 ms tick
is the physics bridge reading records, not Box3D stepping.

`engine_player --headless`, wall time, 1 tick vs 301 ticks (`scale_costs/headless_timing_output.txt`):

| pieces | 1 tick (s) | 301 ticks (s) | per tick (ms) | state line |
|---|---|---|---|---|
| 0 | 0.062 | 0.076 | 0.05 | 587 B |
| 1,000 | 0.107 | 0.597 | 1.63 | 157,224 B |
| 5,000 | 0.244 | 3.550 | 11.0 | 789,890 B |
| 10,000 | 0.432 | 7.740 | 24.4 | 1,507,571 B |
| 20,000 | 0.834 | 17.310 | 54.9 | 3,184,578 B |

The headless loop does a tick and a frame (no draw) per tick (`docs/PLAYER.md`, "Headless"), so 54.9 ms is roughly
the play_bench tick + snapshot + scene_parts + extract (45 ms) plus the player frame's animator and emitter passes
over the same records. **At 20,000 pieces the CPU cannot hold 60 ticks a second today, before any drawing.**

`sel_bench` (ms; `scale_costs/sel_bench_output.txt`): `SelectionSet::set` of all N ids 0.07 / 1.43 / 5.60 / 22.09;
N `contains` against a selection of all N 0.06 / 1.41 / 5.59 / 22.42; N `inspect` 0.31 / 2.12 / 4.29 / 8.75 (about
0.44 µs each); N `local_transform`, `world_transform` or `parent_of` about 1.0-1.2 ms at 20,000 (0.05 µs each).

`rows_bench` (ms per ImGui frame, null backend; `scale_costs/rows_bench_output.txt`): every row submitted
0.37 / 1.75 / 3.45 / 7.26; with `ImGuiListClipper` 0.038 at every size.

## Site by site

### 1. `dirty()`

`EditorSession.cpp:424-430`: when `bus_.revision()` has moved, `scene_.snapshot().entities != clean_`. `clean_` is a
full copy of the entities kept since the last save (`mark_clean`, `:431`). Cached per revision, so idle frames are free,
but every drag frame makes a new revision, and the title bar (`EditorUI.cpp:64`), the viewport title
(`ViewportPanel.cpp:49`), the status line (`EditorUI.cpp:254`) and MCP `editor_state` (`RemoteTools.cpp:532`) read it.
Cost: one O(N log N) snapshot (each entity a `std::map` lookup and a full `EntityRecord` copy with its strings) plus an
O(N) deep compare. Memory: a second full copy of the scene lives in `clean_` (about 24 MB of records alone at 20,000).

**Fix:** a "saved revision" scheme instead of a content compare. Keep, per entity, nothing; keep instead the set of
entity IDs whose record differs from the saved one, maintained from the bus's deltas: every `finish()` (and undo, redo,
abort) reports the deltas it applied (`History::deltas` already has `before`/`after`), and the session compares each
changed entity's new record with its saved record only. A cheap version: a per-entity "saved copy" map filled lazily on
first change since save (copy-on-first-write), and a counter of entities that differ. Then `dirty()` is O(1), and a
change costs O(changed).

**Risk:** dirty must stay content-based, as now: moving something and moving it back, or undoing to the saved state,
must read clean (the tests rely on it, e.g. play/stop). The per-entity compare keeps that. `ReplaceScene` (load, new
scene) resets the saved map. `next_id` is not part of `clean_` today and should stay out. No effect on saves or undo.

### 2-5. The whole-scene path of `CommandBus::execute`

`CommandBus.cpp:217-220` routes a batch of only `SetTransform` to `execute_moves` (`:403-431`) and a batch of only
in-place commands (rename, transform, any component set) to `execute_in_place` (`:360-401`). Both cost what they
change: measured 0.018 ms for one move with history and 0.0023 ms for one move inside a drag transaction, flat from
1,000 to 20,000.

Everything else (`CreateEntity`, `DeleteEntity`, `SetParent`, `ReplaceScene`, `DuplicateEntity`, `:65-68`) takes the
whole-scene path, `:221-344`:
`scene_.snapshot()` (N inspects) → `records()` into a `std::map` (N copies) → `staged = original` (N copies) →
`snapshot(staged)` (N copies) → `Scene::validate` (`matrices`, `Scene.cpp:288-323`: N world matrices in maps) → a
diff of every record (`:328-335`) → `Scene::commit` (`Scene.cpp:514-574`: `matrices` again, then for every entity
compare-and-set of name, parent, transform, all 12 components and the world matrix, then rebuild `children_` and bump
`structure_revision_`). Measured 126 ms for one create at 20,000. Delete, duplicate and reparent also build a
`children` map of the whole scene inside the visit (`:244-246`, `:292-294`).

Undo and redo (`replay`, `:432-466`) and cancelling an open transaction (`abort_transaction`, `:181-204`) also go
through `snapshot()` + `records()` + `Scene::commit()` of the whole scene, even when the step was a single move.
Measured: undo of one move 78 ms, Esc on a drag 76 ms at 20,000.

Bulk creation is the worst case. A batch is capped at 256 commands (`CommandBus.hpp:149`), so an import of N pieces is
N/256 batches, each O(current N): O(N^2/256). Measured 4.97 s for 20,000 pieces, and the same inside one transaction.
`merge()` (`:140-148`) also does a linear `find` per delta into the open transaction's list, so a transaction's merge is
O(D^2) in the deltas it holds; it did not show at these sizes for creates but it will for a 20,000-entity multi-drag
(see 15).

**Fix: command-local undo records and an incremental structural commit.**
- Make create, delete, duplicate and reparent in-place too: stage only the entities they touch (the new ones; the
  deleted subtree; the duplicated subtree; the moved entity), validate only what they touch (IDs below `next_id`, parent
  exists, no cycle via a walk up from the new parent, the moved subtree's world matrices), and commit with a
  `Scene::commit_structure(added, removed, changed)` that creates or destructs only those flecs entities, patches
  `children_` for the parents involved, recomputes world matrices for the affected subtrees (as `moved_worlds` does)
  and bumps `structure_revision_` once. `Scene::children_` (`Scene.hpp:268`) already lets delete and duplicate find a
  subtree without scanning the scene.
- Undo, redo and abort replay `History::deltas` through the same incremental commit instead of `snapshot()` +
  `commit()`: each delta is "this id: before → after", which is exactly an add, remove or change. The conflict check
  (`:450-452`) only needs `inspect(d.id)` per delta.
- Raise or remove the 256-command batch cap for imports, or add a bulk `CreateEntities` command, so an import is one
  batch and one incremental commit: O(N log N) once.
- `merge()`: index the open transaction's deltas by id (`std::unordered_map<EntityId, size_t>`) so merging is O(1) per
  delta. Keep the vector for order.
- `ReplaceScene` stays a whole-scene commit; it is a load.

**Risk:** this is the riskiest change of the slice. The in-place paths of `f06fbd7` set the pattern and the guard:
`Engine/Core/tests/CoreTests.cpp:131` (`in_place_matches_whole_scene`) plays the same batches through both paths and
compares scenes, world matrices to the bit, receipts, errors and undo history. Extend it to every structural command,
to undo/redo/abort, and to mixed batches, keeping the whole-scene path as the reference implementation behind a test
switch. Points to hold exactly: error codes and the `operation` index of the failing command (the whole path validates
the full scene after the batch, `:320-326`, and reports `batch.size() - 1`; an incremental path must report the same
index and the same message for the same bad batch); `Receipt::created` order (breadth first for duplicates);
`next_id` never recycled; a batch that changes nothing keeps the revision and records no step (`:336-339`);
`structure_revision_` moves exactly when it moves now (the physics bridge and `TransformHistory` key on it).
Byte-identical saves are not at risk from the bus: the saved bytes come from `snapshot()` order (ID order from
`entities_`, a `std::map`), which an incremental commit does not change.

### 6-7. Save and load

`read_scene` (`Serialization.cpp:434-705`) is O(N log N) (an `index` map, `:480-485`), but its constant is high: the
`Reader` takes one character at a time through `istream::get` and `peek` (`:40-49`, `:55`, `:65`) and builds each token
in a `std::string`. Measured 349 ms for 8.77 MB (25 MB/s). The file limit is 64 MiB (`:35`); at about 440 bytes per
placed piece (MESH with refs, BODY, COLLIDER) that is about 150,000 pieces, so 20,000 fits.
`write_scene` (`:297-432`) is O(N) with `iostream` and `setprecision(17)`: measured 441 ms (20 MB/s); it validates the
whole scene first (`:298`). `EditorSession::save` adds a snapshot (`:500`) and `mark_clean` another (`:431`).
`EditorSession::load` adds `ReplaceScene` (147 ms measured; whole-scene path) and `mark_clean`. The load also records an
undo step whose deltas hold every entity twice-optional (`History::deltas`), so the history holds a full copy of the
scene per load or import step (128 steps kept, `CommandBus(Scene&, 128)`).

**Fix:** read the whole file into memory once (keeping the 64 MiB limit) and parse from a `std::string_view` with
`std::from_chars`, same tokens, same checks, same error texts. Write with `std::to_chars(..., chars_format::general,
17)` into a buffer instead of `ostream <<` per field. Skip the second snapshot in save (write from the one snapshot,
then hand it to `mark_clean`).

**Risk: byte-identical saves.** The writer's numbers come from `defaultfloat` with `setprecision(17)`, which is
`%.17g`. `to_chars(general, 17)` gives the same digits but differs in formatting edge cases to check: exponent form
(`1e+20` vs `1e+020` is not an issue on MSVC's iostream, but must be proven), `-0` and the sign of zero, and integers in
`uint64_t` (`category`/`mask`, `std::dec`). `std::quoted` escaping of names must stay byte for byte. Guard: write every
`.scene` in the repo (samples, templates, Dead Signal, test fixtures) with the old and new writer and compare bytes in a
test before switching; keep the old writer in the test as the reference. The reader must keep every refusal
(`malformed_serialization`, `bounded_parser_and_stream_flags` in `CoreTests.cpp:740`, `:940`).

### 8. `Scene::snapshot()` and its callers

`Scene.cpp:364-375`: for every entity in `entities_` (a `std::map<EntityId, flecs::entity_t>`, `Scene.hpp:267`), a
full `inspect()` (`:351-362`): 12 flecs `get`s and a copy of every component, strings and vectors included. Measured
13.2 ms at 20,000. About 30 call sites copy the whole scene to read a little of it. The ones that run every frame or
every tick:

| Caller | Line | When |
|---|---|---|
| `EditorSession::frame` | `EditorSession.cpp:1301` | every editor frame |
| `EditorUI::hierarchy` | `HierarchyPanel.cpp:263` | every frame the panel is open (default open) |
| `EditorUI::markers` | `ViewportPanel.cpp:533` | every frame with markers on (default on) |
| `horde_guides_overlay` → `horde_guides` | `HordePanel.cpp:86`, `EditorSession.cpp:2021` | every frame with markers on |
| `EditorSession::dirty` | `EditorSession.cpp:426` | every frame with a new revision |
| `picker_window` (Quick Open) | `WorkflowPanels.cpp:50` | every frame while open |
| `PlayerGame::frame` | `player_game.cpp:259` | every player frame, and every headless tick |
| `write_state` | `headless.cpp:121` | every state line |
| `ScriptWorld::find`, `children` | `script_world.cpp:267`, `:277` | every Lua `find`/`children` call |
| `TransformHistory::refresh` | `transform_history.cpp:20` | each tick when the structure changed |
| physics sync on a structure change | `scene_physics.cpp:719` | each structure change |

Others run on commands: `selection_subtrees` (`EditorSession.cpp:664`, which also walks every entity's parents with
full `inspect`s, so O(N * depth) record copies; used by hide, copy, snap and the V-snap of `nearest_vertex`),
`set_flag_on_subtree` (`:825`), `copy_selection` (`:919`), `reference_edits` (`:993`), `environment()` (`:1924`,
`:1928`), `select_all` (`:242`), MCP tools (`RemoteTools.cpp:610`, `:634`, `:693`), `Game::create` (`game.cpp:1394`),
`ScriptWorld::create`/`attach_new` (`script_world.cpp:94`, `:114`), `GameContent` used-asset scan
(`game_content.cpp:298`).

**Fix:** stop copying records to read them. Add cheap views on `Scene`: `for_each(fn(const EntityView&))` that hands
out references (name, parent, transform, `const Components*`-style accessors through flecs `get`) without copying, and
narrow queries: `ids()`, `children_of(id)` (from `children_`), `find_by_name`, `with<Component>` iteration through a
flecs query. Cache what per-frame code needs between structure revisions: the frame's mesh list (entity, look) only
changes when `structure_revision()` changes (component sets bump it, `Scene.cpp:505`), and between those only
transforms change. So `frame()` can keep the built `MeshBinding`s keyed by structure revision and refresh only world
transforms and outlines. The hierarchy can keep its `records`/`children` maps keyed by structure revision (names are
structural too).

**Risk:** none to undo, transactions or saves (read-only). The flecs references are valid only until the next commit
on the owner thread; views must not be held across `execute`. Determinism: iteration order must stay ID order wherever
it is observable (the headless JSON lists entities in snapshot order; Lua `find` returns the first by ID).

### 9. Physics bridge sync

`ScenePhysics::sync` (`scene_physics.cpp:699-770`) re-mirrors components only when `structure_revision()` changed
(`:716`), which is good, but then calls `sync_entry` for every entry, every call (`:767-769`). `sync_entry`
(`:472-`) starts with `scene.inspect(id)` (a full record copy, used for `record->parent` only) and
`scene.world_transform(id)`, then returns early when nothing moved. The editor calls it every frame
(`EditorSession::sync_physics`, `:1569`, from `frame()`, `:1296`), and a run calls it every tick (`fixed_update`,
`:866-`). Measured 12.2 ms at 20,000 static pieces, of 16.2 ms per tick. `pending_transforms` also inspects per
published body (`:807`), which is fine (only moving bodies).

**Fix:** replace `inspect` with `parent_of` (0.05 µs instead of 0.44 µs), and skip static entries whose world transform
cannot have changed: keep a set of "entries to check" fed by the scene's changes (a per-scene "transform generation"
counter per entity, or the bus's committed IDs), plus kinematic and dynamic entries, which are few. Then a tick of a
static district costs what moves.

**Risk:** physics results must not change (headless JSON and replays are byte-checked). The early-out already decides
"nothing to do" from `synced_world == world`; skipping a check that would have returned early changes nothing, as long
as every way a world matrix changes (own move, parent move, reparent, scale) marks the entry. `check_dynamic_hierarchy`
runs on every sync for dynamic bodies only; keep that.

### 10. Frame extract

`EditorSession::frame` (`:1295-1388`): `sync_physics`; `apply_selection_tags` (`:198-219`, builds two flecs queries
every frame and checks `selection.contains` linearly for each tagged entity); a full snapshot; `animator_inputs` and
the graph issues pass over every record; a `parents` map of every entity (`:1312-1313`); `runtime::scene_parts`
(`frame_parts.cpp:25-129`: a `by_id` map of all records, `:62-64`, then per mesh `look_of` with up to four
`content.resolve` lookups, `drawn`, `shown_pose`, `placed_on_joint` → `options.world` → `TransformHistory::drawn_world`
in Play, `outline_of` walking parents); `emitter_inputs` over every record again; then `renderer::extract_frame`
(`RenderSnapshot.cpp:78-191`: a `std::set` of seen entities, per-binding validation, `scene.world_transform` per mesh,
copy, then sorting all objects by entity). Measured at 20,000: snapshot 12.3, `scene_parts` 9.5, `extract_frame` 7.0 ms.
The desktop renderer's `sync_objects` (`DesktopRenderer.cpp:892-962`) then does, per object, a `std::map` find, a
`parameters()` build and compare per part, and `setTransform`; and a `std::set` insert per object for `live` and
`used_meshes`. Not measured (it needs a window); reasoned to be another several ms at 20,000.

**Fix:** see 8: cache bindings per structure revision and refresh transforms; replace the `std::set`/`std::map` per
frame with flat vectors indexed by a dense entity index; skip hidden entities without building their binding. Slice 2
of the brief (many copies of one mesh without one entity each) removes most of this for placed pieces anyway: an
instance set is one record and one binding, not 20,000.

**Risk:** drawing only. Ticks, headless JSON and replays do not read the frame (`play_session.h:102`), except that the
headless loop makes a frame each tick for poses and effects; the frame's content must stay the same.

### 11. Headless tick and the state JSON

Per tick: the play tick (physics sync, 9), `TransformHistory::begin_tick` and `end_tick`
(`transform_history.cpp:26-49`: two `local_transform` lookups per entity, and a copy of the ID list), and the player
frame (10). 54.9 ms per tick at 20,000 static boxes (measured). The state JSON (`headless.cpp:120-139`) lists every
named entity with its transform and world position: 3.18 MB per line at 20,000 (measured), so `--state-every 60` over
600 ticks writes about 35 MB. MCP `game_state` returns the same text in one message (`RemoteTools.cpp:735-753`).

**Fix:** 9 and 10 for the tick. `TransformHistory` can record only entities that the tick's commits touched (the bus
knows them) instead of reading all before and after. For the JSON: the brief requires today's games' JSON unchanged, so
the listing must stay for existing scenes; placed pieces held in an instance set (slice 2) are not entities and do not
appear. If placed pieces stay entities, add an opt-in filter (e.g. `--state-entities named|moved|none`) whose default is
today's output.

**Risk:** `TransformHistory` decides what is drawn between ticks only; a missed entity would draw at its tick position
(a visible stutter, not a state change). Determinism unaffected.

### 12. Hierarchy panel

`EditorUI::hierarchy` (`HierarchyPanel.cpp:258-310`) snapshots the scene every frame and moves every record into
`records` and `children` maps (`:263`), then calls `tree_node` (`:99-188`) for every root, recursively for open nodes,
with no `ImGuiListClipper`. Each row: `TreeNodeEx`, four `mark()` string concatenations (`:114-115`, `:176`, `:178`;
built even when `--ui-map` is off, because the argument is built before `mark` checks `ui_map.enabled()`), a tooltip
string built per row (`:175`), `session.hidden` twice, `session.locked` twice, `selected().contains` (linear, 15).
`folder_node` (`:186-`) scans all folder members per folder. Measured: rows alone 7.3 ms at 20,000 (`rows_bench`,
an approximation of `tree_node`), plus the 13.2 ms snapshot, plus building the two maps (not measured).

**Fix:** keep `records`/`children` per structure revision (8); flatten the visible tree into a row list (depth, id)
rebuilt when the structure, the open state, the search or the folders change; draw it with `ImGuiListClipper`
(0.038 ms at every size, measured); build `mark` strings only when the UI map is on.

**Risk:** real-input scripts find rows through `--ui-map` (`Row.<name>`, `RowAt.<n>`). With a clipper, rows that are
off screen are not marked; that is already true today, since `mark` only records items that are visible
(`CommandUI.cpp:47`). `RowAt.<n>` must keep counting rows in tree order including the clipped ones (use the flattened
index, not the drawn index). Keyboard navigation and "reveal the selection" (`open_path`, `:290-295`) need the row's
index to scroll to: `ImGui::SetScrollY(index * row_height)`. Drag and drop onto rows is unaffected.

### 13-14. Viewport overlays

`markers()` (`ViewportPanel.cpp:528-551`) snapshots every frame to find lights and cameras (markers are on by default,
`EditorUI.hpp:157`). `horde_guides_overlay` (`HordePanel.cpp:84-`) → `horde_guides()` (`EditorSession.cpp:2019-`)
snapshots every frame to find `horde_spawner` behaviors. `collider_outlines` (`ViewportPanel.cpp:510-526`, colliders on
by default, `EditorUI.hpp:71`; `include_static` true, `scene_physics.h:201`) asks the bridge for every collider's lines
every frame and projects each line through ImGui; a box is drawn as its edges, so 20,000 boxes are on the order of
240,000 `AddLine` calls a frame (reasoned, not measured).

**Fix:** keep the light, camera and spawner lists per structure revision (a flecs query `with<LightComponent>` etc.);
draw collider outlines only within a distance of the camera, or for the selection, above a count threshold; or cache
the projected lines while the camera and scene do not move.

**Risk:** none to edits or saves. Real-input scripts that look for marker positions keep working if the lists are the
same.

### 15. Selection

`SelectionSet` keeps a `std::vector` and `contains` is a linear `find` (`Selection.hpp:30`); `set` de-duplicates with a
linear find per item, O(S^2) (`:38-45`). Measured: selecting all 20,000 takes 22 ms; 20,000 `contains` against that
selection 22 ms. Callers per frame: `tree_node` per row (`HierarchyPanel.cpp:108`), `apply_selection_tags` per tagged
entity (`EditorSession.cpp:203`), `collider_outlines` per line (`ViewportPanel.cpp:506`), markers.
`EditorSession::execute` calls `reconcile()` after every command (`:330`, `:345`), which `inspect`s every selected
entity (`:238`). `selection_roots` (`:245-255`) inspects every selected entity and each ancestor, and does a linear
`contains` per ancestor.

A multi-select drag of all 20,000 (reasoned from the measured unit costs): `update_drag` (`:626-643`) inspects each
(8.8 ms), then executes N/256 = 79 batches; each `execute` runs `reconcile` over 20,000 (8.8 ms each, about 0.7 s per
step), and each batch's 256 deltas are merged into the open transaction by linear search over up to 20,000 deltas
(`CommandBus.cpp:142`). That is about a second per drag frame. Not a target in the brief, but "select a block of 500
pieces and move it" is a normal edit and costs 500 x the same.

**Fix:** `SelectionSet` keeps a hash set beside the ordered vector (order and primary stay as now; `contains` O(1));
`reconcile` checks existence with `scene.native(id)` or `contains(id)` instead of a full `inspect`, and only after
commands that can remove entities (deletes, replaces, undo); `selection_roots` uses `parent_of`; `update_drag` reads
`parent_of` and the attach bone only. `merge` indexed by id (2-5).

**Risk:** listeners and `changes()` must fire exactly as now (tests count them). Selection order and primary must not
change.

### 16. Quick Open

`picker_window` (`WorkflowPanels.cpp:33-110`), every frame while open: a full snapshot (`:50`), an `Item` per entity
with three `std::string`s and a `std::function` (`:51`), every asset too (`:52-56`), a copy of every search string
(`:58-60`), `fuzzy_rank` over all (`FuzzyMatch.cpp:46-60`, a stable sort of all matches), then every ranked row drawn
with no clipper (`:81-104`). Reasoned at 20,000: the snapshot (13.2 ms) plus 20,000 rows (about 7 ms by
`rows_bench`) plus item building and ranking: well over 20 ms a frame while typing.

**Fix:** build the item list once when the picker opens (and when the structure revision changes), re-rank only when
the text changes, cap the shown list (e.g. the best 200) or clip it with `ImGuiListClipper`.

**Risk:** real-input scripts use `Picker.Item.<row>` marks; keep row numbering as ranked order.

### 17. MCP `scene_entities`

`RemoteTools.cpp:605-626`: paged (`limit` 200 by default, `cursor`), but each page takes a full snapshot (`:610`) and
`component_names` for every entity before skipping to the cursor. Reasoned: about 15 ms per page at 20,000 on the
editor thread; listing all 20,000 is 100 pages, about 1.5 s, O(N^2 / limit). `entity_get` by name (`:629-660`) and
`asset_info`'s `used_by` (`:693`) also snapshot.

**Fix:** iterate IDs from the cursor (`entities_` is ordered by ID: `lower_bound(cursor)`), read names through a view,
and only build component names for the page; let `cursor` be the last ID returned rather than a match count. Keep
`total` (needs one pass over names when a filter is given; without a filter it is `scene.size()`).

**Risk:** the MCP contract (`docs/MCP.md`) documents `cursor`; changing it from a count to an ID is a contract change
visible to clients and `Tests/Remote`, so either keep the count semantics (skip with an O(N) name filter but no record
copies) or document the change.

### 19. Picking

Viewport click: `EditorSession::pick` (`:1573-1582`) → `cast_ray` (`:707-723`): a loop over the frame's objects, a
`dmat4` inverse, a resource lookup and a box test each. O(N) per click, only on click (`ViewportPanel.cpp:99-103`);
reasoned at a few ms at 20,000. `ray_hit` (asset drop, effect placement) is the same, on demand. Holding V during a
drag calls `nearest_vertex` (`:767-`) every frame, which builds `selection_subtrees` (a snapshot plus a parent walk with
full inspects) and projects each object's box: O(N) record copies per frame while V is held.

Lua: `engine` raycasts go to Box3D (`script_world.cpp:363-370` → `PhysicsWorld::cast_ray`, `physics_world.cpp:1025`),
Box3D's own broadphase tree, so they do not scale with the scene. Lua `find(name)` and `children(id)` snapshot the
whole scene per call (`script_world.cpp:263-280`): a script calling `find` every tick costs 13 ms a call at 20,000.

**Fix:** picking is fine for M12 (one click). For instance sets (slice 2) pick against the set's bounds, then its
instances. Give `nearest_vertex` a cheap exclude set (`parent_of`). Lua `find`: a name index per structure revision;
`children`: `Scene::children_`. Lua results must stay the same (first match by ID).

### 20. Asset Browser

`AssetPanel.cpp:399-590`: `session.assets()` copies the catalogue (`EditorSession.cpp:2236`) at least twice a frame
(`:304`, `:399`); the folder tree is rebuilt from every path each frame (`:489-500`); the list view draws every row
(`:534-551`) and the grid every tile (`:555-588`), no clipper, but both skip drawing pictures when not visible. This
scales with the number of assets (about 200 meshes and their materials for the district: a few hundred rows), not with
placed pieces. Low priority; add `ImGuiListClipper` to the list view and cache the catalogue copy per database
revision if it shows in a profile.

### 21. Transform propagation

World matrices are stored (`WorldTransform` component) and updated on commit. `commit_transforms`
(`Scene.cpp:439-462`) and `commit_in_place` (`:464-512`) recompute only the moved entities' subtrees (`moved_worlds`,
`:400-437`, breadth first through `children_`). Reads are `std::map` lookups (O(log N), 0.05 µs measured). Moving a
block parent with 500 children costs 500 matrices, which is right. Only the whole-scene path recomputes every matrix
(`matrices()` twice, 2-5). No fix needed beyond 2-5.

### 22. Play start

`PlaySession::start` (`play_session.cpp:24-50`): `ReplaceScene` of the editor's snapshot into the run's bus (whole-scene
commit), physics `create` + first `sync` (builds every body: 20,000 static boxes), `Game::create` and
`ScriptWorld::create` each snapshot to look for behaviors and scripts, `animator_inputs` over a snapshot.
`EditorSession::play` adds its own snapshot (`:1410`). Measured 327 ms at 20,000 (`play_bench`, excluding the editor's
snapshot). Acceptable for a button press; mesh and hull colliders (not used here) cost more per body (another auditor's
topic).

## A gizmo drag, step by step

`ViewportPanel.cpp:332`: `ImGuizmo::Manipulate` every frame. On the first frame of use (`:333-350`),
`session.begin_drag(verb, alt)` (`EditorSession.cpp:614-625`) opens a bus transaction named for the selection ("Move
Piece_12", or "Duplicate and Move ..." with Alt, which duplicates the selection inside the same transaction) and
records each selected root's drawn world matrix. On every frame the gizmo changes (`:400-407`), `update_drag(delta)`
(`:626-643`) turns `delta * start` into a local transform per root and executes `SetTransform` batches of up to 256.
So **the drag is live: one `execute` per frame through the bus**, each committed and drawn; inside the transaction the
bus merges every step's deltas into one record per entity (`CommandBus.cpp:349-352`, `merge`). Release
(`ViewportPanel.cpp:435`; also `:304` when the selection goes, `:385` after typed Enter) calls `end_drag` → `end_transaction` (`CommandBus.cpp:171-180`): deltas whose before equals
after are dropped, and the rest become **one undo step**. Esc (`ViewportPanel.cpp:355`) calls `cancel_drag` (`EditorSession.cpp:650-661`) →
`abort_transaction`, which restores with a whole-scene commit (76 ms at 20,000). Typed values (`:364-388`) go through
the same `update_drag`. Inspector scrubbing is commit-on-release (`EDITOR_UX_PLAN.md`, Phase 1 deviations).

The move itself is cheap: 0.0023 ms per step inside the transaction at any size (measured). What a drag frame costs at
20,000 placed pieces, one entity dragged, default panels and overlays:

| Work per frame | ms at 20k | Source |
|---|---|---|
| `update_drag` + `execute_moves` + `reconcile` (1 selected) | under 0.05 | measured (bus) + reasoned |
| `dirty()` (new revision every frame) | 21.9 | measured |
| `frame()`: physics sync | 12.2 | measured (play_bench) |
| `frame()`: snapshot | 12.3 | measured |
| `frame()`: `scene_parts` | 9.5 | measured |
| `frame()`: `extract_frame` | 7.0 | measured |
| `frame()`: animator, emitter, parents passes | not measured | O(N) |
| Hierarchy: snapshot | 13.2 | measured (snapshot) |
| Hierarchy: rows | 7.3 | measured (rows_bench approximation) |
| Markers: snapshot | 13.2 | measured (snapshot) |
| Horde guides: snapshot | 13.2 | measured (snapshot) |
| Collider outlines | not measured | O(N), about 240,000 lines (reasoned) |
| Renderer `sync_objects` | not measured | O(N log N) |
| **Measured subtotal** | **about 110** | |

The brief's "one live gizmo step under 4 ms" holds for the bus today (0.0023 ms). It cannot hold for the frame until
1 (dirty), 8-10 (snapshots, physics sync, extract) and 12-14 (hierarchy, overlays) are fixed, and slice 2 takes placed
pieces out of the per-entity paths. Suggest the acceptance test measure two things separately: the edit step
(`update_drag` + `dirty()`, the existing `live_drag_cost_on_ten_thousand_entities` extended to 20,000 placed-piece
records, asserted under 4 ms), and the editor frame's CPU time during a drag in `--perf-run` on the generated district.

## Recommended order for slice 1, with risk

1. **`dirty()` per changed entity** (1). Small, local to `EditorSession`; tests that read dirty after edit/undo/save
   cover it. Removes 22 ms per drag frame.
2. **Snapshot-free reads** (8, 12, 13, 15, 16, 17 and the Lua `find`/`children`): views on `Scene`, caches per
   structure revision, `ImGuiListClipper`, a hash set in `SelectionSet`. Read-only; no effect on undo or saves.
3. **Physics sync per changed entry** (9). Guarded by the headless JSON of the three games, which must stay byte for
   byte.
4. **Incremental structural commit** for create/delete/duplicate/reparent, undo, redo and abort, and a bulk create
   (2-5). The largest risk; guard with `in_place_matches_whole_scene` extended to every command, keeping the
   whole-scene path as the reference.
5. **Faster read and write** (6-7). Guard with old-vs-new writer bytes on every `.scene` in the repo.

Undo: unchanged in shape in all of these (`History{name, deltas}` per step, one step per transaction). Transactions:
unchanged (`begin`/`end`/`abort`, nothing executes undo inside one). Byte-identical saves: only 5 touches the writer;
1-4 change how the scene is held and committed, not its ID order or values.

## Not checked

- No GPU time, no draw of 20,000 objects, no editor window: the renderer's `sync_objects`, collider outlines and
  real ImGui cost with fonts and the full editor UI were not measured. `rows_bench` approximates the hierarchy rows.
- The editor-level numbers in "A gizmo drag" add measured parts; the editor frame as a whole was not timed (it needs a
  window: `--perf-run`).
- Mesh and hull collider build cost per piece (another auditor's topic); here every piece has a box collider.
- The phone.
