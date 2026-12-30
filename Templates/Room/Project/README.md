# Room

A small house of one room where nearly everything can be used: a door, a chair, a table, a folder with two pages, a chest with a
drawer, and a lamp with its switch. You see the person from behind. Nothing hurries you, and nothing can be lost.

## Start it

- **On the PC**, from the engine's `bin` folder, in PowerShell (this folder's path in place of the last part):

  ```powershell
  .\engine_player.exe --project <this folder>
  ```

  Press **Play**. Or open the project in the editor and press Play there.
- **On the phone**: the engine's Android build makes `Room.apk`. Installing it, with `adb install -r Room.apk` or by opening the
  file, needs your own tap on the phone. Then start **Room** and press **Play**.

## The keys

| | Keyboard and mouse | Gamepad | Phone |
|---|---|---|---|
| Walk | W A S D | left stick | left thumb, anywhere on the left |
| Look round | mouse | right stick | right thumb |
| Walk faster | Shift | press the left stick | push the thumb all the way |
| **Do what the list says** | E | Y | tap the thing, or its button |
| The next line of the list | Tab | LB | each line has its button |
| Put down what is in the hand | G | X | its button |
| The camera over the other shoulder | Q | RB | its button |
| Pause | Esc | - | II, at the top right |

What you can use has an orange outline (on the phone a ring), and a list beside it says what can be done. The marked line is the
one E does. In the middle of anything, E or a step away stops it. While you read, E turns the page and G stops.

## What to try

1. **The door** is before you: E. You step to it, pull it open, and step back out of its way. Walk in. It opens and shuts from inside too.
2. **The chair**: E sits down. It is pulled out first and drawn up to the table with you on it. Tab first, and it is only pulled out or pushed in.
3. **The folder** lies a little to your left: turn the view to it, and E takes it. Tab, then E reads it. Something clicks when you have finished.
4. **The table**: G puts the folder down where you look, seated or standing: on the table or in the open drawer. Elsewhere there is nowhere to put it. E gets up, E takes it again.
5. **The chest** by the left wall: its drawer was locked until you had read the folder. Open it with the folder in your left hand (the right one does it), G puts it in, Tab and E shut the drawer.
6. **The lamp**: the switch is beside the door.
7. **Sit on the table**: at any side with nothing on it. On the left the books are in the way, and the list says so.

What to look at: whether the hands are on what they touch, whether the feet stay on the floor, and whether anything goes through the body.

## What is simple here

All of the house, the garden, the furniture, the books and the folder are plain boxes in plain colours, made by a script; there
are no textures. The person is the mannequin of the engine's samples, with clips made for any figure, so the hands do not close to
the shape of what they hold. There is no sound. On the phone there are no shadows.

## How it is made

- `Assets/objects/*.object` say what each kind of thing is and does: its states, the parts that move, where to stand, where the
  hand goes, which clip plays. The engine's `docs/INTERACTIONS.md` explains them from nothing, and the editor's Interactions panel shows and changes them.
- `Assets/Scripts/Folder.lua` is the only script: whoever has read the folder may open the drawer.
- `Scenes/room.scene` is the house. `Game.project` has the keys.
- **Tests.** `Tests/whole_round.test` is one round through everything, recorded as it was played, with a check after each step.
  `Tests/room.test` has the rest: the door from both sides, and that it waits for somebody in its way (in a scene of its own), the chair for itself, the locked drawer, the books. Run them after a change:

  ```powershell
  <engine bin>\engine_player.exe --test . | Out-Host
  ```

  The recorded round walks by the clock: move a wall or a piece of furniture, and it has to be played anew. For a change to one
  thing, add a test with `use "<key>" <action>`, which finds its own way (the engine's `docs/SCRIPT_TESTS.md`).
