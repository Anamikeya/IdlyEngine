# Milestone 14 plan: interactions

**All slices are approved.** On 2026-12-29 the user said yes ("use it") to building the other fifteen with: third person (decision 2), up to 300 objects in a
room on the phone without real-time shadows (8), a short list for several actions and a button for each on the phone (11), the page shown large (12), loose things that stay
where they are put (9). Decision 13 was not put to the user by name; its recommended option holds. **Decision 6** (the user, 2026-12-29: "yes"):
colour and masks 6x6, normals 5x5, and normals 4x4 for shiny metal and things held close, with Arm's encoder at medium. The look after slice 4 was offered on 2026-12-30; the user said "complete milestone 14 first",
so 5a to 8 are built now and how it moves is judged with the finished room. How it was approved before:

**Status: slices 0, 0b, 1a, 1b and 1c approved** (the user, 2026-12-27: "ok"), with the recommended options of decisions 1, 3, 5, 7,
10 and 14 and a yes to the phone's memory test (up to 1.2 GiB). **The other fifteen slices are not approved:** they are asked after the user
has tried the proof of slice 1c, with decisions 2 and 4. The user tried 1c on 2026-12-28 ("Interaction works"); the view and the other slices are still to be answered.
**Slices T1, T2 and T3 (tools for agents, 3.1b) approved** (the user, 2026-12-27: "we will make it because it will increase our development speed"). Decision 8 is asked with slice 0's numbers, 6 with slice 0b's pictures. Branch
`milestone-14`, from `milestone-13`'s tip `af0129c` (merged into `main` as `3f81eb5`). No merge and no push without the user's
approval. Nothing is bought or downloaded without asking.

The lab has an approved plan of its own, `docs/INTERACTIVE_ROOM_PLAN.md` in `D:\AI\AI_Filament`: how a room's **light** follows lamps, doors and
loose things, with no people, textures or game rules. It feeds Milestone 16. This plan is about the character, the objects and the memory.

Two older texts use the number 14 for something else: `docs/MILESTONE_13_PLAN.md` (lines 10 and 535: procedural
generation) and the baked light draft in the main checkout. The user changed the order on 2026-12-26: 14 is interactions,
15 the story system, 16 one very detailed house with baked indoor light. The baked light draft is also a file named
`docs/MILESTONE_14_PLAN.md` (uncommitted there, on branch `baked-light`), so the two collide when the branches meet (decision 14).

## Why and the target

The user's game is one small house in which the player can do almost everything: sit at a table, sit on a table, handle a
folder, sit on a chair, with an animation for each, and with a very large number of assets. It must be good on the phone.
Today the engine can do none of it: a character cannot be held in place or turned, nothing decides which object a press
is for, and textures are kept uncompressed twice.

By the end of this milestone:
- an object says in one text file what can be done with it, and hundreds of entities can share that file;
- the player walks to the object, turns, does the action with an animation, stays if it is that kind, and gets out again,
  whatever interrupts it;
- things can be taken, carried, read and put down, and hands reach the thing they touch;
- keys, gamepad and touch choose between several actions on one object;
- a person does this in the editor, an agent over MCP, and a test without a window, with the same result every time;
- textures are compressed for the phone and for the PC, and the engine counts its memory;
- **one small room proves it:** a chair, a table to sit at and on, a folder, a drawer and a door;
- **one very full room is measured on the phone:** 300 different objects with 900 textures, with a budget in numbers.

**Scenes and games without interactive objects behave, save and pack exactly as before** (section 5).

## 1. Audit: what is there now

Four read-only passes on 2026-12-26 over `milestone-13` at `e2aa61b` (committed code only, since another agent was at
work in the folder), and a second reading of the main places while writing this. No engine program was built or run, so
**no number here is a new timing**. Line numbers move; slice 0 looks them up again. Labels:
- **Read:** in the code, a file or a page at the cited place.
- **Computed:** worked out from a file or by arithmetic.
- **Measured:** from an evidence file that already exists.
- **Reasoned:** inferred, not run. A slice has to confirm it.
- **Extract:** only seen in a search engine's summary of the page. Weaker than read.

Short names: `GAME` = `Engine/Gameplay/src/game.cpp`, `MOVER` = `Engine/Gameplay/src/character_mover.cpp`, `ANIM` =
`Engine/Animation/src/animation.cpp`, `PS` = `Engine/Runtime/src/play_session.cpp`, `SW` =
`Engine/Scripting/src/script_world.cpp`, `DR` = `Engine/Renderer/src/desktop/DesktopRenderer.cpp`, `GLTF` =
`Engine/Assets/src/gltf_importer.cpp`, `FIL` = `D:\AI\GameEngine\resources\filament` (read-only), `M15` =
`docs/MILESTONE_15_PLAN.md`.

### 1.1 The character

| # | Fact (read unless marked) | Where | What follows |
|---|---|---|---|
| 1 | The mover runs every tick: gravity, sweeping, pushing out of what it overlaps, and Jump | GAME:832-857 | A character cannot sit. A "held" state is needed first |
| 2 | It writes its own yaw back each tick, and turns only while moving faster than 0.1 m/s | GAME:851-857; MOVER:281-287 | Nothing can turn it on the spot |
| 3 | Lua can only give it a velocity for one tick (`engine.character.move`) and a jump | `docs/lua/engine.lua` | No "go there", no arrival, no blocked |
| 4 | The first-person `player` is not in the characters' list, so `engine.character.*` refuses it; it has no look limits | GAME:1939-1984 | One hold interface for both kinds |
| 5 | The third-person camera looks from a fixed height above the target's origin (1.6 m), not from the head | `third_person_camera.h` | It must come down when the character sits |
| 6 | `ScenePhysics` already has capsule queries (`collide_mover`, `cast_mover`) | `scene_physics.h` | Enough to ask whether a character fits at a place |
| 7 | The first-person `player` moves before scripts, the other characters after them. Its body never turns: its yaw is the camera's, and 0 looks along -Z, where the other kind's 0 faces +Z | GAME:689, 694-722, 854, 1718 | One rule for facing; a held character of either kind is moved in one place (2.8) |
| 8 | No one call finds the person's character | M15 1.1, row 18 | `engine.game.controlled()` comes here instead of in Milestone 15 |

### 1.2 Animation

| # | Fact | Basis |
|---|---|---|
| 1 | Clips, 1D blend spaces, a graph with transitions, and fades that can be interrupted without a pop | read, `docs/architecture/006-scene-format.md` |
| 2 | A clip played over a graph holds the animator until an `any` transition takes it away; no Lua call releases it | read, `animation.h:219-220` |
| 3 | **No bone masks.** ozz takes a weight per joint for each layer (`blending_job.h:101`); we do not pass any | read, ANIM:1154-1187 |
| 4 | Two-bone IK exists and is tested, but only tests call it. It places the hand and does not turn it | read, ANIM:1238-1281 |
| 5 | IK uses where the entity was at the last drawn frame, not at the last tick | read, ANIM:1242; its effect reasoned |
| 6 | Animators are bound when a frame is made, and poses are "visual only" by an old decision | read, `Scene.hpp` (AnimatorComponent) |
| 7 | Attaching to a bone is authored, drawn only, and cannot change in a run from Lua. The commands for it exist | read, `CommandBus.hpp:43, 97` |

**The mannequin** (CC0, 53 joints with fingers, 46 clips; computed from `Mannequin.glb`):
- **Sitting is there and stays in place:** `Sitting_Enter` 1.30 s, `Sitting_Idle_Loop`, `Sitting_Talking_Loop`,
  `Sitting_Exit` 1.03 s. They begin and end in the idle pose at the joints compared. The hips end 0.33 m **behind** the
  root, so the root stands in front of the chair.
- `Interact` (2.00 s) and `PickUp_Table` (0.83 s) both use the **left** hand.
- **How far a hand reaches** decides where furniture can be. The arm is 0.547 m from shoulder to wrist; the palm adds about 0.08 (reasoned:
  the knuckles are at 0.12). `Interact` stands upright, shoulder 1.40 m high: its wrist gets no lower than 0.85 m. `PickUp_Table` leans, at 0.28 s
  shoulder 1.30 m high and 0.24 m forward: down to 0.76 m. In `Crouch_Idle_Loop` the shoulder is at 0.85 m: down to 0.31 m. So a drawer's handle at 1.0 m with the
  feet 0.70 m from it is 0.56 m from the leaning shoulder and can be reached; one at 0.65 m cannot without crouching.
- The sitting clips hold the hips at 0.54 m, a chair's height. A table's top at 0.75 m needs the body about 0.30 m higher (reasoned).
- **No clip** for sitting on a table, lying, a door, a drawer, a folder, reading, washing, turning on the spot, carrying or putting down.

### 1.3 Scripts, scene, physics and screen

| # | Fact (read) | Where | What follows |
|---|---|---|---|
| 1 | Nothing chooses between objects: each `Button` measures its own distance, and two in reach both fire | `Button.lua:29-32, 55-74` | One chooser in the engine owns the press |
| 2 | One script per entity, and script properties have no lists | `Scene.hpp`, `ScriptComponent`, `Components` | Points and actions need a home of their own |
| 3 | No reusable object definition. `engine.spawn` copies an entity of the scene | `docs/lua/engine.lua` | A text file that many entities share |
| 4 | Lua cannot hide anything, switch a light, reparent or draw | the same | Part of it moves into the object's file |
| 5 | A kinematic body moved by its transform is swept and pushes dynamic things | `scene_physics.cpp:1042-1047` | Doors and drawers need no physics joint |
| 6 | The HUD is one shared C++ function for the player, Android and the editor's Play | `game_hud.cpp`; its three callers | A prompt drawn there reaches all three |
| 7 | Phone buttons are always visible with fixed labels, and changing the layout drops the fingers that are down | `touch_controls.h`; `android_main.cpp:158-160` | A state per button, not a new layout |
| 8 | An outline for chosen objects works on both platforms, and only the editor uses it. It shows through walls. Its cost on the phone was never measured | DR:720-740, 802-809 | The highlight is nearly there |
| 9 | Captures do not show the UI | `main.cpp`, `capture()` | An agent could not see a prompt |

### 1.4 Textures and memory

| # | Fact | Basis |
|---|---|---|
| 1 | Textures are RGBA8 only, with mips made on the graphics chip | read, DR:455-470 |
| 2 | After the upload the pixels also stay in main memory. Android needs them when the app comes back, as its renderer is made anew | read, `ResourceRegistry.hpp`; `android_main.cpp:440-448` |
| 3 | So one 2048 texture takes 21.3 + 16 = 37 MiB | computed |
| 4 | Images inside GLB files are never shared between models and have no settings | read, GLTF:825-864 |
| 5 | Everything is loaded at once, on the game's thread, when the first frame is made. No loading screen, no count of bytes | read, `frame_parts.cpp:38-58` |
| 6 | Packing copies source files as they are; it knows no platform | read, `cook.cpp:172-220` |
| 7 | How much memory the phone gives one app was never measured | `m12-limits/LIMITS.md:370` |

**An ASTC encoder is already here, so nothing has to be downloaded.** Two audits disagreed on this. Filament's folder
holds basis_universal, whose header says "any supported from 4x4-12x12" (read again for this plan:
`FIL/third_party/basisu/encoder/basisu_astc_ldr_encode.h`), with a function that packs the blocks
(`basisu_astc_helpers.h:242`). Its library is already built by our Windows build (`lib/basis_encoder.lib`). What offers
only 4x4 is Filament's own KTX2 reader, which we would not use.

**The PC cannot use BC7** with the pinned Filament: that part is compiled only for a header name its desktop headers lack
(read, `GLUtils.h:602-615`). BC1, BC3 and BC5 have a code path; whether this PC's driver offers them to Filament is asked
in slice 0.

**The phone** is a Snapdragon 4s Gen 2 (SM4635) with an Adreno 611, OpenGL ES 3.2, 3.5 GB of memory and 1640x720: a
low-end chip, not the 7s Gen 3's class. OpenGL ES 3.2 includes ASTC in all these sizes (read,
[specification](https://registry.khronos.org/OpenGL/specs/es/3.2/es_spec_3.2.pdf)), so it should work; one log line in
slice 0 confirms it.

**What the phone is known to draw** (measured):

| Run | Result | Where |
|---|---|---|
| Third Person, 28 renderables, with shadows, scale 0.6 | 60 fps, GPU 14 to 18 ms | `m12-phone/README.txt` |
| Physics Shooter, 81 renderables | 60 fps, GPU 15 to 21 ms | the same |
| The lab's town of 1,810 small things, shadows, 60 % size | 60 fps. One ambient light 6.7 ms a frame; baked light 8.0 to 9.4, of which 8.7 with a material instance for each thing | `D:\AI\AI_Filament\README.md`, "On a phone" |
| Baked light in the lab, against one ambient light, 60 % size | the small room 3.2 to 3.9 ms more, the town 1.8 | the same |

**The two pairs of rows cannot be compared:** the engine logs one frame's time, the lab times batches of pictures from idle to idle (3.5). The town's
figures are its street view's. So 300 separate objects are not hopeless, but the lab's things are plain and untextured (reasoned from its README). A
room with 900 textures has never been measured. Milestone 16's baked light needs about 4 ms of the 16.7, so this
milestone must leave them.

### 1.5 How others do it, and what clips exist

- **The common pattern:** the object, not the player, holds what can be done with it: a condition, a place to stand, an
  action, and what is left behind. A place is reserved, used and released, and every step can fail cleanly. Read in
  [Forbus and Wright on The Sims](https://qrg.northwestern.edu/papers/Files/Programming_Objects_in_The_Sims.pdf);
  Unreal's Smart Objects are described the same way (extract). A new object then never changes the player's code.
- **What costs most** (reasoned; no published figure was found): animation that fits each object's size, getting out
  again when interrupted, and combinations such as sitting and reading.
- **Clips we may keep in a public repository:** Quaternius' two libraries are CC0 (read on their pages at itch.io).
  The free part of the second (42 clips, 17 MB; its list is a picture on the page, read) has `Chest Open`, `Walk_Carry`, `Consume`, `Watering` and
  `LayToIdle`; the full one (14.99 dollars, 50 MB) also `IdleToLay` and turning by 180 degrees. The full first one (9.99 dollars, 41 MB; 14.99 with the
  Blender source, 46 MB) is said to add kneeling pick-up, sitting on the ground, turning and "on counter" clips, which may mean sitting on it or leaning on it
  (extract: its page has no list).
- **No source we read that may go in a public repository has a door, a drawer or a book.** Mixamo's and Fab's files may
  not be put in one (Mixamo: a user's post that quotes its FAQ; Fab: reasoned from its licence text).

So hands that reach by IK, and objects the engine moves, are the core of the work, not polish.

## 2. Design

### 2.1 The object file

A new text asset, `.object`, says what one **kind** of thing is. An entity names the file, so 40 chairs share one, and a
change in it reaches all 40. Positions are in the object's own space: metres, +Y up, +Z its front; `yaw 0` faces +Z for every
kind of character. The height of a point to stand on is the floor's under it.

```
ENGINE_OBJECT 1
name "Drawer"
state drawer closed open                    # a state and its values; the first is the default
state lock unlocked locked
part tray "Tray"                            # the child entity of this name
pose tray drawer closed at 0 0 0            # where the part is in this state, from where it was authored
pose tray drawer open at 0 0 0.30 time 0.4
point front on tray at 0 0 0.72 yaw 180     # where to stand. On the tray: the body steps back as it opens
point grip on tray at 0 0 0.02
place inside on tray at 0 0.03 -0.20 size 0.30 0.10 0.25 when drawer open

action open "Open"
  when drawer closed and lock unlocked
  stand front
  enter reach                               # the character's own clip for the grip's height
  hand any grip
  set drawer open at touch                  # the moment that clip touches
action close "Close"
  when drawer open
  stand front
  enter reach
  hand any grip
  set drawer closed at touch
action try "Open"
  when drawer closed and lock locked
  stand front
  enter reach
  hand any grip
  say "It is locked."
```

```
ENGINE_OBJECT 1
name "Chair"                                # authored pushed in, its front to the table
state spot tucked out near                    # near: drawn up to the table with somebody on it
pose self spot tucked at 0 0 0
pose self spot out at 0 0 -0.65 time 0.7
pose self spot near at 0 0 -0.15 time 0.5
point back at 0 0 -0.60 yaw 0               # behind it, to pull or push
point rail at 0 0.85 -0.22
point front at 0 0 0.62 yaw 0               # to stand: the body must fit here
point left at 0.60 0 0.05 yaw 0
point right at -0.60 0 0.05 yaw 0
point seat at 0 0 0.33 yaw 0                # to be held: the clip's hips are 0.33 m behind the feet
point eye at 0 1.15 0.05                    # first person, while seated

action sit "Sit"
  kind stay
  first pull                                # done before, if it can be done now; left out if not
  stand front left right                    # the first that is free and can be reached in a straight line
  hold seat
  posture sitting
  enter "Sitting_Enter"
  set spot near at 0.9
  loop "Sitting_Idle_Loop"
  after spot out                            # when it is left, before the leave clip
  leave "Sitting_Exit"
  exit front left right                     # tried in this order when getting up
action pull "Pull out"
  when spot tucked
  stand back
  enter reach
  hand any rail
  set spot out at touch
action push "Push in"
  when spot out
  stand back
  enter reach
  hand any rail
  set spot tucked at touch
```

```
ENGINE_OBJECT 1
name "Table"                                # top at 0.75 m, 0.8 m deep
place top at 0 0.75 0 size 1.4 0.4 0.8
point edge at 0.4 0 0.80 yaw 0
point on_top at 0.4 0.30 0.55 yaw 0         # the sitting clips, 0.30 m higher than on a chair

action sit "Sit on the table"
  kind stay
  when clear 0.4 0.90 0.20 size 0.5 0.28 0.4   # nothing stands where one would sit
  stand edge
  hold on_top
  posture sitting
  enter "Sitting_Enter"
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit edge
```

```
ENGINE_OBJECT 1
name "Folder"
tag paper
state pages shut open
part cover "Shut"
part inside "Open"
show cover pages shut
show inside pages open
size 0.24 0.02 0.32                         # the room it needs on a place
carry hand at 0.02 0.05 0.08 rot 0 90 0     # in the left hand; mirrored in the right
carry chest at 0 0.05 0.38 rot -50 0 0      # before the chest, while reading
carry view at 0 -0.10 0.45 rot -40 0 0      # first person, before the camera
point left_grip at 0.12 0 0
point right_grip at -0.12 0 0
page "Kitchen, 3 May. The key is in the blue cup."
page "Nobody has asked about it since."

action take "Take"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.9
  enter reach
  take any at touch
action read "Read"
  kind stay
  when self held
  from standing sitting
  uses hands
  hold_at chest
  hand left left_grip
  hand right right_grip
  set pages open at 0.2
  read                                      # shows the pages, large, on the screen
  after pages shut
action put "Put down"
  kind put
  when self held
  from standing sitting
  uses hands
  enter reach
  put at touch                              # onto the place the player looks at
```

The numbers are first guesses from section 1.2; slices 1c, 2b and 3a settle them.

| Line | Means |
|---|---|
| `state <name> <value> <value>...` | A named state, 2 to 8 values. **All that lasts about an object is in its states and its place** (2.4) |
| `part <name> "<child>" [model "<path>"] [collide box, hull or none]` | A child entity the lines below may use; `self` is the entity itself. Model and collider are only read by Place Object (end of 2.1) |
| `pose <part> <state> <value> at <x y z> [rot <x y z>] [time <s>]` | The engine moves the part there when the state has that value |
| `show <part> <state> <value>` | The part and all under it is drawn only in that value. Its lights go out and its emitters (a tap's water) stop with it. **Its colliders stay as they are** |
| `point <name> [on <part>] at <x y z> [yaw <deg>] [rot <x y z>]` | A place to stand, look at, hold or grip. Without a point named `focus`, the player looks for the middle of the object's bounds |
| `place <name> [on <part>] at ... size <x y z> [when ...]` | A surface things are put on. While its `when` is false, nothing in it is ever offered |
| `carry <hand, chest or view> ...`, `size <x y z>` | This thing can be held: how it lies there, and how much room it needs on a place |
| `tag <word>` | What an action elsewhere can ask for: `when holding key` |
| `page "<text>"`, `page image "<path>"` | What `read` shows, one line for each page, at most 32 |
| `based_on "<file>"` | First line after the head: all of that file, with lines of the same name here in place of its own. Ten chair shapes are one chair and nine short files; two folders differ only in their pages |
| `action <id> "<text>"` | What can be done. The lines after it, up to the next `action`, belong to it |

An action's own lines:

| Line | Means |
|---|---|
| `kind once` (default), `stay`, `take`, `put` | Done when the clip is; stays until left; into the hand; out of it |
| `when <condition> [and ...]` | When it can be done. Below |
| `from standing sitting ...` | The postures it can be done in. Default: standing |
| `uses body` (default) or `uses hands` | Hand actions play on the upper body only (2.5) |
| `first <action>` | One action of the same object done before this one if its own `when` holds. Not nested; each has its own row in 2.2's table |
| `stand`, `exit` | Points where the body must **fit** |
| `hold <point>`, `posture <name>`, `reach <m>` | Where the body is kept, which may be inside furniture; what the body then is; how close for `uses hands` |
| `enter`, `loop`, `leave "<clip>"`; `enter reach` | Clips by name, or the character's reach clip for the grip's height |
| `hand <left, right or any> <point>... [from <s> to <s>]` | IK. `any` takes a free hand. Several points: the nth goes with the nth `stand`, so a door has a handle on each side. Without times: about the touch and until the parts have arrived; in a `stay`, all the time |
| `set <state> <value> at <s or touch>`, `after <state> <value>` | A state change, at one tick; one made as a `stay` is left, however it is left. `set held ...` and `set actor ...` change the thing in the hand and the character |
| `take <hand> at`, `put at`, `hold_at chest` | The tick in which the thing changes hands or is laid down; where it hangs during the action |
| `read`, `say "<text>"` | The pages on the screen; one line on the HUD |

Times are seconds of the `enter` clip. An action with no clip counts from its start and lasts to its last time.

**Conditions**, joined only by `and`; no other words, no sums:

| Condition | Example it is for |
|---|---|
| `<state> <value>` | a drawer that is closed |
| `self free`, `self held` | a folder: take it, or read it |
| `holding <tag> [<state> <value>]` | a lock and its key; an empty cup under a tap |
| `actor <state> <value>` | washing dirty hands |
| `clear <x y z> size <x y z>` | the cup on the table where one would sit. A physics overlap that ignores the object itself |
| `var <name> <value>` | reserved: refused with "needs Milestone 15", whose store fills it. Then its `StoryDoor` can be an object file |

`self`, `held`, `actor`, `holding`, `clear` and `var` cannot be names. An action whose only false condition is `clear` stays in
the list, dimmed, and says "Something is in the way".

**The character has a file too,** with the same first line. It says what its skeleton is and what it can do, so no object names a
joint, and another rig needs one new file:

```
ENGINE_OBJECT 1
character "Mannequin"
upper_body "DEF-spine.001"
arm left "DEF-upper_arm.L" "DEF-forearm.L" "DEF-hand.L"    # its elbow's bend axis is added in slice 1b
mirror ".L" ".R"                            # joint pairs: a left-handed clip can be made right-handed
reach low 0.00 to 0.70 "Crouch_Idle_Loop" left touch 0.40
reach mid 0.70 to 1.10 "PickUp_Table" left touch 0.28
reach high 1.10 to 1.60 "Interact" left touch 0.83
state hands clean dirty
posture sitting camera 1.15 cone 100 pitch 60
posture lying camera 0.60 cone 90 pitch 80
```

Clip names in objects are the rig's own; another rig needs clips of the same names (out of scope: a table of names).

**Checked when read,** each error with its line, as `.animgraph` is: unknown names, a point on a part that is not there, an action
that can never be offered, a `stay` that uses the body and has no `exit`, a ring of `based_on`. What only the scene knows is a
content problem of the run and a finding in the editor and over MCP:
- no child of that name; a clip the character lacks; a chair with no free exit;
- **a grip out of reach:** for each `hand`, how far the shoulder is from the grip at the touch, against the arm (1.2);
- a moving part whose entity has no kinematic body: it would jump through things instead of being swept;
- **uneven scale** on an interactive entity or on a part with points or places: what is put under it would be sheared. The shape goes
  into a child; even scale is allowed and scales the points;
- an object with a lasting state or a place and no key; a thing drawn inside a drawer that is not a child of its part; a held body
  that would cut into something other than its own furniture.

Limits: 16 states, 32 parts, 64 points, 32 actions, 64 KiB.

**In the scene** there is one new record, and the version stays 8, as Milestone 12 did for `INSTANCES`:

```
INTERACT <entity> <object ref> "<key>" <n> [<state> <value>]... <m> [<state> "<key>" <state>]...
```

`key` is the object's own name in saves and tests, unique in the scene, or empty: then nothing about it is remembered. The first
list holds the states that differ from the file's defaults: this drawer starts locked. The second holds **links**: this object's
state follows another object's state of the same values, so a wall switch works a ceiling lamp with no script. Rings are refused.
Duplicate gives the copy the next free key (`chair_2`) in the same undo step; `engine.spawn` gives none, and what it makes is not
remembered. A scene without the record is written byte for byte as today. A program older than this refuses a scene that has it, as
with `INSTANCES`. Milestone 15's draft promises no record of its own and version 8; both still hold.

**A chest of three drawers** is three child entities that share one `drawer.object`, so the file needs no way to repeat lines.

**Why not simply** scripts and child entities? One script per entity, no lists, no way back from a script that failed in
the middle, and hundreds of copies to change by hand (1.3). **Why no prefabs?** A house needs shared behaviour first; an
object's look is still an ordinary entity tree, copied by Duplicate or by a generator. To place one from nothing, `part` lines may
name a model and a collider; "Place Object" then makes the entities in one undo step. Later changes to those model names do not
reach copies already placed.

### 2.2 One flow

A new class `Interactions` in `Engine/Gameplay`, plain C++ over the scene, the physics queries and the clips' lengths. It
exists only in scenes with an `INTERACT` record. **It is the only owner of an interaction:** nothing else holds the
character, a reservation or a hand.

A request is "actor A does action X on object B". The player's press makes one; so do Lua, MCP, an input file and, later, an
NPC or a network message.

| Step | What happens | How it ends |
|---|---|---|
| **1. Check** | Conditions, posture, a free hand for each `hand`, and the way the body and the parts will take. **What the action names is reserved:** its `hold` point, the parts and states it changes, the spot it puts on | A refusal with its reason: `unavailable`, `not_clear`, `in_use`, `busy`, `hands_full`, `no_room`, `too_far` |
| **2. Approach** | The mover walks in a straight line to the first `stand` point whose way and place are free | Within 5 cm; or `blocked` after 0.5 s without getting nearer; or 4 s |
| **3. Align** | The character is **held**. It turns, at most 360 degrees a second (180 in first person), and steps to the `hold` point at up to 1 m/s, its legs playing the graph's walk | At the point; at most 1.5 m |
| **4. Enter** | The `enter` clip. `set`, `hand` and taking happen at their times. A `hold` point's height, as on a table, is reached during it | At the clip's length, or when the parts have arrived if that is later |
| **5. Loop** | `stay` only. The `loop` clip, the posture's camera, and the actions allowed `from` this posture | The player leaves, or a script says so |
| **6. Leave** | The first free `exit` point is found, `after` is applied, the `leave` clip plays, the body steps to the exit | The mover has the character again. **All** is released |

- **Only what is named is reserved.** So a sofa with two `hold` points seats two, and somebody who sits on a table can still open its
  drawer or be handed a cup from it.
- **A character is held** by a new call for both kinds, `character_mover` and the kinematic `player`: no gravity, no sweep,
  no Jump, no walking; it stands where it is told, facing where it is told. A `player` on a dynamic body is not supported and says so.
- **A held body follows its point each tick.** That is why the chair takes its sitter along, and why a point *on* a drawer or a door
  leaf makes the person step back or walk with it, always at the same distance from the grip. If there is no room behind them, the
  action is refused with `no_room` before it starts.
- **Fit.** `stand` and `exit` must be free for the whole capsule. `hold` need not be: a person on a chair at a table overlaps both.
  Kinematic and static bodies do not push each other, and a character's colliders already ignore dynamic ones, so this does no harm
  while the mover rests (reasoned; tested in 1a). The rule: **the character is never let go where it does not fit.**
- **Leaving needs a free place.** If every exit is blocked, the character stays seated, the HUD says "No room to get up",
  and it is tried again on the next press.
- **From one posture to another** (sit on the bed, then lie): an action `from sitting` reserves its new `hold` point before the old one is
  given back, and there is no Leave between.
- **Time is counted in ticks,** from the clip's length in the asset, never from the animator. So a run without frames, or
  a character whose clip is missing (0.5 s then, and a content problem), gives the same game.

**The stick.** Only a **new** push counts as "moves the stick": the stick or the keys must have been let go once since the press. So E while
running, or a thumb that rests on the phone's stick, does not cancel the action or make the player stand up at once.

**Interrupted.** Every way out goes through one function, `release()`. The body's action and the hands' action each have their own row
of steps and are looked at separately:

| What happens | In Approach or Align | In Enter | In Loop | In Leave |
|---|---|---|---|---|
| A new push of the stick, or the way-out press | cancelled at once | `once`: the player is free as soon as the last `set` is made and the parts have arrived. `stay`: leaves when Enter ends | Leave, **the newest `stay` only** | ignored |
| A script or a tool cancels | cancelled | a change not made yet is not made; one already made stands; then Leave without its clip | Leave | goes on |
| The object is destroyed, or its action's place is gone | cancelled | the body goes to the nearest free place, else back to where step 3 began | the same | the same |
| The character is destroyed, becomes a ragdoll, or dies | all released, nothing placed; a held thing lies down at its feet | the same | the same | the same |
| Scene change, Restart, Stop | the run ends with everything in it | | | |

So somebody who reads on a chair first stops reading, and gets up at the next press or push. Somebody who reads standing stops when
they walk. During `first`, a cancel ends both actions; what the first has already changed stands.

**The rule for states: a state changes at one tick or not at all.** There is no half-open drawer to remember. A part on its
way to a pose is only a picture of a state that has already changed.

**Doors.** A door turns about its own hinge entity, by a `pose` with a rotation. Its two `stand` points are on the leaf, one on each side
with a handle each, so the opener walks with it and is never in its way. While **another** character's capsule is in the way
the part waits, and after 2 s it goes back and the state with it. That is the one case in which a state changes back,
and it is reported as a change like any other. Closing is the same action the other way.

### 2.3 Choosing: which object, which action

**One chooser per tick, in the engine.** For the controlled character it looks at every interactive object within reach
and gives each a score from the distance to its `focus` and the angle from the view: the camera's in first person, halfway
between the camera's and the character's in third. The camera is the one **of the tick**, never the drawn one. The four best are
tested with a ray, and the first one seen wins. Equal scores go to the lower entity ID. The present target keeps a 15 % advantage, so
the choice does not flicker. It is a plain loop: 300 objects are 300 distances.

**It takes the press.** When there is a line to do, that tick's `Interact` press belongs to the chooser and scripts do not see
it, so one press never does two things. Scenes with no interactive object keep today's input exactly.

| | Keys and mouse | Gamepad | Touch |
|---|---|---|---|
| Do the marked action | `Interact` (E) | Y, as today | the first context button |
| Another action | `InteractNext` (Tab) moves the mark | left bumper | each action has a button of its own |
| Get up, stop reading | a new push to walk, or its own line in the list | the stick, or its line | its own button, always there; or the stick |
| Put down what is held | `PutDown` (G) | X | a context button |
| Point at an object directly | - | - | tap it |

- **On screen:** a short list by the object, or at the bottom centre when that is off screen: "E Open", "Look inside". At most four
  lines: the target's, then those of what is held. **The way out ("Stand up") is a line of its own below them, never counted and never
  pushed out.** With no target, E does it.
- **On the phone** up to four **context buttons** and the way out stand above the right thumb with the actions' texts. They are states of
  buttons in `TouchControls`, so a finger already down keeps what it is doing. The layout made from a game's bindings gives every
  action a fixed button (read, `effective_touch_layout`, at most six). It leaves out `InteractNext` and `PutDown`, and in a scene with
  objects `Interact`'s button becomes the first context button. So nothing is shown twice.
- **A tap on an object** (at most 200 ms and 10 dp, on open screen; anything more is a look) sends a direction from the camera as
  input of that tick. One action: done at once, walking there if the straight way is free. Several: their buttons show.
- **The highlight** is the existing outline, on the target only, with one colour a project can set. It is off on the phone
  if slice 0 shows that it costs more than 1 ms there.
- The action names are ordinary `input_action` lines in `Game.project`, so a game may bind them otherwise. The pad buttons above are free
  in the Third Person template, where B is Roll and the D-pad walks; X is Reload in the shooter. **The project check reports two actions on
  one key or button** in a game that has objects.
- **`suspend(reason)`** switches chooser, list and buttons off together and `resume(reason)` on again. Milestone 15's conversations use it.

### 2.4 What an object remembers

**Everything that lasts is a named value:**

| Name | Value, as text | Example |
|---|---|---|
| `object.<scene>.<key>.<state>` | one of the state's values | `object.Scenes/room.desk_drawer.drawer` = `open` |
| `object.<scene>.<key>.at` | where a carried thing is, only once it has been moved | `in desk_drawer.inside 0.05 -0.02 90`; `floor 1.2 0 3.4 15`; `hand left` (the player's) |
| `actor.<state>` | a state of the player's character | `actor.hands` = `dirty` |

- `Interactions::remember()` gives the values that differ from the scene as authored, sorted by name, **and the names that are back at
  their authored value,** which the keeper erases. Else a drawer that was saved open and then closed would come back open. A `stay` that is
  running counts as left: its `after` values are given, so a folder saved while being read is shut.
- `Interactions::recall(values)` puts them in place **at once**, before the first tick: parts stand in their poses, things lie where they
  lay, no clip plays and no callback runs. Names of other scenes are passed over in silence. A key or value of this scene that is gone is
  dropped with one message.
- **Milestone 14 stores nothing.** It has no save file and no memory across scenes; it proves the two functions by carrying
  the values from one run into another in a test. Milestone 15 puts them into its `GameMemory` as ordinary `engine.state` text values: its
  rule "what lasts is a variable" then holds for doors and drawers without a script. ink cannot spell such names (reasoned), so its draft gets one
  function a story can call: `object("desk_drawer", "drawer")`.
- **A held thing does not go to another scene** (decision 13). Leaving, it is laid down at the player's feet and remembered there.
- **Not remembered:** who sits where, reservations, a part on its way, a clip. A save made on a chair loads standing at
  the scene's entry, as Milestone 15's decision 5 recommends. A folder in the hand is still in the hand.
- **Things that can be carried do not roll about** (decision 9): they lie on a place or on the floor, with no dynamic body. What
  lies in a drawer is a child of its tray, so it moves with it, and a table full of things costs no physics.

### 2.5 Hands and the upper body

**Two channels.** The *body* does one thing: walk, sit, open a door. The *hands* may do another: hold, take, read. So
"sitting" and "reading" are two actions, not a clip for each pair.

- **An action layer** in the animation runtime plays the interactions' clips **over** the graph, fades in and out, and gives
  the character back to its graph with no transition to write. It has two slots, whole body and upper body. The second uses
  ozz's weights per joint, from the character file's `upper_body` joint upwards. While the body steps, its clip plays in the upper slot
  and the graph walks. A script's `Entity:play` still works, underneath: it is seen where the layer leaves room.
- **Which hand.** Both reach clips are left-handed (1.2). `hand any` takes the clip's own hand if it is free, else the other with the clip
  **mirrored** by the character file's joint pairs. So a drawer or a door can be opened with a folder in one hand. A hand that holds
  something is never used for another grip: with both full the answer is `hands_full`.
- **Hand IK** uses the solver that exists, and gains: a target that follows a point each tick, a weight that ramps over 0.15 s,
  the hand turned as the point is turned, the palm and not the wrist on the grip, and the character's place taken at each tick instead of
  each frame. The bend axis of each elbow is measured in slice 1b; it must not be assumed.
- **Holding:** the thing becomes a child of the character and is drawn on its hand joint. `SetParent` keeps the local transform (read,
  `CommandBus.cpp:142`), so each hand-over is one transaction with a `SetTransform`, in the run's copy of the scene. Its collider is
  switched off meanwhile. Fingers: a fixed grip from a clip, if it looks needed.
- **Reading:** for the action's time the thing hangs on the `chest` joint at an angle, and both hands reach its grips by IK. No reading clip is
  needed. **What it says is a panel on the screen** (decision 12): `Interact` turns the page and shuts it after the last, `InteractNext` goes
  back, and on the phone both are buttons. A page on a small texture on a 720-line phone cannot be read (reasoned). Until Milestone 15 brings its font, the text is plain letters without curly quotes.
- **Putting down:** on the place the player looks at, at the free spot nearest to that look, found in a fixed order with a physics
  overlap, so it sees a vase that nobody ever carried. When no spot is free the action is refused with `no_room`. The thing goes to that
  **spot**, not to where the hand was drawn, and the hand reaches for the spot.

**Drawing never decides anything.** Poses, IK and fades are pictures. States, places and times come from the file and the tick.

**What a house needs, and what there is for it:**

| Interaction | Clip | How it will look |
|---|---|---|
| Sit on a chair | real | right, with one seat height |
| Sit on a table | the chair's, raised 0.30 m | faked: a small hop, feet in the air. In the proof |
| Drawer, cupboard, door, switch, grips at 0.7 to 1.6 m | the two reach clips and IK | faked; no wrist or finger work. The drawer is in the proof |
| Take and put at table height | real (`PickUp_Table`) | right |
| Take from 0.3 to 0.7 m | `Crouch_Idle_Loop` and IK (shoulder at 0.85 m) | faked |
| Take from the floor | **missing:** crouched, the palm ends about 0.2 m above it | it works, so nothing that lies there is lost, but the thing jumps the last bit to the hand |
| Read, hold | IK | faked |
| Lie on a bed | **missing** | expressible in the file; needs clips (decision 4) |
| Wash hands, eat, drink, water | **missing** | a tap can be turned; the rest needs clips (decision 4) |

### 2.6 Third person and first person

Object, conditions, flow, states and choosing are the same for both. What differs:

| | Third person | First person |
|---|---|---|
| Body | every clip is seen | nothing is drawn unless the game gives the player a model |
| In a posture | the camera's height goes to the posture's | the eye goes to the `eye` point, or the posture's height; looking round is limited to its cone and pitch |
| Hands | IK on the drawn body | the thing held is a child of the camera (`carry view`); no arms |
| Facing | the character's yaw | the camera's yaw: this player's body never turns, and its yaw 0 looks along -Z (read, GAME:689, 854). One function converts, so files know only +Z |

The room is built and proved in the view the user picks (decision 2). The other is tested with the chair and the door only.

### 2.7 Scripts

The simple cases need no script. A script is for what the file cannot say.

```lua
local Safe = { properties = { code_known = false } }
function Safe:start() self.entity:set_object_state("lock", self.code_known and "unlocked" or "locked", true) end
function Safe:on_object_state(name, value, before)
  if name == "door" and value == "open" then engine.game.announce("Empty.") end
end
function Safe:on_interact(action, phase, actor) end   -- "begin", "loop", "end" or "cancelled"
return Safe
```

- `engine.interact.can(actor, object, action)`: whether, and the reason if not. `use(actor, object, action)`: a request.
  `cancel(actor)`; `current(actor)`: object, action and step; `target()`; `held(actor, hand)`; `suspend(reason)`, `resume(reason)`.
- `Entity:object_state(name)`, `Entity:set_object_state(name, value[, at_once])`. `engine.game.controlled()`.
- Callbacks on the object's script: `on_interact` and `on_object_state`, delivered with the tick's other events.
- **A condition is a state, not a function.** A script that wants to forbid something sets `lock`. So the prompt, the check, the
  headless run and MCP all see the same truth, and the engine never has to call a script for an answer.
- Every new name goes into `docs/lua/engine.lua`, from which Milestone 13's checker learns it. The checker also learns object
  and action names, as it knows the project's scenes and assets.

### 2.8 The tick, repeating runs and headless

One tick, in `PlaySession::tick()`; the two new steps are in bold:
1. the game's input and rules; the first-person `player` moves here, as today, unless it is held or guided; 2. **the chooser: target and
press**; 3. scripts' `tick`; 4. **requests and the flow, states and parts; a held or guided character of either kind is moved here**; 5. the other
characters move; 6. physics; 7. animation with the action layer and IK; 8. events, with the two new callbacks.

So a script's request acts in the same tick. Nothing in it reads the clock, a frame, a drawn pose or an unordered container.

- **Input files** gain `tick 60: use "desk_drawer" open`, `tick 200: interact`, `tick 210: tap 0.1 -0.2`, and
  `tick 90: expect object "desk_drawer" drawer open`, `expect actor sitting`, `expect held "folder"`. A failed `expect` stops the
  run with what was wanted and what was there, and exit code 1. Milestone 15 planned `expect` for its lines and extends this one.
- **The state JSON** gains `interactions` (target, the offered actions, each actor's step and action, states, what
  `remember()` gives) **only in scenes that have objects**, so older references stay byte for byte.
- **`--capture-ui`** for the headless player, and `"ui": true` for `viewport_capture`, draw the HUD into the picture, in a window
  never shown. Milestone 15 had this in slice 6b; it is needed here first.

### 2.9 The editor and MCP

**Editor.** An *Interactive Object* component in the Inspector: file, key, starting states, links. In the viewport the selected object
shows its points: an arrow for standing, a seated or standing outline for `hold`, dots for grips, boxes for places. A small
**Interactions** panel lists the points and actions with what is wrong with each, and **previews** an action at a time of its clip
with the mannequin in place, without Play. A point can be dragged with the gizmo; that changes its line in the `.object` file, keeps
the comments, and is one undo step. `Create > Place Object` makes an object from its file. The scene itself changes only through
the command bus.

**An object file changed during Play** is taken in at the next tick. Whoever uses one of its objects is let go through `release()`; states
whose names and values remain keep them, the others go to their default and are reported. A file with an error changes nothing.

**MCP.** `.object` text goes through `script_read`, `script_check` and `script_write`, as graphs do. `entity_create` takes
`object`. Four new tools:

| Tool | Does | While Milestone 13's debugger has stopped the game |
|---|---|---|
| `interactions_list` | Objects near a place or all: states, points in the world, actions, and for an actor whether each can be done now, or why not. While editing and in Play | works |
| `interaction_use` | In Play: does one action, runs ticks until it is finished, stays, or fails, and answers with the steps passed, the ticks and the changed states. If a breakpoint is hit on the way it answers "stopped at Safe:4"; the action goes on with `debug_continue` | refused |
| `interaction_set` | In Play: sets a state, with or without its movement | refused |
| `interaction_preview` | While editing: the character at an action's time, as a picture **and in numbers**: palm to grip, reach left over, feet above the floor, what the body cuts into. The way for an agent to fit a seat | refused |

Milestone 13's test wants every tool in one of its two lists; the four go in with their slice.

### 2.10 Textures, per platform

**Asked for, never assumed:** a line `textures compressed` in `Game.project`. Without it a game packs the same bytes as today.
Packing gets a platform: `--package <project> <folder> --textures astc|bc|none`; the APK build passes `astc`.

| Map | Phone (ASTC) | PC | `.meta` can say |
|---|---|---|---|
| Colour | 6x6 | BC1; BC3 with alpha | `texture.compress = auto, high, small, off` |
| Normal | 5x5 | BC5, z rebuilt in the shader | `texture.max_size = 1024` |
| Roughness, metal, occlusion | 6x6 | BC1 | |

`high` is 4x4 on the phone, `small` 8x8. The kind follows the material slot, so nobody has to set it. The sizes are first
choices from published advice ([NVIDIA](https://developer.nvidia.com/astc-texture-compression-for-game-assets),
[Google](https://developer.android.com/games/optimize/textures)); the user judged them in the phone's pictures and
said yes (decision 6). **Normals of shiny metal and of things held close are 4x4:** slice 6a needs a way to say that of the normals alone, for images inside a GLB too.

- **The cook** makes every mip, since the graphics chip cannot make them for compressed formats, encodes, and writes ready blocks. The
  player needs no decoder and links no new library. Encoders: Arm's for ASTC at medium
  (`third_party/tinyexr/deps/astcenc` in the Filament checkout; faster and nearer than basis_universal, slice 0b) and `stb_dxt.h` for BC, both in `resources`, linked by the
  packing code only, which only the editor has.
- **Images inside GLB files** become entries of their own, named by their content, so the same wood in ten models is stored and
  loaded once. The packed GLB loses those image bytes; its meshes and clips do not change.
- **A cache** in `<project>/Saved/TextureCache/`, by source, settings, format and encoder version. `Saved/` goes into `.gitignore` and out
  of the APK's list of files, which Milestone 15 had planned.
- **No second copy:** a compressed texture's bytes are let go after the upload and read again from the pack when Android makes the renderer
  anew. RGBA8 textures behave as today.
- A player that meets a format its driver lacks says so in one sentence, and does not start with a black room.

**What it saves** (computed; mips included; an object has a colour, a normal and a half-size mask map):

| 300 objects | Today, graphics + main memory | ASTC | BC |
|---|---|---|---|
| 60 with 1024 maps, 240 with 512 (**the full room**) | 1,440 + 1,080 = **2,520 MiB** | **194 MiB** | 260 MiB |
| all with 1024 maps | 3,600 + 2,700 = 6,300 MiB | 482 MiB | 650 MiB |

### 2.11 Counting, loading, and the phone's budget

- **The renderer counts what it uploads,** by kind (textures, meshes, targets), and the asset cache what it keeps. The numbers go into
  `RendererStats`, the perf log, the phone's 10-second line and `editor_status`, with the ten largest assets. This is exact, and a
  test can hold it.
- **Loading in steps:** a run's assets are listed first and loaded for about 30 ms a frame behind a loading screen with a bar; the game's
  first tick comes after the last one. Headless loads all at once, so results do not change.
- **Clips:** the second, "additive" build of each clip is made only when used, and the raw keys go once the clips are built (5.5 MiB for the
  mannequin today, computed). A house will have hundreds of clips.
- Android's low-memory warning is logged.

**The budget, provisional until slice 0 has measured:**

| For the full room on this phone | Provisional |
|---|---|
| Frame rate, at scale 0.6, one shadow cascade | 60 fps: mean at least 59, no 10 s under 57, 600 ticks in each |
| Graphics time, by the lab's way of timing (3.5) | **12.7 ms** for a whole picture, which leaves Milestone 16's baked light 4 ms of the 16.7. Measured in slice 0 (section 11): Third Person 8.1, 100 objects 11.2, 200 15.3, 300 17.8, 300 without shadows 13.7 |
| Textures | at most 250 MiB |
| The whole app (`TOTAL PSS`) | at most 900 MiB, about a quarter of the phone |
| From Play to playing | at most 10 s, with a bar that moves; no stop over 500 ms |
| Interactions, 300 objects | at most 0.2 ms a tick on the PC, 1 ms on the phone |

**If 60 fps is missed,** these are tried in this order, each measured, and then the user chooses: no shadows; scale 0.5; one material
instance for equal materials; fewer objects. Milestone 12 found that shadows cost most on this phone.

## 3. Slices

Each slice is one commit on `milestone-14`, built in the working folder with no warnings, with its tests, the full suite passing and
section 11 updated. Evidence goes under `docs/evidence/`. **Every number under "done when" is a target, not a measurement.** PC means
this PC (Ryzen 7 5800X, RTX 3080), Release; phone means the user's (SM4635).

### 3.1 First: the numbers and the proof

| # | Slice | Main files | Tests | Evidence | Done when |
|---|---|---|---|---|---|
| 0 | **Numbers.** Bytes counted; which compressed formats each machine takes, logged; the lab's way of timing pictures as a start extra of the engine's app, and one that presses Play again after Home; a generated full room (300 different objects, 900 textures, sizes as in 2.10, walls, one sun with shadows, the district's kind of camera tour) and its APK; references of today's games. Milestone 15's draft corrected as decision 10 says | `DesktopRenderer.*`, `ResourceRegistry.*`, `run_logs.cpp`, `android_main.cpp`, `tools/room/generate_full_room.py`, `Engine/Android/CMakeLists.txt`, `MILESTONE_15_PLAN.md` | `instanced_drawing_tests` (hidden drawing: the count equals sizes worked out by hand), `player_tests` | `m14-baseline/` | On the phone, or marked pending: Third Person and rooms of 100, 200 and 300 objects with small textures, all timed one way; ASTC yes or no; what the outline costs; whether 1.2 GiB can be held (3.5). On the PC: the full room's memory and load time today |
| 0b | **Compressed textures in the lab** (`D:\AI\AI_Filament`, by the user's rule "lab first"; its own commit there) | lab only | lab's own | `m14-astc/` (pictures copied) | One wood, one fabric, one metal and one book cover at 4x4, 5x5, 6x6 and 8x8, drawn **on the phone** beside the original; encoding speed measured |
| 1a | **A character can be held:** hold, release, turn, step to a point; both kinds of character, one rule for facing; the camera's height; the first-person eye with its cone; `engine.game.controlled()` | `character_mover.*`, `game.*`, `third_person_camera.*`, `scene_physics.*`, `script_runtime.cpp`, `engine.lua` | `character_mover_tests`, `gameplay_tests`, `script_stub_tests` | `m14-hold/` | Held 600 ticks on a chair at a table: moves 0.000 m, whatever is pressed; blocked is told within 0.5 s; never **let go** where its capsule does not fit |
| 1b | **The action layer:** two slots, bone masks, mirrored clips, hand IK that follows, turns and reaches with the palm; the reach check | `animation.*` | `animation_tests` | `m14-proof/` | The measured limits below that need no scene; a mirrored clip mirrors every joint within 1 mm |
| 1c | **The proof:** a small scene with a chair at a table and a drawer, and a plain C++ driver for them, reached only by `engine_player --interaction-proof`; the driver goes when 2c replaces it | `play_session.cpp`, `main.cpp` (player), `Tests/Gameplay/`, the scene's generator | `play_parity_tests`, `gameplay_tests` | `m14-proof/` | The gate below |

**Go or no-go after 1c,** on two things.

*What is measured:*
- the feet within 1 cm and 1 degree of the held point, from three starting places, one of them with the chair pushed in;
- the palm within 2 cm of the grip while it touches, also as the drawer moves, and with 1 and with 3 ticks a frame;
- **the same drawer with a folder in the left hand**, opened by the right;
- no pop, measured **in the world**: no joint moves further in one tick than 1.5 times the largest step inside the clips plus what the body's own
  turn and step give it;
- E pressed with W held down, by keys, pad and touch: the action goes through and is not left at once;
- the same input twice gives the same state, with and without frames.

*What is seen:* the user pulls the chair out, sits down and gets up, **sits on the table**, and opens the drawer, in the player on the PC, in third and in
first person, and says whether it is good enough. No test can say that.

| Result | Then |
|---|---|
| **Go** | The user picks the view (decision 2) and approves the rest (decision 1) |
| **Measured well, looks poor** | Better clips first (decision 4), and slice 1c's look again. Slices 2a to 2e do not depend on the look |
| **No-go** | First person with no body drawn: the flow, files and objects stay, and the body's clips fall away. Or stop here; 0, 1a and the textures stand on their own |

**The phone's numbers have a gate too.** If 300 plain objects miss 60 fps after the steps of 2.11, the user gets the largest number that
holds and decides before slice 6a.

### 3.1b Tools for agents (approved 2026-12-27, built after the trial of 1c)

Not part of the interactions, and nothing in them needs a later slice. They come first because every later slice and the house use them.
Stricter types across files and automatic fixes are not in them.

| # | Slice | Tests | Evidence | Done when |
|---|---|---|---|---|
| T1 | **Script tests:** a test is a text file of the project that starts a scene, gives input and says what must then be true ("press E, the drawer is open"). One command runs them without a window, MCP runs them too, and a failure names the file, the line, the tick, what was expected and what was there | `script_test_tests` (new), `headless_tests`, `remote_tests`, `editor_remote_tests` | `m14-script-tests/` | Third Person ships tests of its own that pass; the same run gives the same result twice; each kind of mistake in a test has a clear message; a packed game does not contain them |
| T2 | **Starter instructions:** every new project gets a short guide for agents, the list of Lua functions and an `.mcp.json` that finds the relay | `project_template_tests` | `m14-agent-start/` | A project made from each template has them, every command and path in them works as written, and a person's own files are never overwritten |
| T3 | **The guide over MCP:** an agent asks by topic or word and gets a short, correct answer with an example, offline | `remote_tests`, `script_stub_tests`, `editor_remote_tests` | `m14-agent-guide/` | Every example is run or checked by a test, every function an answer names exists, an unknown word gives the nearest topics |

### 3.2 The system

| # | Slice | Main files | Tests | Evidence | Done when |
|---|---|---|---|---|---|
| 2a | **The object file:** reader, writer, checks, `based_on`; asset type; `INTERACT` record and its command; packing | `Engine/Assets/src/object_file.cpp` (new), `Scene.hpp`, `Serialization.cpp`, `CommandBus.*`, `asset_database.cpp`, `cook.cpp`, `006-scene-format.md` | `object_file_tests` (new), `engine_core_tests`, `asset_tests`, `package_tests` | `m14-objects/` | Every error of 2.1 has a test with its line; scenes without the record are saved byte for byte as before; a copy gets the next key |
| 2b | **The flow:** requests, reservations, the six steps, `first`, interruptions, states and conditions; `use` and `expect` in input files; the JSON | `Engine/Gameplay/src/interactions.cpp` (new), `play_session.cpp`, `headless.cpp`, `input_script.cpp` | `interaction_tests` (new), `headless_tests`, `play_parity_tests` | `m14-flow/` | Every cell of 2.2's table has a test, and after each one nothing is held or reserved; two characters and one chair: one sits, one is told `in_use`; a sofa seats two |
| 2c | **Parts:** poses and `show`, bodies that follow them, doors, links, `clear`. The proof's scene now runs on object files | `interactions.cpp`, `scene_physics.*`, `frame_parts.cpp` | `interaction_tests`, `play_parity_tests` | `m14-parts/` | The door from both sides, with somebody behind it, and for ever; the switch and its lamp; no table-sitting on a cup |
| 2d | **Choosing:** the chooser, the list and the way out, keys and pad, highlight, `suspend`, the clash report; the UI in captures | `interactions.cpp`, `game_hud.cpp`, `input.*`, `player_game.cpp`, `DesktopRenderer.cpp`, `project_settings.cpp` | `interaction_tests`, `player_tests`, `headless_tests` | `m14-choose/` | Twenty objects within reach: one target, never two actions on one press; the target changes once, not back and forth, along a slow turn; "Stand up" is always in the list |
| 2e | **Touch:** context buttons, the automatic layout, the tap | `touch_controls.*`, `android_main.cpp`, `interactions.cpp` | `gameplay_tests` (touch) | `m14-choose/` | A finger on the stick is not dropped when buttons change; no action is shown twice; a tap and a look are never taken for each other at the limits |
| 3a | **Hands:** take, hold, put, places, a drawer's contents, upper-body actions while seated | `interactions.cpp`, `scene_physics.*`, `animation.cpp` | `interaction_tests` | `m14-hands/` | The folder goes from table to drawer to hand to table, seated and standing; closed in the drawer it moves with it to the millimetre and is not offered; a drawer and a door are opened with the folder in hand; 1c's checks with the folder are back (section 11, slice 2c) |
| 3b | **Reading and remembering:** pages, two stays at once, `remember` and `recall` | `interactions.cpp`, `game_hud.cpp` | `interaction_tests`, `player_tests` | `m14-hands/` | A page is read on a 1640x720 capture; first stop reading, then get up; remember, new run, recall: the same JSON for every object, also when remembered in the middle of reading |
| 4 | **Scripts:** `engine.interact`, object states, the two callbacks, stub, checker, `docs/INTERACTIONS.md` | `script_runtime.cpp`, `script_world.cpp`, `engine.lua`, `script_check.cpp`, `SCRIPTING.md` | `script_world_tests`, `script_stub_tests`, `script_check_tests` | `m14-scripts/` | A script's request acts in its tick; the examples of the document run as tests; still no false finding on the shipped scripts |
| | **The user looks:** the proof's scene, by now with door, lamp and folder, played on the PC | | | | Go on, change something, or stop |
| 5a | **Editor:** Inspector, markers, Interactions panel with preview, dragging a point, Place Object; reload in Play. The logic is in `EditorSession`, which has no window | `EditorSession.*`, `InteractionsPanel.cpp` (new), `ViewportPanel.cpp`, `InspectorPanel.cpp`, `EditorCommands.cpp`, `EDITOR_GUIDE.md` | `editor_interaction_tests` (new, no window), `editor_ux_tests`; a real-input script | `m14-editor/` | A chair is made and fitted without typing a number; each change is one undo step; comments in the file survive |
| 5b | **MCP:** the four tools, `entity_create` with `object`, `.object` text, `ui` in captures | `tools.cpp`, `RemoteTools.cpp`, `MCP.md` | `remote_tests`, `editor_remote_tests` | `m14-agent/` | An agent with only the tools and the documents makes a cupboard that was not there before, fits it by previews, uses it in Play, and writes its headless test; a breakpoint in `on_interact` does not hang it |

### 3.3 Memory, the room, the phone

| # | Slice | Main files | Tests | Evidence | Done when |
|---|---|---|---|---|---|
| 6a | **Compressing when packing:** encoders, images out of GLBs, `.meta` keys, platform switch, cache, `Saved/` left out | `Engine/Package/src/texture_cook.cpp` (new), `cook.cpp`, `gltf_importer.cpp`, `importers.cpp`, `GameEngineDependencies.cmake`, `Engine/Android/CMakeLists.txt`, `.gitignore` | `package_tests`, `asset_tests` | `m14-textures/` | Packed twice, the same bytes; each block size decoded again and compared with the original (mean error written down); ten models with one wood pack it once; the player links no encoder; a project without the line packs the bytes it packs today |
| 6b | **Drawing them:** formats and mips in `TextureData`, no second copy, back after Android's Home. **The full room on the phone for the first time** | `asset_types.h`, `DesktopRenderer.cpp`, `pbr_surface.glsl`, `ResourceRegistry.*`, `game_content.cpp`, `android_main.cpp` | `asset_tests`, `instanced_drawing_tests` (hidden captures against RGBA8) | `m14-textures/` | The full room's textures use what 2.10 computes, within 5 %; the picture is the same after the renderer is made again; one line of 2.11's budget after the other measured on the phone, or marked pending. **A miss goes to the user now,** with 6c, 7 and 8 still to come |
| 6c | **Loading in steps,** the bar, clips kept once | `player_game.*`, `game_content.cpp`, `game_hud.cpp`, `animation.cpp` | `player_tests`, `headless_tests` | `m14-loading/` | On the PC no frame over 100 ms while the full room loads; headless JSON as before; the mannequin's clips take at least 5 MiB less |
| 7 | **The room:** `Templates/Room` with its generator, its objects, input lines, a recorded run; `room_apk` | `Templates/Room/`, `Engine/Android/CMakeLists.txt` | `project_template_tests`; the recorded run of 3.4 | `m14-room/` | Criterion 1 |
| 8 | **The phone, documents, report** | `SCRIPTING.md`, `PLAYER.md`, `MCP.md`, `EDITOR_GUIDE.md`, `CLAUDE.md`, `MILESTONE_14_REPORT.md`, a correction in `MILESTONE_13_PLAN.md` | full suite, Android build, device tests if paired | `m14-phone/`, `m14-builds/` | The budget of 2.11 measured line by line, three runs; the report written against section 8, with what was not verified |

**Nineteen commits here** (0, 1a to 1c, 2a to 2e, 3a, 3b, 4, 5a, 5b, 6a to 6c, 7, 8), and one in the lab (0b). Milestone 13 has fourteen. 6a to 6c do
not depend on 1b to 5b and can go first if the phone is at hand early.

### 3.4 The room

One room of about 5 x 4 m, made of simple shapes by a script, as the other samples are, with one sun and one ambient light. It will look
plain: the light is Milestone 16's. In it:

| Object | What can be done |
|---|---|
| **Chair**, pushed in at the table | pull out, sit (which pulls it out first and draws it up again), get up, push in |
| **Table** | sit on it, if nothing stands there; get down; put things on it, also while seated on the chair |
| **Folder**, on the table | take, open and read two pages, shut, put on the table, put into the drawer |
| **Drawer**, locked at first, in a chest with its handle at 1.0 m | try, open, close; holds the folder. A script unlocks it once the folder has been read |
| **Door** | open, close from both sides, walk through; it waits while somebody else stands in its way |
| **Lamp**, on the ceiling, with a switch by the door | on, off: `show` with a light, and a link |

The recorded run does all of it in one go: open the door, come in, pull out the chair and sit down, take the folder, read it, put it on the table, get
up, take it, **open the drawer with the folder in hand**, put it in, close it, switch the lamp off, sit on the table, get down, go out. It is played on
every full test run, with an `expect` after each step.

### 3.5 Measuring on the phone

- **One way of timing for everything:** the lab's, pictures drawn off screen in batches from an idle graphics chip to an idle one. The engine's own figure is
  one frame's (read, `PLAYER.md`), and cannot be compared with the lab's.
- With the start extras (`autopilot`, `scene`, and slice 0's two), a run needs no touch: the camera's tour moves the view, and Play is pressed again after Home.
- `adb shell dumpsys meminfo <package>` at the title screen, after Play, after 5 minutes, and after Home and back. **First a check of the tool itself:** one
  known 2048 texture must raise its graphics lines by about 21 MiB, or our own count is used for graphics and `dumpsys` only for the total.
- **How much memory one app may use** is not tried until Android ends it: that could close the user's other apps. The app fills 100 MiB at a time and stops at
  1.2 GiB or at Android's first low-memory warning.
- Each run three times, one after ten minutes for heat. A line with fewer than 600 ticks is slow motion, whatever the frame rate says.
- The phone has to be paired by the user, and each install needs their tap: in slices 0, 0b, 6b and 8.

## 4. Tests

- **Games without interactive objects are unchanged:** the three games' JSON byte for byte, every repository scene saved byte for
  byte, the three packs before and after.
- **Same input, same result:** each interaction run twice, in the player and in the editor, with frames and without, and with 1 and
  with 3 ticks a frame.
- **Interruptions:** 2.2's table, cell by cell. After each: nobody held, nothing reserved, no thing in a hand that has no owner,
  every state one of its values. Also with a body's and a hands' `stay` at once, during `first`, and from one posture to the next.
- **A run at random:** 20 seeds of 3,600 ticks of random moves, presses and cancels in the room. The same checks after every tick,
  and the character is never let go, or walking, inside a wall or a thing.
- **Awkward cases:** the chair slid against a wall; all exits blocked; the drawer closed on the folder while another action wants it; a door
  with somebody in its way for ever; an object destroyed by its own `on_interact`; a character without the clip; an object with a
  name for a child that is not there; two objects at one place with equal scores; an object file changed in Play while somebody sits there.
- **Remember and recall:** for each state and each kind of place; with a value, a key and a place that are gone; a drawer saved open and closed again; the same key in
  two scenes; values of another scene; recall twice.
- **Textures:** every size from 1x1 up, odd sizes, alpha, a normal map, one image used as colour and as normal; a pack for the
  wrong platform; a damaged block.
- **Every new Lua name** in the stub, **every new tool** in the lists `remote_tests` and Milestone 13's debugger test hold, every new command in the shortcuts file.
- **Real input** only through `InputDriver.psm1`, with the desktop idle: one session with keys and mouse in the player, one
  in the editor.
- Parts are broken on purpose, as in Milestones 12 and 13, to see a test fail for each. Cases that assert a time are
  `SERIAL_CASES`. No test shows a window or a dialog; each has its own temporary folder.

## 5. Rules that hold

| Rule | How it is held |
|---|---|
| Games that use nothing of this are unchanged | `Interactions` is made only for a scene with the record; compression only with its line in `Game.project`; the reference tests |
| Drawing never decides the game | Times from the file, places from points; the "with and without frames" test |
| Always a way out | One `release()`; the random run |
| Scene changes in the editor go through the command bus | Component, Place Object and undo use it; a point's drag is a file change with its own undo, as a material's is |
| No test removed or weakened | Fixed lists (tools, shortcuts, templates) gain the new names in the slice that adds them |
| No warnings, on Windows and Android | each slice's logs |
| **Nothing is downloaded or bought without the user's yes to that item**; `resources` stays read-only | None is needed for the recommended options; decision 4 has the one that may come |
| Files that may not be public never enter the repository | Clips are CC0 or made by us; each has its line in `ASSET_LICENSES.md` |
| Rendering ideas are proved in the lab first | slice 0b before 6a and 6b |
| No visible window, dialog or sound from an automated run; no merge and no push without approval | as before |

## 6. Risks

| Risk | What we do |
|---|---|
| **It works and looks wrong:** feet slide, hips float, the hand misses | The proof is slices 1b and 1c, before the system is built, and the user judges it. Few furniture sizes: one seat height, one table height, one handle height that the arm reaches (1.2) |
| Too few clips for "almost every interaction" | 2.5 lists what is real, faked and missing. Hand IK and engine-moved parts carry doors, drawers and folders. Lying, washing and a good pick-up from the floor need clips (decision 4) |
| A character gets stuck in or behind furniture | It is never let go where it does not fit; approach is a straight line of at most about 1.5 m or it is refused; the random run |
| There is no path finding, so "tap a thing across the room" fails behind a table | It is refused at once, not tried. A real way-finder is out of scope |
| The object file grows into a language | No expressions, no loops: six fixed conditions and `and`. What does not fit is a script |
| Combinations multiply | Body and hands are separate, and postures are named. Both rules are in from the start |
| 60 fps with a full room | Measured in slice 0 before anything rests on it. Order of what gives way in 2.11 |
| ASTC looks poor on some textures, or the phone lacks it | Slice 0b on the phone itself; `high`, `small` and `off` for each texture |
| Encoding is slow: the full room is about 380 megapixels with mips (computed), and the encoder's speed is not known | Measured in 0b; a cache; the encoder can use all cores |
| The pack is stored twice on the phone (in the APK and copied out) | Reported with its size. Reading it inside the APK is out of scope |
| Milestone 13's debugger changes `PlaySession::tick()` and the script runtime at the same time | This starts after Milestone 13 is closed; the lines are read again |
| The phone is not paired | Work goes on; everything of the phone is marked pending, and the budget stays provisional |

## 7. Decisions for the user

Decisions 1, 3, 5, 7, 10 and 14 are needed before the start, with a yes to the memory test on your phone. 2 and 4 come at the go or no-go, 6 with slice 0b's
pictures, 8 with slice 0's numbers, 11 before slice 2d, 9 before 3a, 12 and 13 before 3b. "Recommended" is what happens if you simply say yes.

1. **How is this approved?**
   - **Recommended:** in two parts. Now slices 0, 0b, 1a, 1b and 1c: numbers and proof. The other fifteen after you have sat on the chair and the table yourself.
   - Alternative: all nineteen at once. No waiting for you, but if sitting looks wrong, more has been built on it.
2. **First or third person?** (at the go or no-go; you will have tried both)
   - **Recommended:** **third person.** You want to see all the animations, and the character and sitting clips are there. It costs more:
     every enter and exit must look right, and a camera in a small room needs room.
   - Alternative: **first person.** Much cheaper: no body to animate, small things are easier to aim at. But most animations are then not seen.
   - Alternative: **both, fully.** Every object must be fitted twice; about two more slices (reasoned). In each case the object files serve both.
3. **Where is the proof made?** You said: always the lab first, then the engine.
   - **Recommended:** textures in the lab, since that is rendering. The chair, table and drawer in the engine on the milestone's branch, because the lab has
     no character, no physics and no game.
   - Alternative: everything in the lab. A character, collision and clips would have to be built there first and thrown away.
4. **Better animations.** (at the go or no-go; what is missing is in 2.5)
   - **Recommended:** start with what is in the repository, for nothing. If the proof says that more is needed, first the **free** part of Quaternius' *Universal
     Animation Library 2* (CC0, 17 MB, a **download**): walking while carrying, opening a chest, eating or drinking, getting up from lying. Then, if still needed, his
     first library in full (**9.99 dollars**, CC0, 41 MB; he made our mannequin): kneeling pick-up, turning, "on counter". His free viewer shows whether the clips are what we
     hope, before you pay. **You would buy it**; each licence file is read before anything is committed. For lying down in full: the second library's paid version (14.99 dollars, 50 MB).
   - Alternative: our own clips in Cascadeur. Its Indie plan is 19 dollars a month or 96 a year, only for income under 100,000 dollars a year. The free plan is
     non-commercial and cannot export to a format we read. Fits our furniture exactly, and somebody has to make them.
   - Not possible in our public repository: Mixamo and Fab files.
5. **What did you mean by "a folder"?**
   - **Recommended:** a paper folder: taken from the table, opened, read, put in the drawer. The plan is written for this.
   - Alternative: a folding chair, or something to sit on. That is a chair with one more state, `folded`; the file can say it, and the room changes.
6. **How strongly are the phone's textures compressed?** **Answered 2026-12-29:** the recommended sizes, with normals at 4x4 for shiny metal and things held close.
   - **Recommended:** colour 6x6, normals 5x5, the rest 6x6: the full room in 194 MiB.
   - Alternative: 4x4 for everything: better, but 360 MiB (computed), over the 250 of decision 8. Or 8x8 for small things: worse, and smaller.
7. **Textures on the PC.**
   - **Recommended:** compressed there too (BC1, BC3, BC5) when a game is packed. While editing nothing is compressed, so nothing waits.
   - Alternative: leave the PC as it is. Less work, but the full room then takes 1.4 GiB of a player's graphics memory and 1 GiB of main memory.
8. **The phone's budget** (after slice 0): 300 objects, 60 fps at 0.6 of the screen's size, 250 MiB of textures, 900 MiB in all, and a graphics time that slice 0 has to find.
   - **Recommended:** these, corrected by what is measured.
   - Alternative: 30 fps. It allows nearer the full size and more shadows, but turning the view is less smooth.
9. **Do loose things roll about?**
   - **Recommended:** no. They lie where they are put, on a table, in a drawer, on the floor. It always repeats, costs nothing and can be saved in one line.
   - Alternative: real physics for things you drop or throw. Livelier; but a table with 50 things on it costs time on the phone, and where they lie has to
     be saved for each. It can be added later for single things.
10. **Pieces that move here from Milestone 15:** `engine.game.controlled()`, pictures with the HUD, `expect` in input files, `Saved/` left out of APKs.
    `StoryItem` becomes an object file, `Talk` an action of a person, and `StoryDoor` an object file with `when var`, once Milestone 15 has its store.
    - **Recommended:** yes. They are needed here first. The draft of Milestone 15 is changed in slice 0 and does not grow, but for one function by which a story reads an object.
    - Alternative: leave its text as it is. Then two systems answer the same key.
11. **Several actions on one object.**
    - **Recommended:** a short list beside the object, one key does the marked line, Tab moves the mark; on the phone a button for each. Everything that can be
      done is on the screen.
    - Alternative: one action only, the engine picks. Cleaner to look at, but a table one can sit on, sit at and put things on needs more.
12. **What does reading look like?**
    - **Recommended:** the character holds the open folder, and its page is shown large on the screen, as text or as a picture. It can be read on the phone.
    - Alternative: the camera goes close to the page itself. Nicer, but each page must be made as a picture, at a size that costs memory.
13. **Can a thing in the hand go to another scene?**
    - **Recommended:** no, it is laid down where you leave. Your game is one house in one scene.
    - Alternative: it comes along, made anew from its object file there. That needs Milestone 15's memory, so it would be added there.
14. **Two files are called `MILESTONE_14_PLAN.md`.**
    - **Recommended:** the baked light draft in your main checkout becomes `MILESTONE_16_BAKED_LIGHT_DRAFT.md`, since its light is Milestone 16's. You say yes and it is renamed there.
    - Alternative: this plan gets the longer name. Then `CLAUDE.md`'s rule for finding the current plan needs an exception.

**Downloads and purchases, all of them.** None for the recommended start:

| What | Needed? | Size, price | Licence |
|---|---|---|---|
| ASTC and BC encoders | **No download:** in `resources` (inside Filament) | - | Apache-2.0; public domain or MIT |
| Universal Animation Library 2, free part | Only by decision 4 | free, 17 MB | CC0 |
| Universal Animation Library, full ("Pro") | Only by decision 4 | 9.99 dollars, 41 MB; bought by you | CC0 |
| Universal Animation Library 2, full ("Source") | Only for lying down | 14.99 dollars, 50 MB; bought by you | CC0 |
| Cascadeur Indie | Only as decision 4's alternative | 19 dollars a month or 96 a year | its own terms; income under 100,000 dollars a year |

**What needs you:**
- the answers above;
- **the phone,** paired and charged, for slices 0, 0b, 6b and 8, with a tap for each install, and left alone while it measures. **One test fills its memory** up to 1.2 GiB
  (3.5); Android may close apps in the background. Say no and it is left out;
- **the PC's mouse and keyboard** left alone for two real-input sessions, one in the player and one in the editor (section 4). They wait for an idle desktop;
- about ten minutes after 1c to try sitting in both views, a look after slice 4, and one session in the room on the phone at the end.

## 8. Acceptance

| # | Criterion | How it is judged |
|---|---|---|
| 1 | In the room every line of 3.4's table works, on the PC and on the phone | the recorded run with its `expect`s; the user plays it on both |
| 2 | Sitting, the drawer and the folder look right | **the user's word**, after the measured limits of 3.1 are met |
| 3 | However it is interrupted, the character is free again and nothing is left reserved or held | `interaction_tests`: every cell of 2.2's table; 20 random runs |
| 4 | The character is never let go inside a thing or a wall | the same runs, checked after every tick |
| 5 | One press does one thing, with 20 objects in reach | `interaction_tests` |
| 6 | The choice between several actions works with keys, gamepad and touch | tests for all three; the user on the phone; a real gamepad if there is one, else reported as not verified |
| 7 | The same input gives the same JSON twice, in the player and the editor, with and without frames | `headless_tests`, `play_parity_tests` |
| 8 | What `remember()` gives in one run, `recall()` puts back in another: the same states and places | `interaction_tests` |
| 9 | One object file serves many: a change in it is seen on 40 chairs at once | `editor_interaction_tests` |
| 10 | An agent given only the tools and the documents makes, fits, uses and tests a new object | recorded run in `m14-agent/` |
| 11 | The same in the editor by hand, without typing a number | real-input script; `m14-editor/` |
| 12 | The full room's textures take at most 250 MiB on the phone (194 computed), nothing kept twice | the engine's count, checked against `dumpsys` |
| 13 | The full room meets the lines of 2.11's budget on the phone, as decision 8 set them | `m14-phone/`, three runs, one after ten minutes. A miss is reported with the largest room that holds |
| 14 | After Home and back the room looks as before, and memory is within 5 % of before | `m14-phone/` |
| 15 | Scenes and games without objects or the texture line: the same JSON, the same saves, the same packs | reference tests; packs compared |
| 16 | Windows and Android build with no warnings; every earlier test passes, none removed or weakened | `m14-builds/` |
| 17 | Documents: `INTERACTIONS.md` with examples that run as tests, the Lua stub, MCP, player, editor guide | slice 8 |

Without the phone, 1, 6, 12, 13 and 14 are reported as **not verified** on it, never as passed.

## 9. Cut list, in order

1. Dragging a point with the gizmo; the panel's numbers and MCP stay. Criterion 11 then allows typed numbers.
2. Tapping an object on the phone; the context buttons stay.
3. `Place Object` and models in `part` lines, and with them `entity_create` with `object`; Duplicate and generators do it, and criterion 10's agent starts from a copy.
4. Finger grips.
5. The lamp in the room, and with it links.
6. BC for the PC (decision 7's alternative).
7. The loading bar; loading itself stays in steps.

Not cut: slices 0 to 4 but for the items above, the MCP tools, remember and recall, ASTC with one copy, the phone's measurement, and the room without its lamp.

## 10. Out of scope

- **Milestone 15:** save files, memory across scenes, dialogue, sound (nothing here makes a noise), an inventory screen. **Milestone 16:** the house, baked light.
- People other than the player using objects by themselves. The flow takes any character, and a test has a second one, but nothing decides for them.
- Picking up from the floor that looks right, and lying down and washing hands as finished interactions, until there are clips (2.5).
- Way-finding round furniture; climbing; crawling; two characters in one action.
- Things that roll, stack or break; pouring, cooking, cloth; hinges and sliders in the physics.
- Interactions in networked games. A request and a reservation are kept in one place, so they can be sent later.
- Clips for rigs with other names or proportions; motion taken from a clip's root; inverse kinematics for feet.
- Texture streaming, compressed HDR, smaller packs, packs read inside the APK, loading on another thread.
- Prefabs whose copies follow their original's look.

## 11. Progress

Slices 0, 0b, 1a, 1b and 1c are approved, with the recommended options of decisions 1, 3, 5, 7, 10 and 14.

### Slice 0, 2026-12-27: numbers

Done. All figures, with the hardware beside them, are in `docs/evidence/m14-baseline/README.md`.

- **Built:** the renderer counts its bytes by kind and names the ten largest assets, the assets count what they keep decoded; both are in the perf log, the phone's 10-second
  line and `editor_status`. The compressed formats are logged at the start. The lab's way of timing is `--time-pictures` in the player and the extra
  `time_pictures` on the phone. The extras `resume` and `fill_memory`. The full room's generator and `full_room_apk`. Milestone 15's draft corrected.
- **Formats:** the phone takes ASTC (and BC1, BC3, BC5, BC7); the PC BC1, BC3 and BC5, but Filament does not offer BC7 there. The choices of 2.10 can stay.
- **The full room on the PC today:** 1,440 MiB of textures on the card, as computed in 2.10, 1,089 MiB decoded, 2.1 to 2.3 GiB of main memory in all, 2.6 s from start to first frame (4.5 s the first time).
- **The outline costs 3.1 to 3.4 ms on the phone** (0.2 on the PC), over the 1 ms of 2.3: so it is off there.
- **The phone, one whole picture in the heaviest view, and the lowest 10 s of a lap** (0.6 of the screen, one shadow cascade, small textures):

| Objects | Whole picture | Frame rate, mean and lowest line |
|---|---|---|
| Third Person | 8.1 ms | 59.9, 59.8 |
| 100 | 11.2 ms | 59.9, 59.8 |
| 200 | 15.3 ms | 59.9, 59.8 |
| 250 | 16.5 ms | 59.5, 58.2 |
| 275 | 16.9 ms | **58.8, 53.4: missed** |
| 300 | 17.8 ms | **58.6, 54.2: the budget of 59 and 57 is missed** |
| 300 without shadows | 13.7 ms | 59.9, 59.8 |
| 300 at scale 0.5 | 14.8 ms | 59.9, 59.8 |

- **The largest room that holds the budget: 250 objects**, in steps of 25: mean 59.4 to 59.6, no line under 58.2. 275 miss it (mean 58.6 to 59.1, lowest 53.4).
- **The graphics time decision 8 asks for:** 16.7 less 4 for Milestone 16's light is **12.7 ms** for the whole picture. Today 100 objects with shadows are within it;
  300 without shadows are 1 ms over (13.7).
- **Memory on the phone:** 300 objects with small textures take 400 MiB in all. **1.2 GiB can be held:** three times for a minute at 1,217 to 1,233 MiB `TOTAL PSS`, without a warning, with at least 274 MiB left.
- **The first frame comes 2.1 to 3.6 s after Play,** a freeze that Third Person and every room have: the budget's "no stop over 500 ms" is missed today, for slice 6b.
- **Not as the plan says:** the hidden timed run of the player existed already (Milestone 12). The new app was refused by the phone, so the rooms were measured under the District's name.
  `dumpsys` over five minutes and the ten minutes of heat were run once, not three times. The third way out of 2.11, one material instance for equal materials, was not tried: all
  materials of the room differ.

### Slice 0b, 2026-12-27 and 2026-12-29: compressed textures in the lab

Done, in the lab (its commits `93e3a7b` and `7a6d951`, not pushed). Pictures, lists and what they say: `docs/evidence/m14-astc/README.md`.

- **On the phone:** its card reads all four block sizes, and its errors agree with the PC's within 1.4 steps of 255.
- **Quality:** colour and masks at 6x6 are good enough for all four materials, with a slight tint in patterned cotton when enlarged. Normals at 5x5 are too, but for rough, shiny metal, whose sparkle changes; 4x4 mends most of that.
- **Speed:** Arm's encoder at medium would take 72 s for the full room (380 megapixels, 16 threads, Ryzen 7 5800X), basis_universal 383 s; worked out from their speeds. So 6a takes Arm's, not the plan's first choice.
- **Not done:** the engine draws nothing compressed yet (6a, 6b). Only still pictures were judged.

### Slice 1a, 2026-12-27: a character can be held

Done. Figures and tests: `docs/evidence/m14-hold/README.md`. How it works: `docs/architecture/007-materials-lighting-gameplay.md`.

- **Built:** `Game::hold_character`, `step_character`, `release_character`, `walk_character_to`, `stop_walking`, `set_character_view`, `character_status`, `character_fits`
  and `controlled`, the same for a `character_mover` and for a player on a kinematic body; a dynamic player is refused with the reason. One rule for
  facing (0 is +Z). The third-person camera's height, the first-person eye with its cone. `engine.game.controlled()` in Lua. Nothing calls the rest yet: 1c does.
- **Measured** (ticks and metres, no window): held 600 ticks on a chair at a table with everything pressed, 0.000000 m; the player the same. Blocked is told 30 ticks
  (0.5 s) after the last tick that brought it nearer at 6 cm/s or more, sliding along a wall too. Let go inside something: refused in every place tried.
- **Not as the plan says:** 1.1, row 6: the mover's queries are **not** enough to ask whether a character fits. Once the capsule's segment is inside a box or hull `collide_mover`
  gives no plane, so the middle of a cupboard would have counted as free. `ScenePhysics::character_fits` asks Box3D's overlap query instead. A Mesh collider is only its surface: a capsule
  wholly inside a closed one still counts as fitting, so furniture and walls want box or hull colliders.
- **Added to the plan:** while the target is held, with or without a posture's height, the third-person camera's arm starts straight above it, no higher than its head. From the capsule's middle, as before, it would start inside the table.
- **Confirmed** (2.2, was reasoned): a held body that overlaps a kinematic chair and a static table is not moved, and a loose cup beside it stays.
- **From the review:** let go in the tick a script moved it, a character starts where it was held; let go in the air it falls and cannot jump; put metres away in one tick it reports no speed; a place that is not
  finite is no free place.
- **Tests:** 28 new; all 1437 pass with no compiler warning on Windows or Android (built, not run on the phone). JSON, scenes, Third Person's walk and the three packs unchanged.
- **For later slices:** what the flow moves in a tick (a chair, a door) counts in that tick both where it was and where it goes, so a release beside something that moves out of the way is refused once and asked again a
  tick later. Instance sets, and bodies made or scaled in that tick, count from the next one. A held player with a weapon can still fire it. While the engine turns or lowers the first-person view, looking about is drawn from tick to tick, up to one
  tick late (reasoned); 1c's look will say whether it shows.

### Slice 1b, 2026-12-27: the action layer

Done. Figures, pictures and what looks wrong in them: `docs/evidence/m14-proof/README.md`. How it works: `docs/architecture/007-materials-lighting-gameplay.md`.

- **Built:** two slots, whole body and upper body, over the graph (`play_action`, `stop_action`, `release_action`); mirrored clips; `reach`, `move_grip` and `release_hand`; `CharacterRig`, the skeleton with
  its upper body, pairs and arms; `check_reach`; `clip_pose`. Nothing calls them yet: 1c does.
- **Measured** (no window): every joint of 46 mirrored clips within 0.0014 mm; the palm at most 18.21 mm from any grip tried that the check allows, under 0.01 mm on a drawer while it is pulled, the same bit for bit with no
  frames, 1 and 3 ticks a frame. Opening a front with `PickUp_Table` or `Interact`, near and far, by either hand, moves no joint more than 1.42 times the clip's largest step.
- **The 0.15 s of 2.5 are too short:** the hand then moves 1.64 (left) and 1.93 times (right) that step, over the 1.5 allowed. It now sets out 0.25 s before the touch, and takes 0.2 s back. **This changes the plan's figure.**
- **Missed as written: the crouch.** Its clip hardly moves (2.3 mm a tick), and going down is a fade, so 94.4 mm are 40 times its step; the fade with no hand is 83.9 mm already. A clip for going down would mend it.
- **Just over 1.5 in a case made to be bad:** actions that interrupt each other every few ticks reach 1.54 times.
- **Not as the plan says:** the lean of `PickUp_Table` is in the **hips**, below the `upper_body` joint. So the upper slot turns that joint as the clip has it in the model, and blends joints itself instead of by ozz's weights.
  `play_session.cpp` changed too, not `animation.*` alone: it says each tick where a reaching character is.
- **Added to the plan:** a clip can be stopped at its touch, since `PickUp_Table` straightens up again at once while the hand still pulls. The check also refuses a grip too near, with the elbow past 145 degrees.
- **Measured, not assumed:** both elbows open about -X of the forearm's joint, but single poses are up to 76 degrees off, so a bent arm uses its own plane.
- **Mended after the review:** a reach changed or let go in the tick it was asked for sent the hand to the character's feet; a clip stopped while it faded out by itself faded on. An animator that does not play now refuses actions.
- **What looks wrong:** crouched, the forearm goes through the raised knee unless the grip is outside it: 1c has to choose the place for that. `Interact` points its index finger, some 7 cm through a front: good for a switch, not for a handle. Fingers do not close on the grip. A straight arm is a rod with a sharply bent wrist, and shoulder and body do not help.
  Grips 0.35 m off cramp the arm. It looks best with the elbow bent 45 to 80 degrees: places to stand in 1c should be chosen for that.
- **Tests:** 24 new; all 1461 pass with no compiler warning on Windows or Android (built, not run on the phone). JSON, scenes and the three packs unchanged.
- **For later slices:** which clip goes with which height is the caller's choice; the movement itself has been looked at by nobody.

### Slice 1c, 2026-12-27: the proof

Built and measured; **the user has not tried it yet,** and that is the other half of the gate. How to start it, the keys, figures, pictures and what looks wrong: `docs/evidence/m14-proof/README.md`.

- **Built:** `engine_player --interaction-proof`: a generated room (`Samples/InteractionProof`) with a chair at a table, a drawer and a folder, and a C++ driver (`interaction_proof.cpp`) that pulls the chair out, sits down, gets up, pushes it in, sits on
  the table, opens and closes the drawer and takes and puts back the folder, in third and first person, with hints on the screen. `PlaySession` lets such a driver run in its ticks (`RunDriver`); without one nothing changes.
- **Measured** (no window): the ankles 0.46 mm from the clip's stance on the held point at most, from 12 starts; the palm 5.5 mm from its grip at most, by either hand, with 1 or 3 ticks a frame; no joint over 1.32 times the largest step of what it is held to (legs: walking);
  E with W held goes through by keys, pad and touch and is not left at once; the same bytes of state in 5 runs, with and without frames, in both views. **No measured target is missed,** by the stricter measure the review asked for; by it the first version was at 1.83 times.
- **What the review found, mended:** the person walked through the chair's corner sitting down; the folder was sunk in the table in first person and, unnoticed by a check that measured the wrong place, in the sideboard and the table's edge in third; leaving during the pull was put off for 8 seconds; most of an action had no hint.
- **Mended below it:** a held player no longer fires or reloads. A two-bone chain can say how its end is turned (`TwoBoneIK::end_rotation`), so that a planted foot stays flat. The doubt of 1a was right: a look while the engine turned the first-person view was
  drawn up to a tick off and jumped back; it is drawn on top of the tick's turn now. A tick can ask the game how the player looks (`Game::player_view`); the scene knows it only after a frame.
- **Not as the plan says:** the clips have no turning, no stepping back and no scooting, so the driver plants the feet by itself. The tests are a program of their own that goes with the driver. The other view is another scene, and the state is carried over.
- **What looks wrong:** fingers do not close; stepping up is heavy and wide-legged; the arm with the folder is stiff; sitting on the table is the chair's clip lifted; the chair slides under a seated person by itself; first person shows no hands.
  Better clips (decision 4) would mend most of it, placing and timing will not.
- **Tests:** 19 new; all 1480 pass with no compiler warning on Windows or Android (built, not run on the phone). JSON, scenes and the three packs unchanged.
- **For later slices:** a way into a seat needs the furniture's corners, and room to step back out. Who shuffles forward puts the feet first. A thing on a bone is not where `world_transform` says. A grip needs its arc (over an edge, past a table top) as well as its end. Feet need the body's place some ticks ahead to step in time. Letting go fails while a foot's step has the knees bent into the floor: straighten first, let go a tick later.

### The gate after 1c, 2026-12-28

The user tried the proof on the PC and said: "Interaction works." So it is a **go** on how it looks, with the clips of the repository (decision 4, recommended option).
The view, the other fifteen slices and decision 8 were answered on 2026-12-29 (see the status at the top); decision 6 the same day, after the phone's pictures.

### Slice T1, 2026-12-28: script tests

Done. How to write them: `docs/SCRIPT_TESTS.md`. Figures: `docs/evidence/m14-script-tests/README.md`.

- **Built:** a project's `Tests/*.test` files. A test names a scene, gives input as the headless player's input files do, and says what must be true after a tick, after some tick of the next ones, or on every tick of a range:
  an entity is there, gone or near something, a script's field, an animation's state, a value of the game, a line of the log, an error in a script. `engine_player --test` runs one, some or all and exits with 0, 1 (failed)
  or 2 (a mistake in a test); `--results` writes JSON. `tests_run` does it over MCP.
- **Text, not Lua:** the input already is text by ticks, a person who does not program can read it, and a mistake has its line before anything runs. Lua checks would need the game's own Lua, whose budgets they would use and whose state they could change, or a
  second one with every binding. What is too complicated for a line goes in a field of the script, and the test looks at that.
- **`tests_run` plays the files as saved,** in games of their own: the open scene, Undo History, Play and a stopped script stay as they are, and the answer names what is unsaved. The editor stands still meanwhile, so a call begins no further test after 2 s
  and it waits for a busy user, the only tool that does so without changing anything.
- **A slip does not pass as a check:** an entity no scene has, a field the entity's own script does not have, a table in a field and a tick out of range are mistakes. A script or scene file that is not there fails a test, and so does an
  error after the check that expects one. A log cut at 2,000 lines answers nothing. The review found these holes; each has a test.
- **Measured** (Ryzen 7 5800X, 27 to 76 % other load): Third Person's 5 tests, 25.9 s of play, take 0.83 s; the Physics Shooter's 4, 18.8 s of play, 0.31 s (at 8 to 10 % load, before the review's changes, 0.78 s and 0.31 s). 20 runs gave the same results file each. **No target of the row is missed.**
- **They catch bugs:** nine ways to break a shipped script, in a scratch copy, were all noticed, each with file, line, tick, what was expected and what was there. 18 ways to break the code that runs the tests were all noticed by its own tests.
- **Not as first written:** a check for an error in a script reads `expect error`, not `expect script error`: `the_player_does_not_hold_the_debugger` looks for the debugger's own words "script error" in the player's program. The Physics Shooter's tests have a small scene
  of their own, since the vault in the arena opens only after shooting; the editor lists that scene with the project's others, and no pack has it.
- **Tests:** 16 new; all 1496 pass with no compiler warning on Windows or Android (built, not run on the phone). JSON, scenes and the three packs unchanged.
- **For later slices:** T2's guide can point to `tests_run`; the interaction system's states should be fields that a check can read. `CLAUDE.md` does not speak of the tests yet: T3 adds it.

### Slice T2, 2026-12-28: starter instructions

Done. What a new project has: `docs/MCP.md`, "In a new project". Figures: `docs/evidence/m14-agent-start/README.md`.

- **Built:** a project made from any template gets `AGENTS.md` (the guide, about 1,120 words), a `CLAUDE.md` that only takes it in, `EngineApi/engine.lua` (the list of Lua functions), a `.luarc.json` that shows the list to a Lua
  editor, `.mcp.json` with the relay's full path, and an empty `Saved` folder for what the guide's commands write.
- **One source:** `Templates/Starter`, beside the templates but without a `Template.txt`, so it is none itself. A file named `*.in` loses that ending and has six words filled in (the project's name, the template's name and description, the player, the
  editor, the engine's documents), so its commands run as they stand and no tracked file has a path of a PC. The ending also keeps assistants that work on the engine from taking the guide for theirs. The list is copied from `docs/lua/engine.lua` itself.
- **Kept:** what a template has itself; Third Person's own `.mcp.json` must be the same as the shared one. Projects made earlier get nothing by themselves.
- **Checked as an agent would use it:** the guide's three windowless commands run by PowerShell in a project of each template, 12 of 12 with exit code 0; its script played over the tools; its `.mcp.json` reaching a hidden editor; every switch, tool, path, function,
  action and key looked up. 27 ways to break it were all noticed. **No target of the row is missed.**
- **Limits:** the paths and the list are of the day the project was made; the guide says what to change when the engine moves or is newer. Without the editor open, scripts are checked only by packing the game, and then only those that go into it.
- **Not tried:** an AI agent working from the guide.
- **After the review:** the guide says that packing ends with 0 even when the checker found mistakes, how to put a script on an entity in a scene file, and how quote marks in a path are written in Git Bash (a path with an apostrophe failed
  there); curly quote marks in the engine's path no longer break the PowerShell commands; the starter files are read before the project is made, so a missing one leaves no half-made project that stops a second try; the
  sample's `README.md`, which Horde and Physics Shooter projects get, speaks of the Horde level and no longer of an old build folder.
- **Tests:** 11 new; all 1507 pass with no compiler warning on Windows or Android (built, not run on the phone). JSON, scenes and the three packs unchanged.
- **For T3:** the guide can name the tool that answers questions, in its table of tools and under "More". `CLAUDE.md` does not speak of `Templates/Starter` yet: T3 adds it.

### Slice T3, 2026-12-28: the guide over MCP

Done. What it answers: `docs/MCP.md`, "The guide". Figures: `docs/evidence/m14-agent-guide/README.md`.

- **Built:** the tool `guide`, the 41st. Asked for a topic, a word, a Lua function or a tool it gives a short text with an example; asked nothing, the 27 topics. The texts are `docs/guide/topics.md`, one line of Lua for each of 120 names and one call of
  every tool, with signatures from `docs/lua/engine.lua`, all built into the programs. A misspelled word gives the three nearest topics and Lua names spelled nearly so; a word like none it knows, every topic.
- **The relay answers it itself,** so it works without an editor; the editor has the same for a client of its pipe, also while a script is stopped. The player does not hold it.
- **Every name and example in it is tried,** not its sentences: each line of Lua is checked and run, each tool called through the relay in a hidden editor, and what the topics' examples build in a new Third Person project is played by 16 script tests. Each name, switch and call in an answer is looked up.
  38 ways to break it, 38 noticed. **No target of the row is missed.**
- **Mended after a review:** the first version said a character that is not turned looks along -Z (it is +Z; T2's starter guide had it too), hardly named the engine's behaviors, and led words such as "drawer" and "lamp" astray. Now a test walks and
  compares, the topics `behaviors`, `shooter`, `lights` and `models` are new, and every behavior must be named. `pickup` and `weapon` serve only the first-person `player`; the guide says so.
- **Mended:** the relay told every client that every change is one undo step. That is true for the scene and a material's values; `scene_save`, `script_write` and `material_create` write files, which undo does not bring back. The instructions, the tools'
  descriptions, `docs/MCP.md`, the starter guide and Third Person's `README.md` say so now.
- **Found by trying the examples:** `Game.project` takes no comments, so the file of an example stands beside its fence and not in it; a trigger tells nothing, and no error, unless both colliders have `events` on, which Third Person's Player has not;
  no tool writes an effect or a script test, nor makes an open editor look for new files.
- **`CLAUDE.md`** speaks of T1 to T3 and of what slices 0 to 1c left out.
- **Not tried:** an AI agent working with the guide. Whether its sentences are right beyond names and examples was checked by reading code and trying the tools, so a new sentence needs the same.
- **Tests:** 16 new; all 1523 pass with no compiler warning on Windows or Android (built, not run on the phone). JSON, scenes and the three packs unchanged.

### Slice 2a, 2026-12-29: the object file

Done. The format as built: `docs/architecture/006-scene-format.md`, "Object files" and `INTERACT`. Figures and the examples of 2.1 as files: `docs/evidence/m14-objects/`. **Nothing plays an object yet;** that is slice 2b.

- **Built:** `.object` as an asset type (reader, writer, checks, `based_on`, listed, imported, reloaded and saved as typed); the `INTERACT` record, still version 8; the command `SetInteract`, the 25th; packing with the files an object is based on and its pages' pictures.
- **Every target of the row is met.** Each error 2.1 names, and nearly every other one, has a test with its line. The repository's scenes, the games' JSON and the three packs are byte for byte as before. A copy gets the next free key in the same undo step, also twice in one batch.
- **Errors** say the line, what was found and what was expected, with the names there are: `line 10: action 'a': unknown point 'back'; the points are front, side and grip`. What breaks through a base's line is told with the line of `based_on` and the base's name.
- **Settled where 2.1 left room:** `yaw d` is `rot 0 d 0`, one of the two. The arm line has slice 1b's axes as `bend`, `palm`, `fingers` and `faces`, all required. `and`, `from` and `when` are reserved too. A page's text takes `\n`. Lists are capped where 2.1 gave no number (places 32, tags 16, conditions 8,
  `set` lines 16, links 16). A `show` here replaces the base's for that part and state, the first `page` all of its pages.
- **Rings of links are looked for state by state,** so two objects may follow each other in different states.
- **A link to a key nobody has, a missing child and a start value the file does not have** are allowed in a scene, so that it can be made in any order, and stop Package Project (`object_use.h`), as does a state that both follows another and has a start value of its own. **The run tells of them from slice 2b on, the editor from 5a and MCP from 5b;** until then an entity with a missing or broken object file plays without a word.
- **`kind put` must ask `when self held`,** as `hold_at` does: without it "Put down" would be offered on a thing lying on a table.
- **Paste** keeps a key nothing in the scene has and else takes the next free one. Links follow the copies also between objects selected and duplicated together; a script's entity values do so on Paste but, as before this slice, not on Duplicate of several roots. `engine.spawn` gives no keys, so links inside what it copies are dropped.
- **Renaming** an asset in the editor and Fix Up Redirectors write the new path into the scenes and into the object files, which name others by path alone.
- **Left to later slices:** the scene's other findings of 2.1 (uneven scale, no kinematic body, no key, a clip the character lacks, a grip out of reach, a chair with no free exit), in the run with 2b, in the editor with 5a and over MCP with 5b; the component in the Inspector (5a) and as MCP's text (5b: `scene_entities` names and filters `interact` already, `entity_get` does not show it), and editing object files there; Place Object (5a), for which `part` keeps a model and a collider.
- **Tests:** 25 new, three more cases in `engine_core_tests`, and the random comparison of commits now makes, links and copies interactive objects; all 1548 pass with no compiler warning on Windows or Android (built, not run on the phone).

### Slice 2b, 2026-12-29: the flow

Done. A character does what an object file says: walks up, turns, steps to its point, sits or opens, and is free again. Figures and pictures: `docs/evidence/m14-flow/`.
How it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Interactions".

- **Built:** `Interactions` in `Engine/Gameplay` (the flow, reservations, states, the way round corners), `InteractionFigures` in `Engine/Runtime` (clips, palms, feet), both in every run whose scene has an `INTERACT`; `use` and
  `expect` in input files and script tests; `interactions` in the state JSON; the problems 2a left to the run.
- **Every target of the row is met.** Each cell of 2.2's table has a test for the body and for the hands, and after each nothing is held or reserved. One chair and two characters: one sits, one is told `in_use`. A sofa seats two.
  20 random runs of 3,600 ticks leave nobody stuck, with a character that has legs and with one that has none. 300 objects cost 0.002 to 0.004 ms a tick (target 0.2), at most 0.17 ms in one, and the figures of two characters 0.005 to 0.006 ms more (Ryzen 7 5800X, other programs at 6 to 11 %, seven runs).
- **How it looks:** ankles at most 4.5 mm from their place as an action begins, palms 1.2 mm from the grip, standing feet still, no joint faster than 1.04 times the clips' own fastest. Seen in stills only, on the PC.
- **Differs from 2.2.** The approach is not one straight line to the first `stand` point: it takes the first point that can be reached straight, and if none can, the one with the shortest way round the corners of what
  stands there (what 1c learned). The walk ends within 0.40 m, not 5 cm, and the held body steps the rest; a character that walks to 5 cm turns on the spot. A new line for characters, `leg left`, names the leg's joints and the clip to stand in: with it an
  action waits 26 ticks after a step until both feet are down. Without it nothing waits.
- **Differs from 2.8.** Checks are written as in script tests, `expect object "desk_drawer" drawer is open` and `expect actor posture is sitting`, not as a second language. `interact` and `tap` come with the chooser (2d), `expect held` with taking (3a), `--capture-ui` with something to show (2d).
- **Settled where 2.2 left room:** an action's `hold` point, the states it changes and the parts these move are reserved, and without a `hold` point its `stand` point. The second half of a `first` that can no longer be done is dropped, and the character is free. Hands let go when their owner is 0.3 m beyond reach. With every exit
  blocked a script's cancel leaves the person seated too. A walk has as long as its way needs at the character's speed (half as long again and a second), not 4 s: 10 m, the longest way, took more than that at the proof's 1.5 m/s. Half a second
  without getting nearer still ends it. A push in Align frees a character with legs after at most 9 ticks, as its knees straighten from the step.
- **After review:** a way out while the pulled-out chair is let go of ends `first` too (the person sat down anyway); a ragdoll on a model that is a child of its character ends the action; long walks on an empty floor no longer end as `blocked`;
  characters that share a file and a model each have their own measures; `after` is made also when a `stay` ends by a fall, a death or a lost place, as 2.1 says; a cancel of what is done already does not call it `cancelled`.
- **Until 2c** a part does not move: its state changes at its tick, and the action ends when the part would have arrived. Links and `clear` do nothing. **Until 3a** an action that takes or puts is refused as `unavailable`.
- **For later slices:** two characters who walk into each other in the same tick still overlap by a step for that tick, as before this slice. No test has a hand go from one grip straight to another; 3a has the first such case. The wait of 26 ticks (0.43 s) before a hand sets out is what the feet need: shorten it only with steps that end
  sooner, or an ankle is up to 50 mm off as the hand goes out.
- **First person** goes through the same flow (a chair and a drawer, tested without a picture; the door waits for 2c).
- **Tests:** 58 new, and more in two old ones; all 1606 pass with no compiler warning on Windows or Android (built, not run on the phone).

### Slice 2c, 2026-12-29: parts, doors, links

Done. A door, a drawer or a chair moves with whoever uses it, a switch lights its lamps, and the proof runs on object files. Figures, pictures before and after: `docs/evidence/m14-parts/`; to try it: `docs/evidence/m14-proof/README.md`.

- **Built:** poses, `show`, links and `clear` in `Interactions` (`src/interaction_parts.*`); box and depth queries in the physics; what is hidden is not drawn, lit or emitting in Play and in the player alike. The proof's 1,414 lines of C++ and `RunDriver` are gone;
  about 220 lines choose what a key uses, write the hints and change the view, until 2d's chooser. The room has a door, a hall, a switch, two lamps and a cup, and five script tests.
- **Every target of the row is met.** The door from either side: 0.0 mm off the place at the leaf, the palm 0.000 mm off the handle. Somebody behind it: it waits at a touch for 119 ticks and goes back, less than 1 mm into them (the measure's resolution). For ever: who opened it is free after 120 ticks more. The switch lights both lamps in one tick.
  The edge with the cup is refused. 300 objects cost 0.0025 ms a tick (target 0.2; Ryzen 7 5800X, other programs at 7 %).
- **How it looks:** beside 1c's pictures sitting, drawer and table look alike. Within 3.1's limits but worse than the driver: ankles 6.8 mm off (0.46), a standing foot 3.7 mm off its height (0.2, limit 5), 12.8 mm of air between legs and chair (26). Seen in stills only, on the PC.
- **Differs, worse:** a push while the hand is on its way to the chair frees after 80 ticks instead of 7, since 2.2's table lets a `once` in Enter end first; the proof test's limit went from 30 to 100 ticks. A push while sitting down frees after 254 ticks instead of 213 (first person 225 instead of 205). The check that a hint is there unless one is free soon counts 24 ticks from the press, not 30 from the start of the step,
  which is looser for a press late in the step. The folder cannot be taken until 3a, so its checks are gone until then (below). In first person the view no longer tips down to a handle.
- **Settled where 2.2 left room:** `at` and `rot` of a pose are a shift and turn from where the scene has the part, along the part's own axes; a pose without `time` takes that of the pose it leaves; `clear`'s `at` is the middle of the box. Whoever stands on a part goes along in the same tick. A part waits also when who rides on it would be pushed into
  somebody. Whether there is room to go along is asked at 12 places before anything begins (`no_room`). Loose things are pushed, and ignored by `clear` when they are debris. A state that follows another can be set by itself until the other changes. `hand any` takes the side the grip is on. Exits are looked for as they will be once `after` is made.
  `Interactions::resume` puts somebody straight into a `stay` (the proof's change of view; later a saved game).
- **After the review:** what an `after` changed never goes back: with somebody behind the chair its sitter's chair went back to `near`, where nothing could be done with it any more. Now it waits, and comes out when they have gone. A part whose pose has no time goes back at once with
  a door that turns back; it stayed in the pose that was given up. The random runs have a second room with a door, a latch, a switch, a lamp and a table, and look at the end whether every part is where its state is. Whoever walks into a moving leaf can be in it for one tick (28 mm at most seen), as with two people.
- **3a is done only when these are back**, as in 1c's `interaction_proof_tests` (`432de7c`), on object files: the drawer opened and closed with the folder in the left hand, the palm within 20 mm (`the_palm_stays_on_its_grip_while_things_move`); no joint jumping with the folder in each action
  (`no_joint_jumps_in_any_action`, 1.5 times the clips' largest step); `the_folder_goes_through_nothing` in both views (under 10 mm into any furniture, over 70 mm from a leg's bones); sitting with it, `legs_go_through_neither_chair_nor_table` "chair in, with the folder"; and the change of view with
  it in the hand (`the_other_view_keeps_everything`); a way out while it is taken (`every_action_can_be_left`), the hints and the same state for the same input with it.
- **Found on the way:** the proof's `Game.project` named engine release 14 and the editor, at 11, refused to open it; it says 11 now.
- **Left:** highlights, the list and the choice of the engine (2d), touch (2e), taking (3a). Two parts that meet each other do not wait; only characters are waited for.
- **Tests:** 22 more than after 2b; all 1628 pass with no compiler warning on Windows or Android (built, not run on the phone). Eight parts broken on purpose: seven were noticed, the eighth has its test now.

### Slice 2d, 2026-12-29: choosing

Done. In a scene with things to use the engine chooses one, outlines it, lists what can be done and takes the press; the proof runs on it. Figures and pictures: `docs/evidence/m14-choose/`. How it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Choosing"; for players: `docs/PLAYER.md`, "Using things".

- **Built:** `InteractionChooser` (`interaction_choice.*`, files of its own rather than `interactions.cpp`), the list in the player, the editor's Play and (without keys, until 2e) the phone; `Interact` and `InteractNext` by key and pad; `highlight` in `Game.project`; `suspend` and `resume`; two actions on one key told
  in the run's issues and Package Project's notes; `target`, `offers` and `way_out` in the state JSON; `interact` in input files and script tests, `expect actor target`, `marked` and `way_out`; `--capture-ui` and `--capture-size`. The proof keeps only its change of view.
- **Every target of the row is met.** Twenty things in reach: one target, one action a press; a slow whole turn takes all 20 things once each, never back; "Stand up" in all of 121 looks. The chooser costs 0.037 to 0.039 ms a tick with 300 objects, 20 in reach (Ryzen 7 5800X, other programs at 26 to 38 %): the target of 0.2 is met on average; the worst single tick was 0.12 ms there, and once 0.45 in earlier runs.
- **Leaving sooner** (what 2c left): a push while the hand is on its way to the chair frees after 7 ticks (80), while sitting down after 108 to 151, 114 at the moment 2c measured (254; first person 79; on the table 70 to 113), counted from the start of the step. No joint moves more than 1.12 times its clip's largest step (limit 1.5), and the chair is pushed in or stands out as it should.
  **This differs from 2.2's table:** a `once` whose first `set` is not made yet ends at once, and a `stay` goes up again from as low as it is instead of ending Enter. While the chair comes out it stays at 62: half way is no state, and back takes as long. When no exit is free at the push, it is tried once more when the character sits.
- **Differs from 2.3.** In third person the look is halfway between camera and character only while they agree; once the body faces a right angle away it is the camera's alone, or whoever stands with their back to a chair and looks at it could not choose it. A thing with nothing but grey lines counts 0.4 more, so
  the free chair wins over the blocked edge beside it. Grey are also lines refused because somebody else uses the thing or there is no room, not `clear` alone. A second press within 15 ticks does nothing. `PutDown` waits for 3a.
- **Looked at:** pictures at 1280x720 and 1640x720. Mended: hint lines too thin, the answer to a press under the list, the shooter's score and clock in the proof's first person. Still so: the list covers part of the character when the thing is right before it, and the table's edges have no outline, having no mesh.
- **Mended after the review:** a thing inside furniture with no `focus` point was never the target (when the focus is hidden the points hands go to are tried too); a grey line was marked though no press does it; `InteractNext` beside a single line and `Interact` while getting up were taken from scripts for nothing;
  a push while sitting down was lost when the exit was blocked just then; the middle of a thing without `focus` did not follow its parts.
- **Tests:** 24 more; all 1652 pass with no compiler warning on Windows or Android (built, not run on the phone). Three cases of `interaction_tests` now ask for the sooner way out. The random runs have 24 seeds instead of 20, and more turns at the door, since a push breaks off more. Who walks at a part that
  moves towards them, leaf or chair, may be in it for one tick, less than 5 cm, before it waits: a rule for every seed, with a case of its own (19.9 mm at most). Fifteen parts broken on purpose, fifteen noticed.
- **Not tried:** a real gamepad; the game by hand.

### Slice 2e, 2026-12-29: touch

Done, but not tried on the phone. In a scene with things to use the phone shows a button for each line of what can be done and one for the way out, and a tap on a thing uses it. Figures and pictures: `docs/evidence/m14-choose/README.md`, "Slice 2e". How it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Choosing"; for players: `docs/PLAYER.md`, "Using things" and "Touch controls".

- **Built:** places for five context buttons in `TouchControls`, whose texts alone change; taps in `TouchFingers`, by the times Android gives its touches; `InputFrame::line` and `tap`, which `InteractionChooser` does; `tap <right> <up>`, `interact "<action>"` and `interact leave` in input files and script tests; `--capture-touch`. `interactions.cpp` did not need a change.
- **Every target of the row is met,** in tests on the PC with fingers given to the phone's code. A thumb on the stick walks on through 60 changes of the buttons. No action is on two buttons. 200 ms and 10 dp is a tap, 201 ms or 10.25 dp a look, never both and never neither in 713 tries round the limits. At 1640x720 all five buttons
  are 116 x 44 dp and clear of each other, the stick's side, the pause button and the fixed buttons of every shipped layout. Among 300 things a tick with a tap that hits nothing takes 0.130 to 0.137 ms, one that begins a way across the room 0.06, one that shows the buttons of a thing there 0.30 to 0.31 and
  3.9 at worst, and one with these kept 0.02 and 1.7 at worst (Ryzen 7 5800X, 5 to 8 % in use).
- **Differs from 2.3.** `Interact`'s button does not become the first context button: it goes, and the lines have places of their own, since in the shooter's layout it is a circle of 24 dp, too small for a text. It comes back while nothing can be done, for scripts. The way out's place is the lowest, as in the list on the PC. The automatic layout left out `InteractNext` and `PutDown` already (2d).
- **Differs from the risks (a tap across the room):** a thing behind a table is not refused. `use` finds the way round corners since 2b, up to 10 m, so a tap goes there too; what has no way or is too far says so at once.
- **Settled where 2.3 left room:** the tap goes to the first thing its ray meets, else to the nearest focus within 25 dp that is not hidden. A thing with several lines, or one grey line, stays the target after a tap for 10 s, until the person walks 0.3 m away from it (not in the first 2 s), turns more than 60 degrees away or taps elsewhere. A finger does what its button said when it came down, once; it presses nothing that comes under it later.
  A tap in the middle of an action does nothing, nor one within 15 ticks of a press. The place of a button is dead for 0.3 s after it has gone. A short touch in the stick's drawn circle is no tap; on the rest of the stick's side it is, which the user should judge on the phone. A small ring marks the target, the phone having no outline.
- **The price of taps:** in a scene with things a look or a step begins 10 dp or 200 ms late (up to 250 ms and a frame for a finger that rests), then with all that was kept back; not in the stick's drawn circle, where a thumb walks at once. Whether that is felt only the phone can tell. Scenes without things are as before.
- **After review:** the second of a double tap on "Stop" opened the door behind the button; a thing tapped while walking lost its buttons in under 0.2 s; a re-grip of the stick was a tap; the tap went out from the camera of the lift and not of the touch; the time named was of taps that hit nothing.
  All mended, with tests. Measured properly, a tap that shows buttons across the room cost up to 7.5 ms and each tick after it 0.25, so the lines of a thing out of reach are now asked for once at the tap and then every 15 ticks.
- **Tests:** 21 more, four more in the proof's script tests; all 1673 pass with no compiler warning on Windows or Android (built, not run on the phone). Two old cases follow the new words: the message that lists the input verbs, and the example of `PLAYER.md`. Twenty-three parts broken on purpose, all noticed.
- **Not tried:** the phone: how the buttons lie under a thumb, whether 200 ms and 10 dp suit a finger, what a tap's tick costs there.

### Slice 3a, 2026-12-29: hands

Done, not tried on the phone. A thing can be taken, carried, put on a table or into a drawer, shut in, found again and taken out, standing and seated, and the proof has its folder back. Figures and pictures: `docs/evidence/m14-hands/`; to try it: `docs/evidence/m14-proof/README.md`; how it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Hands"; the numbers of `carry` and `place`: `006-scene-format.md`.

- **Every target of the row is met.** Table to drawer to hand to table goes standing (rules and proof) and seated, with the hands alone (rules only: in the proof no drawer is in reach of the chair). Shut in the drawer the folder is 0.0000 mm from its place in it, and not offered. Drawer and door are opened with the folder in the other hand in as many ticks as without. **2c's list is back** with 1c's limits: palm 0.000 mm on the drawer and 0.037 on the folder (1.128 in one frame of a put; limit 20), joints 1.37 times the clips' step (1.5),
  folder 0.0 mm inside furniture, walls and door in third person and 6.8 mm in first (10) and 92.2 mm from a leg's bones (over 70), legs and chair 12.8 mm of air. From one grip to the next: 1.08 times when the second is asked for as soon as the put is done, 38 ticks after the hand let go; 1.33 times with no tick between, the put cut short at its touch; 0.00 mm at the touch both times.
  Choosing among 300 things with something in the hand: 0.050 to 0.054 ms a tick where a spot is free (target 0.2; Ryzen 7 5800X, other programs at 24 to 68 %). Where nothing is: 0.061 to 0.073 before a full table, 0.152 to 0.157 with a thing of 6 cm, 0.086 to 0.090 before a free table nobody gets to. These are means: everywhere is looked at every tenth tick, and **that one tick costs more than 0.2**, up to 0.54, 1.75 and 0.84 ms.
- **Settled where 2.5 left room:** the held thing has one fixed place beside its holder in the scene, and only the picture has it in the hand. Where to stand and which of its four sides to grip follow from where the thing lies, so `take` and `put` need no `stand`. Standing they are done by the body, seated by the hands. A put asks for its spot again at the touch: taken meanwhile, the thing stays in the hand. Two people may use one table at once, a part that moves only one at a time.
  Who dies, falls or is removed leaves the thing on the floor beside them, never through a wall. `Interact` marks the way out before what is in the hand. An open drawer and what lies in it have each other's lines, or the folder hid "Close the drawer".
- **After the review:** a put looked past what was a child of the furniture, so a cup in a drawer or on a table as its child had the folder put through it: now everything solid counts, the furniture itself too. A full table cost 17 ms a tick (28 with a small thing) among 140 things that can be carried, now as above.
  A thing given another parent during its put ended the run with an exception. The folder went through the hall's wall and the open door when carried close by them (up to 100 mm; that way had not been measured): it is held before the chest there.
- **Differs from 2.3:** `PutDown` is on G but has no gamepad button by default, since X reloads there; the proof's `Game.project` gives it X.
- **How it is carried:** the arm swings with the clip's own arm instead of being held still, and changes to another way of holding before it meets furniture (a look 28 ticks ahead). Pictures only. In first person the thing comes nearer instead.
- **The proof's drawer is changed for it:** it opens 0.39 m in 0.72 s (0.30 in 0.57) and its bottom is higher, or the wrist does not get over the front.
- **Left:** the light switch refuses with the folder in the left hand ("The hands are full"): its file names the left hand, whose finger its point is measured for. Fingers do not close round what they hold. First person has no arms. `read`, pages and `hold_at chest` are 3b.
- **Tests:** 24 more, two of the proof's script tests new; all 1697 pass with no compiler warning on Windows or Android (built, not run on the phone). Old cases that follow the change: the default keys have G, and the proof's player is entity 79 and has `holding` in the state. Eight parts broken on purpose, all noticed.
- **Not tried:** the phone, and how it looks moving: seen in stills only.

### Slice 3b, 2026-12-30: reading and remembering

Done, not tried on the phone. The folder is read, standing and seated, with its page large on the screen, and what has changed in a scene can be kept as names and texts and put back in another run. Figures and pictures: `docs/evidence/m14-hands/`, "Slice 3b"; to try it: `docs/evidence/m14-proof/README.md`; how it works: `docs/architecture/007-materials-lighting-gameplay.md`, "Reading" and "Remembering".

- **Every target of the row is met.** The page is readable at 1640x720 between the stick and the buttons (looked at, standing and seated). Pages turn and reading stops by keys, gamepad and touch. In a chair the reading stops first and the next press gets up. Remembered, a new run, recalled: the same JSON for every object, at five moments of the proof, also while it is read and with the folder shut in the drawer, and at 217 ticks of a day's work in the rules' own room.
- **What it looks like:** both palms at most 0.002 mm from their points, the page 3 to 4 degrees from the face, 0.0 mm of the folder inside furniture on a round with reading in it, 42.9 mm at most in a tick on the way standing and 49.3 seated (70). Seated its highest corner stays 164 mm below the middle of the skull on the way and no point of it comes nearer to that than 197 mm.
- **Keys:** `Interact` turns on and stops after the last page, `InteractNext` turns back, `PutDown` stops. On the phone three buttons that keep their places.
- **The light switch,** which 3a left: a `hand` line can name the other hand too (`hand left button or right button_right`), with a point measured for its finger. The right hand turns the light on with the folder in the left, with the same clip mirrored.
- **Differs from 2.4:** a thing's place is remembered as position and whole turn, not `x z yaw`, or it would not come back bit for bit; `floor` in the world for what lies in no place. A state cannot be called `at`.
- **Settled where 2.4 left room:** in the middle of an action a `stay` counts as left, so a folder being read is remembered shut and in the hand. The page and who sits where are not remembered. What the scene has no longer is left out with an issue.
- **From the review:** a double press that stops the reading, by any key or button, no longer also gets up or puts the folder down (it did). A lamp without a key follows its switch when recalled (it stayed dark). Seated the folder went up beside the face; it now goes at the chest's height. The editor gives a page's picture back when Play stops. The documents said one can walk while reading: a new push to walk stops it, as 2.2 has it.
- **Left:** seated, the elbow goes up behind to the shoulder's height while the folder comes and goes. A lamp with a key that was put into the scene after a save does not follow its switch until that is used. Nobody keeps the texts yet, that is Milestone 15's; the headless state shows them (`remembered`). A page that is a picture was seen once in a changed copy of the proof; its loading has a test, the proof itself has none. No hand turns the page. Fingers still do not close.
- **Tests:** 23 more, and four of the proof's script tests; all 1720 pass with no compiler warning on Windows or Android (built, not run on the phone). 3a's checks for joints and furniture have a round with reading too. Nine parts broken on purpose, all noticed.
- **Not tried:** the phone, and how it looks moving: seen in stills only.

### Slice 4, 2026-12-30: scripts

Done. Scripts hear what is done with a thing, change its states and have characters use things; and one document says how to make a thing from nothing. How to: `docs/INTERACTIONS.md`; the functions: `docs/SCRIPTING.md`, "Interactive objects"; figures: `docs/evidence/m14-scripts/`.

- **Every target of the row is met.** A request made in `tick` takes the first step of the walk, and tells "begin", in that tick. The document is a whole small project (a cabinet that is locked until a note is read, a chair, somebody who shuts what was left open): a test writes its files out, plays its three script tests, with boxes and with the mannequin, and plans its package. No finding on the shipped scripts.
- **Refusals and mistakes:** what cannot be done now is an answer with a reason and a sentence that names what is missing; a wrong name, or an entity that is no such thing, is an error that lists what there is. One for nil says where it comes from.
- **Nobody stays held:** a script that fails, destroys the thing or the character, cancels or asks for more, in every callback of a chair; one stopped in the debugger, also when its tick is given up there.
- **An old fault mended:** since Milestone 6 a script could not destroy what has children: the whole removal of that tick failed with "Entity does not exist". Now all of it goes, and what a destroyed character carried is laid down. The review found it; the first tests used things of one entity.
- **Costs:** 300 changes of state with their 300 callbacks 0.88 ms a tick, `can` 5.8 us (Ryzen 7 5800X, other programs at 34 to 53 %).
- **Added to 2.7:** `engine.interact.find(key)`, without which a script could not get at a thing by its key. `can` and `use` give three values, and `use` begins at once when asked in `tick`. An action that comes `first` has its own begin and end. "end" also comes when somebody is called away after the change was made: the door is open, the note in the hand. A refusal says so when it is what comes `first` that cannot be done. What callbacks change is told in the next tick, so two things that change each other never keep a tick from ending.
- **Differs from 2.7:** its example sets the lock in `start`. That comes again after each load, over what was remembered, so the document puts start values into the `INTERACT` record.
- **The checker** knows keys, actions, states and values, by reading the object files' and scenes' own lines. It does not know which object a name is asked of: an action that only another object has passes.
- **Guide:** the topics `interactions`, `seats` and `carrying`, each with an object file to copy that a test plays, and a line for each function: an agent in a game's project has the guide, not the engine's documents. Doors, seats and things to take lead there now, no longer to `scripts` or `missing`.
- **Left:** no tool writes an `INTERACT` record yet (5b), nor shows one in the editor (5a). The proof's room has no script of its own.
- **Tests:** 36 more; all 1756 pass with no compiler warning on Windows or Android (built, not run on the phone). Existing cases that follow the change: the guide's questions about doors and seats, its number of topics, and the test of the stubs, which now looks at every value a function gives. Of five parts broken on purpose three were noticed at once; one had no test and got one; the last, looking again for new things in `find`, makes no difference today, since a copy has no key.
- **Not tried:** the phone, and how the document's room looks moving: two stills with the mannequin only.

### Slice 5a, 2026-12-30: the editor

Done. A thing is made usable, seen being used and fitted in the editor, without a number typed. How to: `docs/EDITOR_GUIDE.md`, "Make things usable"; figures and pictures: `docs/evidence/m14-editor/`.

- **Every target of the row is met, in a hidden editor.** A plain chair becomes something to sit on by a button, is previewed, and its point is dragged from above; making, dragging, placing and changing a state are one undo step each (undoing the making takes the component off and leaves the new file, as with any new asset; the button pressed again writes another); every other byte of the file stays, comments too. One drag moves the point of 40 chairs (acceptance 9).
- **With a real mouse too** (2026-12-30, with the user's word): `Tests/RealInput/milestone14_interactions.ps1` passes 13 of 13. Its first run failed only at closing, for the script had not saved the scene and the editor asked; it saves now. So acceptance 11 is met. It is a script's hand, not a person's who is new to it.
- **Built:** *Interactive Object* in the Inspector; points in the picture (arrows, a figure, dots, boxes), each with a word on what it is; the panel **Interactions** with a sentence for each action and point and what is wrong beside it; the preview, with a slider and its parts; **Create > Place Object**; object files as text in the Script Editor; a changed file taken in at the next tick of Play, from the editor or another program.
- **Settled where 2.9 left room:** the preview is a run of a copy of the scene without scripts, whose pictures are drawn in place of the entities, so it shows what the game does and the scene never changes; 7 to 35 ms in the proof's room, the first 142 to 145 (Ryzen 7 5800X, five runs, all programs at 48 to 87 % of the CPU). What is wrong is asked of such a run too, 0.3 s after the last change: 4.3 to 5.5 ms there, 25 to 27 ms with 300 more chairs. A file is saved when the hand lets go. Undo of a drag moves only that point back if somebody else wrote the file since, and leaves the step out if they moved the point itself, which it reads the file to know. It writes the old text back to the letter, even one with a mistake, so no step can stand in the way of older ones. Undo waits for Stop, as all undo does. In Play the panel says what is wrong now: what a changed file has mended is taken out, what happened stays.
- **Added to 2.9:** the buttons **Something to Sit On**, **Something to Carry** and **A Switch**, without which "made without typing a number" could not be: they write a file with points placed by the model's size, whose front has to be its +Z. A scale that is the same in all directions (0.002 to 10) is reckoned with, so the room for a person stays a person's; a stretched model is refused with what to do: group it (`Ctrl+G`) and make the group interactive.
- **An old fault mended:** in a view from above, a thing dragged by its middle went 997 m down, points and entities alike: ImGuizmo took OpenGL's depth for another. The first drag of a chair's seat from above found it.
- **Left:** the tools over MCP (5b). There is no button for a door or a drawer, which need parts that move: those begin with a file. The proof's own files name no models, so placing one gives points and nothing to see, and the editor says so. Focus (`F`) followed at once by a view from above left the old picture under the name "Top" in one hidden run; not looked into.
- **Found in review and mended:** undo stood still for good behind a file that had had a mistake; the buttons took a scaled model's metres for the file's; mended problems stayed listed during Play; undo could overwrite a move by another program not seen yet; a previewed object stood still while it was dragged itself; and a drag rounded coordinates it did not change.
- **Tests:** 36 more (`editor_interaction_tests` 25, reload 7, object files 3, `editor_ux_tests` 1); all 1792 pass. Every source of the engine, the tests and the games was compiled again on the final code, with no compiler warning on Windows or Android (built, not run on the phone). One existing case follows the change: it expected "the editor cannot place one yet", and now has the object placed and taken back. Of eight parts broken on purpose five were noticed; the other three got stricter tests and are noticed now. So are all five of the review's corrections in the code, and the view from above, when taken out again.
- **Not tried:** the phone, and a person who has never seen an object file.

### Slice 5b, 2026-12-30: MCP

Done. An assistant makes a usable thing, sees and measures how the body fits it, uses it in Play and writes its test, without a scene or object file by hand. How to: `docs/MCP.md`, "Fitting an object to the body", and the guide's topics `fitting` and `reaching`; the recorded run: `docs/evidence/m14-agent/`.

- **The row's target is met, with one reserve.** A cupboard that was not there before was made, fitted by 16 previews, opened and shut in Play and tested headless (1 passed), over the tools alone. It was made by the agent that wrote the tools, which knew the format and had two files of the proof as examples; no other agent could be started here. The review repeated it with a chest and a wall cupboard, and what did not suffice is mended (below). A breakpoint in `on_interact` does not hang `interaction_use`: it answers `stopped at Safe:4`, and the action goes on with `debug_continue` (in the run and in a test).
- **Built:** `interactions_list`, `interaction_use`, `interaction_set`, `interaction_preview` (45 tools now); `entity_create` with `object`, by 5a's Place Object; `.object` files and `Tests/<name>.test` in `script_read`, `script_check` and `script_write`, a changed object file being an undo step; `Interactive Object` as text in `entity_get` and `entity_set`; `asset_assign` and `asset_info` for object files; `ui` for `viewport_capture`; what is wrong with a scene's objects in the answers.
- **Settled where 2.9 left room:** the preview is 5a's, with a camera of its own that keeps out of walls, and numbers beside the picture: palm to grip, what the arm has left, feet over the floor, hips over the seat, and limbs inside things, now and at their worst over the whole action, and `to_mend` in words. Limbs are looked for by colliders and measured against what is drawn, since a table is one box for its collider and a sitter's knees are rightly under it. `interaction_use` runs the ticks itself until the action is over, also in a paused game, which it leaves paused.
- **Not measured by the numbers:** head and hands, and things without a collider. An empty `to_mend` is no promise that it looks right.
- **An old fault mended:** the check at the start of a game measured the grip of `close` with the door as the scene has it, shut, and reported a miss of 9 cm that nobody would ever see. It now has the parts where the action's `when` wants them. The recorded run found it, by a test that failed. It then also told of the cabinet in `docs/INTERACTIONS.md`, whose handle was 5 cm out of reach for who shuts it, and whose door the forearm went through; that example has new points.
- **Found by the run and mended:** no document had a whole character file; two answers named what does not exist or left out what is wrong. The list is in the evidence's README.
- **The proof's own door:** the preview says that the left forearm of who opens it goes 2.9 cm into the wall beside it (tick 146). Not looked at closely and not changed: the proof's scene and files are compared with their references.
- **After the review:**
  - Feet sank 5.1 cm into the floor on the way up from every low grip, 5.5 cm for who walked off: the crouch fades for 0.2 s, and the feet were the clips' again before that. A fault of slice 2b that the new numbers showed. An IK chain has a `floor` now (`TwoBoneIK::Floor`), which holds until the clip is gone: 0.1 cm, and 1.4 cm from the walk's own clip.
  - `to_mend` tells of a hand that is on no grip at the touch, when the door would open by itself; the guide's advice led there for high grips, and has the times for each height now.
  - The preview from `above` stays under a ceiling; `script_write` names the file it made; `entity_set` with another object file drops what that has not, and answers with `problems` and `problems_elsewhere`; a refusal names `leave: true`, not a Lua call; the guide shows two calls of a tool that is used for two things.
- **Tests:** 15 more (`editor_remote_tests` 12, `physics_scene_tests` 1, `interaction_figure_tests` 2), with the fixed lists of tools and topics extended; all 1807 pass. Every source was compiled again without a compiler warning on Windows and Android (built, not run on the phone). Of six parts of the tools broken on purpose all six were noticed.
- **Not tried:** the phone, real input, a person's own MCP client, and an agent that has not seen this code.

### Slice 6a, 2026-12-30: compressing when packing

Built and tested; **no game gets compressed textures yet**. Until 6b teaches the renderer the formats, a project with the line `textures compressed` is packed as one without it, with a warning, so every pack that is made can be played (`player_draws_compressed_textures` in `cook.h` is the switch for 6b). Failing instead would have stopped who writes the line early. How to: `docs/PLAYER.md`, "The package"; the numbers: `docs/evidence/m14-textures/`.

- **The row's targets:**
  - Packed twice, the same bytes: yes, with the cache, without it and from any number of threads (tests, and the full room).
  - Each block size decoded again: the table is in the evidence. At the sizes of decision 6 the means are 1.65 of 255 for colour at 6x6, 3.46 for masks (occlusion, roughness and metal in one picture) at 6x6 and 5.01 degrees for normals at 5x5 (2.45 at 4x4). For the pictures the lab had too they are its numbers again.
  - Ten models with one wood pack it once: yes, and an eleventh use as a file of the project shares it.
  - The player links no encoder: `the_player_links_no_texture_encoder` looks in both players.
  - A project without the line packs the bytes it packs today: the three games' packs have the SHA-256 of slice 0's references.
- **Built:** `texture_cook.*`, `texture_codec.*` and `glb_pictures.cpp` in `Engine/Package`; `block_texture.*` in `Engine/Assets`, the files a pack holds, without an encoder; the `.meta` keys; `--textures astc|bc|none`; the cache; `Saved/` ignored by Git and left out of the APK's list of files; the tool `texture_cook_report`.
- **Settled where 2.10 left room:**
  - 4x4 for the normals alone is `texture.compress_normals = high`, in an image's `.meta` or a model's for the pictures inside it.
  - One image with two uses gives two textures. In the pack a short text with the image's path and id names them by use, so nothing that refers to it changes. A model's picture becomes `engine-texture:<file>` in its JSON.
  - Pages that are read (object files) stay uncompressed; on a PC `high` and `small` are the same as `auto`; `off` leaves the file as it is, also its size.
  - Models are taken apart with our own JSON reader, in `glb_pictures.cpp`, not in `gltf_importer.cpp` as the row has it; one that cannot be taken apart safely keeps its pictures, with a note.
  - As in the lab: mips, normals (x in colour, y in alpha), encoder and effort. Different: a mask's alpha is dropped, and the encoder is built for SSE4.1 and not AVX2, which is 1 to 14 % faster with the same bytes and would shut out old processors.
- **Slower than thought:** the full room takes 145 to 153 s the first time, not the lab's 72 s, which were worked out from easier pictures; 1.1 s from the cache; BC 4 s. The blocks are 194.0 and 260.0 MiB, as planned. Packs grow a little (the Physics Shooter 26.7 MiB for 22.2): PNG and JPEG are smaller than blocks on disk, not in memory.
- **For 6b:** give `import_glb` the pack's pictures (`PackedImages`), read a texture set where an image is asked for, say in one sentence that a pack is for the other kind of chip (`is_astc`), and set the switch.
- **Found in review and mended:** packing asked the processor for AVX where SSE4.1 and POPCNT are enough; a model that is refused half way left its textures in the pack with nothing to name them; Cancel waited for the level in work, seconds for a large picture, and now takes milliseconds; an `.Obj` got a note about pictures it cannot have; and the errors of masks were measured one channel at a time, which made them look less than half as large.
- **Tests:** 23 more (`package_tests` 17, `asset_tests` 5, `runtime_tests` 1) and `--textures` in the command-line test; all 1830 pass. No compiler warning on Windows or Android (built, not run on the phone). Of ten faults put in on purpose nine were noticed at once; the tenth, a picture used as colour and as mask sharing one file, has a test now. Four of the review's corrections taken out again (Cancel, the two halves of the refused model, `.Obj`) are noticed.
- **Not tried:** the phone, a picture on the screen, an encoder on another processor. Old files in the cache are never cleared away; the folder can be deleted.

### Slice 6b, 2026-12-30: drawing compressed textures

Built and tested on the PC. **The phone was not connected** (looked for at the start, in the middle and at the end), so every phone line of the row and of 2.11 is pending, and no ASTC texture has been drawn by the engine yet: this PC's card reads none. Numbers, pictures and the steps for the phone: `docs/evidence/m14-textures/README.md`.

- **The row's targets** (Ryzen 7 5800X, RTX 3080, 1080p, other programs at 7 to 13 % of the processor):
  - The full room's textures within 5 % of 2.10: BC **260.0 MiB** on the card, measured (260; uncompressed 1,440). ASTC 194.0 MiB in the phone's pack (194), on the phone **pending**.
  - The same picture after the renderer is made again: yes, by a test on the PC, with the same memory; on the phone pending.
  - The budget of 2.11 on the phone, line by line: **pending: phone not connected**. The APK, the script and a table to fill in are ready for slice 8.
- **No second copy:** what the full room keeps decoded in main memory falls from 1,089 to 9 MiB, the most the player uses from 2,108 to 211 MiB or a little more, the start from 2.7 to 1.7 s. A picture takes as long as before.
- **The look:** captures of compressed against uncompressed packs differ by 0.23 to 0.83 of 255 on average, and by eye not at all; three times enlarged a grey floor has a faint speckle of BC1. Normal maps turn the same way and are lit from the same side, also held as a phone has them (x in red, y in alpha), which a test draws in BC3.
- **Built:** `packed_texture.*` in `Engine/Assets`; the formats, mips and shared pictures in `DesktopRenderer.cpp`; `normalIn` in the two materials; `textures_problem()` in `Engine/Player`, asked by the player, `--headless --capture`, the Android host and both of Dead Signal's programs; `--compressed` in `generate_full_room.py`; `full_room_apk` with textures of full size.
- **Settled where 2.10 left room:**
  - `TextureData` has no block formats and mips in it, as the row has it, but the places in the pack. The renderer reads a file when it uploads it, and again after Home, so nothing is kept.
  - One file is on the card once for each color space, however many models show it. `largest_assets()` names it for each of them, so its lines can add up to more than there is.
  - The switch `player_draws_compressed_textures` and `CookOptions::undrawn` are gone rather than set: nothing would ever turn them off.
  - A pack for the other kind of chip stops the player with a sentence that says how to package it again. A run that draws nothing plays it. One texture that is damaged or missing is white, and told of once. On a phone the sentence is drawn on the screen, by our own host and by Dead Signal's: until this slice **neither drew why a game could not start**, only the log had it and the screen stayed black. A test draws that screen on the PC; on a phone it has not been seen.
  - A use that packing did not foresee gets the nearest picture, but never a normal map's: where only that is there, it is white and told of (before the review it stopped the renderer).
  - `--checks` of the room's generator adds `still_room.scene` and `still_textures.scene`, where nothing moves, to photograph on the phone before and after another app, with the PC's captures beside them. The first script would have photographed a moving camera and no normal map.
- **Tests:** 12 more (`instanced_drawing_tests` 6, `asset_tests` 3, `player_tests` 2, `package_tests` 1); all 1842 pass. 6a's test that a project with the line is packed as without it now asks that only such a project gets compressed textures. No compiler warning on Windows or Android. Of 14 faults put in on purpose 12 were noticed at once. The 13th, `--capture` not asking whether the pack fits the chip, is noticed since the test was made stricter, and so is the window not asking, a 15th. Not noticed: a change of `normalIn` left out of the comparison that decides what to set again. It does no harm, as another normal map is another texture, which is compared too.
- **Without the line nothing changed:** seven captures by slice 1c's player and by this one, not one pixel different; the three games' packs have slice 0's SHA-256.
- **Not tried:** everything on the phone; an AMD or Intel card. The phone's line for interactions has no app or scene yet that could measure it (slice 7 has the first).

### Slice 6c, 2026-12-30: loading in steps

Built and tested on the PC. **The phone was not connected** (looked for at the start, in the middle and at the end), so the time to the first picture and the longest stop there are pending. Numbers, raw logs, pictures and the steps for the phone: `docs/evidence/m14-loading/README.md`.

- **The row's targets** (Ryzen 7 5800X, RTX 3080, 1080p, other programs at 6 to 19 % of the processor):
  - No frame over 100 ms while the full room loads: **met in 58 of 60 runs, missed in two** by a single picture each, of 219 and 187 ms; the median run's longest is 69 ms, compressed 50. A series before the review's changes had one of 60, with 239 ms. These look like the driver's first `SwapBuffers`, which takes 100 to 280 ms, falling on a later picture: only the runs with such a picture had their first one early. That is not proven, as none of them was taken apart, and two of the long times were inside our own step that gives assets to the GPU and waits for the driver.
  - Headless JSON as before: yes, the three games' references byte for byte, and the same after loading in 1, 7 or 40 steps.
  - The mannequin's clips: **8.48 MiB less** (at least 5), counted.
  - On the phone, from Play to playing in 10 s and no stop over 500 ms: **pending: phone not connected**.
- **Beside the target:** the Physics Shooter has one picture of about 160 ms in every run, for one model with five PNGs of 2048, and a scene of four such models has five of 150 to 200. An asset is the smallest step. On the phone such a model would take longer still; compressed textures should take most of it away, as in the full room, but that was not measured for this game.
- **The start:** the loading screen after 0.5 s, the full room after 3.2 s (compressed 1.8). Before, the window showed nothing for 2.7 s (1.7): loading takes 0.15 to 0.46 s longer now.
- **Built:** `content_loading.*` in `Engine/Runtime` (lists a scene's assets and loads them for a time); `Loading::InSteps` in `PlayerGame`, used by the player and the Android host; `prepare()` and `render_ui()` in the renderer; `hud_loading()`; `LoadingLog`, whose lines are in the perf log and as a sentence in the player's log and logcat.
- **Settled where the design left room:**
  - Loading does not end with the last file but when the scene is on the graphics card, its shaders compiled: else the first frame would stand for all of that. So after Home the phone shows the bar as well, where it stood still before.
  - 2.11 wants the additive build of a clip "only when used". Taking the difference while playing instead changed poses by up to 7e-5, which a test holds to 1e-6. So it is built for the clips the game itself layers (those with "hit" in the name, `src/clip_names.h`, which the flinch is found by too), and any other that is layered takes the difference then. **The editor shares this:** the Animation panel's Layer button takes the difference while playing for every clip without "hit", and may show it up to 7e-5 off the game's own way of building it. The saving is 8.48 MiB, more than the 5.5 computed.
  - The keys go only in a player. The editor keeps them.
  - A scene a script asks for is read at once and refused as before; the old run stays, standing still, until the new one starts, and goes on if it cannot. Both scenes' assets are in memory for that moment, as they were before. The loading screen comes only after a quarter of a second.
  - The time loading took is not played, no choice is offered meanwhile, and losing the window then pauses the game.
  - Pictures of pages are still read when somebody reads the page.
  - Dead Signal does not use `PlayerGame` and loads as before.
- **Mended after the review:** a scene that names no material, effect or object file was not loaded in steps at all (one picture of 666 ms with four models; now one step a model); pictures of the loading screen counted as frames of the game in a `--perf-log` without `--perf-run`; a scene that could not start was logged as "Loaded".
- **Tests:** 18 more (`player_tests` 8, `runtime_tests` 5, `animation_tests` 2, `instanced_drawing_tests` 2, `headless_tests` 1); all 1860 pass. No compiler warning on Windows or Android. Of 6 faults put in on purpose 4 were noticed at once, a fifth since a test was made stricter; the sixth was code that did nothing, and is gone.
- **Not tried:** everything on the phone; a window that is shown; an AMD or Intel card.

### Slice 7, 2026-12-30: the room

Built and tested on the PC; `room_apk` is built and **not installed**, so criterion 1 is met on the PC by the recorded run and pending on the phone, and the user's word on how it looks (criterion 2) is open for both.
Numbers, pictures and what was mended: `docs/evidence/m14-room/README.md`.

- **The row's target:** every line of 3.4's table works. 3.4's round is recorded, 60 seconds with an `expect` after each step; the lines it does not pass by (the door from inside, the chair for itself, the locked drawer, the folder put down standing, all of them
  with the folder in the hand where that can be) are a second plan. Both are played on every full test run with keys, a gamepad and touch. In their actions the palm is at most 4.7 mm off its grip, a standing foot 5.1 mm off the floor,
  a foot on its way 21 mm in it, no limb more than 6.8 mm in a thing, and the folder in nothing, the person included.
- **Not met: an arm goes into walls, the chair and the open door while the player walks close by them.** The body keeps 0.30 m away and the walk's elbows swing wider. A wider body did not fit through what there is to do.
  Walking to a thing is walking too. A foot goes up to 56 mm through the floor for some ticks as somebody stops (the walk fades into standing), as in Third Person.
- **Built:** the template `Room` (generator, eight kinds of object, one script, README, 12 script tests); the start screen and the pause menu say the keys a game binds, on a phone what the thumbs do; `proof_stills --record`, and its worst values of `body_fit`.
- **Changed in the engine, drawing only:** seated, a hand with nothing to do stays in the lap, and a hand that takes a thing comes from above (`interaction_figures.cpp`).
- **Where the design left room:** the player starts in the garden, within reach of the door, so that the first list says what to press. The door's stand point moves back with the opening. The door is 1.06 m wide: at 0.96 m a carrying arm went into the wall. Taking and putting reach 0.6 m, not 0.9: further the arm does not get, and
  the folder jumped 22 cm. The engine's own 0.8 is too long for the Mannequin too; it was left, as was the 0.9 of the proof's folder.
- **Plain:** everything but the Mannequin and its clips is boxes in one colour, without textures or sound.
- **Tests:** 5 more (`project_template_tests` 4, `player_tests` 1), and the template's own 12; all 1865 pass. No compiler warning on Windows or Android. Put in on purpose and noticed: another key or none for "use", the old place to shut the door from the garden, the folder read too near the chest.
- **Not tried:** everything on the phone; a real gamepad; first person in this room; the player's and the phone's start screen as drawn (the editor's was looked at). The editor's says "Walk, run and jump", as for every game without a clock or targets, though nobody jumps here.

### Slice 8a, 2026-12-30: ready for the phone, documents, draft report

The part of slice 8 that needs no phone; 8b measures on it and closes the report. **The phone was not connected,** so every phone line stays pending. Numbers, the script and its empty table: `docs/evidence/m14-phone/README.md`; the draft: `docs/MILESTONE_14_REPORT.md`.

- **Interactions, 300 objects, on the PC** (2.11: at most 0.2 ms a tick): **0.134 to 0.136 ms as a mean, but 37 to 39 % of the ticks take longer,** 2 of 3,600 over 1 ms, 1.66 ms the longest (Ryzen 7 5800X, RTX 3080, other programs at 7 to 8 %, 5 runs of 3,600 ticks). A tick that looks for a target takes 0.232 to 0.244 ms for that alone (three runs with clocks built in), so it is these 1,600 of 3,600 ticks that miss. On the phone (1 ms) **pending**.
- **Built:** `generate_full_room.py --interactive` (`tools/room/interactive_room.py`): the full room with a file and a key for each object and somebody who takes, carries, puts and marks for ever; it is in `full_room_apk`. The time is in the perf log (`interactions_ms_mean` and after it) and in a line of its own of the phone's log every 10 seconds.
- **Mended:** with something in the hand, "is there room?" was asked anew every tick where there was room, 0.35 ms on average and up to 1.4 each time; 3a kept only the answer "no". Now both hold for 10 ticks, a press asks at once, and after one that is refused the line says why at once. 17 ticks over 1 ms became 2 or 3. Not mended: the rest of a tick that chooses, a little over half of which is asking all 300 things where they are.
- **For 8b:** `phone_run.py` does every pending line of 6b, 6c, 7 and 2.11 in one go and goes on where it was stopped; it installs and measures again when an APK was built again, and looks for the largest room that holds by every line of 2.11 that missed; it has 23 tests against a phone that is not there, and reads slice 0's real logs. The full room is built under the District's package now. `Room.apk` is new and needs a tap.
- **Documents:** read against the code. Wrong were `docs/testing/README.md` (the full room's textures, GameNetworkingSockets "blocked", which report is the current one, the counts of 23 test programs, three programs of this milestone missing) and two lines of `ENGINE_FEATURES.md`. The correction in `MILESTONE_13_PLAN.md` that row 8 asks for was made when that milestone closed (`af0129c`).
- **Tests:** 2 more (`interaction_tests`, `player_tests`); all 1867 pass. No compiler warning on Windows or Android; all six APKs are built from this code (`docs/evidence/m14-builds/`).
- **The review found nine points; all were taken.** The phone's script could say that the room held when memory, loading or interactions had missed, did not look whether textures are kept twice, never installed an APK that was built again, and stopped if no window had the focus for a moment. The new
  test of room that goes did not meet a kept answer, and the line went on offering what a press had just been refused. Numbers without a log were measured again: "1.0 ms each time" was wrong. `docs/testing/README.md` was still stale, and the older phone steps of 6b and 6c are now a pointer.
- **Not tried:** everything on the phone; the phone's script on a real one.

**Not checked while drafting:** everything marked reasoned; the seat, grip and point numbers of the examples (only the drawer's reach was worked out from the clips); the
encoder's speed and quality; what is really inside the paid clip libraries, and whether the second library's joints have our mannequin's names; and
the lines Milestone 13's debugger is changing now. (Slice 0 has since measured which formats the phone and the PC offer, what the outline costs on the phone and how much memory one app may use there, and slice 1b where the lean of `PickUp_Table` is: above.)
