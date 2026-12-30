# Scene file format

Implemented in `Engine/Scene/src/Serialization.cpp` (`write_scene`, `read_scene`). The writer always emits the
current version, `engine::scene_format_version` (8). The reader accepts versions 1 to 8.

## Version 8

Line-based UTF-8 text, tokens separated by whitespace, numbers in the classic C locale. Doubles are written with
`max_digits10` (17 digits, as `%.17g`), so a save/load round trip is exact. Numbers are read and written with
`std::from_chars` and `std::to_chars` and short cuts that give the same values and bytes, whatever the locale (Milestone 12;
`engine_core_tests` compares them with `from_chars` and an `ostream`).

```
ENGINE_SCENE 8 <next_id> <entity_count>
ENTITY <id> <parent> "<name>" <px> <py> <pz> <qx> <qy> <qz> <qw> <sx> <sy> <sz>
...                                    (exactly entity_count ENTITY lines)
COMPONENTS <component_count>
<KIND> <entity> <fields...>            (exactly component_count records)
```

- `next_id`: the next stable entity ID the scene will allocate. IDs are never recycled: `next_id` only grows, also
  across a deleted entity, an undone creation and New Scene in one editor session, so redo brings an entity back under
  its own ID and script links (`e <id>`) and MCP clients holding an ID never meet another entity under it. A saved
  scene keeps its `next_id`; it is not compacted on save.
- `ENTITY`: stable ID, parent ID (0 = root), quoted name (`\"` and `\\` escapes, at most 256 bytes, no control
  characters), local translation, rotation quaternion (x, y, z, w) and scale.
- `COMPONENTS`: at most one `MESH`, `CAMERA`, `LIGHT`, `BODY`, `ENVIRONMENT`, `EMITTER`, `ANIMATOR`, `ANIMGRAPH`, `ATTACH`, `RAGDOLL`, `SCRIPT`, `INSTANCES` and `INTERACT`
  per entity, and up to 64 `COLLIDER`, 64 `MATSLOT`, 16 `BEHAVIOR` and 256 `RAGBONE` records per entity. The writer sorts them by
  entity, then `MESH` with its `MATSLOT`s, `CAMERA`, `LIGHT`, `BODY`, `COLLIDER`, `ENVIRONMENT`, `BEHAVIOR`, `EMITTER`, `ANIMATOR`
  with its `ANIMGRAPH`, `ATTACH`, `RAGDOLL` with its `RAGBONE`s, `SCRIPT`, `INSTANCES`, `INTERACT`; the reader accepts any order, keeping colliders, behaviors and ragdoll bones in file
  order and slots sorted, except that a `RAGBONE` must come after its entity's `RAGDOLL`.
  An `INSTANCES` record is one record, however many `I` lines it has: they are part of it and not counted here.

### Component records

Colors are sRGB in [0, 1], as picked in the editor. Renderers convert them to linear.

| Record | Fields | Meaning |
|---|---|---|
| `MESH <entity> <mesh> <r> <g> <b> <roughness> <metallic> <model> <texture> <material> <u> <v>` | `mesh`: `cube`, `sphere` or `plane`; roughness and metallic in [0, 1]; `model`, `texture` and `material`: asset references (below); `u`, `v` > 0 | Without a `model`, the built-in unit mesh centered at the origin (the plane lies in XZ facing +Y). With one, the imported mesh; `mesh` is ignored. The color tints the mesh. Roughness and metallic apply to built-in meshes and to OBJ files without a material; a GLB model uses its own. `texture` replaces the base color image of the whole mesh. `material` replaces the model's own materials. `u`, `v` multiply the material's UV scale |
| `MATSLOT <entity> <slot> <material>` | part index; material reference, not `-` | A material for one part of the mesh, overriding `material` there. Needs a `MESH` on the entity; if none is read, a default one is created |
| `CAMERA <entity> <fov> <near> <far> <primary>` | vertical field of view in degrees (1–179); 0 < near < far; primary `0` or `1` | Perspective camera looking along the entity's local −Z. Play mode views through the first primary camera by entity ID; its world transform must be rigid (no scale) |
| `LIGHT <entity> <type> <r> <g> <b> <intensity> <range> <inner> <outer> <shadows>` | `type`: `directional`, `point` or `spot`; intensity ≥ 0 (lux for directional, lumens otherwise); range > 0 m; cone half angles in degrees, 0 ≤ inner ≤ outer ≤ 90; shadows `0` or `1` | Directional and spot lights shine along the entity's local −Z; point and spot lights emit from its position with the given falloff radius. Every field is written for every type |
| `BODY <entity> <kind> <vx> <vy> <vz> <wx> <wy> <wz> <linear_damping> <angular_damping> <gravity_scale> <can_sleep> <continuous> <lock_rotation>` | `kind`: `static`, `kinematic` or `dynamic`; initial world-space velocity (m/s) and spin (rad/s); damping ≥ 0; flags `0` or `1` | Physics body simulated in Play mode. `lock_rotation` keeps it upright, as a character's capsule must be |
| `COLLIDER <entity> <shape> <cx> <cy> <cz> <qx> <qy> <qz> <qw> <hx> <hy> <hz> <radius> <half_height> <density> <friction> <restitution> <sensor> <events> <category> <mask> [<model>]` | `shape`: `sphere`, `box`, `capsule`, `mesh` or `hull`; local center and unit rotation; half extents and radius > 0, half height ≥ 0; density and friction ≥ 0; restitution in [0, 1]; flags `0` or `1`; category and mask: 64-bit unsigned integers; `model`: an asset reference (below), written for `mesh` and `hull` only and required for them | Collision shape in the entity's unscaled local frame; world scale is applied when the body is built. A box uses the half extents, a sphere the radius, a capsule the radius and half height (segment along local Y). `mesh` (Milestone 10) is the model's triangles, placed by the center and rotation; it collides on a static body only (or none), so the scene refuses it on a kinematic or dynamic body, and it cannot be mirrored by a negative scale. `hull` is the convex hull of the model's points (at most 64 kept; fewer, down to 16, when Box3D refuses a hull of that many, as it does past 256 half-edges), on any body, its mass from its volume. Both are built from the model's mesh, not a skinned one, when Play starts; a model that cannot be used is reported and the entity gets no body. Every other field is written for every shape. `sensor` detects overlaps without colliding; `events` reports contact, hit and sensor events. Two colliders touch when each one's mask has a bit of the other's category |
| `ENVIRONMENT <entity> <source> <image> <sky r g b> <horizon r g b> <ground r g b> <intensity> <rotation> <skybox> <ev100> <tone> <shadows> <distance> <occlusion> <bloom>` | `source`: `none`, `procedural` or `image`; `image`: asset reference, required for `image`; colors in [0, 1]; intensity ≥ 0; rotation in degrees; EV100 in [−20, 30]; `tone`: `aces`, `filmic`, `agx`, `pbr_neutral` or `linear`; `shadows`: `off`, `low`, `medium` or `high`; distance > 0 m; flags `0` or `1` | How the scene is lit and exposed. The first by entity ID applies. Without one, a procedural sky at EV100 15 is used. An image that cannot be used is reported, and the procedural sky lights the scene instead |
| `BEHAVIOR <entity> <type> <count> [<key> <value>]...` | type and keys: 1–32 of `[a-z0-9_]`, each at most once; at most 32 finite values | Named numbers a runtime system reads when Play starts. The scene gives them no meaning. See `Engine/Gameplay/include/engine/gameplay/game.h` for the ones the gameplay module understands |
| `EMITTER <entity> <effect> <auto_play> <loop> <rate_scale>` | `effect`: asset reference to a `.effect` file, or `-`; flags `0` or `1`; rate scale in [0, 1000] | Plays a particle effect at the entity. `auto_play` starts it by itself in Play and in the editor's preview; otherwise only gameplay fires it. `loop` starts it again when the effect's duration ends. The rate scale multiplies its rate and bursts. Particles are visual only and never change the scene |
| `ANIMATOR <entity> <clips> "<clip>" <speed> <loop> <start> <preview>` | `clips`: asset reference to a model, or `-`; clip name quoted like an entity name, at most 256 bytes, empty allowed; speed in [−10, 10]; start in [0, 3600] seconds; flags `0` or `1` | Plays a clip of the entity's model (its `MESH` model) from `start`. `clips` names another model whose clips play on the joints with the same names; `-` uses the entity's own model. An empty or unknown clip leaves the model in its rest pose. `preview` plays it in the editor while editing. Poses live in the animation runtime and are never written to a scene |
| `ANIMGRAPH <entity> <graph>` | `graph`: asset reference to a `.animgraph` file, not `-`; written only when the animator has a graph | The animation graph (below) that picks what the entity's `ANIMATOR` plays (Milestone 11): its states, blend spaces and transitions replace the animator's clip, loop and start time, which are kept but not played. Needs an `ANIMATOR` on the entity, before or after it; refused without one. A graph that cannot be read, or one that does not suit the model, is reported and the animator plays its clip as if it had none; a clip the model lacks is reported naming its state, which holds the rest pose |
| `ATTACH <entity> "<bone>"` | joint name quoted, 1 to 256 bytes | Draws the entity, and what is under it, on that joint of its parent's model: its transform is then relative to the joint. A joint the parent's model does not have leaves it on the parent. Physics and gameplay see the plain parent transform |
| `RAGDOLL <entity> <trigger> <density> <swing> <twist> <friction>` | `trigger`: `0` on death, `1` on demand, `2` never; density in [1, 100000] kg/m³; swing in [0, 180] and twist in [0, 178] degrees; friction in [0, 10] | Turns the entity's skinned model into jointed bodies that fall from its pose. The bodies are generated from the skeleton when it falls and live in the run's physics, never in a scene: a capsule per long enough bone, sized from the skin, and ball joints that let each bone swing up to `swing` from its rest direction and turn up to `twist` about itself. `friction` is how much the joints resist turning, as a fraction of each part's own weight |
| `RAGBONE <entity> "<bone>" <body> <radius> <density> <swing> <twist>` | joint name quoted, 1 to 256 bytes, each at most once per entity; `body`: `0` as generated, `1` a body of its own, `2` none; radius in [0, 100] m, `0` sized from the skin; density in [0, 100000], `0` the ragdoll's; swing `-1` or [0, 180], twist `-1` or [0, 178], `-1` the ragdoll's | Settings for one bone of the entity's `RAGDOLL`, over what is generated for it. With `body` none the bone has neither a body nor a capsule and only follows its parent |
| `SCRIPT <entity> <script> <count> [<name> <type> <value>]...` | `script`: asset reference to a `.lua` file, or `-`; at most 64 values, each name 1 to 64 letters, digits or `_` not starting with a digit, at most once; `type` and value: `n` a finite number, `b` `0` or `1`, `t` quoted text of at most 4096 bytes without control characters, `v` three finite numbers, `c` four in [0, 1] (an sRGB color with linear alpha), `e` an entity ID (`0` none), `a` an asset reference | Runs a Lua script on the entity in Play and Simulate (Milestone 6). The values are those that differ from the defaults the script declares; the others come from the script, so changing a default there reaches every entity that kept it. A value for a property the script no longer declares is kept, so nothing is lost by renaming one. An entity value may name an entity that no longer exists; duplicating a subtree points the values naming its entities at their copies |
| `INSTANCES <entity> <collide> <shadows> <count>`, then `count` lines `I <px> <py> <pz> <qx> <qy> <qz> <qw> <sx> <sy> <sz>` | `collide`: `none`, `box`, `hull` or `mesh`; `shadows`: `0` or `1`; `count`: 0 to 65,536, and at most 200,000 in all sets of a scene; each `I` line as an `ENTITY`'s translation, rotation and scale, with every scale above 0 when `collide` is `mesh`. Needs a `MESH` on the entity, before or after it | An instance set (Milestone 12, slice 2a): the entity's mesh placed `count` times, relative to the entity, without an entity each. A placement is addressed by its index, the order of the lines; it has no ID or name. `collide` is what each placement collides with, `shadows` whether they cast shadows. They are drawn since slice 2b (`docs/architecture/007-materials-lighting-gameplay.md`), the mesh at each placement and not at the entity; they collide since slice 4: `box` is the box around the model (a cube of 1 m for a built-in cube or sphere, a slab 0.1 m under a plane), `hull` its convex hull and `mesh` its triangles (a built-in mesh: its box, or a ball for a sphere), at each placement and never at the entity, with a default collider's friction and filter. Only while no body on the entity or above it moves |
| `INTERACT <entity> <object> "<key>" <states> [<state> <value>]... <links> [<state> "<key>" <state>]...` | `object`: asset reference to a `.object` file (below), or `-`; key quoted, empty or 1 to 64 letters, digits or `_`, not starting with a digit, unique in the scene; at most 16 states and 16 links, names as keys; a state at most once in each list | An interactive object (Milestone 14): the file says what kind of thing it is, the key is this one's own name in saves, tests and links. The states are those that start otherwise than with the file's first value: this drawer starts locked. A link says that this object's state follows a state of the object with that key, so a wall switch works a lamp; a ring of states is refused ("States follow each other in a ring: ..."). A key no entity has, and names the file does not have, are allowed in a scene and refused by Package Project, and so is a state that both follows another and starts with a value of its own. A copy gets the next free key (`chair`, `chair_2`, `chair_3`), and links inside what is copied follow the copies; what `engine.spawn` makes has no key, so its links to what was copied with it are gone. A running game plays them since slice 2b (`docs/architecture/007-materials-lighting-gameplay.md`, "Interactions"): characters walk up, sit, open and reach, and states change. Parts move, links and `clear` work since 2c. Nothing is offered to a player's press yet (2d) or taken (3a) |

An asset reference is `-` (none), or the 16 hex digit asset ID followed by the quoted path inside the project's
`Assets` folder (at most 1024 bytes, no control characters): `MESH 1 cube 1 1 1 0.65 0 6a1f0c3e9b2d4a01 "models/helmet.glb" - - 1 1`.
A host resolves the ID first and the path if the ID is unknown, so a renamed asset with its `.meta` and a recreated
`.meta` both keep working. Scene files never embed asset data; a reference that resolves to nothing, or to a file
that fails to import, loads and saves unchanged and renders as a magenta placeholder cube.

A model's `.meta` may ask for levels of detail (Milestone 12, slice 3): `lod.count = 3` (1 to 4, the model itself among
them; 1, none, when absent), `lod.ratio = 0.5` (the share of triangles each level aims to keep of the one before) and
`lod.error = 0.01` (how far a vertex of the model may be from a level, as a share of the model's longest side). They are
made when the model is loaded, change only how it is drawn (document 007), and no scene names them.

The `.meta` of an image, or of a model for the images inside it, may say how packing compresses them (Milestone 14, slice 6a), if
`Game.project` has the line `textures compressed`: `texture.compress = auto` (or `high`, `small`, `off`), `texture.compress_normals`
(the same words, for normal maps alone; absent: as `texture.compress`) and `texture.max_size = 1024` (1 to 16384 texels). What a pack
then holds is described in `Engine/Assets/include/engine/assets/block_texture.h`: finished textures in its folder `Textures`, and in place of
the image a short text that names them by use. The player draws them since slice 6b (document 007).

An entity with `COLLIDER` records but no `BODY` is a static collider.

When a scene has no `LIGHT` records, the editor viewport uses its own two editor lights; as soon as one light
exists, only scene lights are used.

Example:

```
ENGINE_SCENE 8 5 4
ENTITY 1 0 "Ball" 0 0.5 0 0 0 0 1 1 1 1
ENTITY 2 0 "Sun" 0 4 0 0 0 0 1 1 1 1
ENTITY 3 0 "Camera" 0 1.5 6 0 0 0 1 1 1 1
ENTITY 4 0 "Floor" 0 0 0 0 0 0 1 10 1 10
COMPONENTS 6
MESH 1 sphere 1 0.25 0.125 0.5 0 - - - 1 1
BODY 1 dynamic 0 0 0 0 0 0 0 0 1 1 0 0
COLLIDER 1 sphere 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.75 0 0 0 18446744073709551615 18446744073709551615
LIGHT 2 directional 1 1 1 100000 10 25 35 0
CAMERA 3 60 0.10000000000000001 1000 1
COLLIDER 4 box 0 -0.5 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.75 0 0 0 18446744073709551615 18446744073709551615
```

## Material files

A `.material` file in the asset folder (`engine::assets::write_material`, `parse_material`) is text: the line
`ENGINE_MATERIAL 1`, then one `key values` line per field. Every key is optional and at most once; unknown keys and
out-of-range values are errors.

```
ENGINE_MATERIAL 1
base_color 0.9 0.3 0.1 1
metallic 0
roughness 0.65
emissive 0 0 0
emissive_strength 1
normal_scale 1
occlusion_strength 1
alpha_mode opaque
alpha_cutoff 0.5
double_sided 0
uv_scale 1 1
base_color_map 84995e8779017a21 "textures/wood_base.jpg"
metallic_roughness_map -
normal_map -
occlusion_map -
emissive_map -
```

Colors are sRGB in [0, 1] (alpha is linear). `alpha_mode` is `opaque`, `mask` or `blend`. Metallic-roughness maps read green
as roughness and blue as metalness, multiplied by the factors; occlusion maps read red.

## Effect files

A `.effect` file in the asset folder (`engine::assets::write_effect`, `parse_effect`) is text like a material: the line
`ENGINE_EFFECT 1`, then one `key values` line per field. Every key is optional and at most once; unknown keys and
out-of-range values are errors.

```
ENGINE_EFFECT 1
duration 1
rate 30
burst 0
lifetime 0.6 1
speed 1 2
cone 20
spawn_radius 0
acceleration 0 -9.81 0
drag 0
spin 0 0
stretch 0
size 0 0.1 1 0.1
color 0 1 1 1 1 1 1 1 1 0
emissive_strength 1
blend additive
texture -
collide_floor 0
floor_height 0
bounce 0.3
world_space 1
max_particles 500
```

Pairs are min and max (`lifetime`, `speed`, `spin` in degrees per second). Directions spread around the emitter's +Y
axis, or the direction a one-shot effect is fired along, within the `cone` half angle (180 is every direction).
`size` is 1 to 8 pairs of life fraction and quad width in metres; `color` is 1 to 8 groups of life fraction and an
sRGB color with linear alpha. Both are interpolated linearly. `stretch` above 0 draws a quad along the velocity,
speed times that many seconds long, for sparks. `blend` is `additive` or `alpha`. `texture` is an image asset
reference or `-` for a soft round dot. `max_particles` is 1 to 20000.

## Animation graph files

A `.animgraph` file in the asset folder (`engine::assets::parse_animgraph`, `write_animgraph`; Milestone 11) is text:
the line `ENGINE_ANIMGRAPH 1`, then parameters, states, blend points and transitions, one per line. `#` starts a
comment outside quotes. Clips are named, not referenced, so a graph refers to no other asset; the names are checked
when an animator binds the graph to its model. At most 64 KiB. A scene's `ANIMGRAPH` record gives an animator its
graph; cooking packages a graph a scene names as it is.

```
ENGINE_ANIMGRAPH 1
param speed float 0 from character.speed            # horizontal m/s, fed each tick
param vertical_speed float 0 from character.vertical_speed
param grounded bool 1 from character.grounded
param air_time float 0 from character.air_time      # s since last grounded
param roll trigger                                   # set by a script, used up by the transition that takes it
blend 0.2                                            # default crossfade, s
start idle

state idle clip "Idle_Loop" loop 1
state locomotion blend1d speed sync 1 loop 1         # a 1D blend space on a float parameter
point locomotion 0.3 "Walk_Loop" 1.4                 # <state> <param value> "<clip>" [playback speed]
point locomotion 3.5 "Jog_Fwd_Loop"
point locomotion 6.5 "Sprint_Loop"
state jump_start clip "Jump_Start" loop 0
state jump_loop clip "Jump_Loop" loop 1
state land clip "Jump_Land" loop 0
state roll clip "Roll" loop 0

transition any roll blend 0.1 when roll and grounded
transition roll locomotion exit 1.1
transition idle locomotion when speed > 0.3
transition locomotion idle when speed <= 0.3
transition idle jump_loop when grounded == 0 and air_time >= 0.15
transition jump_loop land when grounded
transition land locomotion exit 0.35
transition idle jump_start when vertical_speed > 1
transition jump_start jump_loop exit_ratio 0.9
```

- `param <name> float <initial> [from <source>]`, `param <name> bool <0|1> [from <source>]`, `param <name> trigger`.
  Sources: `character.speed`, `character.vertical_speed` and `character.air_time` feed floats, `character.grounded` a
  bool. In a running game they are set each tick, after the characters moved and before the graph is evaluated, from
  the character on the animator's entity or its nearest ancestor that has one; with no character there they keep what
  they were given. A trigger stays set until a transition uses it or the next graph evaluation ends. Scripts set
  parameters and triggers through `Entity:set_param` and `Entity:trigger` (`docs/SCRIPTING.md`).
- `blend <s>` is the default crossfade (0.2 when absent, within [0, 10]); `start <state>` the first state (the first
  state listed when absent).
- `state <name> clip "<clip>" [speed <s>] [loop 0|1]`, or `state <name> blend1d <float parameter> [sync 0|1] [loop 0|1]`
  with 1 to 8 `point <state> <value> "<clip>" [speed]` lines in ascending order of value. Loop defaults to 1, sync to
  0, speed to 1 (within (0, 100]).
- `transition <from|any> <to> [blend <s>] [exit <s>|exit_ratio <0..1>] [when <cond> [and <cond>]...]`. A condition is
  a bare bool or trigger name (true), `<float> <|<=|>|>=|==|!= <number>`, or `<bool> ==|!= 0|1`. A transition needs a
  `when`, an `exit` (seconds played in the state, at the animator's speed) or an `exit_ratio` (the fraction of the
  clip played; only from a single-clip state with `loop 0`). `any` transitions are checked first, then the current
  state's, each in file order; at most one is taken per tick, and an `any` transition never re-enters the current
  state. No transition goes from a state to itself.
- Names are letters, digits and `_`, not starting with a digit, at most 64 bytes; `any`, `and` and `when` are
  reserved. Every state must be reachable from the start. At most 32 parameters, 64 states, 256 transitions, 8 points a
  blend space and 8 conditions a transition. Every error names its line.

## Object files

A `.object` file in the asset folder (`engine::assets::parse_object`, `write_object`, `engine/assets/object_file.h`;
Milestone 14, slice 2a) says what one kind of thing is: its states, its parts and where they are in each state, where a body
stands and a hand grips, and what can be done with it. Any number of entities name one file in their `INTERACT` records, and
it is read once. It is text: the line `ENGINE_OBJECT 1`, then one thing a line, `#` starting a comment. Positions are metres
in the object's own space, +Y up and +Z its front; rotations are degrees about x, y and z.

```
ENGINE_OBJECT 1
name "Drawer"
state drawer closed open                    # a state and its values; the first is the default
part tray "Tray"                            # the child entity of this name
pose tray drawer closed at 0 0 0            # where the part is in this state, from where it was authored
pose tray drawer open at 0 0 0.30 time 0.4
point front on tray at 0 0 0.72 yaw 180
point grip on tray at 0 0 0.02
place inside on tray at 0 0.03 -0.20 size 0.30 0.10 0.25 when drawer open

action open "Open"
  when drawer closed
  stand front
  enter reach                               # the character's own clip for the grip's height
  hand any grip
  set drawer open at touch
```

A chair, a table, a folder, a stool based on the chair and a character: `docs/evidence/m14-objects/Objects`. What each line is
for: `docs/MILESTONE_14_PLAN.md`, 2.1. Options in brackets may come in any order, but `when` is the last: it reads to the
end of the line.

The object's own lines, before its first action:

- `based_on "<file>"`: the first line after the head. All of that file, with the lines here in place of its own of the same
  name: a state, part, point, place, `carry` or action by its name (an action with all its lines), a `pose` by part, state and
  value, `name` and `size`. A `show` replaces all that the base says of that part and state, the first `page` all of the
  base's pages, and tags are added. A file may be based on one that is based on another.
- `name "<text>"`, required (or the base's).
- `state <name> <value> <value>...`: 2 to 8 values.
- `part <name> "<child>" [model "<path>"] [collide <box, hull or none>]`: the entity of that name under this one, at any depth,
  but not under another interactive object. `self` is the entity itself. Model and collider are for placing one from nothing (the editor's `Create > Place Object`, `entity_create` with `object` over MCP).
- `pose <part> <state> <value> at <x y z> [rot <x y z>] [time <seconds>]` and `show <part> <state> <value>`: one state moves a
  part and one state shows it.
  `at` and `rot` are a shift and a turn from where the scene has the part, along the part's own axes there, in its scale; a value without a `pose` is that place. A part turns the shorter
  way round. Without `time` a pose takes as long as the one it leaves, so one `time` does for a door; with neither it is there at once. A part that moves and has colliders needs a kinematic body. A part with `show` lines is
  seen, lit and emitting only in a state one of them names; its colliders stay.
- `point <name> [on <part>] at <x y z> [yaw <degrees> or rot <x y z>]`; `yaw d` is `rot 0 d 0`. A point named `focus` is what the player looks at to choose the thing and where
  its list stands (Milestone 14, slice 2d), on a part that moves if it should go along; without one that is the middle of what is drawn of it, measured again when a part moves.
- `place <name> [on <part>] at <x y z> [yaw or rot] size <x y z> [when <state> <value> [and ...]]`: room for things that are put down (Milestone 14, slice 3a). `at` is the middle of its
  floor and `size` the room over it: a thing goes there only where its own box fits in it and nothing solid is. The furniture's own colliders count, so the top of what it stands on must not be higher than `at`, and a drawer that is one solid box has no room in it. While its `when` does not hold nothing can be put there or taken out. What the scene has lying in a place of a
  part that moves must be a child of that part; the run says so in its issues where it is not.
- `size <x y z>` is the box of a thing that can be carried, and its middle is the object's own zero. +Z is its front, the side it is gripped at: put down, that side is towards the person. It can also be gripped and laid turned by quarters.
- `carry hand at <x y z> [rot <x y z>]`: where the thing is in the **left** hand; the right has it mirrored. The axes are the grip's: its zero is the palm, the fingers point along -Z and +Y is the back of the hand. So a folder with its
  near edge 2.5 cm inside the palm has `at 0 0 -0.13`; `rot 35 0 0` has the fingers point 35 degrees down onto it, for reaching over an edge, and `at` turns with it. `carry view at ... [rot ...]`: before a first person's eyes and turned with the look, +X to the left and +Z ahead
  (without the line: low on the left); `carry chest at ... [rot ...]` (slice 3b): where it is while an action with `hold_at chest` runs, from the middle between the shoulders, +X to the left and +Z ahead. A thing that is taken needs `size` and `carry hand`. `tag <word>` is what `holding <tag>` asks for.
- `page "<text>"` (`\n` for a new line) or `page image "<path>"`, a picture of the project's assets. An action with `read` shows them large on the screen, one at a time, in the file's order. Text far longer than about 900 characters gets small on a phone.
- `action <name> "<text>"`, and after it that action's lines, each at most once except `hand`, `set` and `after`:
  `kind <once, stay, take or put>`, `when <condition> [and <condition>]...`, `from <posture>...`, `uses <body or hands>`,
  `first <action>`, `stand <point>...`, `exit <point>...`, `hold <point>`, `posture <name>`, `reach <metres>`,
  `enter "<clip>"` or `enter reach`, `loop "<clip>"`, `leave "<clip>"`, `hand <left, right or any> <point>... [from <seconds>
  to <seconds>]`, `hand left <point>... or right <point>... [from ... to ...]` (slice 3b: the first where it is free, else the other with its own points, as many), `set [held or actor] <state> <value> at <seconds or touch>`, `after <state> <value>`, `take <left, right or
  any> at <seconds or touch>`, `put at <seconds or touch>`, `hold_at chest`, `read`, `say "<text>"`.
- An action of `kind take` needs `take <hand> at ...`, one of `kind put` needs `put at ...`. With `uses hands`, as the examples have it, neither needs a `stand` or a `hand` line, also for who stands: where to stand and which side to grip follow from where the thing lies. With `hand` a grip is named.
- An action that reads is a `stay` that `uses hands`, `when self held`: `hold_at chest`, a `hand` line for each hand with its point on the thing, and `read`. `set <state> <value> at ...` opens the thing and `after` shuts it. The folder of `Samples/InteractionProof` is an example.
- A condition is `<state> <value>`, `self free`, `self held`, `holding <tag> [<state> <value>]`, `actor <state> <value>` or
  `clear <x y z> size <x y z>` (the middle of a box in the object's space with nothing solid in it but the object and who asks). `var` is refused: it needs Milestone 15.

A character's file has `character "<name>"` in place of `name`, first after the head (or after `based_on`), and `upper_body
"<joint>"`, `mirror "<left>" "<right>"`, `arm left "<upper arm>" "<forearm>" "<hand>" bend <x y z> palm <x y z> fingers <x y z>
faces <x y z>` (the axis the elbow opens about, and in the hand's space the middle of the closed hand, where the fingers point
and where the palm faces; the right arm is made by mirroring), `leg left "<thigh>" "<shin>" "<foot>" "<toes>" bend <x y z> stand
"<clip>"` (optional; the axis the knee opens about in the shin's space, and the clip the character stands still in: with this line the
feet of somebody who steps up to a thing are set down and stay where they are, else the walk of its animation graph is seen), `reach <name> <low> to <high> "<clip>" <left or right> touch
<seconds>`, `state`, and `posture <name> camera <height> cone <degrees> pitch <degrees>`.

Names are letters, digits and `_`, not starting with a digit, at most 64 bytes; `self`, `held`, `actor`, `holding`, `clear`,
`var`, `and`, `or`, `from` and `when` are reserved, and no state is called `at` (that is where a thing is, in what `Interactions::remember` gives). At most 64 KiB, 16 states, 32 parts, 64 points, 32 places, 32 actions, 32 pages,
16 tags, 8 conditions in a `when` and 16 `set` lines in an action.

Every error names its line, what it found and what it expected: `line 14: action 'open': unknown point 'handle'; the points are
front and grip`. Unknown names are refused, and what could never work: a `when` that contradicts itself, a `stay` of the body
with no `exit`, `at touch` without `enter reach`, a `put` without `when self held`, a ring of `based_on`. An error that comes from
what the base says is told with the line of `based_on` and the base's name. What only a scene can tell (no child of a part's
name, a start value or a link the files do not have) is checked by `engine::gameplay::check_object_use` and stops Package
Project.

## Earlier versions

Milestone 10 added the `mesh` and `hull` shapes, and the model reference after them, without a new version: a line of
the other shapes is as it was, and an older reader refuses the new shapes by name rather than misreading them.

Milestone 11 added the `ANIMGRAPH` record the same way, still version 8: it is written only for an animator with a
graph, so a scene without one is byte for byte what Milestone 10 wrote and every older reader loads it, and an older
reader refuses a scene with one (`Unsupported component kind 'ANIMGRAPH'`) rather than misreading it. `ANIMATOR` lines
are unchanged. The per-entity record cap grew by one with it.

Milestone 12 (slice 2a) added the `INSTANCES` record in the same way, still version 8: a scene without an instance set is
byte for byte what it was, and an older reader refuses one that has it with `Unsupported component kind 'INSTANCES'`. It
gets as far as that name because the `I` lines are not counted in `COMPONENTS`. The per-entity record cap grew by one again.

Milestone 14 (slice 2a) added the `INTERACT` record in the same way, still version 8: a scene without an interactive object is
byte for byte what it was, and an older reader refuses one that has it with `Unsupported component kind 'INTERACT'`. The
per-entity record cap grew by one again.

- **Version 7** (Milestone 5): no `SCRIPT` record.
- **Version 6** (Milestone 4): no `EMITTER`, `ANIMATOR`, `ATTACH`, `RAGDOLL` or `RAGBONE` record.
- **Version 5** (Milestone 3 slice S5): `MESH` has no material or UV scale, `LIGHT` no cones or shadows, `BODY` no rotation
  lock, `COLLIDER` no filter; `MATSLOT`, `ENVIRONMENT`, `BEHAVIOR` and the `spot` type are rejected.
- **Version 4** (Milestone 3 slice S4): `MESH` has no asset reference fields.
- **Version 3** (Milestone 3 slice S2): `MESH`, `CAMERA` and `LIGHT` records only; `BODY` and `COLLIDER` are
  rejected as unsupported kinds.
- **Version 2** (Milestone 3 slice S1): identical to version 3, but no component kinds existed, so
  `COMPONENTS` must be 0.
- **Version 1** (Milestone 2): no `COMPONENTS` section.

Before components existed the editor drew every entity as the built-in cube, so loading a version 1 or 2 file
gives every entity a default `MESH` (cube, default color). Old files look the same, and the next save writes
the current version.

## Validation and limits

Loading is all-or-nothing: a file that fails any check leaves the open scene untouched.

- A scene file is at most `max_scene_file_bytes` (256 MiB; 64 MiB before Milestone 12's fix F3), and every token
  has a fixed length; numbers must parse completely and be finite. A file that goes on past the limit is refused with
  "The scene file is over 256 MiB...", wherever the limit falls, not as a malformed record. The writer keeps to the
  same limit: a scene that would write out longer is refused, "The scene is too big to save...", and nothing is
  written, so the editor never saves a file it cannot open (numbers are written with 17 significant digits, so a
  saved file can be longer than the one read).
- At most `Scene::max_entities` (100,000) entities.
- At most `max_instances_per_set` (65,536) instances in a set and `max_instances_per_scene` (200,000) in a scene. The reader
  refuses by the count in the record's first line, before it reads or keeps a placement: "INSTANCES record with 65537
  instances: at most 65536". Memory grows as the lines come, never from the count. A bad line is named: "Malformed I line 3
  of 412 in the INSTANCES record of entity 7"; a placement with bad values by its index, from 0: "Instance 2: Scale must be
  invertible". So is one whose world transform (the entity's times its own) is not finite, as an entity's is refused:
  "Instance 2: World transform overflow".
- Component records must name an existing entity, use a known kind and enumerator, have every field, and not
  repeat a kind for one entity. Kinds an entity may have several of are refused by count, with the limit:
  "Too many MATSLOT records for one entity: at most 64" (COLLIDER 64, MATSLOT 64, BEHAVIOR 16, RAGBONE 256), and a
  `BEHAVIOR` with more than 32 values as "BEHAVIOR record with 33 values: at most 32". Unknown kinds fail with `Unsupported component kind '<KIND>'`, never silently.
- After parsing, `Scene::validate` requires: `next_id` nonzero; entities in strictly ascending ID order (so no
  duplicates), every ID below `next_id`; names of 1–256 non-control bytes; finite transforms with a unit-length
  quaternion and no scale component below 1e-8 in magnitude; existing parents and no parent cycles; and the
  component ranges in the table above. The same validation guards every command, so the editor cannot create a
  scene it could not save.

Tests: `Engine/Core/tests/CoreTests.cpp` (`serialization_roundtrip`, `components`, `malformed_serialization`,
`bounded_parser_and_stream_flags`, `physics_components`, `asset_references`, `format_v6` to `format_v8_scripts`, `format_v8_animgraph`, `format_v8_instances`, `format_v8_interact`, `keys_of_interactive_objects`, `refusals_keep_their_words`) and the editor's `persistence`,
`documents`, `components_and_rendering`, `physics_play`, `asset_workflow` and `acceptance_workflow` groups.
