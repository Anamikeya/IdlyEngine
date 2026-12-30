# Interactive objects

A chair that is sat on, a cabinet that opens, a note that is taken and read: how to make one from nothing, with text files alone. The
engine does the rest: it outlines the thing, lists what can be done with it, walks the character there, turns it, puts its hand
on the handle, moves the door, and lets go again.

The files below are a whole small game. Write each to the path above it, and it runs as it stands; the engine's tests do just that
(`the_examples_in_interactions_md_are_played`). Every line an object file can have is in
[architecture/006-scene-format.md](architecture/006-scene-format.md), "Object files"; every function for scripts in
[SCRIPTING.md](SCRIPTING.md), "Interactive objects".

1. [What it is made of](#what-it-is-made-of)
2. [A cabinet that opens](#a-cabinet-that-opens)
3. [A chair to sit on](#a-chair-to-sit-on)
4. [A note to take and read](#a-note-to-take-and-read)
5. [A script that notices, and one that acts](#a-script-that-notices-and-one-that-acts)
6. [Trying it](#trying-it)
7. [Making it look right](#making-it-look-right)
8. [With an open editor, over MCP](#with-an-open-editor-over-mcp)
9. [When it does not work](#when-it-does-not-work)

## What it is made of

| | |
|---|---|
| **An `.object` file** in `Assets` | What this kind of thing is: its **states** (`door closed open`), its **parts** that move with them, **points** where one stands and grips, and its **actions**. Any number of things in the game share one |
| **An `INTERACT` record** in the scene | "This entity is one of those", with its own name, the **key**, and the states it starts with |
| **A character** | Any entity with the `character_mover` or `player` behavior. With a model it has an `.object` file too, which says where its arms are |
| **A script**, only if something shall happen besides | It hears what is done (`on_interact`, `on_object_state`), changes states and has characters do things |

**A condition is a state, not a function.** Whether a cabinet can be opened is asked every tick, to draw the list. So the file says `when lock
unlocked`, and a script changes `lock` at the moment something happens.

## A cabinet that opens

It is locked at first. Whoever tries it hears so.

**`Assets/objects/cabinet.object`**

```text
ENGINE_OBJECT 1
name "Cabinet"
state door closed open                       # the first value is the one it starts with
state lock unlocked locked
part door "Door"                             # the child entity called "Door"
pose door door closed at 0 0 0               # part, state, value: how far it is from where the scene has it
pose door door open at 0 0 0 rot 0 -100 0 time 0.8
point front at 0.36 0 0.71 yaw 180           # where one stands: before it, beside the door's swing, looking at it
point side at 0.10 0 0.85 yaw 180            # to shut it, nearer to the open door
point handle on door at 0.52 1.0 0.03        # moves with the door
point edge on door at 0.56 1.0 0             # what one takes hold of when it stands open
point focus at 0 1.0 0                       # what the player looks at, and where the list stands

action open "Open the cabinet"
  when door closed and lock unlocked
  stand front
  enter reach                                # the character's own clip for something at this height
  hand right handle or left handle from 0 to 0.5   # lets go before the door has turned past the arm
  set door open at touch                     # when the hand is there
action try "Open the cabinet"
  when door closed and lock locked
  stand front
  enter reach
  hand right handle or left handle
  say "It is locked."
action close "Close the cabinet"
  when door open
  stand side
  enter reach
  hand any edge from 0 to 0.8
  set door closed at touch
```

- Positions are metres in the entity's own space: +Y is up and **+Z is its front**. `yaw 180` looks back along -Z, at the thing.
- A part's points are in the part's space. The entity "Door" is at the hinge, so that turning it swings the door; the panel one sees is its child.
- A part that moves and has a collider needs a **kinematic** body, or it stays solid where it was. `BODY 5 kinematic` below.
- `hand any` is the hand on the grip's side, or the other when that one holds something. `hand right handle or left handle` says which comes first. `from 0 to 0.5` are the seconds the palm goes along with the grip; without it, until the action is over.

The project, with the `.meta` file that gives each asset its id. The id is any 16 hexadecimal digits no other asset has; scenes name the asset by it.

**`Game.project`**

```text
ENGINE_PROJECT 1
name "Interactions"
start_scene "Scenes/room.scene"
```

**`Assets/objects/cabinet.object.meta`**

```text
version = 1
id = 0000000000000c01
```

**`Scenes/room.scene`** (the note, the chair, Ann and the scripts are of the sections below)

```text
ENGINE_SCENE 8 19 18
ENTITY 1 0 "Sun" 0 5 0 -0.5 0 0 0.8660254037844386 1 1 1
ENTITY 2 0 "Floor" 0 -0.5 0 0 0 0 1 10 1 10
ENTITY 3 0 "Cabinet" 0 0 -1 0 0 0 1 1 1 1
ENTITY 4 3 "Cabinet Body" 0 0.6 -0.27 0 0 0 1 0.6 1.2 0.5
ENTITY 5 3 "Door" -0.3 0 0 0 0 0 1 1 1 1
ENTITY 6 5 "Door Panel" 0.3 0.6 0 0 0 0 1 0.6 1.16 0.04
ENTITY 7 0 "Table" 2 0 -1 0 0 0 1 1 1 1
ENTITY 8 7 "Table Block" 0 0.375 0 0 0 0 1 0.8 0.75 0.6
ENTITY 9 7 "Note" 0 0.757 0.15 0 0 0 1 1 1 1
ENTITY 10 9 "Sheet" 0 0 0 0 0 0 1 0.15 0.01 0.2
ENTITY 11 0 "Chair" -2 0 0 0 0 0 1 1 1 1
ENTITY 12 11 "Seat" 0 0.225 0 0 0 0 1 0.45 0.45 0.45
ENTITY 13 11 "Back" 0 0.7 -0.2 0 0 0 1 0.45 0.5 0.05
ENTITY 14 0 "Player" 0 0 2 0 1 0 0 1 1 1
ENTITY 15 14 "Player Body" 0 0.85 0 0 0 0 1 0.4 1.7 0.25
ENTITY 16 0 "Ann" 2 0 2.5 0 1 0 0 1 1 1
ENTITY 17 16 "Ann Body" 0 0.85 0 0 0 0 1 0.4 1.7 0.25
ENTITY 18 0 "Eye" 0 1.6 5 0 0 0 1 1 1 1
COMPONENTS 31
LIGHT 1 directional 1 1 1 85000 10 25 35 1
MESH 2 cube 0.6 0.6 0.6 0.8 0 - - - 1 1
COLLIDER 2 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615
INTERACT 3 0000000000000c01 "objects/cabinet.object" "cabinet" 1 lock locked 0
SCRIPT 3 0000000000000c05 "Scripts/Cabinet.lua" 0
MESH 4 cube 0.5 0.35 0.2 0.7 0 - - - 1 1
COLLIDER 4 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615
BODY 5 kinematic 0 0 0 0 0 0 0 0 1 0 0 0
COLLIDER 5 box 0.3 0.6 0 0 0 0 1 0.3 0.58 0.02 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615
MESH 6 cube 0.6 0.45 0.3 0.7 0 - - - 1 1
MESH 8 cube 0.5 0.35 0.2 0.7 0 - - - 1 1
COLLIDER 8 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615
INTERACT 7 0000000000000c0a "objects/table.object" "table" 0 0
INTERACT 9 0000000000000c04 "objects/note.object" "note" 0 0
SCRIPT 9 0000000000000c06 "Scripts/Note.lua" 1 cabinet e 3
MESH 10 cube 0.9 0.9 0.8 0.9 0 - - - 1 1
INTERACT 11 0000000000000c03 "objects/chair.object" "chair" 0 0
MESH 12 cube 0.6 0.45 0.3 0.7 0 - - - 1 1
COLLIDER 12 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615
MESH 13 cube 0.6 0.45 0.3 0.7 0 - - - 1 1
BODY 14 kinematic 0 0 0 0 0 0 0 0 1 0 0 0
COLLIDER 14 capsule 0 0.9 0 0 0 0 1 0.5 0.5 0.5 0.3 0.6 1000 0 0 0 0 18446744073709551615 18446744073709551615
BEHAVIOR 14 character_mover 1 speed 1.5
MESH 15 cube 0.2 0.4 0.7 0.7 0 - - - 1 1
BODY 16 kinematic 0 0 0 0 0 0 0 0 1 0 0 0
COLLIDER 16 capsule 0 0.9 0 0 0 0 1 0.5 0.5 0.5 0.3 0.6 1000 0 0 0 0 18446744073709551615 18446744073709551615
BEHAVIOR 16 character_mover 2 speed 1.5 input 0
SCRIPT 16 0000000000000c07 "Scripts/Tidy.lua" 1 cabinet e 3
MESH 17 cube 0.7 0.3 0.3 0.7 0 - - - 1 1
CAMERA 18 60 0.05 300 1
BEHAVIOR 18 third_person_camera 2 distance 2.6 height 1.5
```

In that scene, for a thing that can be used:

- `INTERACT <entity> <id> "<file>" "<key>" <n> <state> <value>... <m> ...`: the cabinet's key is `cabinet`, and **one** state starts otherwise than the file says,
  `lock locked`. A key is unique in the scene; one that nobody asks for by name may be empty, `""`.
- After the states come links, here none (`0`). `INTERACT 62 ... "lamp" 0 1 light "switch" light` is a lamp whose `light` follows that of the thing with the key `switch`: a light
  switch needs no script.
- The entity itself has no scale: what one sees are children with a scale of their own. Points would be scaled too, and a stretched entity shears them. (The editor's buttons reckon with a scale that is the same in all directions.)
- Characters have a capsule on a kinematic body, 1.8 m high here. Their feet are at the entity's zero.

With the editor open these files are read when a project is opened. It does not notice a scene file you change, and its next save overwrites it: close it, or change
the scene with its own tools. Over MCP nothing has to be closed: [below](#with-an-open-editor-over-mcp).

## A chair to sit on

What one stays in is `kind stay`: `enter` leads into it, `loop` goes on until they get up, `leave` leads out.

**`Assets/objects/chair.object`**

```text
ENGINE_OBJECT 1
name "Chair"
point before at 0 0 0.62 yaw 0               # stands before it, the back to it
point seat at 0 0 0.33 yaw 0                 # where the feet are while seated
point focus at 0 0.7 0

action sit "Sit down"
  kind stay
  stand before
  hold seat                                  # the body is held here, whatever is solid there
  posture sitting                            # its name; a character's own file says how high the eyes are then
  enter "Sitting_Enter"                      # clips of the character's model
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit before                                # where to get up to: `stay` always needs one
```

**`Assets/objects/chair.object.meta`**

```text
version = 1
id = 0000000000000c03
```

Several `stand` or `exit` points are several ways: the first in the line that is free is taken, and of the `stand` points one with a clear way to it before one that needs a way round. A chair that is pulled out first has another action, `pull`, and `first pull` in `sit`:
`Samples/InteractionProof/Assets/objects/chair.object`.

## A note to take and read

What is carried needs its `size`, where it is in the hand (`carry hand`), and actions of the hands alone (`uses hands`), so that one can walk or sit meanwhile.

**`Assets/objects/note.object`**

```text
ENGINE_OBJECT 1
name "Note"
size 0.15 0.01 0.2                           # its box, and its middle is the entity's zero; +Z is the side one takes it by
carry hand at 0 0.02 -0.08                   # in the left hand; the right has it mirrored
carry chest at 0 -0.1 0.33 rot 45 180 0      # while it is read
state seen no yes
point left_edge at -0.06 0 0
point right_edge at 0.06 0 0
page "The cabinet sticks. Lift the handle first, and it opens."

action take "Take the note"
  kind take
  when self free                             # nobody has it
  from standing sitting
  uses hands
  reach 1.2
  enter reach
  take any at touch
action read "Read the note"
  kind stay
  when self held                             # the one who asks has it
  from standing sitting
  uses hands
  hold_at chest
  hand left left_edge
  hand right right_edge
  read                                       # shows the pages large on the screen
  set seen yes at 0.3                        # seconds from the beginning
action put "Put the note down"
  kind put
  when self held
  from standing sitting
  uses hands
  reach 1.2
  enter reach
  put at touch
```

**`Assets/objects/note.object.meta`**

```text
version = 1
id = 0000000000000c04
```

Things are put down on a `place`. The table has one, and nothing else:

**`Assets/objects/table.object`**

```text
ENGINE_OBJECT 1
name "Table"
place top at 0 0.75 0 size 0.8 0.4 0.6       # the middle of its floor, and the room over it
```

**`Assets/objects/table.object.meta`**

```text
version = 1
id = 0000000000000c0a
```

## A script that notices, and one that acts

Object files know nothing of the story. That is what scripts are for, and most need only the two callbacks, on the script of the thing itself:

- **`on_interact(action, phase, actor)`**: a character does something with it. `phase` is `"begin"`; for a `kind stay` `"loop"` once they are there; and always one of `"end"`
  (it was done: the door is open, the note in the hand, also when they were called away right after that) or `"cancelled"` (it was not). An action that comes `first` is told of by itself.
- **`on_object_state(name, value, before)`**: a state has changed, whoever changed it.

Both come at the end of the tick in which it happened. Who has read the note knows how the cabinet opens:

**`Assets/Scripts/Note.lua`**

```lua
local Note = { properties = { cabinet = Entity() } }

function Note:on_object_state(name, value, before)
  if name == "seen" and value == "yes" then
    self.cabinet:set_object_state("lock", "unlocked")
  end
end

return Note
```

**`Assets/Scripts/Note.lua.meta`**

```text
version = 1
id = 0000000000000c06
```

**`Assets/Scripts/Cabinet.lua`**

```lua
local Cabinet = { properties = { tries = 0, opened_by = "" } }

function Cabinet:on_interact(action, phase, actor)
  if phase ~= "end" then return end
  if action == "try" then
    self.tries = self.tries + 1
    if self.tries == 2 then engine.game.announce("Perhaps there is a trick to it. Is there no note?") end
  elseif action == "open" and actor.valid then
    self.opened_by = actor.name
  end
end

return Cabinet
```

**`Assets/Scripts/Cabinet.lua.meta`**

```text
version = 1
id = 0000000000000c05
```

A script can also have a character do something, as the player's key does: the character walks there and does all of it. Ann shuts the cabinet five seconds after it was opened, unless
somebody else has.

**`Assets/Scripts/Tidy.lua`**

```lua
local Tidy = { properties = { cabinet = Entity(), patience = 5.0 } }

function Tidy:start()
  self.open_for = 0
  self.why = ""
end

function Tidy:tick(dt)
  if self.cabinet:object_state("door") == "closed" then
    self.open_for = 0
    return
  end
  self.open_for = self.open_for + dt
  if self.open_for < self.patience or engine.interact.current(self.entity) then return end
  local begun, reason, text = engine.interact.use(self.entity, self.cabinet, "close")
  if not begun then
    self.why = reason .. ": " .. text -- Somebody stands there, say. Asked again in the next tick.
  end
end

return Tidy
```

**`Assets/Scripts/Tidy.lua.meta`**

```text
version = 1
id = 0000000000000c07
```

- **What cannot be done now is an answer, not an error.** `use` and `can` give `false`, a reason (`"unavailable"`, `"not_clear"`, `"in_use"`, `"busy"`, `"hands_full"`, `"no_room"`, `"too_far"`)
  and a sentence for you: *It cannot be done now: 'open' needs lock unlocked, and it is locked*. A mistake is an error, and says what would work: *'cabinet' has no action 'opne'; its actions are open, try and close*.
- **A use takes many ticks.** Asked for in `tick` it begins in that tick; in a callback or `late_tick`, in the next. `engine.interact.current(actor)` says how far it is.
- **The actor may be gone.** Things are destroyed in the same tick too: ask `actor.valid` before you use it. A thing may destroy itself in its own callback, or whoever uses it, and a script may fail there: whoever was busy with it is let go, and what a destroyed character carried is laid down.
- **What a state is at the beginning belongs in the scene's `INTERACT` record.** `start` runs in the first tick, and `set_object_state` there is a change like any other: `on_object_state` comes, and a door is seen swinging unless you
  give `true` for "at once".
- **`engine.interact.find("cabinet")`** gives the thing with that key. A copy made with `engine.spawn` has no key: keep the entity that `spawn` returns.
- **`engine.interact.suspend("talking")`** takes the list and the outline from the screen, so that E is yours; it lasts until `engine.interact.resume("talking")`.

## Trying it

**`Tests/room.test`**

```test
test "The cabinet is locked until the note has been read"
tick 5: use "cabinet" try
tick 5: expect log has no "Interactions:"     # nothing is wrong with the object files and the scene
tick 5: expect "Cabinet" script tries is 1 within 300 ticks
tick 300: use "cabinet" open
tick 301: expect actor refused is unavailable
tick 310: use "note" take
tick 310: expect actor left_hand is note within 300 ticks
tick 600: use "note" read
tick 600: expect object "cabinet" lock is unlocked within 100 ticks
tick 690: interact leave                      # stops reading; the note stays in the hand
tick 700: use "cabinet" open
tick 700: expect object "cabinet" door is open within 400 ticks
tick 1000: expect "Cabinet" script opened_by is "Player"

test "Ann shuts what was left open"
scene "Scenes/room.scene"
tick 5: use "note" take
tick 200: use "note" read
tick 290: interact leave
tick 300: use "cabinet" open
tick 300: expect object "cabinet" door is open within 400 ticks
tick 500: axis move_x 1
tick 500: expect object "cabinet" door is closed within 1200 ticks

test "One sits down on the chair, and gets up again"
tick 5: use "chair" sit
tick 5: expect actor posture is sitting within 400 ticks
tick 400: press MoveForward
tick 400: expect actor posture is standing within 200 ticks
```

Then, in the engine's folder:

```powershell
.\engine_player.exe --test C:\Games\Interactions
.\engine_player.exe --headless C:\Games\Interactions --ticks 60 | Out-Host
```

The first plays the tests ([SCRIPT_TESTS.md](SCRIPT_TESTS.md) has all their lines), the second gives what there is after a second: `issues` in it says what is wrong with an object. `engine_player.exe --project C:\Games\Interactions`
opens a window to play it: walk with W A S D, look with the mouse, E does the marked line, Tab marks the next, G puts down.

## Making it look right

In the editor, **Window > Interactions** shows the points of the selected object in the picture, plays each action without starting the game, and lets you drag a point until it looks right, which changes its line here
([EDITOR_GUIDE.md](EDITOR_GUIDE.md), "Make things usable").

These characters are boxes, and a box has no hands: every action takes half a second and moves nothing but the door. For a person who reaches for the handle:

1. Take the mannequin with its clips from `Samples/PhysicsShooter/Assets/models/Mannequin.glb`, and from `Samples/InteractionProof/Assets` the files `objects/mannequin.object` and `Animation/Proof.animgraph`, each with its `.meta`, into the
   same folders of your `Assets`.
2. In the scene, take the boxes away that stand for the bodies, or the mannequin stands inside one: here the lines `ENTITY 15`, `MESH 15`, `ENTITY 17` and `MESH 17`. Then give each character the four lines below. The number after the first word
   is the character's own entity, 14 for the player and 16 for Ann. The counts change with them: `ENGINE_SCENE 8 19 16` and `COMPONENTS 37`.

```scene
MESH 14 cube 1 1 1 0.65 0 3587bebaf186dc15 "models/Mannequin.glb" - - 1 1
ANIMATOR 14 - "Idle_Loop" 1 1 0 1
ANIMGRAPH 14 b8b6514ed23fc61a "Animation/Proof.animgraph"
INTERACT 14 2d5316b96872538f "objects/mannequin.object" "" 0 0
MESH 16 cube 1 1 1 0.65 0 3587bebaf186dc15 "models/Mannequin.glb" - - 1 1
ANIMATOR 16 - "Idle_Loop" 1 1 0 1
ANIMGRAPH 16 b8b6514ed23fc61a "Animation/Proof.animgraph"
INTERACT 16 2d5316b96872538f "objects/mannequin.object" "" 0 0
```

3. `enter reach` now picks a clip by the grip's height over the floor (0 to 0.7 m crouched, 0.7 to 1.1, 1.1 to 1.6), and the arm goes the rest of the way. A model of your own needs a file of its own with its bones: the lines `arm`, `leg` and
   `reach` ([006-scene-format.md](architecture/006-scene-format.md)).

What makes the difference, in this order:

- **Where one stands.** 0.5 to 0.7 m from the grip, and the grip to the side of the hand that takes it, not before the belly. Nearer, the elbow goes into the body; further, the arm does not get there.
- **Room.** Somebody is 0.6 m wide, and the elbows of the Mannequin's walk nearly a metre: a doorway wants 1.1 m, or an arm goes into its side. The way there, the place to stand and the swing of a door must be free of colliders, else the action is refused (`no_room`) or the door goes back.
- **`rot` on a grip** turns the hand: +Y is the back of the hand, the fingers point along -Z.
- **`time` on a pose.** A drawer takes about 0.7 s, a room's door 2.
- **How far an arm gets.** A `take` or `put` whose `reach` is longer than the arm lets somebody stand too far off, and the thing jumps into the hand. For the Mannequin 0.6 is right, standing at a table; without the line it is 0.8.
- **A door pulled towards who opens it** goes through them if they stand still. Give the stand point to a part without a mesh that a `pose` moves back with the opening: `Templates/Room/Project/Assets/objects/door.object`.
- **A clip's length.** `set ... at 1.0` is seconds from the start of `enter`; `at touch` is when the hand is there, and always right with `enter reach`.

Things to copy, all in `Samples/InteractionProof/Assets/objects` (`engine_player.exe --interaction-proof` plays them): `door` (from both sides), `drawer` (with a place inside), `chair` (pulled out and pushed in), `table_edge`,
`switch` and `lamp` (a link, and parts shown by a state), `sideboard` (a place), `folder` (carried and read, with parts of its own).

## With an open editor, over MCP

An assistant connected to the editor ([MCP.md](MCP.md)) needs no scene file by hand:

1. **The parts.** `script_write` with `"asset": "objects/cabinet.object"` writes the file above, or says which line is wrong; its `.meta` is made with it. Then `entity_create` with a `name`, `"object": "objects/cabinet.object"` and a `position` makes the
   entity with its key and a child for each `part` line, here "Door". A part line may say what it looks like, `part door "Door" model "models/door.glb" collide box`; without a model the child is empty.
2. **What one sees.** Give the children their place, a mesh, colliders and, if they move, a kinematic body with `entity_set`; boxes go under them with `entity_create` and `parent`.
3. **Whether it fits.** `interaction_preview` plays an action and answers with a picture and with numbers: how far the palm is from the grip, the feet from the floor, the hips from the seat, and what the body goes into. `to_mend` names what is
   wrong. The numbers need a character file on the character (above); the topic `reaching` of the tool `guide` has one for the Mannequin. Move the point in the file, and ask again.
4. **Whether it works.** `play`, then `interaction_use`: it runs the ticks until the action is over and says how it went. `interactions_list` says what can be done and why not.
5. **That it stays so.** `script_write` with `"asset": "Tests/cabinet.test"`, `scene_save`, `tests_run`.

## When it does not work

| What you see | Why |
|---|---|
| Nothing is outlined | The file was refused: run the game `--headless` and read `issues`, or ask `interactions_list` for `problems` (the log has them too, after `Interactions:`), which names the file, the line, what it found and what it expected. Or the character stands too far off, or looks elsewhere |
| A line is grey, or `use` is refused | The third value of `engine.interact.can` says what is missing |
| The door opens and people walk through where it was, or against it where it is no more | A part with a collider and no kinematic body |
| It goes back by itself | Somebody or something stood in its way for two seconds |
| The character stops half way and gives up | The way is blocked, or the `stand` point is in a wall or over a hole |
| A script's callback never comes | The script is not on the entity with the `INTERACT` record, or the name is misspelt: `scripts_check` finds both a name near a callback and an action, state or value that no object file has |
