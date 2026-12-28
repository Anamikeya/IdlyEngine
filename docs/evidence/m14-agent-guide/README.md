# Milestone 14, slice T3: the guide over MCP

What the tool `guide` answers and where its texts are: `docs/MCP.md`, "The guide". PC: Ryzen 7 5800X, GeForce RTX 3080 (it draws the editor's
and the player's pictures the examples ask for). Run on 2026-12-28.

| Target of the plan's row | Result |
|---|---|
| Every example is run or checked by a test | Met. 120 lines of Lua, one for every function, method, field, type and event: each checked by the script checker and run three ticks in Play without a script error (`every_line_of_lua_is_checked_and_runs`). 41 calls of tools, one for each, made in one order through `engine_mcp.exe` in a hidden editor (`one_call_of_every_tool_works_as_the_guide_shows_it`). The examples of the 27 topics: calls made, files written, scripts put on entities, two commands run by PowerShell, and eleven script tests on what they do, with the template's own five beside them: 16 of 16 passed (`the_topics_examples_work_as_written`) |
| Every function an answer names exists | Met. Every name in backticks in a topic, and in all answers every `engine.` name, switch and example call, is looked up in what the program has or in the source that reads it, a switch in the program named before it (`every_name_in_an_answer_exists`). Thirteen bits of Lua (`self`, `nil`, `10 / 2`...) are not looked up but tried (`what_the_topics_say_of_lua_is_so`). Names, parameters and read-only fields are compared with the script checker's list, which is itself compared with the live bindings (`script_stub_tests`) |
| An unknown word gives the nearest topics | Met: three topics for a misspelled word; for a word like none it knows every topic, as three would be chance; also for foreign and broken words up to 100,000 bytes (`an_unknown_word_gives_the_nearest_topics`) |

It works with no editor (`remote_tests.relay_answers_the_guide_without_an_editor`) and while a script is stopped
(`editor_debug_tests.every_mcp_tool_works_or_is_refused_while_stopped`).

## Do the tests notice

`break_guide.py` breaks the texts and the code 38 ways, one at a time: 38 noticed, and with nothing broken every case passes (`broken_guide.txt`, on the final
texts and code).

## Size and time

`measure_guide.py`, output in `measured.txt`: over the relay's stdin and stdout, the median of five times each question. Another program was running: CPU load 23 % just before,
70 % just after.

| Asked | Questions | Answer, bytes, median and most | Time, ms, median and most |
|---|---|---|---|
| A topic | 27 | 1,099, 1,535 | 0.06, 0.07 |
| A Lua name | 120 | 142, 1,586 | 0.04, 0.07 |
| A tool | 41 | 380, 1,160 | 0.04, 0.06 |
| Unknown words | 3 | 1,545, 1,612 | 0.50, 5.96 (a word of 400 letters) |
| Nothing: the list of topics | 1 | 1,831 | 0.05 |

The first answer of a relay that is up and has read nothing yet takes 0.30 ms (median of 5 relays).

## Nothing else changed

`pack_hashes.py`, output in `packs.txt`: the packs of Third Person, Physics Shooter and Dead Signal have the SHA-256 written in `docs/evidence/m14-agent-start/README.md`.
`headless_tests.reference_json_unchanged` and the scenes' references pass as they were. The player does not hold the guide (`the_player_does_not_hold_the_guide`).

Build: 0 warnings on Windows and Android. Full suite: 1,523 of 1,523 in 75 s, 8 at a time (CPU load of other programs 17 to 54 % in three looks just before).

## What a review found

The first version passed its tests and said wrong things all the same:

- A character that is not turned was said to look along -Z. It looks along +Z; only a camera looks along its -Z. Two lines of Lua had it wrong too, and the starter guide since slice T2. `ahead_is_where_a_character_walks_and_a_camera_looks` now walks
  three ways and compares.
- The engine's behaviors were hardly named, and a pickup was said to be something to write. The topics `behaviors` and `shooter` name all 25, and say that `pickup` and `weapon` do nothing for a `character_mover`.
- Words of a house (drawer, lamp, folder, stairs) led to topics that had nothing to do with them. They have their topics now, two of them new (`models`, `lights`), and a word like none known gets the whole list in place of three topics taken by spelling.
- A switch of the wrong program passed, and some words were looked up in a way that could not fail. What the texts say of Lua is now tried in play.

The lamp of the topic `lights` was looked at once: Third Person at `ev100` 6 without its sun, a picture after 60 ticks with the lamp on, off, and off and on again. The ground's mean brightness is 25.41, 23.47 and 25.41 of 255. The pictures are not kept.

## Not checked

- No AI agent has worked with the guide yet. What agents will ask is a guess; the words that lead to a topic are in its `words:` line and easy to add to.
- The events' lines (`on_hit` and the like) are called by the test's script, not by a real hit. The trigger events are also played for real, in the zone example.
- The zoom example runs, and reads the camera's distance; that the picture then comes closer was not looked at.
- That the sentences are right, beyond the names in them and what the examples show, was checked by reading the code and by trying the tools in a hidden editor, not by a test. The review above shows what that misses. The topic `shooter` has only its example played; its sentences come from `game.cpp`.
- Android: built, not run on the phone. The guide is not in any app.
