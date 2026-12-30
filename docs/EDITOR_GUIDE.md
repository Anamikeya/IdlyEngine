# How to use the editor

A guide to working in the editor, from starting it to playing your scene. Every key named here is the default, and all of them can be
changed. The full list is in `EDITOR_SHORTCUTS.md`. To build the editor, see `build/building.md`.

## Start it

A preset build puts the editor in `build\<preset>\bin`:

```powershell
build\windows-msvc-release\bin\engine_editor.exe --sample
```

| Option | What it does |
|---|---|
| (none) | Opens an untitled scene with one cube, and treats the current folder as the project |
| `--sample` | Opens the Physics Shooter sample |
| `--project <folder>` | Uses this folder as the project, and opens the start scene its `Game.project` names; without one, a scene with one cube (the Message Log says why when a `Game.project` cannot be read or its start scene is not there) |
| `--scene <file>` | Loads this scene at the start, instead of the start scene |
| `--config-dir <folder>` | Keeps settings in this folder instead of `%APPDATA%\GameEngine\` |

With no options, the current folder matters: imports go to its `Assets` folder, and `Untitled.scene` saves there too. Choose a project
first if you mean to keep your work.

Closing the main window asks about unsaved changes. Closing the black console window behind it ends the editor at once, without asking.

## What's on screen

| Panel | Use it to |
|---|---|
| **Toolbar** | Create, undo, save and play. It also holds the scene file path and the Move, Rotate or Scale choice |
| **Scene Hierarchy** | See, find and arrange everything in the scene |
| **3D Viewport** | Look around, select and move things, and play |
| **Inspector** | Change the values of what's selected. It shares its place with the next two, so click its tab if another is in front |
| **Lighting** | Set the sky, exposure and shadows for the scene |
| **Material Editor** | Change the material selected in the Asset Browser |
| **Effect Editor** | Change the particle effect selected in the Asset Browser |
| **Animation** | Preview, scrub and mark the selected animator's clips. Closed until **Window > Animation** opens it, and it floats |
| **Interactions** | See what can be done with the selected object and where one stands, sits and reaches, preview each action, and make an object interactive. Closed until **Window > Interactions** opens it, beside the Inspector |
| **Asset Browser** | Import, find and use models, images, materials and HDR images |
| **Message Log** | Read what the editor has told you, filtered by severity |
| **Console** | Type commands and change settings |

Drag a tab to move a panel. **Window** turns panels on and off, saves a layout with **Save Layout...**, and restores the original with
**Reset Layout**. Panels stay inside the main window, because separate OS windows aren't supported yet.

**To learn the keys as you go:** hover over a button to see what it does and its shortcut, and hold `F1` or `?` to see the keys that
work where the mouse is. You can also press `Ctrl+Shift+P` and type part of a command's name.

## Make your first scene

1. Open **Project... > New Empty Project...** in the toolbar, type a folder path and press Enter. This creates the folder, an `Assets`
   folder and `main.scene`.
2. Open **Create...** and add a **Floor**, then a **Cube**. The cube is selected and sits on the floor.
3. With the mouse over the viewport, press `W` and drag the red arrow to move the cube to one side.
4. Open **Create...** and add a **Falling Sphere**. It appears 3 m above the center of the floor.
5. Press `Ctrl+S` to save. A message in the bottom-right corner confirms it.
6. Press `Alt+S` to simulate. The sphere falls and comes to rest on the floor. Press `Esc` to stop, and it goes back to where it started.

A plain **Cube** has no collider, so the sphere would fall straight through it. To make something solid, use **Falling Cube** or **Floor**,
or add a collider with **Add Component** in the Inspector.

A collider's **Shape** can also be **Mesh** or **Hull**, with a **Model** to build it from. **Mesh** follows the model's
triangles exactly, for floors, terrain and buildings; it only works on something that does not move (no Rigid Body, or a
static one), and the Inspector refuses it on a body that moves. **Hull** wraps the model's points like shrink-wrap, with
no hollows, and works on anything, so a crate or a rock can fall and roll. When one is selected the viewport draws its
edges; with colliders shown, the others are drawn as boxes around them. In a scene with over 2,000 colliders, only those
within 50 m of the camera and those of the selection are drawn, and a line at the viewport's top left says so.

## Move around the viewport

The mouse must be over the viewport.

| Input | Action |
|---|---|
| Hold RMB, then `W` `A` `S` `D` | Fly |
| Hold RMB, then `Q` / `E` | Fly down / up |
| Hold RMB, then `Z` / `C` | Widen / narrow the view while held |
| RMB + wheel | Change flying speed |
| Shift while flying | Move three times as fast |
| Alt + LMB drag | Orbit around the selection |
| Alt + RMB drag | Dolly |
| MMB drag, or Alt + MMB drag | Pan |
| LMB drag | Move forward and back, and turn |
| LMB + RMB drag | Move up, down and sideways |
| Wheel | Zoom |
| `F` | Frame the selection |

| Key | Action |
|---|---|
| `Alt+G` / `Alt+H` / `Alt+J` / `Alt+K` | Perspective / front / top / side view |
| `Alt+4` / `Alt+3` / `Alt+2` | Lit / unlit / wireframe |
| `G` | Game view, which hides the editor's helpers |
| `F11` | Maximize the viewport |
| `Ctrl+0` to `Ctrl+9` | Save this camera position as a bookmark |
| `0` to `9` | Go back to a bookmark |

The two buttons at the viewport's top left choose the view and what it shows, such as the grid, shadows and colliders. The controls at
the top right set snapping and camera speed.

## Select and change things

Click to select, and Ctrl+click to add to or remove from the selection. In the Scene Hierarchy, Shift+click selects a range. `Ctrl+A`
selects everything and `Esc` deselects.

Press `W` to move, `E` to rotate and `R` to scale, or `Space` to go to the next one. ``Ctrl+` `` switches between world and local axes.

| While dragging the gizmo | Effect |
|---|---|
| Hold Alt when you start | Copy the selection and move the copies |
| Hold Shift | The camera follows what moves |
| Hold `V` | Snap to the nearest vertex |
| Press `Esc` | Cancel the drag |

**Snapping:** use **Grid**, **Rot** and **Scale** at the viewport's top right, with the value beside each one. `[` and `]` change the
grid size.

**Exact values:** keep the mouse button down on the gizmo and type a number.

| Type | Result |
|---|---|
| `x3` | Moves 3 m along X from where the drag began |
| `z-1.5` | Moves 1.5 m back along Z |
| `y90` on a rotate ring | Turns 90 degrees around Y |
| `2` on the center of the scale gizmo | Scales to twice the size |
| `2` on an arrow or ring | Goes along that handle's axis |

Press Enter or release the button to confirm, `Esc` to cancel, and Backspace to edit. Deleting everything you typed hands control back to
the mouse. The number is always an amount from where the drag began, not a final position. To set a final position, use the Inspector.
A plane handle needs an axis letter first, and the whole typed drag is one undo step.

**Other edits:** `Ctrl+D` duplicates, `Ctrl+C` and `Ctrl+V` copy and paste, `F2` renames, `Delete` deletes, `Ctrl+G` groups, `H` hides and
`Ctrl+H` unhides everything. `End` drops the selection onto the surface below it.

**Undo:** `Ctrl+Z` and `Ctrl+Y`. **Window > Undo History** shows every step, and clicking one jumps there. Selecting, hiding and bookmarks
aren't undo steps. A scene the editor opens as it starts (`--scene`, `--sample`, the project's start scene), or with a
project chosen in the Project Browser or with **File > Open Project**, starts with an empty history. The history keeps the newest
128 scene changes, and beside them the newest 128 material edits, 128 effect edits and 128 clip event edits: the 129th
of a kind drops the oldest of that kind, which can no longer be undone. The first time that happens for a kind the
Message Log says so with a warning naming the step; later drops of that kind are quiet until the history starts empty
again (the editor starts, or a project is opened). Opening a scene with **File > Open** is itself an undo step and
does not start the history again.

**What's selected** has an orange line around its outer edge, lighter orange for the others when several are selected. The line follows
the model's silhouette only. No box is drawn, and no edge inside it. It shows even where something else hides the model, and selecting a
group outlines its members. The game's own view shows no outline.

### Instance sets

An instance set is one object that places its mesh many times, for a level's many equal pieces. The Scene Hierarchy has one row for
it, with the count: `Building_07: 412 instances`. Clicking a piece in the viewport selects that instance alone, and Ctrl+click adds or
takes one; clicking the row selects the whole set, and Ctrl+click on a piece of it then takes the whole set away. The gizmo, `F`, `End`, `V`, `Ctrl+D`, `Ctrl+C`, `Delete` and `H` then do to the
selected instances what they do to objects, each one undo step. Copying some and pasting makes a new set of only those.

In the Inspector, **Instance** holds the selected instances' places in their sets, those of every selected set together, and
everything under it is the whole sets': **Select whole set** goes there. **Instance Set** has what its pieces collide with (see below), whether they cast
shadows, how many there are and how many are hidden, with **Show** to bring those back. **Add Component > Instance Set** turns an
object with a mesh into a set of one.

**Collides as** says what every piece of a set is to physics: characters, falling things, shots and hordes. **None**: nothing. **Box**: the
box around its model, turned and scaled with it; right for most buildings and the cheapest. **Hull**: the model shrink-wrapped, with no hollows.
**Mesh**: its triangles exactly; not for mirrored pieces. A built-in sphere is a ball by Hull or Mesh, and then needs one scale along every axis.
Pieces stand still: under an object whose Rigid Body moves they do not collide. The Inspector and the Message Log name a piece that cannot
collide, and why; the others still do. With colliders shown, pieces are outlined as other colliders are, but of a selected set too only those within 50 m
once there are over 2,000. A game may move a set or change its pieces while it plays: a piece costs its group of at most 128 to be
built again, a move of the whole set all of its pieces, every tick it moves.

A horde takes the upright box round every box collider and every piece, however they are turned. On a large level, or one of turned walls,
arches and hulls, give one object the **horde_navigation** behavior: the horde then goes round the colliders' own outlines and through an arch that collides
as Mesh, no frame waits for the whole level's ways to be found, and with `avoidance` its agents steer clear of each other. `tile` and `cell` can stay as they are;
a larger `cell` shuts narrow gaps (at 2 m those under about 4.5 m), never opens a wall. A closed model that collides as Mesh is solid to the horde like any other, but
do not put a spawner itself inside one: ground where a spawner, a target or the player starts stays open, and what appears there cannot get out.
`area_x` and `area_z` keep the horde within that many metres of the object, 0 for the whole level.

- **Edit > Break Out Instances** turns the selected instances into objects of their own, where they stand. An object always casts
  shadows, so one from a set that casts none gains one.
- **Edit > Gather into Instance Set** puts the selected objects into one set: into the set selected with them, or a new one. They need
  the same Mesh Renderer, no children, and nothing else but the collider a set gives (its box, its hull or its triangles).

**Unhide All** and **Show** also reach hidden instances that an undo or a redo would bring back: they come back shown. After Play,
instances stay selected, except those of a set the game numbered anew and any chosen in another level it had loaded.

An instance has no name and no parent of its own, so `F2` renames the set, and **Group** and **Move to Root** need whole objects.

## Arrange the scene

In the Scene Hierarchy:

- Drag a row onto another to make it a child. **Move to Root** in the right-click menu undoes that.
- Double-click a row to frame it in the viewport.
- Use the search field and the **Mesh**, **Light**, **Camera** and **Physics** buttons to filter the list.
- Use the eye icon to hide a row, and the lock icon to protect it from selection in the viewport.
- Right-click empty space for **New Folder**. Folders only organize the list here, and don't affect the scene or the game.

## Edit values in the Inspector

Drag a number to change it live, holding Shift for fine steps or Ctrl for coarse ones. Click a number to type one. With several objects
selected, an edit reaches all of them, and values that differ show as "Multiple Values".

- **Add Component** and **Remove** add and take away parts such as lights, bodies and colliders.
- **Search properties** and **Modified** narrow down what's listed.
- The arrow beside a changed value resets it.
- Right-click a value to copy, paste, reset or add it to Favorites.
- **Lock** keeps showing this object when the selection changes.

## Use assets

**To import**, drop a file on the window, or type its path at the top of the Asset Browser and press Enter. Imports run in the
background, and a long one shows a progress bar with Cancel. Files are copied into the project's `Assets` folder.

Supported files are `.glb`, `.obj`, `.png`, `.jpg`, `.tga`, `.ppm` and `.hdr`, up to 64 MB. Re-export `.gltf` models as self-contained
`.glb` files. A skinned or animated model brings its skeleton and animations with it; hold the mouse over it in the Asset Browser to
see how many joints it has and the names of its animations, and see **Animate models** below. A model that needs more than 256 bones
to draw is refused, and a vertex moved by more than 4 joints keeps the strongest 4.

**Levels of detail.** A model gets coarser versions of itself, drawn when it is small on the screen, if its `.meta` file (a text file
beside the model) asks for them: `lod.count = 3` (1 to 4 with the model itself; 1 is none), and if you like `lod.ratio` (the share of
triangles kept from one to the next, 0.5) and `lod.error` (how far a level may stray, as a share of the model's longest side, 0.01).
Press **Rescan** after changing them. They change only the picture, never collision or how a game runs. Measure before you rely on them:
each level in use is one more thing to draw, and a scene of small models can get slower.

**Compressed textures** are for packing only: while you edit, every texture is as you made it. The line `textures compressed` in
`Game.project` asks for them, and the `.meta` of an image or a model says how strongly (`texture.compress`, `texture.compress_normals`,
`texture.max_size`): `docs/PLAYER.md`, "The package". The editor never shows them, so look at the package too. It plays on the kind of
graphics chip it was made for, PCs unless you say otherwise.

If you add files to `Assets` yourself, press **Rescan**.

| To | Do this |
|---|---|
| Put a model in the scene | Drag it to the viewport, or double-click it |
| Use an asset on the selected object | Select it, then press **Assign to selection** |
| Fill an Inspector field | Drag the asset onto the field, or pick from the field's list |
| Find the asset an object uses | Press `Ctrl+B` |
| Find anything by name | Press `Ctrl+P` |
| Rename or move an asset | Press `F2`, or right-click it. Slashes move it to another folder, and references follow |
| Use an asset by its name | Type its package name, such as `/Game/Textures/Brick`, in a field's list and press Enter |
| See the browser over everything | Press `Ctrl+Space`, and `Esc` to close it |

**Package names.** Every asset also has a name in Unreal's style: `/Game`, then its folder and file name without the extension, so
`Assets/Textures/Brick.png` is `/Game/Textures/Brick`. Hold the mouse over an asset to see its name. Names ignore upper and lower case, so
`/game/textures/brick` finds the same asset. If two assets in one folder share a name apart from the extension, add the extension
(`/Game/Textures/Brick.png`) to say which. Scenes still store each reference by the asset's ID, so names are for finding and typing.

**Redirectors.** Moving or renaming an asset leaves a small `.redirect` file at its old path saying where it went, so anything that
still uses the old name, such as a scene you don't have open, still finds it. **Fix Up Redirectors (N)** appears in the Asset Browser
while there are any (also in the command palette). It rewrites every scene file in the project, the open scene (one undo step; save it
afterwards), and the materials and effects that use an old path, then deletes the redirectors. A redirector that leads nowhere, or
round in a loop, is kept and reported.

**Materials:** type a name beside **New material** and press it. Double-click a material to open it in the Material Editor, or press
`Ctrl+E` to open the selected object's material. Material changes save themselves when you release a control, and they can be undone.

## Add particle effects

A particle effect is a `.effect` file in the asset folder: how particles are born, move, change and look. An entity
plays one through a **Particle Emitter** component. Particles are only for show: they never push anything, score or
change the scene, and a run plays the same with them or without them.

1. Type a name in the Asset Browser's name field and press **New effect**. The effect is selected and its Effect Editor
   opens with a double-click.
2. Press **Place in scene** in the Effect Editor, or drag the effect onto the viewport. An emitter appears and starts
   playing at once. **Create... > Particle Emitter** does the same with the effect selected in the Asset Browser.
3. Change values in the Effect Editor. Dragging shows the change on every emitter using the effect, and releasing saves
   it to the file as one undo step.

| Part of the Effect Editor | What it sets |
|---|---|
| Emission | How long one cycle lasts, particles per second, a burst at the start of each cycle, and how many may live at once |
| Motion | Lifetime and speed (min and max), the spread cone around the emitter's up axis, a start sphere, acceleration (gravity by default), drag, spin, and stretch, which draws streaks along the velocity for sparks |
| Floor | Particles can bounce on a flat floor at a height, keeping some of their speed |
| Look | **Additive** adds light (sparks, flashes); **Alpha** covers what is behind (smoke, dust). Strength above 1 blooms. An image replaces the soft round dot |
| Size and color over life | Up to eight keys each: a time from 0 (birth) to 1 (death), then a width or a color with alpha |

**Restart** starts every emitter again. **View > Play Effects** turns the preview off while editing; Play and Simulate
always run their own particles from the beginning, and Stop throws them away. **View > Restart Effects** is also in the
viewport's view menu.

In the Inspector, a Particle Emitter can be told not to play by itself, in which case gameplay fires it, not to loop, and
to scale its rate. The shooter's **Impact Effect Template** works this way: give it an emitter and every hit fires that
effect along the surface it struck.

## Write scripts

A script is a Lua file in the asset folder that runs on the entities whose **Script** component names it, in Play and
Simulate. Its properties show in Details, where each entity can have its own values. [`SCRIPTING.md`](SCRIPTING.md) is
the reference: what a script declares, what the engine calls, and what a script can do.

1. Type a name in the Asset Browser's name field and press **New script**. It makes `Scripts/<name>.lua` from a template
   that names every function the engine calls.
2. Double-click it, or press **Edit Script** in Details, to open it in the **Script Editor**, a tab beside the Asset
   Browser. Lua is colored and lines are numbered. A moment after you stop typing, the text is checked: a mistake is
   shown in red with its line, and its line is marked. What the script checker advises (Milestone 13), such as a
   misspelled name of the engine, is listed in amber above the text, and its lines are marked amber: click a row to go
   there. The list follows the project too: name the missing action in Project Settings and its row goes. Advice stops nothing: such a script is saved, played and packaged like any other, and Play says once in the
   Message Log how many warnings the scripts it runs have. The functions and properties it declares are listed above the
   text; click a function to go to it, and rest the pointer on **Properties** for all of them. Beside the line numbers is the column for
   breakpoints ("Stopping in a script", below). **Ctrl+S** saves the script while its text has the keyboard; elsewhere it saves
   the scene. **Find** (or Ctrl+F in the text) finds and replaces. **Revert** goes back to the saved text.
3. Select an entity and choose **Add Component > Script**, with the script selected in the Asset Browser, or drop the
   script on the Script field. Details then shows a field for each property; the arrow beside one takes it back to the
   script's default. A value the script no longer declares, after a rename in it, is shown dimmed with **Remove**.
4. Press Play. What scripts print, and their errors, go to the Message Log, with a link to the line that made them;
   an error also shows as a toast and stays marked in the Script Editor until the script is saved again.
   In a scene with scripts but no game (no player or game mode), a click still selects; double-click the view to give
   the scripts the mouse and keys (`engine.input`), and press Esc to take them back.

**Changing a script while playing.** Save it, from the Script Editor or from any other editor, and the running scripts
take it within half a second, without a restart: each entity keeps the values its script has built up, gains the
default of a property that is new, and runs the new code from then on. A script saved with a mistake keeps the last good
code running. Stop and Play again to start everything afresh.

**Another editor.** **Open in External Editor** opens the script at the cursor's line, with VS Code by default
(`code -g "{file}:{line}"`). The **...** button beside it sets the command; `{file}` and `{line}` are filled in. A file
changed by another editor is read again in the Script Editor if it has no unsaved changes; otherwise it asks which to keep.

**What each script costs.** **Window > Script Performance** (Milestone 13) shows it while the game runs, four times a second,
and after Stop until the next Play. The line at the top names the costliest script, with the function and the entity most of
it went to. The table has a row for each script; click a column to sort by it.

- The numbers are means a tick (1/60 s): calls, milliseconds, instructions, and kilobytes allocated. **Longest** is a single
  call, **Skipped** and **Errors** are counts. **Own ms** leaves out what a spawn sets off inside the script (applying changes,
  loading another script), which have rows of their own at the bottom; **Total ms** has it in.
- The arrow opens a row: the functions the engine calls, then the five heaviest entities. Click an entity to select it, a
  script to open it. After Stop only entities of the open scene can be selected: not one that was spawned while playing, nor
  any of another scene the game had gone on to.
- The costliest script's row opens by itself after the first second of play. It does so once, until you close the editor; after
  that, or once you have opened or closed a row, the rows stay as they are.
- **Last 5 seconds** shows only the last 300 ticks, by script. The graph shows each of those ticks, of the script opened
  last or of all scripts.
- Time says whether a script matters. Instructions repeat exactly when the run does, so they show whether a change made it
  do less; but a raycast or a spawn takes time and hardly any instructions.
- A `*` says memory was cleared in the longest call, which its time may include; a `~` that the instructions are not exact,
  because the script uses coroutines. Rest the pointer on a row for its totals and which tick had its longest call.
- A script that calls another script's function pays for it itself. A script saved while it runs starts its row again.

### Stopping in a script

The editor can stop a script between two of its lines, half way through a tick (Milestone 13).

1. In the **Script Editor**, click beside a line's number, or press `F9` on the line. A red dot is a breakpoint. A line without code
   has none: it goes to the next that has some. Where nothing can stop, a note says why.
2. Press Play or Simulate. When the line is about to run, the game stops and the **Script Debugger** opens, a tab beside the
   Inspector (also **Window > Script Debugger**). A yellow arrow marks the line.
3. Look at the values, step, or go on.

| Key | Button | What it does |
|---|---|---|
| `F5` | Continue | Goes on to the next stop |
| `F10` | Over | To the next line, past the functions this one calls |
| `F11` | Into | To the next line of any script |
| `Shift+F11` | Out | On until this function has returned |
| `F9` | | Sets or removes a breakpoint at the cursor's line |
| | Break | In a running game: stops at the next line any script runs |

The keys work in the Script Editor and in the Script Debugger only, whichever has the keyboard; `F11` elsewhere still maximizes the
viewport. In a paused game `F10`, `F11` and `Shift+F11` run the next tick up to its first script line.

- **The text** in the panel is the script as it runs, and cannot be changed there. What you have typed in the Script Editor and not saved is
  never touched. **Edit** opens the script there at the line.
- **Stack:** the functions that called each other, the innermost first. Click one for its line and its values.
- **Values:** the function's own, then `self`, then what it has from outside and the globals. The arrow opens a table or an entity; a long table comes a hundred at a
  time. Rest the pointer on a value for its type and its whole text. Values can only be read.
- **A condition:** right-click the column, or a breakpoint in the panel's list: `self.hp < 10`, `self.open == true`, `self.target ~= nil`. One value by its path, one comparison and
  a constant. Its dot has a bar in it.
- **Break on errors** stops where a script's error happens when nothing in the script catches it. It is off each time the editor starts.
- **Breakpoints** lists everyone's, with how often each was reached and stopped. Click one to go there, **x** removes it. Blue ones are an MCP client's
  (`docs/MCP.md`, "Debugging a script"); a hollow one stops nowhere, and its tip says why.
- **Breakpoints follow their lines.** Two lines typed above one move it down by two; one whose line you delete goes with it, and the Message
  Log says so. They go by the text that runs, else by the saved one, so a line you have just typed can have one once the script is saved. A client's stay at the line it gave.
- **Yours are remembered** for each project (the last 20), in `breakpoints.txt` of your own editor settings, never in the project. A client's are not.
  Those of a script that is gone wait: the Message Log says so when the project opens, and they are set again once the script is back and the assets are rescanned. **Remove All Breakpoints** in the command palette forgets them too.
- **Nothing stops in a coroutine,** while a script loads, or in an `on_stop` that the engine calls.

`engine_editor --break-at "/Game/Scripts/Gate:12 if self.hp < 10"` (repeatable; the condition may be left out) sets a breakpoint of your own at the start.

While a script is stopped, the window's title, the toolbar and the viewport say where, `STOPPED at Gate:12`, and the mouse is free.

- **Continue**, where Play's button is, goes on. `Alt+P` does the same outside a text.
- **Stop, Restart** and closing the editor work: the rest of that tick runs without its scripts, no error is counted for them, and
  their `on_stop` runs as ever. `Esc` stops too; it does not pause.
- You can look at everything: select, move the camera, read values. With one entity selected, the Inspector shows what its
  script has made of each property at that line, `Now 3`, under the value the scene gives it. What a script keeps besides its
  properties is in the Script Debugger.
- Everything that would change the game, the scene, the project or its assets is refused: "stopped at Gate:12; continue or
  stop first". Keys and mouse for the game are dropped, and what was held is let go when the tick ends.
- You can save a script. The running game takes it once the stopped tick has ended; until then a breakpoint's place is
  that of the text that runs, which the Script Debugger then says is older than the file.
- A step that comes to the end of the tick leaves the game paused.
- The Script Debugger opens for a stop at your own breakpoint, also when a client let the game run into it. It does not open for a stop that only a client asked for.
- The Message Log says where and why it stopped: `breakpoint set over MCP`, `script error, break set over MCP` and `break asked for over MCP` are a client's. You may go on from it, and a client may go on from
  yours. Turning **Edit > Allow MCP Control** off removes a client's breakpoints, its break on errors and a break it asked for, and leaves yours.

The time it was stopped is in no measurement, and the game goes on as if it had not been stopped: what is left of the frame's time is dropped.

## Animate models

Placing a model that has animations gives it an **Animator** component playing its first animation, and it plays while you
edit. Poses are only for show while editing: they never change the scene, its undo history or its file. What the scene
keeps is what the Animator says: the clip, speed (negative plays backwards), whether it loops, where it starts, and whether it
plays while editing (**Preview while editing**). **Clips from** plays another model's animations on the joints with the same
names. **Graph** gives the Animator an animation graph (a `.animgraph` file, `docs/architecture/006-scene-format.md`): its
states and transitions then pick the clips, and the clip, loop and start time are kept but not played. A graph that cannot be
read, or a clip it names that the model lacks, is reported among the viewport's problems for as long as it stays so. Select
an animator and press **Assign to Selection** on a graph in the Asset Browser to give it that graph (one undo step). Add an
Animator to any skinned model with **Add Component > Animator**.

**Editing a graph.** Double-click a `.animgraph` in the Asset Browser to open it in the **Script Editor**: its words are
colored, it is checked a moment after you stop typing (the error in red, its line marked), and its states and parameters
are listed above the text. **Ctrl+S** saves it; text that does not read is not saved. Animators using it start it again
from the next frame, in the preview and in Play.

**Window > Animation** (or **Open Animation panel** under the Animator in the Inspector) opens the Animation panel for the
selected animator. It floats; drag its title onto a dock to keep it there.

| In the Animation panel | What it does |
|---|---|
| **Play** / **Pause**, **Restart** | Holds or resumes the preview, or starts the Animator's clip again from its start time |
| The timeline | Drag it to scrub; the animation holds where you leave it. Triangles mark the clip's events |
| A clip's **Play** | Crossfades to it over **Crossfade (s)**. Only the preview changes |
| A clip's **Layer** | Plays it once on top of the current clip, as its difference from its first frame: a flinch over a walk |
| A clip's **Default** | Makes it the clip the Animator starts with. This changes the scene, as one undo step |
| **Events** | Named moments of a clip, such as `footstep`. **Add at** marks one at the timeline's time; drag a time to move it. They are saved in the model's `.meta` file, each change one undo step, and gameplay hears them every time playback crosses them |
| **Graph** (an animator with a graph) | The state it is in and, during a fade, each state's share. Each parameter as a number or a checkbox, and each trigger as a button: setting one changes the preview, or the running game, never the scene. In Play a parameter fed by the character (`from character.speed`...) is set again every tick. **States and transitions** lists them: a state's button fades to it; a transition from the current state is drawn brighter, and marked `>` when its conditions hold now (an exit time may still be waited for) |

**View > Play Animations** stops every preview while editing (scrubbing still works); **View > Restart Animations** starts them
all again; **View > Show Bones** draws the skeletons. Play and Simulate run every animator from its clip's start, in step with the
game's ticks, and Stop throws that away.

**To hold something in a hand**, put it under the character in the Scene Hierarchy, then **Add Component > Attach To Bone** and pick
the joint in **Bone** (or type its name). Its transform is then relative to that joint, and it is drawn there as the character
moves; the gizmo and outlines follow it. Physics and gameplay still see it at its plain place under the character.

## Ragdolls and debris

**Add Component > Ragdoll** on a skinned model makes it fall as jointed bodies: on death (when gameplay kills it), on demand,
or never (**Falls**). The bodies are made from its skeleton when it falls, start from the pose it is in, and move on as that
pose was moving. Long bones get a capsule sized from the skin around them; hands and feet ride on the bones above them.
**Swing** and **Twist** say how far each joint may turn from its rest, **Joint friction** how much it resists. Under the
section, Details says how many bodies the ragdoll has and how heavy it is (hover for each one).

**Show ragdolls**, or **View > Show Ragdolls**, draws the capsules on the model as it stands. **Add bone settings** adds settings
for one bone: its **Body** (as generated, a body of its own, or none, so it only follows its parent), **Radius**, **Density**,
**Swing** and **Twist**. Each change is one undo step. Only these settings are saved; bodies exist only while the scene runs.

In Play or Simulate, **Ragdoll now** in Details (or **Play > Ragdoll Selected**) makes the selection fall, and **Stand up** hands
it back to its animator. Its own collider sits out while it lies, and a shot pushes the part it hits. Stop takes the bodies away.

**Play > Drop Debris** drops eight pieces that look like the selected entity from above it. Debris bounces and piles up, and goes
two seconds after it settles, or after ten seconds; there are at most 64 pieces at once (a new piece past that replaces
the oldest, with no message), and Stop takes them away.

## Make things usable

A chair to sit on, a drawer, a switch, a folder to carry: such a thing has an **object file** (`.object`), a text that says what can be
done with it and where. Many objects of a scene may share one file, and a change in it is a change to all of them, in every scene.
[INTERACTIONS.md](INTERACTIONS.md) says how to write one from nothing; here is what the editor does.

**From a model, without typing a number:**

1. Select the model and open **Window > Interactions**. Press **Something to Sit On**, **Something to Carry** or **A Switch**. That
   makes an object file named after it, with its points placed by the model's size. The model's front has to be its +Z. A model that is
   scaled the same in all directions is fine; one that is stretched has to be put into a group first (`Ctrl+G`), and the group made interactive.
2. Press **Preview** beside an action. The scene's character does it in the picture, without Play: **Run** plays it, the slider and the
   buttons under it go to a moment. Nothing in the scene changes, and **Close Preview** shows it as it is.
3. Click a point in the list or in the picture and drag its arrows. The preview follows the hand. `W` moves a point, `E` turns it,
   `Esc` during the drag puts it back. From above (`Alt+J`) it is easiest to place where one stands.

| In the picture | Is |
|---|---|
| A green ring with an arrow | Where one stands, and which way one looks |
| A blue figure | Where the body is kept, sitting or standing |
| An orange dot | Where a hand goes |
| A yellow dot | Where the eyes of a first person are, or what one looks at to choose the object |
| A box | A place where something can be put |

What is wrong stands in yellow beside the action or point it is about, a moment after the last change: a hand that does not get there,
a place to stand inside a wall. With nothing selected the panel lists the scene's objects.

- **A drag of a point changes its line in the file,** and saves it at once. The rest of the file, comments too, stays as it is. It is one
  undo step like any other. If something else has changed that point since, undo leaves it alone and says so.
- **Undo of the three buttons** takes the component off the model and leaves the new object file in the Asset Browser, as with any new
  asset. Pressing a button again makes another file, such as `chair_2.object`; delete the one you do not want.
- **Create > Place Object...** puts an object into the scene from its file, with the models and colliders its parts name, in one step.
  Dragging the file from the Asset Browser does the same. A file that names no model gives an object with nothing to see yet.
- **In the Inspector,** *Interactive Object* has the file, the **Key** that scripts and other objects call it by, and the state it starts
  with, or "The same as" a state of another object: a lamp that follows its switch. **Add Component** adds one.
- **Open File** shows the text in the Script Editor. A text with a mistake is not saved, and the line is named.
- **While the game runs** a changed file counts from the next tick, whether the change came from here or from another program. Whoever uses
  such an object is let go first. A file with a mistake changes nothing. What the panel says is wrong goes away as the file is
  mended. Undo waits for Stop.

## Light the scene

In the **Lighting** panel, start with **Outdoor** or **Indoor**, then adjust the sky or HDR image, exposure, tone mapping and shadows.
**Add sun** and **Add key light** create lights. Other lights are under **Create...**, and each light's settings are in the Inspector.

A scene with no lights uses two default editor lights. Once you add a light, only your own lights apply.

## Play

| Key | Action |
|---|---|
| `Alt+P` | Play, or carry on a paused run |
| `Alt+S` | Simulate: the world runs and the camera stays yours |
| `F8` | Leave the player to look around, or go back to the player |
| `Shift+F1` | Free the mouse without pausing |
| `Esc` | Free the mouse and pause. Press again to stop |

Clicking the view takes the mouse back. Stopping discards everything that changed during the run, including your own edits, and restores
the scene. The viewport's edge shows the mode: green when playing, blue when simulating, yellow when you've left the player. Saving and
undo are off until you stop.

A run says once in the Message Log, as a warning starting `Game:`, when it reaches a limit that changes what it does
without an error: the horde is full (4,096 agents; spawns past that are refused), more than 1,024 clip events crossed
in one tick (the oldest are dropped), or the game is in slow motion (its ticks take longer than real time, and at most
five run a frame, so the rest of the time is dropped; said after 30 such frames in a row, or after three or more that
took five seconds together). Effects past 200,000 particles
and lights past what the renderer lights or shadows (the 255 point and spot lights nearest the camera, one shadowed
directional light, 60 shadow maps for point and spot lights, a point light taking 6) are warnings too, once while they
last.

A script can take the game to another scene with `engine.game.load_scene` (`docs/SCRIPTING.md`). Play goes on there:
the open scene as it is in the editor, any other as saved. **Stop** returns to the scene you were editing, and
**Restart** starts again the scene being played. The packaged game does the same, tick for tick.

### The Physics Shooter sample

Open **Project... > Open Physics Shooter Sample**, press **Play**, then click the view. Destroy all 9 targets in 90 seconds.

| Input | Action |
|---|---|
| `W` `A` `S` `D` | Move |
| Mouse | Look |
| LMB | Fire |
| `Space` | Jump |
| `Shift` | Sprint |
| `R` | Reload, or restart once the game has ended |
| `E` | Interact: what a script makes of it, such as pressing a button; near a thing that can be used, the marked line of its list |
| `Tab` | The next line of that list |
| `Q` | Shoulder: a third-person camera changes sides |

The sample opens from its folder in the source tree, so saving changes those tracked files. To experiment freely, copy
`Samples\PhysicsShooter` somewhere else and open the copy:

```powershell
engine_editor.exe --project <copy> --scene <copy>\physics_shooter.scene
```

### What a new project has for an assistant

A project made from any template in **File > Project Browser...** has an `AGENTS.md` (and a `CLAUDE.md` that points to it): a
short guide for AI assistants, and for you, with commands that can be run as they stand. With it come the list of Lua functions,
`EngineApi/engine.lua`, a `.luarc.json` for your Lua editor and a `.mcp.json` for Claude Code (`docs/MCP.md`, "In a new project"). They are
yours to change, and no packaged game holds them.

### The Third Person template

**File > Project Browser...** makes new projects from the engine's templates: Blank, Physics Shooter, Horde, Third
Person and Room. A new project is a copy in a folder of its own, so the template never changes. Third Person (Milestone 10) is
the Mannequin on a character mover with a camera behind it, in a test level of steps, slopes, a corridor with a low
ceiling, crates and a rock, to a goal the HUD announces. **Play** opens on a start screen titled with the project's
name (its `Game.project` `name`, as for every project; "PHYSICS SHOOTER" is the sample's own); click the view or
**Start** to begin, which also gives the game the mouse. A game without a time limit shows no score until a script
scores (`engine.game.add_score`). Its controls:

| Input | Action |
|---|---|
| `W` `A` `S` `D`, left stick | Move (half a stick walks) |
| Mouse, right stick | Turn the camera |
| `Space`, A | Jump |
| `Shift`, left stick click | Sprint |
| `C`, RMB, B | Roll |
| `Q`, right bumper | Shoulder |

The bindings are in the project's `Game.project` (`docs/PLAYER.md`, "Input"); the clips are picked by the Player's
animation graph, `Animation/Character.animgraph`, and `Scripts/CharacterAnimation.lua` starts the roll. The project's
`README.md` says how to have Claude Code extend the level, and its `.mcp.json` already names the `engine_mcp.exe`
beside the editor that made it (see the next section and `docs/MCP.md`).

### The Room template

A house of one room where things are used (Milestone 14): a door, a chair, a table to sit on, a folder to take, read and put into a drawer, a lamp and its
switch. Its `README.md` has the keys and a tour. Select the chair or the door and open **Window > Interactions** to see how such a thing is
made, and [INTERACTIONS.md](INTERACTIONS.md) to make one. Its tests, `Tests/*.test`, play all of it.

## Ship the game

**Edit > Project Settings** names the game and says how it starts: its start scene, other scenes a script loads, the
window, and a **Credits** file with the credits and licences of your assets. **File > Package Project...** then makes a
folder the game runs from on its own, with nothing to install, on 64-bit Windows 10 or later:

| File | What it is |
|---|---|
| `<Game>.exe` | The player, named after the game |
| `<Game>.pak` | What the game's scenes use, and nothing else, in one file |
| `materials\` | The renderer's shaders |
| `vcruntime140.dll` and three more | Visual Studio's C++ runtime |
| `THIRD_PARTY_NOTICES.txt` | The licences of the libraries in the player, then your credits file |
| `PACKAGE_MANIFEST.txt` | What Package Project wrote, with each file's size and SHA-256 |

Type or browse to a folder: an empty one, or one you packaged into before. The dialog says what is there. Package Project
leaves anything else in the folder alone, and will not write over a file it did not make. The package uses the files as
they are saved; with unsaved changes, **Save and Package** saves the scene first. The progress shows in the corner, with
**Cancel**, which leaves the folder as it was. Close the game before packaging over it: a running game's files cannot be
replaced. Zip the folder to send it, or copy it anywhere. `docs/PLAYER.md` describes the game it makes.

From a command line, `engine_editor.exe --package <project> <folder>` does the same and prints what it wrote. `--textures astc|bc|none` after it says for
which graphics chip a project that asks for compressed textures gets them.

What the script checker advises about the packaged scripts is in the Message Log, or printed (`docs/SCRIPTING.md`, "What the
checker finds"). It never stops a package.

## Check messages

Corner messages appear for saves, loads, imports, warnings and errors. Hover over one to keep it open, and press `x` to close it. They
all stay in the **Message Log**, which also records smaller actions. Use its buttons to filter by severity, and click a link in an entry
to select the object or show the asset it names.

## Use the Console

Press the backtick key to open the Console. Suggestions appear as you type, `Tab` completes, and Up and Down recall earlier lines.

| Type | Effect |
|---|---|
| `help` | List everything, or add a word to search |
| `stat fps`, `stat timings`, `stat none` | Show or hide performance numbers. The physics, gameplay, animation, particle and script times are means of the current Play, or of the last one after Stop (since Milestone 13; before, of every Play since the editor started) |
| `show collision` | Toggle collider outlines |
| `asset.resolve /Game/Textures/Brick` | Show the asset a package name finds, and any redirectors on the way |
| `camera.speed 5` | Set a value. A name alone shows the current value |
| `r.shadows off` | Turn a view setting off. `r.bloom`, `r.ambient_occlusion` and `r.skybox` work the same way |
| `Viewport.FocusSelected` | Run any command by its ID, as listed in `EDITOR_SHORTCUTS.md` |

## Change your shortcuts

Open **Window > Keyboard Shortcuts**. Search for a command, click its key and press the new one. The panel warns you about a conflict, and
right-clicking removes a key. Mouse gestures can't be changed yet.

## Let Claude Code work in the editor

**Edit > Allow MCP Control** (or starting the editor with `--mcp`) lets an MCP client such as Claude Code read and change
the open scene through `engine_mcp.exe`, for this session only. While one is attached, **MCP connected** shows at the
right of the menu bar. Choose the menu item again to close the connection. `docs/MCP.md` says how to add it to Claude
Code and lists the tools.

Each change the client makes is one step in **Undo History**, named `MCP: <what>`, and a line in the Message Log, so
Ctrl+Z takes it back like your own. While you drag a gizmo, type in a field, answer a dialog or play with the mouse
held, the client's changes wait up to two seconds and are then refused: you always win. Undoing a scene being opened,
by you or the client, also puts the scene file back: the toolbar's file field shows the old scene again, and Save
writes there.

## Where your work is kept

| What | Where |
|---|---|
| A scene | The `.scene` file named in the toolbar's **Scene file** field |
| Assets, materials and effects | `Assets\` in the project folder |
| Hidden objects and instances, and bookmarks | `<scene file>.editor`, beside the scene. Hidden instances are kept as the saved scene counts them: hide some after deleting others, or after undoing an addition you had saved, and they are written when you save |
| Keys, layout and editor settings | `keymap.ini`, `layout.ini` and `editor.ini` in `%APPDATA%\GameEngine\` |

**Opening things:** `Ctrl+O` picks a scene file. **Project... > Open Project...** only loads a scene by itself if the folder has a
`main.scene`, so use `Ctrl+O` for any other name. In the Asset Browser, **Scenes** lists the scene files beside the current one: click one,
then press **Load**. A scene saved in another project, the nearest folder above it with an `Assets` folder, opens that project with it,
so its materials and models come from where it was saved. `--scene` does the same, unless `--project` names the project.

## If something goes wrong

| Problem | Try this |
|---|---|
| A shortcut does nothing | It may belong to another panel, so move the mouse there. Keys are also off while a dialog is open, a drag is in progress, or a text field has the keyboard. Hold `F1` to see what works |
| The mouse is stuck in the game | Press `Esc`, or `Shift+F1` to free it without pausing |
| "Stop Play mode first" | Press `Esc` until the run stops, or press **Stop** |
| "Nothing to snap to below the selection" | `End` had nothing to do: the object is already resting on a surface, or it's at ground level or lower with nothing under it |
| Things fall through an object | It has no collider. Add one with **Add Component** in the Inspector |
| An import fails | Check the file's type and size above. The error stays in the Message Log |
| The asset list is empty | The wrong folder may be open as the project. Assets are read from its `Assets` folder |
| A panel is missing or the layout is a mess | Use the **Window** menu, or **Window > Reset Layout** |
| The sample's scene doesn't load | Use **Open Physics Shooter Sample**, since **Open Project...** only looks for `main.scene` |
| A corner message covers part of the Inspector | It goes by itself, or press `x` |
