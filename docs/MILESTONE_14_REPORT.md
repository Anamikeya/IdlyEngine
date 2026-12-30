# Milestone 14 report: interactions, and textures compressed

**Draft until slice 8b.** The phone was not connected since slice 6b, so everything of the budget on the phone is open. The lines marked **not verified** are neither passed nor failed. 8b measures them (`docs/evidence/m14-phone/README.md`) and closes this report.

Branch `milestone-14`, plan `docs/MILESTONE_14_PLAN.md`, on `milestone-13`'s tip `af0129c`. Slices 0 to 7 are committed there, 8a is this one. Nothing is merged.

Times were measured on this PC, an AMD Ryzen 7 5800X with an NVIDIA RTX 3080, Release build, unless they say phone (Redmi A4 5G, Adreno 611, 1640x720). "E/" is `docs/evidence/`.

## In short

- **A character can use things.** It walks up, turns, sits, opens, takes, carries, reads, puts away and gets up again, in a room of its own (the template Room), by keys, gamepad and touch, and a new chair, door or note is one text file.
- **You have said "Interaction works" of the proof** (2026-12-28). How the finished room looks and plays you have not judged yet (criterion 2).
- **Textures are compressed when a game is packed** and drawn so: the full room of 300 objects takes 260 MiB on this PC's card instead of 1,440, and the player's main memory falls from 2,108 to 211 MiB. The loading screen has a bar.
- **Scripts, the editor and assistants over MCP** can make, preview, measure, use and test such things.

**What was missed or is not good:**

- **The interactions of 300 objects stay within 0.2 ms a tick as a mean (0.134 to 0.136), not in every tick:** 37 to 39 % of the ticks take longer, 2 of 3,600 over 1 ms. A tick that looks for something to use takes 0.232 to 0.244 on average for that alone.
- **2 of 60 loads of the full room had a picture that stood over 100 ms** (219 and 187 ms; the target was none). The Physics Shooter, whose textures are not compressed, has one of about 160 ms every time.
- **Feet go up to 56 mm through the floor for some ticks when somebody stops,** as in Third Person: the walk fades into standing.
- **Arms go into walls, the chair and the open door while the player walks close by them.** The body keeps 0.30 m away and the elbows swing wider. 33.8 mm was the most seen, and the measure does not see much deeper.
- **Criterion 10 is not shown with an agent new to the code.** The agent that made a cupboard with the tools alone had written those tools.
- **No ASTC texture has been drawn by the engine yet:** only a phone can.
- Fingers do not close round what they hold, and first person has no arms.

## Acceptance

The criteria are the plan's section 8.

| # | Criterion | Result |
|---|---|---|
| 1 | In the room every line of 3.4's table works, on the PC and on the phone | **Met on the PC by the recorded runs:** a round of 60 s with an `expect` after each step, and a second one for what it does not pass by, both on every full test run, with keys, a gamepad's and a finger's input made by the tests (`project_template_tests`, E/m14-room). **Not verified:** the phone, and your playing it on either |
| 2 | Sitting, the drawer and the folder look right | **Not verified: your word on the finished room.** The measured limits are met in the room's actions: palm at most 4.7 mm off its grip, a standing foot 5.1 mm off the floor, no limb more than 6.8 mm in a thing (E/m14-room). It was looked at in stills only |
| 3 | However it is interrupted, the character is free again and nothing is left reserved or held | **Met:** each cell of 2.2's table, and 24 random runs of 3,600 ticks (`interaction_tests`) |
| 4 | The character is never let go inside a thing or a wall | **Met** in the same runs, looked at after every tick. Who walks at a door or chair that moves towards them may be in it for one tick, 28 mm at most seen |
| 5 | One press does one thing, with 20 objects in reach | **Met** (`interaction_tests`): 20 things, one target, one action a press |
| 6 | The choice between several actions works with keys, gamepad and touch | **Met in tests for all three. Not verified:** you on the phone, and a real gamepad: none was tried |
| 7 | The same input gives the same JSON twice, in the player and the editor, with and without frames | **Met** (`headless_tests`, `play_parity_tests`, `interaction_figure_tests`) |
| 8 | What `remember()` gives in one run, `recall()` puts back in another | **Met** (`interaction_tests`, and at five moments of the proof, E/m14-hands). Nothing keeps it on the disk: that is Milestone 15's |
| 9 | One object file serves many: a change in it is seen on 40 chairs at once | **Met** (`editor_interaction_tests`) |
| 10 | An agent given only the tools and the documents makes, fits, uses and tests a new object | **Done, but not by a stranger.** A cupboard was made, fitted by 16 previews, opened and shut in Play and tested, over the tools alone (E/m14-agent). The agent had written the tools and had two of the proof's files as examples. **Not shown with an agent new to the code** |
| 11 | The same in the editor by hand, without typing a number | **Met in a hidden editor** by clicks and drags given to its interface alone (E/m14-editor). **Not verified by hand:** the script for a real mouse, `Tests/RealInput/milestone14_interactions.ps1`, is written and was never run |
| 12 | The full room's textures take at most 250 MiB on the phone, nothing kept twice | **Not verified on the phone.** In its pack they are 194.0 MiB, worked out (194 planned). On the PC, whose format is larger, 260.0 MiB measured (260 planned), and 9 MiB instead of 1,089 stay decoded in main memory (E/m14-textures) |
| 13 | The full room meets the lines of 2.11's budget on the phone | **Not verified.** Line by line below |
| 14 | After Home and back the room looks as before, memory within 5 % | **Not verified on the phone.** On the PC the picture and the memory are the same after the renderer is made again (`instanced_drawing_tests`). In slice 0 the room with small, uncompressed textures came back on the phone with 400 MiB for 399 |
| 15 | Scenes and games without objects or the texture line: the same JSON, saves and packs | **Met:** the three games' JSON and every scene byte for byte (`headless_tests`, `engine_core_tests`); the three packs' SHA-256 as in slice 0, compared last in 6b |
| 16 | Windows and Android build with no warnings; every earlier test passes, none removed or weakened | **Met on Windows, 1,867 of 1,867, and both builds have no warning** (E/m14-builds). These are the working folders, with every changed source compiled again, not builds from nothing. Some earlier cases follow changes made on purpose; section "Tests that changed". **Not verified:** the tests on the phone, last run in Milestone 13 (781) |
| 17 | Documents | **Met:** `INTERACTIONS.md`, whose files a test writes out and plays, the Lua stub, compared with the bindings, `SCRIPTING.md`, `MCP.md`, `PLAYER.md`, `EDITOR_GUIDE.md`. In 8a their switches, paths and names were checked against the code and their parts on this milestone read; not every older section was read again |

### The budget of 2.11

300 objects, scale 0.6, no shadows, as you decided on 2026-12-29.

| Line | Budget | PC | Phone |
|---|---|---|---|
| Frame rate | mean 59 fps, no 10 s under 57, 600 ticks each | - | **not verified.** Slice 0, small uncompressed textures: 59.9 and 59.8 |
| One whole picture | 12.7 ms | - | **not verified.** Slice 0, small uncompressed textures: **13.7, over it** |
| Textures | 250 MiB | 260.0 MiB in the PC's format | **not verified,** 194.0 worked out |
| All memory | 900 MiB | 211 MiB of main memory or a little more | **not verified** |
| From Play to playing | 10 s with a moving bar, no stop over 500 ms | 3.2 s (compressed 1.8), longest picture 69 ms in the median run (compressed 50), 219 at worst | **not verified** |
| Interactions | 0.2 ms a tick on the PC, 1 ms on the phone | **mean 0.134 to 0.136: met. 37 to 39 % of the ticks over it** (5 runs, other programs at 7 to 8 %) | **not verified** |

The whole picture is the line most in doubt: nothing since slice 0 was meant to make it faster but smaller textures to read, and slice 0's were small already. If a line misses, the script looks for the largest room that holds it (not for interactions: the app has no smaller room of things to use), and 2.11 has the other ways out.

**Targets of the slices beside these:**

| Slice | Target | Result |
|---|---|---|
| 1b | The hand's setting out within 1.5 times the clip's largest step | **Met only with more time** than the plan's 0.15 s: it sets out 0.25 s before the touch |
| 1b | The same for a crouch | **Missed:** 94.4 mm a tick; going down is a fade, 83.9 mm of it with no hand at all |
| 2b, 2c | 300 objects under 0.2 ms a tick when nobody chooses | **Met:** 0.002 to 0.004 ms |
| 2d, 3a | Choosing among 300 under 0.2 ms | **Met as a mean:** 0.037 to 0.039, with something in the hand 0.050 to 0.054, before a full table up to 0.157. Single ticks up to 0.54, 1.75 and 0.84 ms |
| 6a | The same bytes packed twice; the player links no encoder | **Met.** The first packing of the full room takes 145 to 153 s, not the 72 s worked out before; 1.1 s from the cache |
| 6c | No picture over 100 ms while the full room loads | **Missed in 2 of 60 runs** (219 and 187 ms), probably the driver's first pictures; not proven |
| 6c | The mannequin's clips at least 5 MiB less | **Met:** 8.48 MiB |

## What was built

| Slice | Commit | What |
|---|---|---|
| 0, 0b | `64b0635`, `f4b2ea7` | Bytes counted by kind, one way of timing, the full room; compressed textures judged in the lab and on the phone |
| 1a | `1d86437` | A character can be held, turned and stepped |
| 1b | `cfc3aa9` | The action layer: clips over the graph, mirrored, hands on grips |
| 1c | `8d14c66` | The proof you tried |
| T1 to T3 | `2f48f49`, `92d9764`, `0b0c477` | Script tests without a window; instructions in every new project; the guide over MCP |
| 2a | `618a71c` | The object file |
| 2b, 2c | `432de7c`, `fe77e02` | The flow from the check to the release; parts, doors, links |
| 2d, 2e | `06f276b`, `d7a3e6f` | Choosing, the list and the outline; buttons and taps on the phone |
| 3a, 3b | `9514b0a`, `9893a23` | Hands: taking, carrying, putting; reading; remembering |
| 4 | `fee6322` | `engine.interact`, the callbacks, `INTERACTIONS.md` |
| 5a, 5b | `ef4f846`, `0bf6b3c` | The Interactions panel with its preview; four MCP tools |
| 6a to 6c | `68afee7`, `8e7d73c`, `0ae9f54` | Textures compressed when packing, drawn so; loading in steps |
| 7 | `91ebff4` | The template Room and `room_apk` |
| 8a | the commit that adds this file | 300 interactive objects measured, the phone's script, this draft |

**Faults older than this milestone, found and mended:** a script could not destroy anything that has children (since Milestone 6); a drag in a view from above went 997 m down in the editor; on a phone nothing said why a game could not start, the screen stayed black.

## Tests that changed

None was removed. In the slices' own words (the plan's section 11), what follows changes made on purpose: fixed lists of tools, topics, keys and templates grew; three cases of `interaction_tests` ask for the sooner way out since 2d; one of the proof's limits went from 30 to 100 ticks in 2c, and another counts more loosely for a late press; 6a's test that a project with the
texture line is packed as without it asks since 6b that only such a project gets them. The proof's checks with the folder were gone in 2c and came back in 3a with their old limits.

## Not done, not tried

- **On the phone:** everything since slice 0b. A person's thumb on the buttons, whether 200 ms and 10 dp part a tap from a look, the page and the bar as they are drawn, the sentence that says why a game cannot start.
- **A real gamepad; the real-input script; first person in the Room; an AMD or Intel card.**
- **A person's own MCP client, and an agent that has not seen this code.**
- Nobody but you has seen it move: every other judgement of looks is from stills, and yours was of the proof.
- Loading of Dead Signal is as it was, and no game but the full room has `textures compressed`.
- Old files in the texture cache are never cleared away. The folder can be deleted.

## Questions for you

1. **How does the Room look and play?** (Criteria 1 and 2.) On the PC now, on the phone in 8b.
2. **The phone, for 8b:** connected and unlocked on its home screen, about 45 minutes and the device tests, more if a line misses, and one tap for the new app.
3. **The real-input script** needs the PC for some minutes with nobody at it. May it run?
4. **Interactions in every tick under 0.2 ms?** The mean is within it. Asking only the things near by where they are could save up to about half of a tick that chooses (0.120 to 0.129 of 0.232 to 0.244 ms, three runs with clocks built in, E/m14-phone; not tried). I would do it only if the phone's line misses.
