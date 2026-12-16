# Milestone 11 plan: the animation graph

Branch `milestone-11`, worktree `D:\AI\GameEngine-Integration`, from `main` at `85fef1e` (Milestone 10 merged).
**Status: done.** Slices 0 to 11 are committed on `milestone-11`; the report is `docs/MILESTONE_11_REPORT.md`. Do not
merge into `main` without the user's approval.
Approval: 2026-12-14, "Approve all (Recommended)": every decision in section 6 takes its recommended option. For
decision 8 the user will sign the Claude Code CLI in and pair the phone; no gamepad is on hand, so the real gamepad
check is reported as not verified.

Goal: the second of the milestones toward story-driven third-person games made with AI help (the roadmap of 2026-12:
M10 agent toolkit and third-person core, **M11 animation graph**, M12 story runtime, M13 cinematics and NPCs, M14
combat and world scale). It takes everything the Milestone 10 report moved here ("Moved to Milestone 11") but the MCP
extras, which decision 7 defers again. By the end of this milestone:
- a character's animation is driven by an **animation graph**: a plain-text `.animgraph` asset of states, transitions
  and 1D blend spaces, fed by the character mover with no lag, which an assistant can read and write as easily as a
  script. The Third Person template's `CharacterAnimation.lua` no longer picks clips;
- the Physics Shooter's first-person player moves on `CharacterMover`: it climbs steps and keeps to slopes;
- skinned poses, ragdolls and horde agents are drawn between their two tick states as rigid bodies already are, and
  Lua can drive the third-person camera through `engine.camera`;
- on Android, touch controls give a game's own named actions and axes, so the Third Person template's `Roll`,
  `Shoulder` and analog movement work on a phone;
- `engine_editor --project <folder>` opens the project's start scene;
- the checks M10 could not make are made where the user can make them possible: Claude Code's own run through MCP,
  the template walked with real keys, a real gamepad.

No new dependency is needed for any of this. `D:\AI\GameEngine\resources` stays read-only; a node editor would need
one, and decision 2 asks about it.

## 1. Audit: what is there now

Taken from five read-only maps of the code made for this plan (animation, the shooter's player, interpolation, touch,
the leftovers), checked against the Milestone 10 report.

### Animation

- `CharacterAnimation.lua` (`Templates/ThirdPerson/Project/Assets/Scripts`, 104 lines) picks eight clips by speed
  thresholds (0.3, 2.6 and 5.4 m/s) and state (jump start, loop, land, roll) in `late_tick`, and calls
  `Entity:play(clip, 0.2, loop)`. Its `tick` also moves the character during a roll through `engine.character.move`;
  a graph cannot do that, so that part stays in Lua.
- **A clip a script picks shows one tick late.** `PlaySession::tick` updates the animation (step 5) before the
  scripts' `late_tick` (step 9), and applies their clip requests after it (step 10).
- **The blender holds two base layers** (`current` and `previous`) and one additive layer (`animation.cpp:511-532`).
  `play` during a crossfade drops the older clip at once, a visible pop. There are no blend spaces and no phase sync,
  so walk, jog and sprint are separate clips that crossfade at fixed speeds.
- The animator has no parameters, no state, no reference to a graph; the headless state JSON has nothing about
  animation; MCP can write only `.lua` text assets.
- The scene's `ANIMATOR` line is checked byte for byte by two `engine_core_tests` cases (`CoreTests.cpp:1065,1081`), so
  it should not grow a field.

### The shooter's player

- `move_player()` (`game.cpp:524-575`) drives a **dynamic** capsule: velocity set per axis each tick, grounded by five
  rays, `normal.y > 0.6`; no steps, no slope limit, a 0.25 s jump cooldown, no coyote time. Only the child camera
  turns; the body keeps its authored rotation (`lock_rotation`).
- `CharacterMover` (M10) has steps, a slope limit, snap, coyote time, a buffer, pushing and riding, but it turns the
  body toward its velocity and has **no teleport**: a respawn would keep its fall speed.
- `gameplay_tests` (including `Tests/Gameplay/scripted_behavior_tests.cpp`, compiled into it) builds a dynamic player
  and ticks without `move_characters`; nine of its cases check how that player moves. They must keep passing
  unchanged.
- The player's setup check refuses any body that is not dynamic ("Player '...' needs a dynamic body",
  `game.cpp:315-316`).
- `Samples/PhysicsShooter` is not only the sample: the Physics Shooter and Horde templates point at it and
  `physics_shooter_apk` packs it, so a change to its scenes changes both templates and the phone build.
- Dead Signal does not use the player, the mover or Box3D for movement (its own 2-D sim, shared by host and client
  prediction). It is out of scope.

### Drawing between ticks

- M10 slice 5 draws rigid entities, debris and the camera between a tick's two states (`TransformHistory`,
  `ScenePartsOptions::world`, `PlaySession::drawn_debris`).
- **Not interpolated:** skinned poses (`frame_parts.cpp:86` takes the tick's pose; `previous_pose()` already exists
  and is unused for drawing), ragdoll poses (`pose_ragdolls` makes a new pose each tick and keeps no previous),
  horde agents (position, yaw and clip time at the tick), and particle emitters on moving entities (`emitter_inputs`
  takes the scene's end-of-tick world, so a local-space effect jumps away from an interpolated mesh).
- There is no `engine.camera` Lua table. `ThirdPersonCamera` has no setter for its settings, and `Game` gives only
  const access to it.

### Touch

- The Android host (`Engine/Android/src/android_main.cpp`) keeps `InputMap::shooter_defaults()` forever (`:65`), even
  after the game's own bindings are loaded. Its buttons hold raw key codes (FIRE, JUMP, RELOAD, USE at
  `android_main.cpp:150-153`); USE is the `Interact` action, and `shooter_defaults()` also has a `Shoulder` action with
  no button. The stick is
  digital WASD with a 0.35 dead zone; sprint is a rim gesture on `left_shift`; look calls `Game::look` directly, so
  `look_x`/`look_y` are 0 for scripts.
- On a phone the Third Person template walks (digitally), jumps and looks; `Roll` and `Shoulder` cannot be reached,
  and `engine.input.pressed("Roll")` is silently false.
- No touch code compiles on Windows (`touch_input.h` includes `<android/input.h>`), and no test covers touch at all.
- Dead Signal's Android host (`Games/DeadSignal/src/android/main.cpp`) includes `touch_input.h` and uses `TouchInput`
  (`move()`, `aim()`, the classifier, `take_button_taps`) from `engine_android_host`; its touch is only checked on a
  phone.
- `InputMap` already has a private `touch(Device)`, meaning "this device was used" (`input.cpp:546`).
- A `Game.project` with an unknown key is refused, so new lines need the parser and a release bump (now 10).

### The editor and the test suite

- `engine_editor --project <folder>` alone always makes a starter cube (`Main.cpp:330-333`) and never reads
  `start_scene`; "Create Cube" stays under every loaded scene in Undo History. `EditorUI::enter_project` (the Project
  Browser) already does the right thing and can be shared. `cube` is kept for `--smoke` (`Main.cpp:444-461`).
  Neither `CommandBus` nor `EditorSession` can clear the history today.
- `Tests/RealInput/editor_ux_phase1.ps1:190-215` clicks `History.0` and reads "1/N" history counts that include the
  starter "Create Cube" step.
- An elevated editor's pipe refuses a relay that is not elevated, and the relay says the user is not let in, which
  is misleading.
- `editor_remote_tests`' `relay_drives_a_hidden_editor_end_to_end` waits up to 90 s and 120 s inside a program with
  CTest's 60 s default timeout; several pipe waits are 2 s of wall clock under `-j 8`.
- The GNS client firewall prompt from new build folders is closed by slice 0.

## 2. Design

### 2.1 The animation graph asset (slice 1)

A new text asset type, `.animgraph`, parsed like `.effect` (`Engine/Assets/src/importers.cpp`: `parse_animgraph`,
`write_animgraph`, `AssetType::AnimGraph`, 64 KiB cap, errors with their line). Clips are named, not referenced, so
cooking copies the file as it is.

```text
ENGINE_ANIMGRAPH 1
param speed float 0 from character.speed            # horizontal m/s, fed each tick
param vertical_speed float 0 from character.vertical_speed
param grounded bool 1 from character.grounded
param air_time float 0 from character.air_time      # s since last grounded
param roll trigger                                   # set by Lua, used up by the transition that takes it
blend 0.2                                            # default crossfade, s
start idle

state idle clip "Idle_Loop" loop 1
state locomotion blend1d speed sync 1 loop 1         # a 1D blend space on a float parameter
point locomotion 0.3 "Walk_Loop" 1.4                 # <state> <param value> "<clip>" [playback speed]
point locomotion 3.5 "Jog_Fwd_Loop"
point locomotion 6.5 "Sprint_Loop"
state jump_start clip "Jump_Start" loop 0
state jump_loop  clip "Jump_Loop"  loop 1
state land       clip "Jump_Land"  loop 0
state roll       clip "Roll"       loop 0

# transition <from|any> <to> [blend s] [exit <s>|exit_ratio <0..1>] [when <cond> [and <cond>]...]
transition any roll blend 0.1 when roll and grounded
transition roll locomotion exit 1.1
transition idle locomotion when speed > 0.3
transition locomotion idle when speed <= 0.3
transition idle jump_loop when grounded == 0 and air_time >= 0.15
transition jump_loop land when grounded
transition land locomotion exit 0.35
```

(Example only; the template's graph is written in slice 4.) The rules:
- Operators `< <= > >= == !=`; a bare bool or trigger name means true; conditions joined by `and` only (two
  transitions for an "or").
- `any` transitions are checked first, then the current state's, each in file order; the first that holds wins, and
  **at most one transition is taken per tick**, so there are no loops and the result is deterministic.
- An `any` transition is never taken into the state that is already current (roll does not restart roll while the
  trigger is held); there is no "restart" in this milestone.
- `exit` is seconds played in the state (at the animator's speed: half speed takes twice as long); `exit_ratio` the
  fraction of the clip played, allowed only on a single-clip state with `loop 0` (refused when read on a looping state or a blend space, where `exit` is used instead).
- A transition must have a `when`, an `exit` or an `exit_ratio`; one with none would fire on the first tick and is
  refused when read.
- A trigger stays set until a transition uses it or until the end of the **next graph evaluation** (inside
  `AnimationSystem::update`), not the end of `PlaySession::tick`. So a trigger set in `late_tick`, which is applied
  after this tick's `animation_.update`, is seen by the next tick's graph exactly once.
- Checked when read: unique names, declared parameters, operators that suit the parameter's type, points in order,
  every state reachable, the transition rules above; at most 64 states, 256 transitions, 32 parameters, 8 points a
  blend space.
- Clip names are checked when an animator binds the graph: an unknown clip is an issue naming the state, never a
  crash, and that state holds the rest pose.
- Idle stays its own state, not a blend point: syncing its phase with a walk looks wrong, and it keeps the reported
  clip `Idle_Loop` meaningful.

### 2.2 The graph at run time (slice 2)

The graph runs **inside `AnimationSystem`** (`Engine/Animation`, which already depends on `Engine/Assets`), so the
editor's preview, the player, the headless runner and Android all use one path (decision 1).
- `AnimatorInput` gains `std::shared_ptr<const assets::AnimGraphData> graph`; a new graph (or a hot-reloaded revision)
  restarts the instance, as new clips do. It is filled where the animator's model and clips are resolved today:
  `SceneView::animator_inputs` (`scene_view.cpp:160`, used by the play session in the editor, the player, headless
  runs, a `.pak` through its virtual paths and Android) and `EditorSession::animator_inputs` (the edit preview). An
  unreadable graph is an issue naming the entity, and the animator then plays as if it had none.
- **A fade stack, for animators with a graph:** up to three states fading, each with its own weight ramp and one to
  eight clip layers, flattened into one ozz `BlendingJob` (weight = state weight x point weight). Interrupting a
  transition pushes a state instead of dropping one, so a graph character does not pop. Sampling buffers and contexts
  grow to about six per graph animator.
- **Animators without a graph keep today's two-layer path unchanged** (`current`, `previous`, the additive layer), so
  shooter enemies, Dead Signal's zombies, `previous_pose()` and the ragdoll start velocities `start_ragdoll` takes from
  it are exactly as before, and `a_crossfade_blends_the_old_clip_into_the_new_one` keeps its meaning. The pop of
  `play` during a fade stays on that path (left for later).
- **1D blend spaces:** weights piecewise linear between the two neighbouring points, clamped at the ends. With
  `sync 1` every point is sampled at one shared normalized phase, and the state's length is the weighted blend of the
  clips' lengths (ozz's own sample does this), so feet do not slide.
- **Parameters:** `set_param(entity, name, double|bool)`, `trigger(entity, name)`, `param(entity, name)` and
  `set_state(entity, name, blend)`, each a `Result` (`NotFound` for no animator or parameter, `InvalidArgument` for the
  wrong type).
- **`AnimatorStatus`** gains `state`, `graph` and the parameters. On a graph animator, `clip` is the heaviest point of
  the **target** state (the one being faded into) from the tick it becomes the target, `fading_from` the heaviest clip
  of the state fading out, and `fade` the target state's weight (1 with no fade). So an idle-to-locomotion fade
  reports `Walk_Loop` at once rather than `Idle_Loop` until the locomotion weight passes 0.5, and with points at 0.3,
  3.5 and 6.5 m/s Walk leads below 1.9 m/s, Jog to 5.0 and Sprint above: several ticks each at 30 m/s^2. Slice 2
  proves this with a synthetic speed ramp at 30 m/s^2 (Walk, Jog and Sprint each reported for at least one tick), so
  the Third Person walk test (all eight clips seen in `clip`, a crossfade) keeps its checks without a change to
  `Tests/walk_to_goal.txt`.
- **Clip events on a graph animator** come only from the clip reported in `clip` (the heaviest point of the target
  state), once per pass of that clip; other points and fading states emit none, so a footstep is heard once, not
  once per point. Layered clips (`play_layered`) emit as today.
- **`play` on a graph-driven animator** (decision 4): it moves the animator into an implicit "manual" state with that
  clip until `set_state` or a transition from `any` takes it out. `play_layered` stays allowed on top (Dead Signal's
  flinch). A ragdolled animator stops evaluating its graph, as it stops playing clips today. This is part of slice 2.
- Determinism: fixed step only, doubles, no wall clock, instances in a `std::map`, transitions in file order.
  `the_same_inputs_give_the_same_poses_bit_for_bit` gets a graph twin.

### 2.3 The graph in scenes, games and scripts (slices 3a and 3b)

Slice 3a: the scene record, cooking and the Inspector and MCP field. Slice 3b: the character feed, the Lua API and the
headless JSON.

- **Scene record** (decision 3): `ANIMGRAPH <id> <graph ref>`, written only when an animator has a graph (as
  `MATSLOT` is), stored as `AnimatorComponent::graph`; the reader refuses it on an entity with no `ANIMATOR`, and the
  per-entity record cap grows by one. **The version stays 8**, as M10's `mesh` and `hull` shapes did: a file with no
  graph is unchanged and every older reader still loads it; a file with one is refused by an older reader naming the
  record, never misread. `ANIMATOR` lines and the generators that write them are unchanged.
  `docs/architecture/006-scene-format.md` says so under "Earlier versions".
- **Cooking** follows `animator->graph` (`cook.cpp:108`). Cooking follows scene references (`cook.cpp:100-115`), so
  a graph is first cooked here, not in slice 1.
- **Inspector and MCP:** a "Graph" asset field in `make_animator` (`PropertyTables.cpp:179`), which gives the Inspector
  and `entity_get`/`entity_set` the field with no other code. Setting it goes through `EditorSession::execute`, one
  undo step.
- **The character feed:** in `PlaySession::tick`, just before `animation_.update`, every animator whose graph declares
  `from character.*` parameters reads the character on its entity, or on its nearest ancestor that has one:
  `speed` = |velocity xz|, `vertical_speed`, `grounded`, `air_time` (a counter kept with the character). Character
  state is final after the physics step, so the graph sees this tick's movement: **no one-tick lag**.
- **Lua:** `Entity:set_param(name, number|bool)`, `Entity:trigger(name)`, `Entity:param(name)` and
  `Entity:anim_state()`, queued through `ScriptHost` as clip requests are and applied in two places: after the scripts'
  `tick` (so a trigger set there acts this tick) and after `late_tick` (acts next tick, once: see the trigger rule in
  2.1). Stubs in
  `docs/lua/engine.lua` (`script_stub_tests` enforces them) and rows in `docs/SCRIPTING.md`.
- **Headless JSON:** an `"animators"` array (entity, state, clip, fading_from, parameters) in `write_state`, so the
  headless runner and MCP `game_state` show the graph. Runs stay identical twice.

### 2.4 Third Person on the graph; seeing and editing graphs (slice 4)

- `Templates/ThirdPerson/Project/Assets/Animation/Character.animgraph` (written by `tools/generate_project.py`), set on
  the Mannequin's animator. `CharacterAnimation.lua` shrinks to the roll: on `pressed("Roll")` while grounded it calls
  `self.entity:trigger("roll")` and starts its own 1.1 s roll timer in the same tick, as today, and moves the character
  at 5 m/s while that timer runs. The graph gives only the pose; Lua does not wait for `anim_state() == "roll"`, which
  would be seen a tick late and shift the roll by one tick. So `Tests/walk_to_goal.txt` still reaches the goal. The
  template's `README.md` says how to change the graph.
- **Editing is text** (decision 2): a `.animgraph` opens in the editor's existing text editor (the script editor's
  ImGuiColorTextEdit), checked on save with errors by line, as scripts are. That editor and the script tools are
  Lua-only in several places, each of which learns `AssetType::AnimGraph`: `RemoteTools.cpp:704, 722, 798, 1167,
  1190` (`:1060`, assigning a script to an entity, stays Script-only), `EditorSession.cpp:1729, 1772, 2452, 2470`,
  `ScriptPanel.cpp:121` and the type switches in `AssetPanel` and `CommandUI`. New `.animgraph` files are created by
  their extension (`script_write` today always creates through `create_text(..., AssetType::Script, ..., ".lua",
  ...)`, `asset_database.cpp:672`).
- **The Animation panel gains a Graph block:** the current state and the fade stack with weights, the parameters as
  sliders and checkboxes (the run's values only, never the scene), a button per trigger, and the list of states and
  transitions with the active ones marked.
- **MCP:** `script_read`, `script_check` and `script_write` take `.animgraph` paths too (the tool names stay, their
  descriptions and `docs/MCP.md` say so); `script_check` on a graph parses it and, with a new optional `model`
  argument, checks its clip names. That argument changes `script_check`'s input schema, which `remote_tests` checks.
  The tool count stays 31.

### 2.5 The shooter's player on CharacterMover (slices 5 and 6)

Decision 5. The `player` behavior gets a second movement path chosen by its body:
- **A dynamic body** runs today's `move_player` unchanged, so old projects and every current test fixture behave as
  before.
- **A kinematic body** (a non-sensor capsule, no parent) runs a `CharacterMover` that `move_player` owns and ticks in
  `pre_physics`, where the player moves today, so its order relative to the weapon and the scripts does not change.
  The wish comes from the player's `yaw`; the body keeps its authored rotation (a new no-turn setting on the mover),
  so the first-person camera does not turn twice.
- The setup check "Player '...' needs a dynamic body" (`game.cpp:315-316`) becomes "needs a dynamic body, or a
  kinematic non-sensor capsule with no parent". A test checks that a scene with a kinematic player is refused with a
  clear issue when it is not a capsule (or has a parent), and still accepted when it is.
- Settings map from the `player` keys (`walk_speed` to `speed`, `sprint_speed`, `acceleration`, `air_acceleration`
  to `air_control`, `jump_speed` to `jump_height` = v^2/2g, 1.38 m for today's 5.2 m/s, so the jump peak is kept). New
  optional keys in the `player` template: `step_height`, `max_slope`, `snap_distance`, `coyote_time`, `jump_buffer`,
  `push_force`, `terminal_speed`; on a dynamic body they are reported as unused if set.
- `CharacterMover::teleport(position)` clears velocity, coyote time and the buffer; respawn below `spawn_floor` uses
  it. `Game::grounded()` and the headless `velocity` come from the mover's state for a kinematic player (the JSON keys
  are the same).
- **Slice 6 switches the sample:** `BODY 13` becomes kinematic in `generate_project.py` and `make_horde_arena.py`, and
  the four scenes with the player are regenerated (values only; version 8). This also changes the Physics Shooter and
  Horde templates (they point at the sample) and `physics_shooter_apk` (decision 5). Then every test that plays the
  sample or those templates is run: the MCP bot that wins the shooter through `game_input`,
  `sample_scene_settles_without_exploding`, `play_parity_tests`, `headless_tests`,
  `engine.player.headless_command_line`, `runtime_tests`, `player_tests`, `project_template_tests`,
  `editor_shooter_tests`, `editor_package_tests`, `systems_smoke_tests`; the Android build; and with real input
  `Tests/RealInput/shooter_acceptance.ps1` and `milestone6_shooter.ps1`. If one fails, the fault is fixed in the mover
  or the scene (a crate's mass, a doorway), never by loosening the test.
- What changes in feel, and is said in the report: velocity is clamped as a vector, the player keeps momentum in the
  air with no input (today it brakes at 12 m/s^2), coyote time and a jump buffer replace the 0.25 s cooldown, the
  ground limit goes from about 53 to 45 degrees, steps are climbed, falling crates pass through the player and it can
  no longer be shoved by physics.

### 2.6 Drawing poses between ticks (slice 7), and `engine.camera` (slice 8)

A design choice, not one for the user: before and after states kept per tick, blended at draw time, as rigid bodies
already are. Re-sampling the clips at the frame's time would be exact for clips but a full sample per character per
frame and no help for ragdolls; parent-space blending is the fallback named in Risks.
- **Skinned animators:** blend `previous_pose()` and `pose()` joint by joint in model space (translation and scale
  lerped, rotation slerped the short way). At alpha 1, with equal pointers or with different sizes the tick's pose
  pointer itself is returned. The blended pose is cached per (tick, alpha), so a paused run, which keeps a fixed
  fractional alpha, blends once and uploads nothing new after that. A cut (`play` with blend 0, `set_time`, a restart)
  marks the animator so it is not smeared across the cut.
- **Ragdolls:** `RagdollRun` keeps the previous pose, set in `pose_ragdolls` before the new one.
- **Horde agents:** at the start of each tick the id, position, yaw, clip and clip time of every agent are copied
  (about 29 bytes an agent, 119 KB at 4,096); `HordeDrawing::add` blends position, the shortest yaw and the clip time
  (unwrapped for a looping clip) by agent id, since removal reorders them, and snaps new agents, changed clips and
  jumps over 2 m. Skinned and crowd poses then come from the blended clip time as they do now.
- **Emitters** on moving entities take the drawn world, as meshes do.
- A `PlaySession::frame_view()` gives the frame side a `SceneView` whose `shown_pose` is the drawn pose, so attached
  items (a weapon in a hand) follow the same blend. The tick side (`view()`) stays tick-exact: clip events, ragdoll
  starts and ragdoll posing never read a blended pose. Both hosts use it; `set_interpolation(false)` keeps the
  headless runner drawing each frame as its tick left it.
- **`engine.camera`** (slice 8, its own slice so it can be cut or landed cleanly): `active()`; `entity()`; `target()`
  and `set_target(e)` (with the behavior's own target checks); `yaw()` and `pitch()` in degrees; `turn(dyaw, dpitch)`
  and `set_angles(yaw, pitch)` within the pitch limits; `switch_shoulder()` and `side()`; `distance()` and
  `set_distance(m)` (aim zoom); `forward()` (flattened along the yaw) and `position()`. Every call but `active()` is an error without a `third_person_camera`, as `engine.horde` is
  without a horde. The Lua API speaks degrees, `ThirdPersonCamera` radians; the binding converts. Stubs and
  `docs/SCRIPTING.md` rows with it.

### 2.7 Touch controls for a game's own input (slice 10)

Decision 6. The last feature slice, so the cut order can drop it whole (section 3). New repeatable `Game.project`
lines that name the game's actions and axes:

```text
touch_stick left move_x move_y sprint "Sprint"
touch_look look_x look_y scale 1
touch_button "Roll" at 168 52 radius 28 label "ROLL"
```

- Positions are in dp from the bottom-right corner, or with `left`/`top` for the other corners. Every name must be one
  of the game's actions or axes; the reader refuses others with their line, and the writer gives the same text back.
- **With no `touch_*` lines, a layout is made from the bindings:** a stick on `move_x`/`move_y`, a look drag on
  `look_x`/`look_y`, and a button for each other action except the `Move*` and `Sprint` actions, at most six, in an arc
  at the bottom right. Third Person gets JUMP, ROLL and SHOULDER with no file change.
- **The shooter's buttons stay explicit.** The automatic rule applied to `shooter_defaults()` would give five buttons
  (JUMP, FIRE, RELOAD, INTERACT, SHOULDER), not today's four, so when a game has no input lines at all (the shooter's
  fixed actions) the layout is today's host layout exactly: FIRE, JUMP, RELOAD and USE (the `Interact` action), no
  Shoulder button, at today's places and radii. Before the slice starts, those positions, radii and labels are copied
  from `android_main.cpp:150-153` into the test as data, and a test pins the layout to them.
- `InputMap::set_screen_touch(ScreenTouch)` and a new `Device::Screen` in the last-device-drives rule (named so it does
  not read as the existing private `InputMap::touch(Device)`, "this device was used"). The stick goes into its axes as
  an analog value through the axis's dead zone and scale (half a push walks at half speed), the drag goes in as look
  motion like the mouse, so `frame.look_x/look_y` carry it and the host turns the view through the frame as
  `GameInput::apply` does on Windows. `frame.gamepad` stays true only for `Device::Gamepad` (`input.cpp:593`), and
  `kind_of()` reports the screen as its own kind. The direct `Game::look` call goes, so look is not applied twice.
- **The Android host uses the game's own bindings** after the game opens and when the scene changes.
- **Testable on Windows:** the new platform-free code (the layout, hit tests, feeding an `InputMap`) goes into
  `Engine/Gameplay` (`touch_controls.h`) and is built **on top of** `TouchInput`'s finger tracking, which keeps its API
  and behaviour, because Dead Signal's Android host uses `TouchInput` (`move()`, `aim()`, the classifier,
  `take_button_taps`) directly. The parts of `TouchInput` that need no `<android/input.h>` may move behind it into a
  header that also compiles on Windows; `touch_input.h` keeps its names. The drawing moves beside `game_hud`. Headless
  `--input` gains `touch "Roll"` and `stick move <x> <y>` statements.
- `current_engine_release` becomes 11. A project with `touch_*` lines is refused by an M10 editor, as any newer
  project is; a project without them is written as before apart from `engine 11`.
- A **Third Person APK** target (`gameengine_add_apk(third_person_apk ...)`). Installing and feeling it need the phone
  and the user's tap (section 4, decision 8).
- Dead Signal keeps its own twin-stick controls; it has no named bindings. Because it shares `TouchInput`, the slice is
  done only when `dead_signal_apk` builds and `dead_signal_tests` pass; its touch on a phone is not verified without
  the phone (Risks).

### 2.8 Editor fixes and test-suite margins (slice 9)

- **Start-up scene:** the choice moves into one function both start-up paths use (`EditorSession`, tested without a
  window): `--scene` wins; otherwise, with `--project` and a readable `Game.project` whose `start_scene` exists, that
  scene; otherwise the starter cube. The cube is made only when nothing else is loaded; the function returns the cube's
  id when it made one, which `--smoke` uses as today (`Main.cpp:444-461`).
- **History after start-up:** emptied only when a real scene was loaded (the `--scene`, `start_scene` and Project
  Browser paths), never in the cube fallback, so `Tests/RealInput/editor_ux_phase1.ps1`'s `History.0` and "1/N"
  checks, which include the starter "Create Cube" step, are unchanged; that script is re-run in slice 11 anyway.
  Clearing is new code: `CommandBus::clear_history()` in `Engine/Commands` (with its own `engine_core_tests` cases:
  undo and redo empty afterwards, revision kept, the clean mark kept) and `EditorSession::reset_history()` over it.
  The real-input scripts that start with `--project` and click `Row.Cube` use scratch projects with no
  `Game.project`, so they still get the cube. `CLAUDE.md` and `docs/MCP.md` change with it.
- **An elevated editor:** the discovery file says `"elevated": true`, the relay answers "the editor runs as
  administrator; start Claude Code the same way, or the editor without elevation", and the editor logs a warning when
  MCP is turned on while elevated. The pipe's access is not widened. The check is injectable: `EditorSession` takes
  an "elevated" flag that tests set, and the relay's message is tested from a discovery file the test writes with
  `"elevated": true`. **No test starts an elevated process** (that would raise a UAC prompt on the user's screen).
- **Ids are not reused after undo:** documented (next id only grows, for redo, script links and MCP clients holding
  ids) in `006-scene-format.md` and `docs/MCP.md`; no code change.
- **Timeouts:** `editor_remote_tests` gets a CTest `TIMEOUT` of 180 s; the 2 s wall-clock pipe waits in
  `remote_mcp_tests` and `editor_remote_tests` become 10 s. Margins only: every check stays as it is.

## 3. Slices

| # | Slice | Done when |
|---|---|---|
| 0 | GNS clients to a loopback address bind loopback (`cmake/thirdparty/gns_loopback`) | **Done, `7ff69e0`**: the six connecting GNS cases bind only 127.0.0.1 (`docs/evidence/m11-firewall/`); `gns_client_to_loopback_binds_only_loopback`; 876/876 |
| 1 | The `.animgraph` asset: type, parser, writer, asset database | Round trips; every error has its line; caps and the transition rules of 2.1 refused; the asset listed and prepared by the asset database (cooking is checked in 3a, once a scene can refer to a graph) |
| 2 | The graph in `AnimationSystem`: fade stack for graph animators, 1D blend spaces with sync, parameters, transitions, status, clip events, the `play` policy | Animation tests (section 4) pass, bit-for-bit determinism with a graph included; an interrupted crossfade does not pop; the 30 m/s^2 ramp reports Walk, Jog and Sprint each for at least one tick; animators without a graph unchanged |
| 3a | `ANIMGRAPH` in scenes, cooking, the Inspector and MCP field | A v8 scene with a graph round-trips and one without is byte-identical to before; the graph cooked into a pack; the field set through `entity_set` as one undo step |
| 3b | The character feed, the Lua API and stubs, headless `animators` | Speed and grounded seen by the graph in the same tick; a trigger set in `tick` acts this tick, one set in `late_tick` acts on the next tick exactly once; headless JSON identical twice |
| 4 | Third Person on its graph; the Animation panel's Graph block; graphs through MCP's script tools and the text editor | The recorded walk reaches the goal, all eight clips and a crossfade still seen, the states reported; the template unchanged by use; `remote_tests` pass with `script_check`'s new schema |
| 5 | The kinematic player path in `player` (and its setup check), `CharacterMover::teleport` and no-turn | Kinematic twins of the player cases pass with the dynamic cases' thresholds; steps and slopes in first person; a pickup sensor collected; respawn clears velocity; a bad kinematic player refused with a clear issue |
| 6 | The sample's player switched to kinematic (and with it the Physics Shooter and Horde templates and the shooter APK) | Every test in 2.5's list passes unchanged, the MCP bot test included; the Android build has no warnings |
| 7 | Poses, ragdolls, horde agents and emitters drawn between ticks; `frame_view()` | Interpolation tests (section 4); the run unchanged with them drawn; editor and player draw the same frames |
| 8 | `engine.camera` | Its tests in `script_world_tests` and `third_person_camera_tests`; stubs match |
| 9 | Editor start-up scene and history, elevation message, id docs, test margins | Start-up tests without a window; `clear_history` tests; real-input scripts that need the cube still get it; no elevated process started |
| 10 | Touch controls for named actions and axes; Third Person APK | Touch tests on Windows; the shooter's layout equals the recorded host layout; `dead_signal_apk` builds and `dead_signal_tests` pass; Android builds with no warnings |
| 11 | Real input, Claude Code end to end, builds, the report | **Done**: section 7 in `docs/MILESTONE_11_REPORT.md` (phone and gamepad not verified); 979/979 |

Each slice is one commit on `milestone-11`, built in `build-m8-windows-msvc-release` with no warnings, with its tests,
the full suite passing and plan section 8 updated.

Cut order if time runs short:
1. the headless `touch` and `stick` statements;
2. horde agents drawn between ticks (skinned poses and ragdolls stay);
3. emitters drawn between ticks;
4. the Animation panel's list of states and transitions (the state, parameters and triggers stay);
5. `engine.camera`'s `set_target` and `set_distance`, then slice 8 as a whole;
6. the Third Person APK;
7. slice 10 as a whole (touch controls move to a later milestone; the Android host keeps today's controls).

## 4. Tests

| Area | Tests |
|---|---|
| `.animgraph`: read, written, round trip; errors with lines; caps; unknown parameter, bad operator, unreachable state; a transition with no `when` or exit; `exit_ratio` on a looping or blend-space state | `asset_tests` |
| Graph: blend-space weights and synced phase; fade stack and an interrupted transition with no pop; transition order, `exit`, `exit_ratio`, a trigger used once, an `any` transition not re-entering its state; `clip` under a fade (the target's heaviest point) and the 30 m/s^2 ramp; clip events from one clip only (a footstep once, not once per point); `play` on a graph animator; unknown clip an issue; graph poses bit for bit; an animator without a graph posed exactly as before | `animation_tests` |
| Scene: `ANIMGRAPH` round trip; refused without `ANIMATOR`; a scene with no graph written exactly as before | `engine_core_tests` |
| `CommandBus::clear_history` | `engine_core_tests` |
| Cooking follows the graph | `package_tests` |
| Lua `set_param`, `trigger`, `param`, `anim_state`; stubs match | `script_world_tests`, `script_stub_tests` |
| Character feed in the same tick; a trigger set in `late_tick` fires on the next tick exactly once; ragdoll stops the graph | `runtime_tests` |
| Headless `animators` JSON, identical twice | `headless_tests` |
| Third Person walk: goal reached, all eight clips, a crossfade, states reported | `project_template_tests` |
| The graph field in the Inspector table and through `entity_set`; `script_check` (new `model` argument) and `script_write` on a graph, a new `.animgraph` created by its extension | `editor_animation_tests`, `editor_remote_tests`, `remote_tests` (the tool schema) |
| Kinematic player: walking, sprinting, looking, standing, walls, jump peak, respawn, determinism, pickups, a 0.35 m step, a 45 degree slope; a kinematic player that is not a capsule, or has a parent, refused with a clear issue | `gameplay_tests` (including `scripted_behavior_tests.cpp`), `character_mover_tests` (`teleport`, no-turn) |
| The sample on a kinematic player, and the templates that point at it | `editor_remote_tests` (the bot), `gameplay_tests` sample cases, `play_parity_tests`, `headless_tests`, `player_tests`, `runtime_tests`, `project_template_tests`, `editor_shooter_tests`, `editor_package_tests`, `systems_smoke_tests` |
| Pose blend: alpha 0 and 1 exact, shortest slerp, scale kept, sizes differ | `animation_tests` |
| Between ticks: a skinned model's joints, a ragdoll's, horde agents (new, teleported and clip-changed agents snap), a local-space emitter's frame; the run unchanged with all drawn | `runtime_tests` (`interpolation_tests.cpp`) |
| Editor and player draw identical poses and crowd instances | `play_parity_tests` |
| `engine.camera`: angles, turn, limits, target, distance, shoulder; an error without a camera; deterministic | `script_world_tests`, `third_person_camera_tests` |
| Touch: `touch_*` lines read and written, unknown names refused; with no input lines the layout equals today's host layout (FIRE, JUMP, RELOAD, USE; places, radii and labels recorded from `android_main.cpp`); `Device::Screen` never sets `frame.gamepad`; Third Person gets JUMP, ROLL, SHOULDER; a tap inside one frame counts; half a stick is half an axis; a drag is look motion used once; last device drives; two buttons at once; lifting off a button releases it | `touch_controls_tests` (new, `gameplay unit`), `input_tests` |
| `Game.project` with touch lines round-trips; engine release 11 | `runtime_tests` |
| Start-up scene choice (the cube id still returned for `--smoke`); history empty after loading a real scene, kept in the cube fallback; the elevation message and discovery field from an injected flag and a test-written discovery file | `editor_workflow_tests`, `remote_tests` |
| Dead Signal still builds and runs its checks on the shared `TouchInput` | `dead_signal_tests`, the `dead_signal_apk` build |
| Real input: the Third Person template walked to the goal with real keys from `--project` alone; the busy wait against a real drag; the shooter's acceptance steps 3, 5 and 6 on the kinematic player; the M6 shooter script; the editor UX history checks | `Tests/RealInput/milestone11.ps1`, `shooter_acceptance.ps1`, `milestone6_shooter.ps1`, `editor_ux_phase1.ps1`, with the focus and idle guards |
| Everything before this milestone | Unchanged; none removed or weakened |

No test opens a visible window or a dialog, and none starts an elevated process; captures use the hidden-window path,
each test its own temporary folder.

## 5. Risks

- **The recorded walk and the blend space.** `project_template_tests` (`:594`) needs `Walk_Loop`, `Jog_Fwd_Loop` and
  `Sprint_Loop` each to be the reported clip at some tick; with a blend space Walk leads only while accelerating
  (30 m/s^2). Reporting the target state's heaviest point (2.2) avoids Idle hiding Walk during the idle fade, and
  slice 2's synthetic ramp proves each band lasts at least one tick before slice 4. If it still did not, the fix
  would be a slow span in `Tests/walk_to_goal.txt` (`axis move_y 0.4`), which changes a recorded test input and so
  would be put to the user first. The test's checks are not changed.
- **The roll** must keep its distance and timing in Lua, or the recorded walk misses the goal; Lua keeps its own roll
  timer (2.4) for that reason.
- **Blend cost:** up to six sampled clips per graph character instead of two or three. Only the Mannequin and a few
  shooter animators use graphs; hordes have their own system. Checked with `engine_editor --hidden --config-dir
  <scratch> --scene ... --perf-run ... --perf-log ...`, so no visible window opens.
- **The shooter's feel and the MCP bot.** Crates and enemies the player used to shoulder aside may now block it
  (pushing is capped, kinematic enemies are walls). If the bot test fails, the scene or the mover is fixed, not the
  test. The dynamic path stays for old projects, at the cost of two movement paths in `game.cpp`.
- **Pose blending in model space** shortens a bone slightly mid-tick (about 0.4% at 10 degrees a tick). If it shows
  (a ragdoll tumbling), blend in parent space instead, about twice the cost. This is a design choice (2.6), not a
  decision for the user.
- **Determinism:** nothing on the tick side may read a drawn pose; tests prove a run drawn at 144 Hz equals one never
  drawn.
- **Bone uploads every frame** instead of every tick for moving characters (about 2.4 times at 144 Hz), on the phone
  too; measured with `--perf-log` where the phone is reachable.
- **The release bump to 11:** an M10 editor refuses a project an M11 editor saved. The same happened at 9 and 10.
- **Touch feel** (sizes, reach, look speed, real multi-touch) can only be judged on the phone; the tests prove the
  mapping, not the feel.
- **Dead Signal touch** shares `TouchInput` with the new touch code. Its API and behaviour are kept, the APK is built
  and `dead_signal_tests` run, but its touch on a phone is **not verified without the phone**.
- **The sample's dependants.** Switching the sample's player (slice 6) also changes the Physics Shooter and Horde
  templates and the shooter APK; all their tests are in slice 6's list.
- **Things outside the agent's hands:** the Claude Code sign-in, a gamepad and the phone (decision 8). Each is
  reported as not verified if not made possible.
- **Scope.** Four tracks (graph, shooter player, interpolation and camera, touch) plus fixes, in twelve slices against
  M10's nine. The graph and the shooter's player come first; touch is the last feature slice and the last in the cut
  order, so it can move to a later milestone whole.

## 6. Decisions for the user

1. **Where the animation graph runs.** Recommended: inside `AnimationSystem`, with states, transitions and 1D blend
   spaces (2.2), one path for the editor, player, headless runs and Android, with no lag. Alternative: states and
   transitions only on today's two-layer blender (the pop fixed, no blend spaces), a smaller slice; walk, jog and
   sprint stay separate clips.
2. **How graphs are edited.** Recommended: as text (the editor's text editor, MCP's script tools), with the Inspector
   field and a live Graph block in the Animation panel; no new dependency. Alternative: a node editor as well (imnodes
   or imgui-node-editor), which means fetching a new dependency into `resources` (your approval), a layout file beside
   each graph and two or three more slices.
3. **The scene record for a graph.** Recommended: a new `ANIMGRAPH` record with the version kept at 8, as M10's mesh
   and hull shapes were: files without a graph are unchanged, and an older reader refuses one with a graph by name.
   Alternative: version 9 for every saved scene, so an M10 engine refuses all M11 scenes.
4. **Hit reactions on graph characters.** Recommended: a game cue or script that plays a clip (a hit, a flinch) still
   plays it on a character driven by a graph; the graph takes the character back through one of its `any` transitions,
   or when a script says so (in the engine: `Entity:play` moves the animator into a "manual" state until `set_state`
   or an `any` transition). Alternative: such cues are refused on graph characters with an error, and every reaction
   must be written into the graph.
5. **The shooter's first-person player.** Recommended: a second path in `player` for a kinematic body on
   `CharacterMover`, with the sample switched to it and the dynamic path kept for old projects and tests. Switching
   the sample also changes the **Physics Shooter and Horde templates** (they point at it) and the **shooter APK**
   (it packs it): new projects from those templates get the new movement. Alternatives: `player` and
   `character_mover` on one entity (one movement path, but movement then runs after the scripts, the test harnesses
   change and two behaviors' rules clash); the dynamic path removed (old projects stop moving, and existing tests
   would have to be rewritten); or the kinematic path added but the sample, templates and APK left on the dynamic
   player (no slice 6; the shooter does not climb steps).
6. **Touch controls.** Recommended: `touch_stick`, `touch_look` and `touch_button` lines in `Game.project` naming the
   game's own actions and axes, with a layout made from the bindings when there are none and the shooter's layout
   kept exactly (engine release 11), as the last feature slice. Alternatives: touch as a virtual gamepad (smaller;
   only actions with a `pad:` binding get a button, no placement, and a real pad and the screen share one state); or
   touch left out of this milestone (the phone keeps today's controls; Third Person's `Roll` and `Shoulder` stay
   unreachable there).
7. **MCP extras.** Recommended: packaging through MCP, MCP resources and prompts, other machines and a headless editor
   stay for later; `engine_editor --package` already packages with no window, and the tools already read what the
   resources would. Alternative: packaging through MCP in this milestone (one more slice; it needs a rule for the
   package folder, which is outside the project and has files removed on repackaging, for example only
   `<project>/Build/<name>`, or any folder with `confirm: true`).
8. **What only you can make possible.** Will you sign the Claude Code CLI in (`claude auth login`) so its own run can
   be made? Is there a gamepad on this PC to try once? Can the phone be paired for the Third Person APK and the device
   tests (installing needs your tap)? Without each, that check is reported as not verified, as in M10.

## 7. Acceptance

- The Windows build in the working folder and the Android build finish with no warnings. Every existing test passes,
  and none is removed or weakened.
- The Third Person template's Mannequin is animated by `Character.animgraph`: it walks, jogs and sprints through a
  blend space whose points all share one normalized phase (`animation_tests`), jumps, lands and rolls, and
  `CharacterAnimation.lua` picks no clips. The recorded walk still reaches the goal.
- An assistant can read, check and change a graph through MCP, and the change shows in Play.
- The Physics Shooter's player climbs a 0.35 m step and walks up a 45 degree slope, and the shooter is still won
  through `game_input` alone. The real-input acceptance steps (walk, wall stop, jump) pass, and so does
  `milestone6_shooter.ps1` (the shut gate stops the player) on the kinematic player.
- At 144 Hz, skinned characters, ragdolls and horde agents are drawn between their tick states, and a run drawn so is
  identical tick for tick to one never drawn.
- A script can turn the third-person camera, swap its shoulder and change its distance through `engine.camera`.
- With touch input fed in tests, the Third Person template rolls, swaps the shoulder and walks at half speed on half a
  stick; the shooter's touch layout is unchanged. On the phone, if it is paired, the Third Person APK plays.
- `engine_editor --project <Third Person project>` opens its level with nothing in Undo History.
- With real keys, the Third Person template is walked to the goal (`Tests/RealInput/milestone11.ps1`), and the
  editor's busy wait holds against a real drag.
- Dead Signal still builds for Android and passes `dead_signal_tests`.
- If the CLI is signed in: Claude Code, set up as `docs/MCP.md` says, extends the Third Person level and wins it,
  choosing its own calls. If a gamepad is on hand: the template is walked with it once.

Evidence goes into `docs/evidence/m11-firewall/` (slice 0), `m11-animgraph/`, `m11-shooter/`, `m11-interp/`,
`m11-touch/`, `m11-realinput/`, `m11-mcp/` and `m11-builds/`.

## 8. Progress

### Slice 0: GNS clients to a loopback address bind loopback (done, `7ff69e0`)

- GNS opened a client's UDP socket with no local address, so a test connecting to 127.0.0.1 bound 0.0.0.0 and Windows
  Firewall asked about the program from every new build folder. `cmake/thirdparty/gns_loopback` writes a patched copy
  of GNS's socket thread into the build folder at configure time (`resources` untouched; configuring fails if the line
  it replaces is gone): a loopback remote binds the loopback address of its family. Other remotes are unchanged, so
  LAN play still binds every interface.
- New test `gns_client_to_loopback_binds_only_loopback` reads the process's UDP table after a loopback connect.
  `docs/evidence/m11-firewall/`: the six connecting GNS cases sampled while running, every endpoint on 127.0.0.1.
- `tools/android.cmd` clears `MSYSTEM` as `msvc.cmd` does. `CLAUDE.md`: the firewall note.
- 876/876 in `build-m8-windows-msvc-release`; Windows and Android 0 warnings.

### Slice 1: the `.animgraph` asset (done)

- `AssetType::AnimGraph` (`.animgraph`, `to_string` "animgraph") and the data in `asset_types.h`: `AnimGraphData`
  (parameters, default blend, start state, states, transitions in file order), `AnimGraphParam` (float, bool or
  trigger, initial value, `from character.*` source), `AnimGraphState` (a clip, or a `blend1d` space with its points,
  sync and loop), `AnimGraphTransition` (from a state or `any`, optional blend, `exit`/`exit_ratio`, conditions joined
  by `and`) and the `max_animgraph_*` caps (64 states, 256 transitions, 32 parameters, 8 points, 8 conditions, 64-byte
  names).
- `parse_animgraph`, `write_animgraph` and `validate_animgraph` in a new `Engine/Assets/src/animgraph.cpp`, declared in
  `importers.h`. 64 KiB cap; `#` comments outside quotes; CRLF read. Every parse error names its line (a missing
  header or a graph with no state the last line read, a file over 64 KiB the line it passes the cap on); checks made in
  code (`validate_animgraph`, used by `create_animgraph`/`save_animgraph`) name the state or transition instead. All the
  rules of 2.1 are checked when read: unique names, declared parameters, operators that suit the type (floats compare,
  bools bare or `== / != 0|1`, triggers bare), points in ascending order, every state reachable from the start (`any`
  transitions lead from every reachable state), a `when` or an exit on every transition, `exit_ratio` only from a
  single-clip `loop 0` state, no transition from a state to itself, the caps. The writer's text is canonical:
  `parse(write(g)) == g` and `write(parse(write(g))) == write(g)`.
- Choices where 2.1 left room: `start` is optional (the first state when absent) and may come before its state; `point`
  lines may come anywhere and are attached in file order; `loop` defaults to 1, `sync` to 0, `speed` to 1 (within
  (0, 100]); `blend` values within [0, 10] s, `exit` within (0, 3600] s; `any`, `and` and `when` are reserved names;
  clip names must be quoted; a trigger takes no `from`; `character.grounded` feeds only a bool and the other three only
  floats.
- `AssetDatabase`: `load_animgraph` (cached, revisioned, `Failed` with the path and line when broken),
  `create_animgraph`, `save_animgraph`, `validate_all`, `prepare_import`/`commit_import`, `import_file` and
  `unload_unused` know the type; the "supported" lists name `.animgraph`. Cooking is untouched (a graph is copied as
  it is; checked in 3a). `content_pack_tests` compares graphs between a folder and a pack when a sample holds one.
- `docs/architecture/006-scene-format.md`: "Animation graph files", the format and the plan's example (with a
  `jump_start` exit_ratio added), which a test parses. `CLAUDE.md`: the format in "Content formats".
- MCP and the editor know the type: `assets_list`'s `type` enum gains `"animgraph"` (before, a client could not filter
  for graphs and an unfiltered list gave a type its schema did not allow); the Asset panel shows `ANIMGRAPH` with its
  own colour and an `AnimGraph` filter chip, and the asset picker's type name `animgraph` selects graphs. Opening and
  checking graphs as text stays in slice 4.
- New `asset_tests` cases (7): `animgraph_text_is_read_with_its_comments`, `animgraph_text_round_trips_exactly`,
  `animgraph_errors_name_their_line` (60 broken graphs, each with its line and reason: unknown parameter, bad
  operator, unreachable state, a transition with no `when` or exit, `exit_ratio` on a looping or blend-space state
  and the rest), `animgraph_caps_are_refused_on_the_line_past_them`,
  `animgraph_checks_name_states_and_transitions_when_built_in_code`,
  `animgraph_assets_are_listed_prepared_created_and_reloaded`, `the_documented_animgraph_example_parses_and_round_trips`.
  New `editor_remote_tests` case `assets_list_filters_by_every_asset_type`: the enum holds every `AssetType`'s name
  once, and a graph is listed under `animgraph` and described by `asset_info`.
- After review: messages from `validate_animgraph` name a state or parameter once (not "state 'b': state 'b' ..."),
  and a source out of range is called unknown before the type's source rules.
- 884/884 in `build-m8-windows-msvc-release` (876 + 8); Windows 0 warnings. Android not built for this slice.

### Slice 2: the graph in `AnimationSystem` (done)

- `AnimatorInput::graph` (`std::shared_ptr<const assets::AnimGraphData>`): another pointer (a new graph or a reloaded
  revision) starts the animator again, as new clips do. Binding checks the graph (`validate_animgraph`) and looks up its
  clip names; a missing clip is an `AnimationIssue` naming the state and clip (`take_issues()`, once per bind) and that
  state holds the rest pose; a graph that does not validate is an issue and the animator plays its authored clip as if
  it had none. Filling the field from the scene (`SceneView::animator_inputs`, `EditorSession::animator_inputs`) waits
  for 3a, where `AnimatorComponent::graph` exists.
- All in `Engine/Animation/src/animation.cpp`. **A fade stack** for graph animators: at most three states, the target
  ramping in linearly over its blend; when a state is pushed the older ones keep the weights they have at that moment
  as their shares of what the target does not take, so an interrupted fade does not pop; a fourth push drops the
  lightest state on the stack and the rest are renormalized, a pop of at most its weight (a third or less with three
  states). Every (state, point) with a weight above 0 is one layer of one ozz
  `BlendingJob`; sampling buffers and contexts (`Slot`) grow per animator as needed. **Animators without a graph run the
  old code unchanged** (`current`, `previous`, the additive layer; the branch is taken before any of it).
- **1D blend spaces:** piecewise linear between the two neighbouring points, clamped at the ends. `sync 1`: one
  normalized phase, advanced by `dt / L` with `L` = the weighted sum of the points' lengths (duration / point speed).
- **Each update of a graph animator:** first at most one transition (`any` ones in file order, never into the state
  already targeted; then the target state's own; `exit`/`exit_ratio` and every `when` condition must all hold; exits
  have a 1e-9 s tolerance for summed fixed steps; `exit` counts playback seconds, scaled by the animator's speed), then
  every trigger is cleared, then each state on the stack advances
  and the fade progresses. Evaluating before advancing makes a parameter change act on this tick's pose, and `exit 1.1`
  leaves after exactly 66 ticks of 1/60 s.
- **Status:** `graph`, `graph_held`, `state` (the target; empty while a clip `play` started holds it), `params`, `layers`
  (state, clip, weight, time of every blended clip). `clip`/`time`/`duration` are the target's heaviest point (the first
  of equals, as at 5.0 m/s; at 1.9 m/s Walk is a hair heavier in doubles), `fading_from` the heaviest clip of the heaviest older state, `fade` the target's
  weight.
- **Clip events** of a graph animator come only from the clip reported in `clip`; layered clips are heard as before.
- **API:** `set_param(entity, name, double|bool)`, `trigger`, `param` (a `GraphParam`), `set_state(entity, name,
  optional blend)` (none: the graph's default; the target already: nothing), each `NotFound` for no
  animator, no graph or an unknown name, `InvalidArgument` for the wrong type, a non-finite number or a bad blend;
  `hold_graph(entity, held)` is `NotFound` only for no animator (on one without a graph it does nothing).
  `play` on a graph animator pushes a state of its own with that clip (only `any` transitions and `set_state` leave it);
  `play_layered` works on top; `set_time` sets the target's time (the phase for a synced space) and ends the fade.
- **Ragdolls:** `PlaySession::start_ragdoll` holds the animator's graph (`hold_graph`), `stop_ragdoll` lets it go,
  and so does a ragdoll that physics loses in `pose_ragdolls`; its clips keep their place, as a ragdolled animator's
  clips do today, and a trigger set while held is cleared by that update, so standing up does not act on it.
- **Restarts:** a graph animator restarts for new clips or a new graph only, not for the authored clip, loop or start
  time it does not play; the start time is compared as stored (a negative or non-finite one is 0), so such an animator
  without a graph no longer starts again on every `set_animators`. The runtime test with a scene comes in 3b.
- Choices where 2.2 left room: the stack's weights (shares fixed at each push, linear target ramp), a transition
  needs its exit and its conditions together, a trigger is cleared by the evaluation even when a transition does not
  use it, a held graph drops triggers each update, set_state to the target is a no-op (no restart).
- New `animation_tests` cases (10): `a_blend_space_weighs_its_neighbouring_points_and_syncs_their_phase`,
  `an_interrupted_graph_fade_keeps_every_fading_state_and_does_not_pop`,
  `graph_transitions_go_in_file_order_one_a_tick_with_exits_and_triggers_used_once`,
  `a_30_m_s2_speed_ramp_reports_walk_jog_and_sprint_each_for_a_tick_at_least` (Idle first, then Walk 3 ticks, Jog 7,
  then Sprint, in order, with a Walk-over-Idle crossfade seen), `graph_clip_events_come_only_from_the_reported_clip`,
  `play_on_a_graph_animator_holds_its_clip_until_set_state_or_an_any_transition`,
  `a_graph_clip_the_model_lacks_is_an_issue_and_its_state_rests`,
  `a_new_graph_starts_the_animator_again_and_the_same_one_does_not`, `graph_poses_are_the_same_bit_for_bit` (the twin of
  `the_same_inputs_give_the_same_poses_bit_for_bit`: poses, states and events), and
  `an_animator_without_a_graph_is_posed_exactly_as_before` (the same trace alone and beside a graph animator, with an
  interrupted two-layer fade, and pinned to elbow and hand positions recorded from a build of `9a8c075`).
- After review: `exit` scaled by the animator's speed, held triggers dropped, a lost ragdoll lets its graph go, no
  restart of a graph animator for authored fields and the start time compared sanitized, the fourth-push pop bounded
  and checked, the no-graph trace pinned to the code before graphs, `hold_graph`'s contract written as it is, one
  `clip_duration`. Two more cases: `a_graph_exit_counts_playback_seconds_at_the_animator_speed`,
  `a_graph_animator_ignores_its_authored_clip_and_a_bad_start_time_restarts_nothing`.
- Not done here: `take_issues()` has no caller yet (no scene gives an animator a graph before 3a); 3a drains it into
  the play session's issues and the editor's problems, kept while the bind stands rather than for one frame. The
  per-tick vectors of graph evaluation and status are measured in slice 4's perf check.
- 896/896 in `build-m8-windows-msvc-release` (884 + 12); Windows 0 warnings. Android not built for this slice.

### Slice 3a: `ANIMGRAPH` in scenes, cooking, the Inspector and MCP field (done)

- `AnimatorComponent::graph` (an `AssetRef`, checked as every reference is). The record `ANIMGRAPH <id> <graph ref>`
  (`Engine/Scene/src/Serialization.cpp`), written right after its `ANIMATOR` line and only when there is a graph, so a
  scene without one is byte for byte what Milestone 10 wrote; still version 8. The reader takes it before or after the
  `ANIMATOR` (records come in any order) and refuses it without one ("ANIMGRAPH record on an entity with no ANIMATOR"),
  twice, with `-`, or in a version 7 file; an older reader refuses it by name. The per-entity record cap grows by one.
  `006-scene-format.md` (the record, "Earlier versions"), `CLAUDE.md`.
- **Filled from the scene:** `GameContent::animgraph(ref, problem)` loads a graph through the asset database (cached
  data, new data for a new revision; one that does not read is remembered for its revision and not read again every
  frame until it is re-imported or the folder rescanned); `SceneView::animator_inputs` sets `AnimatorInput::graph` from it, so the editor's
  preview, Play, the player, headless runs, a `.pak` and Android all bind it. A graph that is missing, is not a
  `.animgraph` or does not read is a problem naming the entity ("Animator on '...': Animation graph '...' cannot be
  used: ...; it plays its clip instead"), and the animator plays as if it had none. `add_references` keeps the graph,
  the editor's asset rename (`reference_edits` and scene files on disk) and MCP `asset_info`'s `used_by` follow it.
- **`take_issues()` has its caller:** `runtime::GraphIssues` (`scene_view.h`) drains the animation system's issues after
  each `set_animators` and reports them again on every frame for as long as that bind stands (the same graph and clips
  pointers on the same entity), as "Animator on '<name>': <issue>"; another graph, other clips or the animator gone
  ends it. `EditorSession::frame` (asset problems, the viewport) and `PlayerGame::frame` (content problems: stderr's
  `Content:` lines and the headless `content_problems`, so the player says each once while it lasts) hold one beside
  each animation system: the editor one for its preview and one for the run (emptied when a run starts, loads a scene or
  stops), so a run's bind ending never hides the preview's. Choice where the plan left room (a change from the slice 2
  entry above): they go through the frame's problem list, not `PlaySession::issues()`, which only grows and would list a
  bind's issue again for every run; they are content problems, as "there is no clip" already is. So that MCP sees them
  in Play, the editor's `game_state` now fills `content_problems` from the last frame's problems (`docs/MCP.md`).
- **Cooking** (`cook.cpp`) follows `animator->graph` like the clip source; a graph is packaged as it is once it reads
  (one that does not is a problem of `Assets/<path>`, with its line), and a reference to an asset that is not a graph is
  a problem of the entity's Animator, and that asset is not packaged for it.
- **Inspector and MCP:** a "Graph" asset field (type `animgraph`) last in `make_animator`, so the Inspector's picker
  and `entity_get`/`entity_set` (`graph asset <id> <path>`) have it with no other code; set through
  `EditorSession::execute`, one undo step. `docs/MCP.md`, `docs/EDITOR_GUIDE.md`, `docs/PLAYER.md` say so.
- New tests: `engine_core_tests` `format_v8_animgraph` (round trip; the text with no graph pinned exactly and again after
  undo; the record before its animator; refused without `ANIMATOR`, in version 7, twice, as `-`, malformed, on a
  missing entity; half a reference refused by the command); `editor_animation_tests`
  `an_animators_graph_is_an_inspector_field_and_picks_its_clips` (the table's field, one undo step, the graph's states
  while editing and in Play, the scene text, a rename followed, undo) and
  `graph_problems_are_shown_for_as_long_as_the_graph_is_bound` (a missing clip shown on every frame while editing, in
  Play and after Stop, still after the entity was destroyed in Play, gone with another graph; a graph that is not there
  or not a graph; one that does not read stays unread when mended on disk until it is re-imported); `package_tests`
  `an_animators_graph_is_cooked_into_the_pack_and_plays_from_it` (left out until a scene names it, packaged byte for
  byte, bound from the pack with no problem for 30 ticks; a broken graph and a model in its place refused, and a
  material in its place left out of the pack);
  `editor_remote_tests` `an_animators_graph_is_set_through_entity_set_as_one_undo_step` (one step each way, `entity_get`'s
  text reads back unchanged, `used_by`) and `game_state_lists_the_last_frames_content_problems`.
- After review: one `GraphIssues` per animation system in the editor (a run's animator destroyed in Play no longer
  hid the preview's problem after Stop) and the player's emptied for a new run; `game_state`'s `content_problems`; a
  graph that does not read cached by revision; cooking no longer packages what is named as a graph and is not one; the
  rename fix-up of clips and graph without a bitwise `|`.
- Not done here: MCP `asset_assign` and the Asset panel's drop do not yet give an animator a graph (the field does);
  reading and checking graphs as text through MCP is slice 4.
- 901/901 in `build-m8-windows-msvc-release` (896 + 5 CTest cases; `format_v8_animgraph` runs inside
  `engine.core.acceptance`, now 31/31); Windows 0 warnings. Android not built for this slice.

### Slice 3b: the character feed, the Lua API and stubs, headless `animators` (done)

- **The character feed** (`PlaySession::feed_graphs`, `Engine/Runtime/src/play_session.cpp`): just before
  `animation_.update`, after the characters moved and physics stepped, every graph animator with a `from character.*`
  parameter is set from the character on its entity or its nearest ancestor that has one: `speed` (|velocity xz|),
  `vertical_speed`, `grounded` and `air_time`. `CharacterState::air_time` is new (`character_mover.h`): 0 at the end of
  a grounded tick, otherwise the last value plus the step. `AnimationSystem::graphs()` lists the running graph
  animators with their graph, which is how the feed finds the sources. An animator with no character above it keeps
  its values.
- **Lua** (`script_runtime.cpp`): `Entity:set_param(name, number|boolean)`, `Entity:trigger(name)`, `Entity:param(name)`
  and `Entity:anim_state()`, through new `ScriptHost` calls (`set_graph_param`, `graph_trigger`, `graph_param`,
  `graph_state`). `ScriptWorld` queues writes as `GraphRequest`s (`take_graph_requests()`), which `PlaySession` carries
  out after the scripts' `tick` (they act this tick) and after `late_tick` (next tick; a trigger is used by that tick's
  evaluation exactly once). It reads through `Setup::graphs`, a `GraphView` (state and parameters) the play session makes
  from `AnimationSystem::status`. Stubs in `docs/lua/engine.lua`, rows and an "Animation graphs" section in
  `docs/SCRIPTING.md`.
- **Headless JSON** (`headless.cpp`): an `"animators"` array after `"scripts"`: every animator posed now, in scene
  order, with `entity`, `name`, `state` (`null` without a graph, `""` while a played clip holds it), `clip`, `time`,
  `fading_from`, `fade` and `parameters` (numbers for floats, booleans for bools and triggers). MCP `game_state` has it
  too (it writes the same state). `docs/PLAYER.md`, `docs/MCP.md`; `006-scene-format.md` says when sources are fed.
- Choices where 2.3 left room: `PlaySession::start` binds the scene's animators itself (as a host's frame does), so
  every graph runs from the first tick in the editor, the player and the headless runner alike. Writes are checked
  when made (Lua error at the line: an entity with no Animator or no graph, a graph that could not be used, a parameter
  the graph lacks, the wrong type, a non-finite number, a parameter a character feeds). Only an entity spawned since the
  last frame has no animator yet: reads on it are `nil` and its writes wait unchecked in the play session
  (`waiting_graph_requests_`, the last per parameter) until a frame binds it; they are dropped if the entity or its
  graph goes, and after `graph_write_wait_ticks` (60) with one issue for an animator that never binds. `param` reads
  back the call's own writes not yet carried out, as other script changes are seen at once. A write that fails when
  carried out is an issue ("Entity N: ..."). Graph writes from `tick` act before this tick's animation, `play` (as
  before) after the late ticks, so a `play` in the same `tick` wins; `docs/SCRIPTING.md` says so. The `animators` array
  lists animators without a graph too (the shooter's enemies), so it shows every clip being played. No `set_state` for
  Lua (2.3 names none). `AnimationSystem::contains` and `graph(entity)` are new, for the play session's checks.
- New tests: `runtime_tests` (new file `Tests/Runtime/graph_feed_tests.cpp`, on a temporary copy of the Third Person
  template) `the_character_feed_reaches_the_graph_in_the_tick_the_character_moves` (every tick of a walk and a jump, the
  four fed values equal the character's, on the character's own animator and on a child's, and the state is what the
  graph's rules give for this tick's values: no lag; a root animator with no character is never fed),
  `a_trigger_set_in_tick_acts_this_tick_and_one_set_in_late_tick_acts_next_tick_once` (a Lua probe: `wave` set in
  `tick` of tick 20 is taken on tick 20; `late` set in `late_tick` of tick 80 is pending after tick 80, taken on tick 81,
  entered once in 160 ticks; `param` reads its write at once; `late_tick` sees this tick's state and speed; the graph
  runs on tick 1 before any frame), `graph_writes_wait_for_a_spawned_animator_and_are_refused_where_they_cannot_act`
  (writes to a copy spawned in `tick` wait, coalesced, and act on the tick after the next frame; a copy destroyed
  before a frame takes its writes with it; writes every tick to an animator whose model is missing keep one waiting
  write and are dropped after 60 ticks with one issue; a write to a fed parameter and any call on an animator whose
  graph could not be used are Lua errors) and `a_ragdoll_holds_its_graph_until_it_stands_or_its_entity_goes`
  (the runtime check slice 2 left here: held while ragdolled, a trigger dropped, let go by `stop_ragdoll`, and by
  `pose_ragdolls` when the ragdolled entity is destroyed); `script_world_tests`
  `graph_parameters_and_triggers_are_queued_for_the_host_and_read_back_at_once` (queue order and kinds, reads before and
  after the graph runs, eight refusals with their messages, an uncaught one at its line); `headless_tests`
  `the_state_lists_animators_with_their_graph_and_repeats_byte_for_byte` (Third Person on a blend-space graph, walked and
  jumped from an input file: 12 lines identical across two runs, `idle`, `move` and `air` seen, speed 0 standing, above
  1 m/s while walking and above 0.3 whenever the state is `move`, no content problem); the existing
  `the_sample_played_twice_with_the_same_input_gives_the_same_json` also checks the shooter's enemies are listed with a
  `null` state and `{}` parameters; `character_mover_tests` `air_time_is_zero_on_the_ground_and_one_step_more_each_tick_in_the_air`.
  `script_stub_tests` passes with the four new stubs.
- After review: the animators bound when the run starts (the editor and player read the same on tick 1); waiting
  writes coalesced and dropped after 60 ticks with one issue; writes to a fed parameter refused; a graph that could not
  be used is a Lua error instead of an issue on every write; the `play` / graph write order documented; the tests above
  that check the fed speed, the no-graph animators, the air time step and waiting writes.
- 908/908 in `build-m8-windows-msvc-release` (901 + 7); Windows 0 warnings. Android not built for this slice.

### Slice 4: Third Person on its graph; the Graph block; graphs through the text editor and MCP (done)

- **The template** (`Templates/ThirdPerson`, rewritten by `tools/generate_project.py`): `Assets/Animation/Character.animgraph`
  (with its `.meta`, id from the path) on the Player's Animator (`ANIMGRAPH 8 f0c529d6303beb79 "Animation/Character.animgraph"`;
  no entity, id or other line of `level.scene` changed). Its rules are those `CharacterAnimation.lua` followed in M10:
  `idle`; `move`, a synced blend space on `speed` with Walk at 1.5, Jog at 4.5 and Sprint at 7 m/s (the mover's walk
  and sprint speeds, so they show alone); `jump_start` on the first tick off the ground going up (`air_time < 0.025`),
  `jump_loop` after it (0.3 s or falling) or after 0.15 s off the ground, `land` held 0.35 s unless running on above
  2.6 m/s; `roll` from `any` on the trigger, left after `exit 1.1` by speed or into the air. `CharacterAnimation.lua`
  picks no clip: on `pressed("Roll")` while grounded it calls `trigger("roll")` and starts its own 1.1 s timer in the
  same tick, accumulated exactly as before, and moves the character at 5 m/s while it runs. That timer ends a tick
  before the graph's `exit 1.1`; a trigger fired on the tick the graph leaves `roll` was spent there (an `any`
  transition never enters the state it is in) and the character rolled with no Roll shown, so the script holds a press
  on that one tick and starts the roll on the next (found in review). `Tests/walk_to_goal.txt` is
  unchanged and still reaches the goal: no slow segment was needed. `README.md` ("Changing the animation"),
  `docs/EDITOR_GUIDE.md`, `docs/SCRIPTING.md` (the roll as the example of a trigger).
- **Text:** `AssetDatabase::create_animgraph_text` and `save_animgraph_text` check with `parse_animgraph` (nothing written
  when it does not read; the error has its line), then write the text as typed, comments kept, and cache the parsed graph
  with a new revision. `EditorSession`: `script_file`/`script_text`/`save_script` take graphs (the next frame binds the new
  revision, in the preview and in Play); `check_graph(text, model)` gives the graph, the clips it names and, with a model,
  those the model lacks ("state 'x' plays 'Clip'", every state that plays it); `create_graph(path, text)`; `assign_graph(entity, graph)` (one undo
  step "Assign Graph", refused without an Animator). `write_animgraph_transition` and `to_string` for parameter types and
  sources are public in `importers.h`.
- **The Script Editor** (`ScriptPanel.cpp`) opens `.animgraph` files (double-click in the Asset Browser, **Edit**): the
  format's words colored, `#` comments, checked a moment after typing with the error on its line, states and parameters
  listed, Ctrl+S refused for text that does not read. **Assign to Selection** on a graph gives it to the selected
  entity's Animator (before, it set the mesh's texture to the graph).
- **The Animation panel's Graph block** (`AnimationPanel.cpp`, from `EditorSession::graph_overview`): the graph, the
  target state (or a played clip, or held by a ragdoll), the fade stack with each state's or played clip's share (two
  played clips fading are two entries, named by clip), each parameter as a
  drag or checkbox and each trigger as a button (the preview's or the run's values, never the scene; a fed one says
  `from character.*`), and under **States and transitions** a button per state (`set_state`) and every transition as
  its line: brighter when it leaves the current state, marked `>` when its conditions hold now.
- **MCP** (`RemoteTools.cpp`, `tools.cpp`): `script_read`, `script_check` and `script_write` take `.animgraph` paths;
  `script_check` on a graph gives `ok`, `kind`, `start`, `states`, `parameters`, `transitions` and `clips`, or the error
  and its `line`, and with the new optional `model` argument `missing_clips` (with its note, kept beside the "not made
  yet" note of a new graph). A new graph is made by its extension at
  `<folders>/<name>.animgraph` (folders and name as a script's name: no dots, at most 8 parts). `asset_info` gives a
  graph's summary (`graph`/`graph_error`); `asset_assign` gives a graph to an Animator. Tool count still 31.
  `docs/MCP.md`.
- Choices where 2.4 left room: `assign_script` stays Script-only (a graph is not a script). A departure from 2.4's line
  list: `apply_script` (`RemoteTools.cpp`, MCP `entity_set`'s SCRIPT block) does not learn `AssetType::AnimGraph`
  either; a graph reaches an Animator through `entity_set`'s ANIMATOR `graph` field (slice 3a) or `asset_assign`; the editor checks a graph's clips only through MCP's `model` (the Script Editor shows parse errors; a missing
  clip still shows among the viewport's problems once bound); missing clips are reported with `ok: true`, since such a
  graph reads and binds (the state rests) and `script_write` saves it.
- New tests: `asset_tests` `animgraph_text_is_created_and_saved_as_typed_after_it_is_checked`; `editor_animation_tests`
  `a_graph_is_edited_as_text_and_its_animators_run_the_saved_text_at_once` (text, `check_graph` with and without a
  model, a refused save leaving the file, `assign_graph` one step and its refusals, `graph_overview`'s state, stack,
  parameters and transitions, a saved change run by the preview at the next frame and by Play, `create_graph`);
  `editor_remote_tests` `script_tools_read_check_and_write_animation_graphs_and_play_shows_the_change` (a new graph
  checked, with `model` and its missing clip, broken with line 4, refused paths, written as typed, read, `asset_info`,
  assigned as one step, overwritten in Play only with `confirm`, and the running game's `game_state` moving from
  `idle` to `walk`); `remote_tests` `script_check_takes_an_optional_model_for_animation_graphs` (the schema). Added
  checks in `project_template_tests`: the walk reports the states `idle`, `move`, `jump_start`, `jump_loop`, `land` and
  `roll`, the graph on every tick with no played clip, the animators in the state JSON; the template lists the graph
  file and the project starts in `idle` with no problem. The eight clips and the crossfade are seen as before. After
  review: `project_template_tests` `a_roll_pressed_as_the_last_one_ends_shows_its_roll_animation` (the walk with a second
  Roll at 665, ignored mid-roll; at 666 or 667, the graph back in `roll` from 667 for the whole 1.1 s), and checks for
  two states sharing a missing clip, two played clips as two stack entries, and both notes of `script_check`.
- Cost: `engine_editor --hidden --perf-run 10` on a copy of the template (`docs/evidence/m11-animgraph/`): animation tick
  0.011 ms mean (0.008 ms with the M10 script); 900 headless ticks of the recorded walk take the same wall time (about
  0.29 s with start-up) either way.
- 913/913 in `build-m8-windows-msvc-release` (908 + 5); Windows 0 warnings. Android not built for this slice.

### Slice 5: the kinematic player path in `player`, `CharacterMover::teleport` and no-turn (done)

- **`CharacterMover`** (`character_mover.h/.cpp`): `CharacterSettings::turn` (default true; false keeps the yaw it began
  with) and `teleport(position)`: at rest there, velocity, coyote time and the jump buffer cleared, not grounded until
  the next tick finds the ground. A slope of exactly `max_slope` can now be walked: Box3D gave a 45 degree ramp a normal a
  rounding below cos 45, so the limit is taken 1e-5 lower (under a thousandth of a degree; the 44/46 cases unchanged).
  **A behaviour change outside the plan:** this is the shared mover, so it applies to every `character_mover`
  character (Third Person's included), not only the player; the 44/46 and 34/36 slope cases and Third Person's
  recorded walk are unchanged.
- **The `player` behavior** (`game.cpp`): a dynamic body runs `move_player` exactly as before (its wish computation moved
  into `wanted_velocity`, the same expressions). A kinematic body with a non-sensor capsule and no parent gets a
  `CharacterMover` owned by the game and ticked in `pre_physics` where the player moves today (before the weapon and the
  scripts); its wish comes from the player's `yaw` and the move input, `turn` is off and only the position is written
  (one `SetTransform`, none when it stands still), so the body keeps its authored rotation and the camera does not turn
  twice; its body stops touching dynamic bodies (`set_character`), which the mover pushes instead. Below `spawn_floor` it
  goes back to the start through `teleport`. Settings: `walk_speed`/`sprint_speed` as its speeds, `acceleration`,
  `air_acceleration / acceleration` as `air_control` (clamped to 0..1), `jump_height = jump_speed^2 / 2g` with the
  world's gravity times the body's `gravity` scale (1.38 m for 5.2 m/s), and the new keys `step_height`, `max_slope`,
  `snap_distance`, `coyote_time`, `jump_buffer`, `push_force`, `terminal_speed` (the mover's defaults), added to the
  `player` template so the Inspector and MCP's `entity_set` take them. The respawn puts the body at the start with the
  new `ScenePhysics::place(entity)`: the next sync sets its pose and stops it instead of sweeping a kinematic body
  there (a sweep takes the whole distance as one step's speed, which the world's speed limit clamps, so the body did
  not even arrive and scripts or a ragdoll spawned from it would have seen hundreds of m/s).
- **The setup check:** "Player '...' needs a dynamic body, or a kinematic body with a capsule collider and no parent",
  followed, when the body is kinematic, by every reason that applies, joined by "; ": "its kinematic body has no capsule
  collider (a sensor capsule does not count)", "it has a parent", "it also has a character_mover behavior" (that one
  would move it twice a tick; the entity stays a character, not the player). On a dynamic body the new keys are
  reported ("... has a dynamic body, which does not use step_height, ... (keys for a kinematic player)") only when set
  to something other than their default, since the editor adds every key of the template at its default. **For the
  user to confirm:** 2.5 says "reported as unused if set"; reporting any key that is present would flag every player
  added from the editor. A test checks that the template's values are `CharacterSettings`' defaults.
- `Game::grounded()` is the mover's for a kinematic player; new `Game::player_velocity()` (the mover's, or the dynamic
  body's) and `Game::player_character()` (the mover's state; null for a dynamic player); both report nothing once the
  player's entity is gone. The headless state's
  `player.velocity` comes from `player_velocity()` (same keys; a dynamic player's value unchanged). `game.h`'s behavior
  list and `docs/PLAYER.md`. The sample, its templates and the APK are untouched (slice 6).
- Choices where 2.5 left room: `turn` is a setting on the mover rather than a `character_mover` key (only the player
  uses it); the kinematic player is not one of `Game`'s characters (`is_character`, `character_move` and Lua's
  `engine.character` do not see it), so scripts cannot steer it and the third-person camera never takes it as its
  default target; the mover's initial yaw is the body's authored facing.
- Tests. `gameplay_tests`: the player cases became one body run twice, unchanged for the dynamic player and with the same
  thresholds for a kinematic one (`Arena::kinematic_player`; `begin()` now requires the path it asked for):
  `kinematic_player_walks_where_it_faces_and_sprints_faster`,
  `kinematic_player_looking_turns_the_camera_and_the_walking_direction`,
  `kinematic_player_stands_on_the_floor_and_is_stopped_by_walls`, `kinematic_player_jumps_only_from_the_ground`,
  `kinematic_player_falling_out_of_the_arena_returns_to_the_start_at_rest` (plus: velocity one tick of gravity at most
  after the respawn), `kinematic_player_walking_through_a_pickup_collects_it`,
  `the_same_input_gives_the_same_game_with_a_kinematic_player`; new `a_kinematic_player_climbs_a_35_cm_step_keeping_its_rotation`,
  `a_kinematic_player_walks_up_45_degrees_and_not_up_50`, `a_kinematic_player_needs_a_capsule_and_no_parent` (a box, a
  sensor capsule, a parent and a static body refused with their messages; a root capsule beside a sensor taken),
  `a_dynamic_player_reports_the_kinematic_players_keys_it_does_not_use`; in `scripted_behavior_tests.cpp`
  `scripted_pickups_collect_like_the_cpp_ones_for_a_kinematic_player`. `character_mover_tests`:
  `a_mover_that_does_not_turn_keeps_its_yaw_while_one_that_does_turns`,
  `teleport_clears_velocity_coyote_time_and_the_jump_buffer`, `a_character_walks_up_a_slope_of_exactly_its_max_slope`.
- After review: `a_kinematic_player_needs_a_capsule_and_no_parent` also refuses a box with a parent (both reasons) and a
  player with a `character_mover`; the kinematic respawn case checks that the body is at the start and at rest on the
  respawn tick; new `a_player_that_is_gone_has_no_velocity_and_no_mover` (both paths),
  `scripted_bonus_zone_scores_like_the_cpp_one_for_a_kinematic_player` (the ninth player-moving case of the audit), and
  in `scene_physics_tests` `a_placed_kinematic_body_arrives_at_rest_where_a_swept_one_falls_short`.
  `docs/architecture/007-materials-lighting-gameplay.md` notes the kinematic path.
- 931/931 in `build-m8-windows-msvc-release` (913 + 18); Windows 0 warnings. Android not built for this slice.

### Slice 6: the sample's player switched to kinematic (done; real input pending in slice 11)

- `Samples/PhysicsShooter/tools/generate_project.py`: the player's body is `kinematic` (sleep 0, rotation locked as
  before, bullet off: it only applies to dynamic bodies); its collider and `player` keys are unchanged, so the mover
  takes its defaults (0.35 m steps, 45 degrees, the jump peak of 5.2 m/s). The collider's density and friction are
  inert on the kinematic body and kept for a switch back to dynamic (said in a comment). Regenerated with `python -I`:
  the one `BODY 13` line changes in `physics_shooter.scene`, `stress_test.scene`, `script_stress.scene` and, through
  `make_horde_arena.py` (which copies the player from `physics_shooter.scene`, so it needed no edit),
  `horde_arena.scene`; version 8, nothing else written differently (the generators, rerun before the change, reproduced
  the committed files exactly). The Physics Shooter and Horde templates point at the sample, and `physics_shooter_apk`
  packs it, so all three move the same way now.
- Every test of 2.5's list passed unchanged on the first run, with no change to the mover or a scene: the MCP bot that
  wins the shooter through `game_input` (`editor_remote_tests`), `sample_scene_settles_without_exploding` and the
  other sample cases of `gameplay_tests`, `play_parity_tests`, `headless_tests`, `engine.player.headless_command_line`,
  `runtime_tests`, `player_tests`, `project_template_tests`, `editor_shooter_tests`, `editor_package_tests`,
  `systems_smoke_tests`. `docs/evidence/m11-shooter/slice6_headless_and_builds.txt`: a headless walk and jump in the
  sample (the mover's velocity in the state), the ctest line and the Android build's end.
- After review, three `gameplay_tests` cases (no existing case changed): `sample_player_moves_on_a_character_mover` and
  `horde_arena_player_moves_on_a_character_mover` (the scene's player body is kinematic, the game runs it on a
  `CharacterMover`, it walks at 5 m/s and stays grounded; without them a revert to a dynamic player passed every test),
  and `a_patrolling_enemy_walks_through_a_kinematic_player_held_against_a_wall` (a kinematic enemy, moved by its
  transform, patrols through a kinematic player pressed against a wall: the player is not pushed into the wall, thrown
  or lifted, and the enemy reaches the end of its patrol). All passed with no change to the mover.
- Docs: the sample's `README.md` (how the player moves now, after the Play/Stop lines),
  `docs/architecture/007-materials-lighting-gameplay.md` (the dynamic controller's heading, table and costs now say it
  is the dynamic path, and the sample uses the kinematic one).
- Not run here: the real-input scripts `Tests/RealInput/shooter_acceptance.ps1` (walk, wall stop at 15 < z < 15.7,
  jump peak and landing) and `milestone6_shooter.ps1` (the shut gate, a Lua-moved kinematic body, stops the player)
  move the mouse and press keys; slice 11 runs both on the kinematic sample with the focus and idle guards and records
  their steps in `docs/evidence/m11-realinput/`. Until then 2.5's list is met except for these two.
- 934/934 in `build-m8-windows-msvc-release` (931 + 3; Dead Signal built, `dead_signal_tests` 16/16); Windows 0
  warnings. Android: `tools\android.cmd cmake --build build-m8-android-arm64` built both APKs (`PhysicsShooter.apk`,
  `DeadSignal.apk`) and the device test programs, 0 warnings.

### Slice 7: poses, ragdolls, horde agents and emitters drawn between ticks; `frame_view()` (done)

- `Engine/Animation`: `blend_poses(from, to, t)` blends two poses joint by joint in model space (translation and scale
  lerped, rotation slerped the short way; a mirrored joint keeps its mirror on x). `to` itself at t >= 1, for one
  pointer, for poses holding the same matrices (a ragdoll at rest, a held clip: nothing new to upload), for a missing
  pose or sizes that differ; `from` itself at t <= 0. A joint sheared at either end (under a parent scaled unevenly), or
  mirrored at one end only, has its matrix lerped instead, so it never jumps as t leaves 0 or reaches 1. `PoseBlend` keeps the last blend while it is asked for with the
  same poses and t. `AnimationSystem::drawn_pose(entity, alpha)` blends `previous_pose()` into `pose()`, kept per
  animator. Cuts are drawn where they land: a `play` with no crossfade (or from the rest pose), `set_time`, `restart`
  and a graph state pushed with no blend (a transition or `set_state` with `blend 0`, a graph `play` with 0) mark the
  animator, whether the cut is posed in the tick or by a host frame's `set_animators` before it.
- `SceneView` takes an optional `Drawing` (the animators' poses and the entities' places as drawn): `shown_pose`,
  `joint_model`, `attachment_correction` (the parent where the frame draws it, so an item on a joint follows the drawn
  parent and joint; before, the parent's tick place was used, off by up to its motion in a tick) and `drawn_world` (so
  emitters) use it. `PlaySession::frame_view()` gives that view at
  `interpolation_alpha()`; `view()` stays the tick's, and everything on the tick side (clip event places, ragdoll starts
  and posing, the animators' world for IK) keeps reading it. `RagdollRun` keeps its previous pose (set in
  `pose_ragdolls` before the new one, the starting pose at the start); `drawn_ragdoll_pose()`. Poses are drawn between
  ticks only once a tick has ended since the run started or resumed, so resuming never draws behind the paused frame.
- `HordeDrawing`: `begin_tick` (called at the start of each tick) copies every agent's id, position, yaw, clip and clip
  time, sorted by id (24 bytes an agent); `forget_tick` on resume; `add(..., alpha)` draws each agent through
  `HordeDrawing::between` (position and clip time lerped, the yaw the short way), found by id, and snaps one that is
  new, changed its clip, started its clip over or moved more than 2 m. Skinned agents and crowd instances use the drawn
  state; the skinned budget picks by the drawn positions too. The horde's clip times only grow, so no unwrapping is
  needed.
- Hosts: `PlayerGame::frame` binds animators from `view()` and draws models, the horde (with the alpha) and emitters from
  `frame_view()`; with `set_interpolation(false)` (the headless runner) from `view()` at alpha 1, as before.
  `EditorSession::frame` the same through a new `frame_view()` (Play: the run's; editing: `view()`), and
  `emitter_inputs` with it. `EditorSession::shown_pose`, `drawn_world`, bone lines and picking stay on the tick's view.
- The run is unchanged: the headless state JSON of the sample, the horde arena and the Third Person level (400 ticks
  with input) is byte for byte what it was before the slice (`docs/evidence/m11-interp/slice7_headless_unchanged.txt`).
- New tests: `animation_tests` `a_pose_blend_is_exact_at_its_ends_turns_the_short_way_and_keeps_scale`,
  `an_animator_is_drawn_between_its_ticks_and_a_cut_where_it_lands`,
  `a_graph_state_taken_with_no_blend_is_drawn_where_it_lands`; `runtime_tests` (`interpolation_tests.cpp`)
  `a_skinned_model_and_a_ragdoll_are_drawn_between_their_tick_poses` (every joint where the blend puts it, the frame's
  binding the same pose, paused and just resumed at the tick's), `a_horde_agent_is_drawn_between_its_ticks_unless_it_is_new_jumped_or_changed_its_clip`
  (`between` on its own, then the horde arena at 144 Hz with every agent skinned), `an_emitter_on_a_moving_entity_is_drawn_where_the_entity_is_drawn`
  (a local-space effect's particles on a falling box, drawn on the drawn box), `drawing_poses_ragdolls_the_horde_and_emitters_changes_nothing_the_run_does`
  (the sample with a ragdoll and the horde arena: snapshot, ragdoll poses, agents and footsteps equal every tick to a
  run never drawn); `play_parity_tests` `the_editors_play_and_the_player_draw_the_same_poses_and_crowds_between_ticks`
  (horde arena, a skinned budget of 4: poses and crowd instances equal, agents drawn off their tick places).
  `the_editors_play_and_the_player_draw_the_same_frames_between_ticks` now also compares the poses and checks the
  enemies' walks are drawn between their tick poses (a check added, none removed). After review:
  `runtime_tests` `an_item_attached_to_a_joint_follows_the_drawn_parent_and_joint` (a box on the joint of a walking
  enemy drawn at drawn parent x drawn joint x its own transform; it fails without the fix) and `play_parity_tests`
  `a_player_drawing_no_interpolation_draws_poses_and_the_horde_as_the_tick_left_them` (interpolation off, mid-tick:
  models, poses and skinned agents exactly as the tick left them, sample and horde arena); the pose blend test gained a
  sheared and a one-end-mirrored joint; the emitter test's folder is unique per run.
- One existing check changed with the behaviour: `editor_animation_tests`'
  `play_mode_animates_with_the_fixed_ticks_and_stop_returns_to_the_preview` drew the frame after updates that end on a
  tick (alpha 0) and expected the tick's pose (0.5). Drawn between ticks, as a moving body already was, that frame shows
  tick 29 (29/60, same tolerance); the 0.5 is now checked on the animator's pose. No other test changed.
- Docs: `docs/PLAYER.md` (what a window's frames draw between ticks, and cuts; fired effects such as footstep dust
  start where their tick placed them).
- 944/944 in `build-m8-windows-msvc-release` (934 + 10); Windows 0 warnings; the headless hashes checked again after the
  review fixes, unchanged. Android not built for this slice; the cost of uploading blended bones each frame not measured.

### Slice 8: `engine.camera` (done)

- `ThirdPersonCamera::set_angles(yaw, pitch)` (radians: the yaw wrapped, the pitch within the limits, and the idle time
  reset, as `turn` does, so it is a look: no drift behind the target for `recenter_delay`, and characters steer by it
  in the same tick) and `set_distance(m)` (0 to `ThirdPersonCamera::max_distance`, 1000 m, which the constructor also
  holds the authored `distance` to: the swept sphere measures in float, and far longer casts passed through walls; a shorter arm is pulled in on the next tick, a longer one eases
  out at `return_rate`, as after a wall). `Game` gains a non-const `third_person_camera()` and
  `set_third_person_target(e)` with the behavior's own checks (an entity of the scene, alive, neither the camera nor an
  entity under it: the camera moves what hangs under it, so the behavior's `target` now refuses those too); a
  new target forgets the last place, so the jump between targets is not taken for movement, and the pivot glides to it
  at `follow_rate` (before the camera's first tick it starts there).
- `ScriptHost` gains `has_camera`, `camera_entity`, `camera_target`, `camera_set_target`, `camera_yaw`, `camera_pitch`,
  `camera_turn`, `camera_set_angles`, `camera_switch_shoulder`, `camera_side`, `camera_distance`,
  `camera_set_distance`, `camera_forward`, `camera_position` in radians, implemented by `ScriptWorld`
  (`script_world.cpp`). Without a third-person camera (no game, or a camera with nothing to follow) every one but
  `has_camera` is an error ("This scene has no third-person camera ..."), as `engine.horde` is without a horde. Angles
  or a distance that are not finite, a distance outside 0 to 1000, and the camera or an entity under it as the target
  are errors. `camera_entity` and `camera_target` give 0 (nil in Lua) once that entity is gone.
- `engine.camera` in `script_runtime.cpp`: `active`, `entity`, `target`, `set_target`, `yaw`, `pitch`, `turn`,
  `set_angles`, `switch_shoulder`, `side` (an integer, 1 or -1), `distance`, `set_distance`, `forward`, `position`;
  degrees in and out, converted in the binding. Choices where 2.6 left room: `distance()` is the arm length asked for
  (the setting), not the arm now; `position()` is where the camera's last tick put it, and before its first tick the
  camera entity's place; `forward()` is the unit vector along the yaw, `(-sin yaw, 0, -cos yaw)`; turning is allowed
  whether or not the camera is the primary one (the mouse only turns it when it is).
- Docs: `docs/lua/engine.lua` (the `engine.camera` class and its 14 functions), `docs/SCRIPTING.md` (seven rows in "The
  engine").
- New tests: `third_person_camera_tests` `set_angles_wraps_the_yaw_keeps_the_pitch_within_its_limits_and_counts_as_a_look`,
  `a_shorter_distance_pulls_the_arm_in_at_once_and_a_longer_one_eases_out`,
  `a_new_target_is_followed_from_the_next_tick_with_the_behaviors_checks` (not itself, not 0, not an unknown id; a
  target that goes stops the camera; nothing to set without a camera); `script_world_tests`
  `scripts_turn_zoom_swap_and_retarget_the_third_person_camera` (angles and forward in degrees, turn and set_angles at
  the pitch limits, the yaw wrapped, shoulder, distance and the arm that tick, position before and after the first tick,
  the character walking the way the script turned the camera, a new target followed, bad calls as errors at their
  line), `camera_calls_without_a_third_person_camera_are_errors_at_their_line` (no game, and a camera with nothing to
  follow), `a_scripted_camera_repeats_tick_for_tick` (300 ticks of turns, swaps, zooms and retargets: camera and
  character equal in two runs). `script_stub_tests` pass with the new stubs.
- Review fixes: the distance capped at 1000 m (a script's 1e20 had put the camera through walls); `target()` and
  `entity()` nil once gone (stubs `Entity?`); entities under the camera refused as targets, by script and by the
  behavior; the snap before the first tick documented. Four more tests: `third_person_camera_tests`
  `the_arm_is_never_longer_than_max_distance_so_walls_still_stop_it`,
  `neither_the_camera_nor_what_hangs_under_it_can_be_its_target` (by `set_third_person_target` and by the authored
  `target`, with its setup issue); `script_world_tests`
  `camera_distances_targets_gone_and_entities_under_the_camera_are_checked` (1e20 an error, 1000 allowed, a child of the
  camera an error, a destroyed target nil at once and an error to follow again, the camera then still),
  `scripts_turn_a_third_person_camera_that_is_not_the_primary_one`.
- 954/954 in `build-m8-windows-msvc-release` (944 + 10); Windows 0 warnings. Android not built for this slice.

### Slice 9: editor start-up scene and history, elevation message, id docs, test margins (done)

- `CommandBus::clear_history()` (`Engine/Commands`): undo and redo emptied; the scene, the revision and `recorded()` kept;
  refused while a transaction is open. `EditorSession::reset_history()` over it (also drops the session's own steps:
  material, effect, events and folder edits, and a pending document change); refused in Play and during a drag.
- One start-up choice for both paths, `EditorSession::open_startup_scene(scene, use_project_start, starter_cube)` with
  `startup_scene_file()`: `--scene` wins; else, with `use_project_start`, a readable `Game.project` whose
  `start_scene` file exists; a scene loaded so empties the history. Otherwise the starter cube, made only when no
  document was loaded before (`--sample` loads its own), selected, marked clean, its "Create Cube" step kept; its id is
  returned for `--smoke`. A scene that cannot be read is reported (`problem`) and the cube made instead; so are a
  `Game.project` that does not read and a start scene it names that is not there (no `Game.project` at all: the cube,
  nothing said). A `--scene` without `--project` opens its own project first, as before, now inside
  `open_startup_scene`; if that project refuses (a newer engine's), the scene is not loaded under the open project: the
  cube, and why. `Main.cpp` calls it through `EditorUI::start_up` after the UI exists, instead of making the cube first;
  `--smoke` never reads a start scene (it always gets its cube); `--sample` opens its scene through
  `open_startup_scene` too (empty history) and no start scene is read over it. `EditorUI::enter_project` (the Project
  Browser and File > Open Project) calls it with no cube, passing the scene its settings name (a `Game.project`'s, or
  the defaults' first scene as before), and keeps its empty new scene for a project with none. Checked: every `Tests/RealInput` script that
  starts with `--project` alone (`editor_ux_phase1`-`3`, `editor_workflow`, `milestone5_animation`, `milestone5_effects`)
  makes a scratch project with no `Game.project`, so it still gets the cube and its step; the rest pass `--scene` and
  read history counts only relative to a step taken in the run. None was run (they move the mouse).
- Elevation: `EditorEndpoint::elevated`, written as `"elevated"` in the discovery file (absent in older files: false);
  `remote::process_elevated()` (the token's `TokenElevation`), `elevated_editor_message()` and
  `access_problem(endpoint, error, relay_elevated)`. `EditorSession::elevated` is read from the process when the
  session is made and set by tests; `McpServer::start(folder, elevated)` writes it and `McpControl::set(true)` notes a
  warning in an elevated editor. The relay (`mcp_main.cpp`), failing to connect to an editor whose file says elevated
  while it is not, answers "The editor runs as administrator; start Claude Code the same way, or the editor without
  elevation." when Windows refused access (PermissionDenied); for another failure but a busy pipe (Conflict) it gives
  its usual answer with `elevated_editor_hint()` appended. The pipe's access is not widened. No test starts an elevated
  process.
- Ids are not reused after undo: documented in `006-scene-format.md` (`next_id`) and `docs/MCP.md`; no code change.
- Margins: `editor_remote_tests` has a CTest `TIMEOUT` of 180 s (`Tests/CMakeLists.txt`); the 2 s wall-clock pipe
  waits in `remote_mcp_tests.cpp` and `editor_remote_tests.cpp` (`wait_for_lines`, `wait_until`, `wait_for`, the
  connect-and-pump loops, `receive(2000)`, `connect(..., 2000)`) are 10 s, and so are the connects expected to succeed
  that used the 1 s default or 1000. Short waits that expect nothing (`receive(50)`, `connect(..., 200)`) are unchanged,
  and every check is as it was.
- Docs: `CLAUDE.md` (the start-up scene), `docs/MCP.md` (`--project` opens the start scene; the elevated editor; ids),
  `docs/EDITOR_GUIDE.md` (the `--project` and `--scene` rows; history after start-up, `--sample`, the Project Browser
  and File > Open Project), `006-scene-format.md`.
- New tests: `editor_workflow_tests` `the_start_scene_of_game_project_opens_with_an_empty_history`,
  `a_scene_named_on_the_command_line_wins_over_the_start_scene`,
  `a_scene_alone_opens_its_own_project_and_not_under_one_that_refuses` (a newer engine's project: not loaded, the cube
  and why),
  `without_a_start_scene_the_starter_cube_is_made_and_its_step_kept` (no `Game.project`, a missing start scene and an
  unreadable `Game.project`, both with the reason, no `--project`, no project; the cube's id moved, undone and redone
  as `--smoke` does),
  `a_scene_that_cannot_be_read_falls_back_to_the_cube_and_says_why`,
  `no_cube_is_made_over_a_scene_already_open_or_when_none_is_wanted`,
  `reset_history_keeps_the_scene_the_document_and_the_clean_mark` (also reset while dirty: still dirty, clean again
  back at the mark); `engine_core_tests` `clear_history` (inside the one
  `engine.core.acceptance` test); `remote_tests` `discovery_files_say_whether_the_editor_is_elevated`,
  `relay_explains_an_elevated_editor_it_cannot_reach` (a discovery file the test writes with `"elevated": true` and no
  pipe: the "start an editor" answer with the hint; if the test itself runs elevated, the relay is too and no hint);
  `editor_remote_tests` `an_elevated_editor_says_so_in_its_discovery_file_and_warns` (the injected flag, both ways).
- 964/964 in `build-m8-windows-msvc-release` (954 + 10); Windows 0 warnings. Android not built for this slice.

### Slice 10: touch controls for named actions and axes; Third Person APK (done)

- Finger tracking out of the Android host: `gameplay::TouchFingers` (`Engine/Gameplay/include/engine/gameplay/
  touch_fingers.h`, `src/touch_fingers.cpp`, its own library `engine_touch` with no dependencies) is `TouchInput` without
  Android's events, behaviour unchanged; `down`, `moved` and `up` are public. `Engine/Android/src/touch_input.h` keeps its
  names: `TouchInput` derives from it and only reads `AInputEvent`s, and `TouchRole`, `Stick` and `Point` are aliases, so
  Dead Signal's host is untouched. `engine_android_host` links `engine::touch`.
- `ScreenTouch` and `InputMap::set_screen_touch` (`input.h`): actions held and tapped, stick positions and drag movement by
  the game's names (unknown names ignored). `Device::Screen` in the last-device-drives rule: an action going down or
  tapped, a stick axis leaving 0 or a drag touches it; `kind_of` matches no binding to it; `frame.gamepad` stays
  `Device::Gamepad` only. A stick goes into its axes through the axis's dead zone and scale: inside the dead zone 0,
  outside it the push itself (not rescaled as a pad's is), so half a push is exactly half the axis. A drag is axis
  movement as the mouse's (`axis_motion`, so `look_x`/`look_y` carry it), used by the next `take()` and dropped after
  it. While the pad or screen drives, mouse movement is kept as before.
- `touch_controls.h`/`.cpp` in `Engine/Gameplay`: `TouchStickDef`, `TouchLookDef`, `TouchButtonDef`, `TouchLayout`;
  `parse_`/`write_`/`check_touch_*` and `validate_touch_layout`; `shooter_touch_layout()` (the host's layout before this
  slice: FIRE `Fire` 78,92 r42, JUMP `Jump` 168,52 r28, RELOAD `Reload` 162,138 r26, USE `Interact` 78,182 r24; a left
  stick on `move_x`/`move_y` sprinting with `Sprint`; a look drag); `effective_touch_layout(own, project input)` (own
  lines; else, no input lines, the shooter's; else a stick on `move_x`/`move_y`, a look on `look_x`/`look_y`, and a
  button per action but the `Move*` ones and `Sprint`, at most six, in fixed arc slots, the first the largest; labels the
  name in capitals); `screen_touch_for` (a stick point and buttons to a `ScreenTouch`; rim forward, amount > 0.97 and
  forward > 0.7, holds the sprint action as before); `TouchControls` (`arrange` in dp from a corner, `classify`: a
  button within 1.2 radii, the stick's 42% of the screen, else the look drag or nothing; `read`/`feed`: the fingers'
  held buttons, taps and drag, 2.5 mouse units a dp times the look's `scale`).
- `Game.project` (`ProjectSettings::touch`): `touch_stick <left|right> <x axis> <y axis> [sprint "<action>"]`,
  `touch_look <x axis> <y axis> [scale <s>]` (once each), `touch_button "<action>" at <x> <y> [left] [top] [radius <dp>]
  [label "<text>"]` (up to 16, one per action; radius 28 and the capitalised name when left out). Words are checked on
  their line; names once all lines are read (touch lines may come before the input lines), against the effective
  bindings, with the touch line's number. Written after the input lines, always with `radius` and `label`, so the plan's
  three lines come back as written. `current_engine_release` is 11 (the Third Person template's file still says 10; a
  project made from it is stamped 11).
- `PlayerGame::touch_layout()` (effective, made once). Headless `--input`: `touch "<action>"...` (a tap on one tick,
  fingers held over a range; the action needs a button in the layout) and `stick move <x> <y>` (until the next `stick`,
  or over its range; `0 0` lifts it). They run through a fresh `InputMap` for the tick before and the tick, so presses
  and sprint come from the same edges as on the phone; the stick's axes replace `axis` values on its ticks. `main.cpp`
  passes the game's layout; without one, the layout from the bindings (the shooter's for the default bindings).
- The Android host (`android_main.cpp`): the game's own `InputMap` and `TouchControls`, remade when the game's bindings
  or layout pointer changes (checked each frame, so after it opens and on any change); `layout_controls` arranges them
  and the pause button; `classify_touch` keeps the pause button and asks the controls; `feed_controls` feeds the map,
  takes a frame with the frame's time and turns the view from `frame.look_x/look_y` as `GameInput::apply` does (the
  direct `Game::look` call and the fixed WASD/shift codes are gone). Drawing moved beside the HUD:
  `player::draw_touch_controls` (`game_hud.h`), today's look, labels shrunk to fit their button.
- `third_person_apk` (`gameengine_add_apk(... PROJECT Templates/ThirdPerson/Project)`, `ThirdPerson.apk`, 18.4 MB):
  built, not installed (no phone). `dead_signal_apk` and `physics_shooter_apk` built.
- Android warnings: the first Android build since slice 6 gave 64 (`-Wsign-conversion`, `-Wdouble-promotion`), 63 from
  slice 7's pose blending (`animation.cpp` `split`/`slerp_short`/`compose`/`blend_poses`: `std::size_t` indices,
  explicit `double`) and its tests (`animation_tests.cpp` `column_length`, `interpolation_tests.cpp` `joint_at`,
  `joints_off`, the bone pick), 1 from this slice's headless test; all fixed, values unchanged.
- Docs: `docs/PLAYER.md` ("Touch controls (Android)", the input file's `touch` and `stick`; the documented example uses
  them and its test checks them), `docs/SCRIPTING.md` (`move_x`/`move_y` from the touch stick), `CLAUDE.md` (the touch
  lines, the statements, the APKs, the layout table). Evidence: `docs/evidence/m11-touch/touch_tests.txt`.
- New tests: `touch_controls_tests` (new, `gameplay unit`): `touch_lines_are_read_and_written_and_unknown_names_refused`,
  `with_no_input_lines_the_layout_is_the_recorded_host_layout` (the host's four buttons as data: label, device code,
  place, radius; each code's action under the defaults; pixels, stick radius, hint and the 42% split as the host had
  them), `third_person_gets_jump_roll_and_shoulder_from_its_bindings` (also six at most, no overlap, own lines win),
  `a_tap_inside_one_frame_counts`, `half_a_stick_is_half_an_axis` (dead zone, rim sprint, scale and invert),
  `a_drag_is_look_motion_used_once` (a sliding button finger, the look's scale),
  `the_last_device_touched_drives_and_the_screen_is_never_the_gamepad`,
  `two_buttons_at_once_and_lifting_off_a_button_releases_it`, `fingers_keep_their_roles_as_the_android_host_gave_them`;
  `input_tests` `the_screen_is_a_device_of_its_own`; `runtime_tests`
  `project_settings_with_touch_lines_round_trip_at_engine_release_11`; `headless_tests`
  `an_input_file_touches_buttons_and_pushes_the_stick` (and `the_input_file_example_in_player_md_is_accepted` checks the
  new lines); `project_template_tests`
  `by_touch_the_third_person_template_walks_at_half_speed_on_half_a_stick_rolls_and_swaps_its_shoulder` (fingers through
  `TouchControls` into the game: 4.050 m/s at 0.9 of the stick, 2.025 at 0.45; ROLL tapped enters `roll`; SHOULDER swaps
  the camera's side).
- After review: a game with `Move*` actions and no `move_x`/`move_y` axes gets a stick on its actions (`touch_stick
  <side> actions [sprint ...]`, `TouchStickDef::by_actions()`: each Move action held past 0.35 of the push, as the
  phone's W/A/S/D before; refused for a game with none of them), so it can still walk on a phone; a thumb resting on the
  stick takes the screen back from keys or the pad when it crosses the axis's dead zone outward or moves 0.25 from where
  it was when the screen last drove (`InputMap::screen_retake`); `touch_fingers.h` includes `<utility>`; label limits
  are said in bytes; `run_android_tests.ps1` mirrors `Templates` (`touch_controls_tests` reads the Third Person
  template on the device); PLAYER.md says any touch line replaces the whole automatic layout, that the stick's push is
  not rescaled past the dead zone, and how a resting thumb takes the screen back; `docs/testing/README.md` lists
  `touch_controls_tests`. New tests: `touch_controls_tests`
  `a_game_with_move_actions_and_no_move_axes_walks_by_a_stick_on_its_actions`, `input_tests`
  `a_thumb_resting_on_the_stick_takes_the_screen_back_when_it_pushes`.
- Behaviour change on the phone, to check there: the shooter's stick was digital (past 0.35 it held W/A/S/D, full walk
  speed, `engine.input.held("MoveForward")` true); it now drives `move_x`/`move_y` analog through the axes' 0.15 dead
  zone, so the shooter walks slower unless pushed to the rim, and `held("MoveForward")` is false on the phone (scripts
  should read `engine.input.axis("move_y")`). A game whose touch stick names the Move actions keeps the digital feel.
- The Third Person template's `Game.project` still says `engine 10` (left as is; a project made from it is stamped 11).
- 979/979 in `build-m8-windows-msvc-release` (964 + 15, `dead_signal_tests` included); Windows 0 warnings; Android
  (`build-m8-android-arm64`) 0 warnings, the three APKs built (`ThirdPerson.apk` 18.4 MB, `PhysicsShooter.apk`,
  `DeadSignal.apk`). Not verified: touch on a phone (feel, reach, multi-touch, Dead Signal's twin sticks, the Third
  Person APK playing), as no phone was used.

### Slice 11: real input, Claude Code end to end, builds, the report (done)

- Real input on `build-m8-windows-msvc-release` with the focus and idle guards: the new `Tests/RealInput/milestone11.ps1`
  17/17 (start-up with `--project` alone, the walk to the goal with real keys, the busy wait against a real drag),
  `shooter_acceptance.ps1` all 26 steps and `milestone6_shooter.ps1` 14/14 on the kinematic player, `editor_ux_phase1.ps1`
  39/39. Runs stopped by the desktop being in use are kept in `docs/evidence/m11-realinput/stopped_runs/`. One fix in
  `milestone11.ps1`: `Hide-Paths` also replaces the doubly escaped JSON form of the scratch path.
- Claude Code CLI 2.1.346, signed in, extended the Third Person level, changed `Character.animgraph` (idle at half
  speed), saw it in Play, won and saved, choosing its own calls (`docs/evidence/m11-mcp/claude-code-2026-12-14/`). A
  first run lost its editor process partway; the second succeeded.
- Final builds: Windows 0 warnings after touching all 280 engine sources, 979/979; Android 0 warnings, three APKs
  (`docs/evidence/m11-builds/`). No phone, no gamepad.
- `docs/MILESTONE_11_REPORT.md`; `CLAUDE.md` names Milestone 11; `docs/testing/README.md` lists `milestone11.ps1`.

### Phone checks (2026-12-16, after the report; partly done)

- The Xiaomi (24116RNC1I, 1640x720 landscape, 2 px a dp) was paired over wireless debugging with the current APKs
  installed. Evidence: `docs/evidence/m11-phone/` (`phone_checks.txt` has every command).
- Device tests (`run_android_tests.ps1 -Serial ... -OutFile ...`): 598 passed, 2 failed; 23 of 25 programs (two show
  no cases on Android). `touch_controls_tests` 10/10, `character_mover_tests` 23/23, `third_person_camera_tests`
  18/18, `dead_signal_tests` 16/16, `networking_gns_tests` 8/8 (its ninth case is Windows only). Failing: the x64
  trace comparison in `animation_tests` (off by up to 1.79e-4 on arm64; cause not verified) and the `std::stod`
  read-back of a subnormal in `remote_tests` (json_number shown neither wrong nor right on arm64).
- Third Person, the shooter and Dead Signal each start and draw their title screen or menu at 59.8-59.9 fps.
- Not done: everything that needs a touch. The phone refuses synthetic input from adb (`INJECT_EVENTS`); Xiaomi's
  "USB debugging (Security settings)" is a phone setting and was left off. So no game got past its title screen; the
  touch layouts in play, the analog stick, ROLL, SHOULDER, the look drag and Dead Signal's touch were not tried.
- Found: Dead Signal's menu hint line overlaps the lower part of Quit on a 720 px high screen.

## 9. Left for later

- Packaging through MCP, MCP resources and prompts, other machines and a headless editor (decision 7).
- The pop of `play` during a crossfade on animators without a graph (they keep the two-layer path, 2.2).
- A node editor for graphs (decision 2), 2D blend spaces, layers and masks in the graph, root motion.
- Dead Signal on `CharacterMover` or on the shared touch code: its 2-D sim and client prediction are independent and
  would lose exact prediction between x64 and arm64 on Box3D.
- Reusing ids after undo, or compacting the next id on save.
- Drawing the orbit camera from the live mouse yaw between ticks (it is drawn up to about two ticks behind the mouse).
- The small known issues: the pad read only while the game holds the mouse, the toolbar's scene field after a redone
  New Scene, `command_run` view toggles saving the user's view settings, no Project Browser picture for Third Person.
- Hordes over the network and on the phone (Milestone 9's deferred slice 5).
