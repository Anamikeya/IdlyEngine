# Materials, lighting and gameplay (Milestone 4)

How the systems added in Milestone 4 fit together, and why they are built this way. The file format is in
`006-scene-format.md`; results are in `../MILESTONE_4_REPORT.md`.

```text
Scene (generic data)          MESH + material refs, LIGHT, ENVIRONMENT, BODY, COLLIDER, BEHAVIOR
   |                                    |                       |
   v                                    v                       v
EditorSession.frame()          ScenePhysics (Box3D)      gameplay::Game (Flecs components)
   | resolves refs               raycast, impulses,        input, movement, weapons, damage, rules
   v                             events                           |
ResourceRegistry + FrameSnapshot        ^                         v
   |                                    |_________________  HudState (plain data)
   v                                                              |
DesktopRenderer (Filament)                                 GameHud (ImGui, editor only)
```

Filament types stay in `Engine/Renderer/src/desktop`. Box3D types stay in `Engine/Physics/src/physics_world.cpp`.
`Engine/Gameplay` links neither, nor ImGui, nor the editor: `gameplay_tests` runs the whole game with no window.

## Materials

**One Filament material per blend mode.** `Engine/Renderer/materials/pbr.mat` is compiled three times with
`matc -TBLENDING=... -TTRANSPARENCY=...`, because blending is fixed when a Filament material is built. Everything else
is set per `MaterialInstance`: factors, five samplers, culling, double-sidedness and the mask threshold. Every sampler
is always bound, with a fallback that means "no change" (white, or a flat normal), so a missing map cannot fail a draw.
The renderer compares parameters and writes only what changed, so a still scene sets no parameters per frame.

**Instance sets (Milestone 12, slice 2b).** `pbr_instanced.mat` is `pbr.mat` for an entity's `INSTANCES`: the same surface
(both include `pbr_surface.glsl`), each instance placed by `instance_placement.glsl`. The renderer cuts a set into tiles of
at least 64 placements that lie together, at most 64 tiles a set (`InstanceTiles.hpp`), and each frame the CPU lists, tile
by tile, the placements in view and, apart from them, those whose shadow can fall into view. So a tile is two renderables:
one the camera sees, and one for shadow maps, whose colour pass is culled away. Ambient occlusion's depth pass culls as
shadows do, so it would draw the second one too. It skips blended materials, so an opaque part's shadow renderable has the
blended one, which casts the same shape; a cut-out part's has the masked one, for its alpha test, and is drawn there twice.
A small set scattered over a whole level is one tile, and still draws
only what is in view. The placements lie in a texture a set (RGBA32F, three texels each), the lists in one texture for all
(R32F); an unchanged set seen from an unchanged view writes neither, a moved view writes the lists once, and an edit
writes the 256-placement rows it touched. A picture of a set is that of the same pieces as entities, but for rounding
(`instanced_drawing_tests`). The materials' `base`, `slots` and `placements` are `precision: high`: a phone may hold others in
16 bits, and `base` counts through the lists of every set. What differs from entities:

- A blended set is sorted back to front within a tile and has no depth pass before its colour, as an entity has
  (`transparency: twoPassesOneSide`), so a closed blended shape shows its far faces when its material is double-sided.
  Tiles sort against each other and against entities by the middle of their boxes.
- Within a tile the pieces are drawn in the order of the placements, not front to back.
- A skinned model stands as it rests. An animator, ragdoll or attachment on the set's entity does not pose it.
- One set lights as one renderable a tile: Filament's 255 lights and 60 punctual shadow maps count as before.

The editor marks single placements of a set (`InstanceMarks`, slice 2c). Hidden ones are left out of both lists, so they
neither show nor shade. Each tile with selected ones gets one more renderable in the outline's mask, which lists only those, and
the primary one has its own; an outline of the whole set goes before them. The game never has marks, and a set without any is
drawn as before. A change of marks makes only the masks again.

**Levels of detail (Milestone 12, slice 3).** A model whose `.meta` has `lod.count` above 1 gets coarser index lists over
its own vertices when it is imported (`mesh_levels.cpp`, meshoptimizer 0.18), after the model in the same index buffer.
Each level knows how far a vertex of the model is from it at most, as a share of the model's longest side: measured, as
meshoptimizer's own figure is a mean. The renderer (`LevelsOfDetail.hpp`) draws a level once that is at most 4 pixels of
the viewport, by the model's size and its distance from the eye, and never while the model is over 667 pixels long: the
error says nothing of shading. A finer level comes back at that size, a coarser one 10 % below it, so nothing at a threshold
changes back and forth. `set_level_bias` multiplies the 4 pixels: 1 on a PC, 2 on Android, 0 for full detail.

- An entity's renderable changes its index range, for colour, shadow and outline at once. A tile of a set has a renderable
  for each level and pass, in the scene only while it lists something. Shadows use the level of the colour pass: another
  would shade the surface it belongs to. The outline of a single selected placement follows that placement's level.
- A level that would come in no sooner than the next, coarser one is never drawn, so it is not uploaded. Placements keep
  their levels when others are added to the set or removed from it, and with them their hysteresis.
- Full detail always: sets with a blended part (they are sorted back to front, which one list can do and several cannot),
  crowds, thumbnails and the material preview.
- A level keeps texture coordinates and bones, and takes normals from the model's vertices, so its shading is a little
  different. A model whose triangles each have texture coordinates of their own cannot be simplified there.
- Ticks, collision, picking and the headless JSON read only the model.

**gltfio's `AssetLoader` stays unused** (M3 plan, D4): it would own an entity tree outside Flecs. The importer reads the
same files with cgltf and produces plain CPU data.

**Which material applies to a part:** the part's slot in `MESH`/`MATSLOT`, then the mesh's material, then the model's
own material, then the mesh's roughness and metallic values. The mesh's color always tints, and its texture always
replaces the base color map.

**Color space comes from the slot.** Base color and emissive are read as sRGB, metallic-roughness, normal and occlusion as
linear. A standalone image gets one GPU texture per color space it is used in. A GLB's images are decoded per space too.

**Compressed textures** (Milestone 14, slice 6b) come only from a pack. `TextureData` then has no pixels but the places in the pack, one for
each use (`packed_texture.h`), and the renderer reads a file when it first draws it: nothing stays in main memory, and a renderer made
again after Android's Home reads it again. The slot says the use: colour and emissive, normal, or mask (metallic-roughness,
occlusion). One file is on the GPU once in each color space, however many models and materials show it, and goes with the last of them;
`stats()` counts it once, `largest_assets()` for each that shows it. The mips come with the file. A compressed normal map has only x and y, and
the shader's parameter `normalIn` says where: 0 all three in red, green and blue, 1 x in red and y in alpha (ASTC), 2 x in red and y
in green (BC5); z is `sqrt(1 - x*x - y*y)`.

**Tangents.** `MeshVertex::tangent` holds xyz and a handedness, from the glTF `TANGENT` when present, otherwise derived from
UVs on the CPU. Conventions, each checked by readback in `--render-test`:

- UV `v = 0` is the image's first row; materials use `flipUV: false`.
- A normal map's +Y leans towards the image's top. `packTangentFrame` makes `q.w` positive when the matrix's second
  column is along `cross(t, n)`, while the shader's bitangent is `cross(n, t) * sign(q.w)`, so `tangent_frame` passes
  `cross(t, n) * handedness`.
- Filament does not normalize its tangent frame, and a non-uniform scale makes the axes very different lengths: on a
  32 m floor box the map all but vanished. `pbr.mat` divides by the axis lengths.

**Editing.** A `.material` file is the source of truth. A drag previews (`preview_material`: a draft, no file, no history);
release saves (`save_material`: atomic file write, one undo step). Scene and material edits share Undo and Redo. Each
material edit records how deep the scene's undo stack was, which puts the two histories in order without changing
`CommandBus`.

## Lighting

**Environment** is a component, because it belongs to a scene and must save, undo and copy into Play like anything else.
The first by entity ID applies; a scene without one gets the defaults (procedural sky, EV100 15).

**Image-based light.** A procedural sky or `.hdr` becomes an equirectangular texture, then `IBLPrefilterContext` builds the
cubemap, reflections and irradiance on the GPU. Only source changes rebuild; intensity and exposure do not.
Rotation shifts the image's columns before conversion, since a Filament skybox cannot rotate.

**Exposure** is EV100, mapped onto aperture, shutter and ISO, because Filament clamps each. Indoor and outdoor presets differ
mainly by exposure, so a 3000 lm bulb reads correctly indoors at EV100 6. The Create menu sizes a point light for the
scene's exposure rather than one fixed number.

**Shadows** use PCF at every quality level: DPCF drew no shadow at all in `--render-test` on this driver. `stable` cascades
keep edges from swimming as a first-person camera turns. Filament allows one directional light to cast shadows: the
brightest.

**Default lights.** A scene with no lights uses two editor lights. A scene with any light uses only its own.

## Resource lifetime

| Stage | Owner | When it goes |
|---|---|---|
| Decoding | A worker (`prepare_import`, `std::async`) | Handed to the owner thread by `poll_imports` |
| CPU data | `AssetDatabase` cache and `ResourceRegistry` | `release_unused_assets`, every 240 frames, for assets no scene references. A later reference re-imports from disk, with the same handle |
| GPU objects | `DesktopRenderer`, on the render thread | The first sync after no object draws them |

Material descriptions stay in the registry: they are small and hold no pixels. The worker touches only its own file and
data; the catalogue, cache and GPU stay on the owner thread. References in a loaded scene still load synchronously on
first use.

## Physics additions

| Addition | Notes |
|---|---|
| `PhysicsWorld::cast_ray`, `ScenePhysics::raycast` | `b3World_CastRay` with a filter callback: closest hit, sensors skipped, one body ignorable, category and mask from the scene |
| `apply_linear_impulse_at`, `apply_impulse` | `b3Body_ApplyLinearImpulse`. Dynamic bodies only; static and kinematic refuse. Keeps no scene state and no undo history |
| `lock_rotation` | `b3MotionLocks` on all three rotation axes |
| Collision filters | `ColliderComponent::category` and `mask`, saved in the scene |
| Hit events | On for colliders with `events`, above Box3D's default 1 m/s threshold |

**Instance sets (Milestone 12, slice 4).** `ScenePhysics` keeps a static body for each block of a set's `InstanceList` (at most 128
placements), with a shape a placement; Box3D's mesh shapes have no place of their own, so a set that collides by `mesh` has a body a
placement. The blocks are immutable and shared, so a sync compares pointers and builds anew only the blocks an edit made; it does so only
when the scene's structure changed or the set moved. A set moved in a world that stands still (the editor's) moves its bodies when something next asks that
world; one moved in a running world is built anew, which wakes what slept on it. Contacts, rays and movers name the set's
entity. Hulls are made once per (model, pose, scale) for entities and once per model for sets, which place Box3D's copy by a transform; the last
1,024 are kept. Box3D raises scales below 0.01 to 0.01, so `PhysicsWorld` puts that part of a scale into the points (`baked_part`). A model's Box3D mesh is freed
with its last collider, but not during a sync, which destroys bodies to build them anew. `parse_horde` takes the box round every placement (`instance_bounds`) as it takes entities' box colliders.
With a `horde_navigation` behavior in the scene (slice 6) it takes `ScenePhysics::ground_outlines` instead: convex outlines of every solid
collider that no force moves, as physics built it, and `HordeWorld` gets tiles (`flow_tiles.h`) and avoidance (`orca.h`). Every cell a wall touches is blocked, whatever
the cells' size, and so is ground closed off all round on which neither the player, a target nor a spawner starts (`HordeWorld::close_pockets`). The search and the
fields have a budget a step that counts work and never time, so runs stay deterministic; until a search ends the ways found before stand.

Nothing touches the world during a callback: events are polled after the step, the ray callback only records, and deletion
goes through the runtime bus and takes effect at the next sync.

## Gameplay

**Behaviors, not shooter types in the scene.** `Components::behaviors` holds `{type, [(key, number)]}`. The scene validates the
shape and gives it no meaning. `Game::create` parses them into typed Flecs components on the runtime scene. A scene with no
`game_mode` or `player` runs no game and pays nothing. The price is that values are numbers, and a misspelled key falls back
to its default; unknown behavior types are reported. `behavior_templates()` lists what is understood.

**Tick order**, at a fixed 60 Hz:

1. `pre_physics`: timers, movement (sets velocity), firing (raycast and impulse), movers, one command batch.
2. `ScenePhysics::fixed_update`: sync, step, publish poses.
3. `post_physics`: collision and sensor events, damage, score, win and loss.

Commands are batched because `CommandBus::execute` copies the scene per transaction. Runtime commands use the runtime bus,
which keeps no history.

**Player controller: a dynamic capsule with locked rotation (until Milestone 11; still the path for a dynamic body).**
Each tick sets its velocity, approaching the wanted speed at a limited acceleration. Friction is 0, so it slides along
walls.

| Option | Verdict |
|---|---|
| Dynamic capsule, locked rotation | **Chosen** (Milestone 11: kept for dynamic bodies). One collision path: walls and floors stop it through the normal solver, and it pushes crates |
| Kinematic with `b3World_CastMover` and `b3SolvePlanes` | Rejected then; added in Milestone 11 as the second path, and the sample's. Handles steps and slopes better, but needs its own collision logic and manual pushes |
| Unlocked dynamic body | Tips over |

Costs of this dynamic path: no automatic stair stepping, and it can push hard against light crates. Since Milestone 11
the sample uses the kinematic row instead (below). Ground is checked with five short rays. Falling below `spawn_floor`
returns the player to the start.

Milestone 11 (`docs/MILESTONE_11_PLAN.md`, 2.5) adds the rejected option as a second path, chosen by the body: a
dynamic body still runs the controller above unchanged; a kinematic body with a solid (non-sensor) capsule, no parent and
no `character_mover` behavior runs a `CharacterMover` (Milestone 10's mover on `b3World_CastMover` and the solved planes,
`Engine/Gameplay/include/engine/gameplay/character_mover.h`), which climbs steps, stops at `max_slope` and pushes dynamic
bodies with `push_force`. The body keeps its authored rotation; only the camera turns. Any other body is refused with a
setup issue that names what is missing (`game.h`, the `player` behavior). Since Milestone 11's slice 6 the sample's player
(and so the Physics Shooter and Horde templates and the shooter APK) is kinematic, with the mover's default step height
(0.35 m) and slope limit (45 degrees).

Milestone 14 (`docs/MILESTONE_14_PLAN.md`, 2.2 and 2.6) lets one owner in the host take a character of either kind, a
`character_mover` or a player on a kinematic body (`game.h`, "Holding characters"). A player on a dynamic body is refused with
the reason. Games that hold nobody run as before.
- **Guided** (`walk_character_to`): the mover walks in a straight line to a point and stands there, within 5 cm, until it is
  held or stopped. After 0.5 s without getting nearer (at 6 cm/s or more), or 4 s in all, it is free again and `character_status` says
  `blocked`.
- **Held** (`hold_character`, `step_character`): no gravity, no sweep, no walking and no Jump. It goes to its place at up to
  1 m/s and 360 degrees a second (180 in first person), through anything, or follows a moving place at once.
- **Let go** (`release_character`) only where its whole capsule has room (`ScenePhysics::character_fits`). `collide_mover`
  cannot answer that: it gives no plane for a box or hull the capsule's segment runs through, so the question is Box3D's
  overlap query. A Mesh collider is its surface alone, so a capsule wholly inside a closed one counts as having room.
  Physics sees a move one step later, so what was moved in this tick is asked about by itself, where the scene has it now,
  and counts where it was too. It starts from where it was held, whatever a script did to it in that tick, and falls if
  there is no ground within its snap distance.
- **Facing** is one number for both kinds: 0 is +Z, a quarter turn is +X. A camera's yaw is the other way round, and
  `facing_of_view` and `view_of_facing` turn one into the other.
- **The view** (`set_character_view`): a height above the feet for the third-person camera and the first-person eye, or a
  point for the eye, and for the first-person look a cone to either side and pitches. All of it glides there and back.
  While its target is held, with a view or without, the third-person camera's arm starts above it, no higher than its
  head: the capsule's middle may be inside a table.
- A held or guided player moves in `move_characters()`, after the scripts, with the other characters, not in `pre_physics()`.

**The action layer** (Milestone 14, 2.5; `animation.h`, "The action layer", and `character_rig.h`). An `AnimationSystem` plays clips over
an animator's graph or clip, which goes on underneath and shows again when they end. Interactions (below) use it; no script does yet.
- **A character** (`CharacterRig`) is a skeleton with its upper body's first joint, its left arm and hand, and the marks that pair left and right
  joints. The right arm comes from the left by the mirror, whatever axes the right joints have.
- **Two slots**, `Body` and `UpperBody` (`play_action`, `stop_action`, `release_action`). Joints outside the upper body stay bit for bit. The upper
  body is turned as its clip has it in the model, not on the hips below: the reaching clip leans from the hips. ozz's weights per joint
  could do neither, so the layer blends joints itself, before ozz makes the matrices.
- **A mirrored clip** (`ActionClip::mirrored`) swaps the pairs and mirrors each turn in the model, seen from the rest pose.
- **Hands** (`reach`, `move_grip`, `release_hand`) put the palm on a grip in the world. A grip's rotation has -Z where the fingers point and
  +Y at the back of the hand, for either hand. ozz's two-bone solver moves the arm, six rounds, since the hand's turn moves the wrist the palm needs. The elbow opens in the plane the clip
  bends it, or about the rig's measured axis when straight, and hangs halfway between where the clip has it and down.
- **Times:** let the hand set out 0.25 s before the clip touches; for `PickUp_Table`, which touches at 0.28 s, that is as it begins. In 0.15 s, amid the arm's own swing, it jerks.
- **Changing its mind:** a hand goes on from where the last `update` posed it, so of several calls in a tick only the last counts, and frames between them change nothing.
- **Stopping:** `stop_action` at the touch keeps the body bent while the hand pulls, also when the clip was already fading out because it ends.
- **The model** stands with +Y up and faces +Z, its left at +X. A model imported again has a new skeleton, and its character has to be given again.
- **Ticks, not frames:** `PlaySession` tells the system each tick where a reaching character is (`solved`, `place`), before `update`.
- **`check_reach`** says before an action whether the palm will be on its grip: neither too far nor with the elbow past 145 degrees.
  It moves only the arm; what the body does to help has to be in the pose it is given (`clip_pose`).

**What slice 1c's proof taught** (its driver in C++ is gone since 2c; `Options::before_interactions` of `play_session.h` is what a host has left, to ask for actions in a tick; the proof uses it for its change of view alone since 2d):
- **Planted feet:** a `TwoBoneIK` per leg with `end_rotation`, the turn the foot keeps in the world. Where the hip gets too far away the foot rolls over its ball instead of leaving the floor.
- **A host's look on top of the tick's turn:** `TransformHistory::drawn_local` adds what the mouse turned since the tick to the tick's blend. A host that moved the entity too still has it drawn where it put it.
- **How the player looks** is in the scene only after a frame has written it (`Game::update_view`). A tick asks `Game::player_view`, or its outcome depends on the frame rate.
- **A held or guided player's weapon** neither fires nor reloads: its hands belong to whoever holds it.

**Interactions** (Milestone 14, slice 2b; `interactions.h`, plan 2.2). `Interactions` exists in a scene with an `INTERACT` record and is the only owner
of "actor A does action X on object B": Check, Approach, Align, Enter, Loop, Leave, one row of steps for the body and one for the hands.
- **In the tick:** after the scripts and before the characters move. Who died in it is seen at its end (`after_tick`). A ragdoll gives everything back at once (`lost`), also when the model is a child of the character. A `stay` that was begun makes its `after` however it ends, as long as the object is there.
- **Reserved** from the check on: the `hold` point, the states an action changes and the parts these move; without a `hold` point the `stand` point it chose.
  `release()` is the one place that gives back.
- **Where to stand:** the first `stand` point with room that can be reached in a straight line, in the file's order; if none can, the one with the shortest way round.
  `interaction_way.h` finds that way round the corners of what stands about, by the capsule's own radius. The walk ends within 0.40 m of the point,
  and the held body steps the rest, so a character does not turn on the spot in front of a chair. It has as long as the way needs at the character's speed, and ends as `blocked` after half a second without getting nearer.
- **A held body glides:** a start and a stop that ease, at most 1 m/s and 360 degrees a second, longer for a longer turn. It stays level over the floor and rises onto a seat within `enter`.
- **Settling:** with a `leg` line in the character's file the action waits 26 ticks after a step, until both feet are down, before a hand or the seat's clip begins. An actor without legs or
  clips does not wait.
- **States** change at one tick or not at all. The time of a pose counts from there, so an action ends when its parts have arrived.
- **Parts** (slice 2c, `src/interaction_parts.h`) move first in the tick, on an eased way, in one transaction of the command bus, so physics moves their bodies in the same tick and whoever stands on a point of a part
  (the drawer's front, a door's leaf) goes along. A pose is a shift and a turn from where the scene has the part; if somebody else moves the part, that is its new place. What a state is at the start is made at once.
- **Somebody in the way:** before a part moves on, `ScenePhysics::depth_in` asks whether its colliders, or whoever rides on it, would go deeper into another character. At a touch it waits; after 120 ticks it goes back with its state and its links, and who
  asked is told `blocked`, "Somebody is in the way". If the way back is blocked as well, they are set free after two seconds more and the part goes on when it can. What an `after` changed never goes back, since nobody is there any more to whom the old state would belong: the chair waits, and who got up is free after the two seconds.
  A part whose pose has no time is there at once, on the way back as well. Loose things are pushed. Who walks into a moving leaf is in it for that one tick, as two who walk into each other are.
- **No room to go along** is asked before anything begins: 12 places on the way of a `stand` point that moves (`no_room`).
- **Links:** a state follows another object's in the same tick, along a chain too. It can be set by itself until the other changes again.
- **`show`:** a part, with all under it, is neither drawn nor gives light nor particles in a state in which no `show` line names it (`Interactions::drawn`, `PlaySession::shown`). Its colliders stay. The editor shows everything until Play.
- **`clear`** counts everything solid in the box but the object itself, who asks and what debris there is; `at` is the box's middle.
- **`resume`** puts somebody straight into a `stay`: for a host that goes on elsewhere, as the proof's other view does and a saved game will.
- **`InteractionFigures`** (`Engine/Runtime/src`) draws it: clips on the action layer, palms on grips, a two-bone solver per leg that keeps a standing foot where it stands and lets it step when the body
  has gone too far. It reads the interactions and is read by nothing in the game: the state is the same with and without frames.
- **`first`** (pull the chair out, then sit) is one request; both halves are reserved together, and a way out during the first ends both, until the second begins.
- **A way out in Enter** (slice 2d) does not wait for what has not happened: before the first `set` the hand comes back and nothing changes; in a `stay` the body goes up again from as low as it is
  (`leave` begins part way, `ActionClip::start`); with no exit free just then it sits down and tries once more. Once a state has changed, its part arrives first, as before.
- **What is wrong with the scene's objects** goes into the run's issues, each once: a clip the character does not have, a grip out of reach, a moving part without a kinematic body, a
  seat with no free exit, an object with states and no key.

**Hands** (slice 3a; plan 2.5). A thing with `carry hand` can be taken, held and put down.
- **Held** it is a child of the character, at one fixed place beside them, and its colliders are out of the physics (`ScenePhysics::leave_out`). Both change in one transaction. Where it is seen is drawn: `SceneView` has it on the hand's joint, or before a first
  person's eyes, and the rules never read that. `Interactions::held` says who has it, `lies_in` in which place it lies.
- **Taking** finds where to stand from where the thing lies: at arm's length from one of its four sides, where there is room and a way. Standing the whole body does it; seated the hands alone, within reach. It is in the hand at the touch, if it still lies within 3 cm of where it was.
- **Putting** looks at the places before the person, nearest to the look first, and in each at the spot looked at and then at a grid of 5 cm in a fixed order. `ScenePhysics::box_free` with the thing's own box says whether a spot is free, so what nobody ever carried counts too, also when it is a child of the table or of the drawer, and so do these themselves. A full place is asked about in blocks: what covers the middle of a block covers each of its spots, and half a turn takes the same room. The spot is kept for the hand on its
  way and asked again at the touch: taken meanwhile, the thing stays in the hand. In a part it becomes the part's child and goes with it. A part that moves serves one person at a time.
- **Whose holder dies, falls down, is destroyed or leaves the scene:** `lay_down` puts the thing on the floor beside them, on a free spot from 0.5 m outwards that no wall is before. `Game::on_removal` and the scripts' `Setup::removing` tell it before the entity goes, since a child goes with its parent.
- **How it is carried** (`InteractionFigures::carry`): hanging beside the leg and swinging with the clip's own arm; further back, over a table's height, over a chest's or before the chest where there is no room for that; beside the seat or on the lap. The next 28 ticks are asked for, so the arm changes before it must. On the way from one to
  another it goes up first and then across, by the way of several that meets least, and bends aside for what is still in it. No picture of it changes a run.

**Reading** (slice 3b; plan 2.4). A `stay` of the hands with `hold_at chest` and `read`: the body is seated, or stands, or walks on if it was walking when the reading began: a new push to walk ends it.
- **Two stays at once:** `leave()` ends the one that began last, so first the reading stops and then one gets up. The page counts from the moment the thing is before the chest until it is left (`Interactions::reading`, `turn_page`), and is a number in the rules; the text on the screen is drawn.
- **The offer** has the page (`InteractionOffer::page`), no target, and two lines that keep their places: `next_page` and `page_back`, grey with the reason at either end. `Interact` turns on and stops after the last page, `InteractNext` turns back, `PutDown` stops at once. For 15 ticks after a press that ended it, or stopped it before the page was there, no key and no button does anything (scripts do not see it either): a double press neither gets up nor puts the thing down.
- **On the screen:** `draw_page` (`game_hud.h`) in the player, on the phone and in the editor's Play; `page_room` is the largest sheet between a phone's stick and buttons. A page that is a picture comes through `DesktopRenderer::ui_picture`, which keeps one texture until another is asked for; the last one is let go from ImGui's materials first, or Filament ends the program.
- **In the hands** (`InteractionFigures::before_chest`): the thing goes before the chest in 36 ticks (seated 44), and each palm to its own point; the hand that carried it slides round the edge to its point on the way, and the look ahead for furniture has the thing turned by that slide. Seated the way is the thing's own and the hand goes along: up beside the seat behind the table's edge, then in before the chest, its highest corner below the chin; the elbow goes up behind for that. A first person sees it low before the eyes.

**Remembering** (slice 3b; plan 2.5). `Interactions::remember()` gives named texts of what differs from the scene as authored and changes nothing; `recall()` puts them in place at once, before the first tick, without a clip.
- **Names:** `object.<scene>.<key>.<state>`, `object.<scene>.<key>.at` and `actor.<state>`; the scene's name comes from `InteractionSetup::scene`, so `recall()` passes over those of other scenes. An object without a key is not remembered; `recall()` gives its states that follow another's the values of what they follow, so a lamp needs no key. One with a key that follows keeps its own value, and as authored when the memory does not name it: a lamp with a key put into the scene after the save stays dark though its switch is on.
- **`at`:** `in <key>.<place>` or `floor`, then position and turn, or `hand left` or `hand right` and the quarter it is gripped at. The numbers are written so that they are read back the same bit for bit; a yaw alone would not be.
- **In the middle of something** a `stay` counts as left: its `after` values are given, so a folder that is being read is remembered shut and in the hand. A state is what the rules have, not where its part is on the way. Who sits where and the page are not remembered.
- **`remember(true)`** is for going to another scene: what is held is given as laid down. `back` has the names of this scene that are as authored again, for the keeper to erase.
- **What the scene has no longer** (a key, a state's value, a place) is dropped with a line in `take_problems()`.
- Nobody keeps the texts yet: the store and the saved game are Milestone 15's.

**Choosing** (slice 2d; `interaction_choice.h`, plan 2.3). `InteractionChooser` picks one target a tick for the character that is played and turns `Interact` and `InteractNext` into one request.
- **In the tick:** after the game, before the scripts, which do not see a press it took (`ScriptWorld::take_out_input`), nor the rest of that key's hold. It goes by the tick's camera, never the drawn one.
- **Score:** metres to the object's `focus` point (else the middle of its bounds, measured again when a pose moves a part of it) and the angle it is off the look; the smallest wins, the present target counts 15 % less, equal ones go to the lower entity id. In third
  person the look is the camera's and the body's while they agree, the camera's alone once the body faces a right angle away or more. A thing whose every line is blocked counts 0.4 more, so a free one beside it wins. The four best are tried with a ray to the focus and, when something hides that, to the points hands go to
  (without any, 0.9 m above where one stands): a drawer's middle is inside the desk around it, its handle is not.
- **The offer** (`InteractionOffer`): at most four lines (the target's, then those of an open drawer it lies in or of what lies in it, then what the hands hold) that the character could begin now, one that is refused just now with its reason (something in the way, no room, somebody else using it), and the way out apart from them. `draw_interactions` (`game_hud.h`) draws it for the player and the editor, `draw_touch_controls` as buttons for the phone.
- **The mark** is only on what a press does, never on a grey line. A press the chooser has no use for is the scripts': `InteractNext` with fewer than two lines, `Interact` while something only goes on by itself.
- **Room** for what is held: the answer, whether there is some or none, stays for 10 ticks (`room_asks`) before everywhere is looked at again, since looking takes 0.35 ms on average and up to 1.4 on a PC among 300 things; a press asks at once, so nothing is put where there is no room, and after a refused one the line says why.
- **Haste:** a second press within 15 ticks of one that began something is taken and does nothing, so a double press does not stop what it began.
- **A screen** (slice 2e) sends two things with a tick's input, kept like presses until a tick has seen them: `InputFrame::line`, the object and action a button showed when the finger came down (so a finger that comes down as the target changes does what the person read), and `InputFrame::tap`,
  a place in the picture. The tap is followed from the camera of the tick in which the finger came down (`ScreenPoint::ago`; the chooser keeps the last 18), for the first person from where the person looked then: what is hit first if it, or what it is part of, can be used, else the thing whose focus is nearest within 0.14 half heights and not hidden. One line in all begins at once by `Interactions::use`, which finds the way;
  otherwise the thing is kept as the target (`Picked`) over what is nearer; out of reach its lines are asked for again only every 15 ticks, since each means finding the way. While something is being done, and for 15 ticks after a press that began or ended something, a tap is dropped; the way out has its button.
- **The buttons** (`TouchControls`): places for four lines and the way out, worked out once for a screen and layout; `show_offer` changes only what they say. `Interact` and `InteractNext` are hidden there, so nothing is shown twice. Each touch has a number: one that came down on a line, or on a place whose button has gone, presses nothing more until it is lifted. The place of a button stays a dead button for 0.3 s after it has gone, or the second of a double tap would be a tap on what is behind it.
- **Tap or look** (`TouchFingers::watch_taps`): until a finger has moved 10 dp or been down 200 ms its movement is kept back (one that rests sends nothing, so it is let go by the first frame after 250 ms), then delivered whole, so each finger is one or the other. The times are the platform's own; a lift told of up to 50 ms late still counts by its time. In the stick's drawn circle a finger is never a tap. Scenes with nothing to use do not watch for taps, so nothing is held back there.
- **`suspend(reason)`**, `resume(reason)`: no target, no list, and presses go to the scripts, until every reason is gone.

**Input.** `InputMap` maps device codes to actions, and a press shorter than a tick still reaches the next one. The editor's
`GameInput` reads GLFW and feeds it; gameplay never sees a device.

**Mouse look** applies at once and writes the camera once per rendered frame, so aim does not wait for a tick. Movement and
shots use the aim as of their tick, so a recorded run is reproducible (`the_same_input_gives_the_same_game`).

**HUD.** `Game::hud()` returns plain `HudState`; `Engine/Editor/src/GameHud.cpp` draws it. A standalone runtime replaces only that.

**Restart** discards the runtime scene, bridge and game and builds new ones from the editor scene, staying in Play.
It cannot leave stale state behind, since nothing survives.

## Skeletal animation: investigated, deferred to Milestone 5

| Question | Finding |
|---|---|
| What Filament supports | Bones through `RenderableManager::Builder::skinning` and `setBones`, with `BONE_INDICES` and `BONE_WEIGHTS` vertex attributes; morph targets; clip sampling in gltfio's `Animator` (`applyAnimation`, `applyCrossFade`, `updateBoneMatrices`) |
| What our importer keeps | Bind pose only. It bakes node transforms into one mesh, drops joints, weights, skins, clips and the node tree, and warns |
| The catch | `Animator` works on gltfio's `FilamentAsset`, whose entity tree is the one M3 rejected. Using it would put a second scene graph beside Flecs |
| What would be needed | CPU: `MeshVertex` or a parallel stream with 4 joints and weights; `SkeletonData` (joint hierarchy, inverse bind matrices); `AnimationClip` (sampled channels) in `gltf_importer.cpp`. Runtime: an `AnimationComponent` and a system evaluating clips on the fixed tick or per frame. Renderer: `Surface` carries a bone palette handle, and `Builder::skinning` with `setBones` per frame. Materials: `pbr.mat` needs no change, since skinning happens in Filament's vertex stage |
| Can the import path extend safely | Yes. It is additive, and static meshes keep today's layout if skinning data is a separate stream. Nodes must stop being baked for skinned primitives, since joints need them |

Deferred because it is not needed for the playable slice, and the M4 brief puts the shooter first. Suggested M5 order: importer
data and tests with `Fox.glb`, then bind pose through `setBones`, then one clip, then blending.
