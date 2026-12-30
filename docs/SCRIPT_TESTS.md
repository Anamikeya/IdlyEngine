# Script tests

A script test starts a scene of your project, plays it with input you write down, and says what must then be true: the gate
is open, the score is 300, the player is through the door. The engine plays it without a window, much faster than real
time, and tells you what was not as expected. Run the tests after a change to see at once what it broke.

Tests are plain text files that end in `.test`, in the project's `Tests` folder (folders inside it are read too). They are
never part of a packed game.

```test
test "E at the button opens the gate"
scene "Tests/scripts.scene"
tick 1-125: hold MoveForward
tick 140: press Interact
tick 140: expect "Button" script presses is 1
tick 140: expect "Gate" near 0 4.5 -4 within 0.1 m within 130 ticks

test "The gate stays shut by itself"
scene "Tests/scripts.scene"
tick 1-300: expect "Gate" script opened is no
```

The Physics Shooter's `Tests/scripts.test` and the Third Person template's `Tests/level.test` are real ones to copy from.

## Running them

| How | |
|---|---|
| `engine_player.exe --test <project folder>` | All tests of a project. Without a folder: the one you are in |
| `... --only Tests/scripts.test` | One file. Repeat `--only` for more |
| `... --only "The gate stays shut by itself"` | One test, by its name |
| `... --results results.json` | The results as JSON too (below) |
| `tests_run` over MCP ([MCP.md](MCP.md)) | The same from an assistant, with the project open in the editor |

Each test takes a line, a failed one a further line for everything that was wrong:

```
passed  Tests/scripts.test  "E out of reach does nothing"  (90 ticks)
FAILED  Tests/scripts.test  "E at the button opens the gate, for 300 points"
    Tests/scripts.test:16: tick 140: expected "Gate" script opened is yes; it was no
```

That is the file and line of the check, the tick, what was expected, and what there was. The exit code is 0 when every test
passed, 1 when one failed, and 2 when a test has a mistake in it or could not be run. In PowerShell pipe the output
(`| Out-Host`), or the program is not waited for.

## Writing one

One statement a line. `#` starts a comment. Names with their quotes: `"Player"`.

| Line | Meaning |
|---|---|
| `test "Name"` | A test begins; everything to the next `test` belongs to it |
| `scene "Scenes/level.scene"` | The scene it plays, from the project folder. Without it, the project's start scene |
| `tick 30: press Jump`, `tick 1-60: hold MoveForward` | Input, exactly as in the headless player's input files ([PLAYER.md](PLAYER.md), "The input file") |
| `input "Tests/walk.txt"` | Input from such a file, in place of the test's own |
| `tick 60: expect ...` | What must be true after tick 60 |
| `tick 60: expect ... within 30 ticks` | True after some tick from 60 to 90. For what takes a while: a door that swings, a fall |
| `tick 1-60: expect ...` | True after every tick from 1 to 60 |
| `ticks 600` | Play so long. Only needed to look for errors in scripts after the last check |

There are 60 ticks in a second. A test ends once all its checks are decided, after 36,000 ticks (ten minutes) at most.

### What can be expected

```test
test "Every check there is"
tick 10: expect "Crate" exists
tick 10: expect "Crate" is gone
tick 10: expect "Player" near 0 1 -5 within 0.5 m
tick 10: expect "Player" near "Door" within 2 m
tick 10: expect "Player" is not near "Door" within 2 m
tick 10: expect "Player" y above 1
tick 10: expect "Door" script opened is yes
tick 10: expect "Door" script message is "The door opens"
tick 10: expect "Door" script spot is near 1 2 3 within 0.1
tick 10: expect "Player" animation state is jump_loop
tick 10: expect "Player" animation clip is "Jump_Loop"
tick 10: expect "Player" animation speed at least 4
tick 10: expect game score is 300
tick 10: expect game health below 100
tick 10: expect game phase is won
tick 10: expect game player.crouching is yes
tick 10: expect log has "The vault is open"
tick 10: expect log has no "missing"
tick 10: expect error "attempt to index"
tick 10: expect no error
tick 10: expect entity 24 exists
```

Things that can be used (Milestone 14; `INTERACT` in the scene and an `.object` file) have lines of their own. The tests of
the engine play them, and `Samples/InteractionProof/Tests/room.test` has ten: a switch and its lamps, a door, a chair, a cup in the way,
a drawer, a chair used with the keys alone, and a chair and a switch used as on a phone, one of them while walking and one with a double tap. A project made from the template Room has a house of such things and a recorded round through all of them (`Tests/whole_round.test`); [INTERACTIONS.md](INTERACTIONS.md) makes some, with their tests. For example:

```test
test "Sitting down, and only one at a time"
tick 10: use "kitchen_chair" sit
tick 10: use "kitchen_chair" sit as "Ann"
tick 10: expect actor "Ann" refused is in_use
tick 10: expect actor step is approach
tick 10: expect actor posture is sitting within 400 ticks
tick 400: expect object "kitchen_chair" spot is near
```

- **`use "<key>" <action>`** is input as `press` is: the character that is played does this with the object of that key; `as "<entity
  name>"` has another do it. One that is refused does not fail the test by itself: check for what should have happened.
- **`interact`** is the press of the key that does the marked line of what can be done (`Interact`), and **`interact next`** the one that marks the
  next line: `tick 60: interact`. A game with `input_action` lines of its own needs one named `Interact`, and for `interact next` one named `InteractNext`. What is in the hand is put down by `press PutDown`. Walk and look so that the thing is the target first.
- **As on a phone:** `interact "sit"` is a finger on that action's own button, `interact leave` one on the way out's (while something is read `interact "next_page"` and `interact "page_back"`), and `tap 0.1 -0.2` a tap on the screen, right and up of its middle in halves of its
  height ([PLAYER.md](PLAYER.md), "The input file").
- **`object "<key>" <state>`** is what one of the object's states is, by the names of its file: `drawer is open`. Of a thing that can be carried also `held` (`yes` or `no`) and
  `place`, the key of the object it lies on or in and the place's name: `expect object "folder" place is "desk_drawer inside"`, or `none`.
- **`actor`** is the character that is played, `actor "Ann"` another one: `posture` (`standing`, `sitting`...); `action`, `object`
  (its key) and `step` (`approach`, `align`, `enter`, `loop`, `leave`) of what the body does, `hands_action`, `hands_object` and `hands_step` of
  what the hands do meanwhile, each `none` when nothing; `left_hand` and `right_hand`, the key of what is in it, or `none`; `page`, the number of the page that is read, from 1, or `none`; `refused`, why the last `use` was not begun or was broken off
  (`unavailable`, `not_clear`, `in_use`, `busy`, `hands_full`, `no_room`, `too_far`, `blocked`, `cancelled`), or `none`; and the
  character's own states. Of the character that is played also what the list on the screen has: `target`, the key of the thing it is about,
  `marked`, the action a press would do (`none` also when every line only says why not), and `way_out`, such as `"Stand up"`; each `none` when there is none.
- **Entities** go by name, capitals and all. When two have the same name, use the number: `entity 24`. Positions are in the
  world, in metres.
- **`script <field>`** is a property of the entity's script, any other field its functions keep in `self`, or one of its class.
  It must hold a number, a text, `true` or `false`, a `Vec3`, an entity (compared by its name) or an asset; one that is not set is
  `none`. A table or a function is a mistake in the test. To check something complicated, let the script work it out into a field
  and check that.
- **`animation`** looks at the entity's animator: `state` (of its animation graph), `clip`, or a parameter of the graph.
- **`game <value>`** is any value under `game` in the headless player's state ([PLAYER.md](PLAYER.md), "The state"):
  `score`, `health`, `ammo`, `reserve`, `phase`, `last_event`, `targets_remaining`, and with a dot inside one,
  `counters.shots`.
- **`log`** is what scripts print and what the game logs, everything from the start to that tick. The game's own lines tell
  of trouble that is no error, such as a model that is missing: `expect log has no "Content:"`. After 2,000 lines
  printed by scripts no more of them are kept: a check that would need the rest is an error, not a guess.
- **`error`** is met by an error at any time up to that tick, `no error` when there was none so far.
- **Comparisons**: `is`, `is not`, `above`, `below`, `at least`, `at most`, `near 5 within 0.1`, `has "part of a text"`.
- **Numbers**: two whole numbers must be the same for `is`; with a fraction, a difference up to 0.000005 is rounding. A result
  that is not a number (0 / 0) equals nothing, not even `none`; infinity is above every number.
- **Values**: a number, `yes` or `no`, `"a text"` (one word needs no quotes), a place `1 2 3`, or `none`.

An error in a script fails a test, whether or not the test looks at that script. So do a script that an entity should run and
that is not in the project, and a scene that a script loads and that is not there: a file that was renamed is noticed. A
test that wants the error says so with `expect error`, which excuses the errors with that text (without one, all) up to the
check's last tick, and none after it.

### Mistakes in a test

An entity no scene has, a field the entity's script does not have, a word that is not one of these, or a number that is none is a mistake in the test, not a
failed check. It is reported as an error, with its line and where there is one the nearest right word:

```
ERROR   Tests/scripts.test  "The gate stays shut by itself"
    Tests/scripts.test:22: mistake in the test: there is no entity named "Gat", and no scene of the project has one; did you mean "Gate"?
```

An entity that should be there and is not is a failed check, when a scene of the project has one of that name: what a script
spawns is a copy, with the name of the original. A field that the script would set later, or another script from outside
(`door.script.locked = true`), is `none` until then and no mistake. A `within` check is a mistake only when it still cannot be
answered on its last tick: a field may be `false` first and a number later.

## The same every time

A test plays the files of the project as they are saved, in a game of its own, tick by tick with no clock. The same files
give the same result, and the same results file byte for byte. Tests do not see each other, and nothing they do is saved.

## The results file

`{"passed":3,"failed":1,"errors":0,"tests":[...]}`. A test has `file`, `line`, `name`, `outcome` (`passed`, `failed`,
`error`), `ticks` played, and `problems` when there are any. A problem has `kind`, `line`, `tick`, then `expected` and
`actual` for a check, `message` for anything else. The kinds are `check`, `script_error`, `physics`, `mistake` and
`not_run`. It holds no times, and files go by their paths in the project, so it is the same in another folder.

## Why text and not Lua

Checks could have been Lua functions. They are lines of text because the input already is, by ticks, and a check belongs
beside the input it is about; because a person who does not program can read and write them; and because a mistake can be
found, with its line, without running anything. Lua checks would also have to run in the game's own Lua, where they use its
instruction and memory budgets and could change what they look at, or in a second one with every binding again. What scripts
may do is the same in a test as in the game.
