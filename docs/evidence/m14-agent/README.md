# Milestone 14, slice 5b: a new object made over MCP alone

2026-12-30, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080. A hidden editor, reached through `engine_mcp.exe`; the project is a new copy of the Third Person template in a scratch folder, which has no interactive object. How the tools work: `docs/MCP.md`, "Fitting an object to the body".

**Who did it, and what they knew.** The same agent that wrote the four tools and the guide's topics on the same day. So this is no proof that somebody new gets there: it knew the format, and that a door needs a kinematic body. What it used in the first pass is the tools' answers, the guide, `docs/architecture/006-scene-format.md` and two files of `Samples/InteractionProof` (`mannequin.object`, copied, and `door.object`, read). It did not look into the engine's sources until an answer was wrong; then it did, to mend it. The review does it again with another object.

| What the row asks | Outcome |
|---|---|
| Makes a cupboard that was not there before | `script_write`, `entity_create` with `object`, one `entity_set` and eight `entity_create` for what one sees |
| Fits it by previews | First pass: 16 previews. The last ones have nothing in `to_mend`: palm 0.1 cm from the handle and 0.1 cm from the door's edge at the moment of the touch, and nothing over the limits of `docs/MCP.md`: the feet on the floor to a tenth of a centimetre, and for `close` the left forearm 0.8 cm in the door (tick 12; told of from 1 cm) |
| Uses it in Play | `interaction_use` open and close: `done` both times |
| Writes its headless test | `Tests/cupboard.test`; `tests_run`: 1 passed, 0 failed |
| A breakpoint in `on_interact` does not hang it | `interaction_use` answers `stopped` at Cupboard:4, `debug_continue` lets the action end, the door is open |

- `first_pass.txt`: the first pass as it was, 64 calls, mistakes included. It ends with a **failed** test, by a fault of the engine (below). Its 17 pictures were not kept: the names in it, `01-` to `17-`, are not the files of this folder.
- `transcript.txt` and the pictures: the second pass after the mending, 40 calls, none refused. It is not a second attempt from nothing: `cupboard_run.py` makes the calls whose numbers the first pass found. Run it again with `python -I docs/evidence/m14-agent/cupboard_run.py <bin folder> <new scratch folder>`.
- `01` and `02` opening it, `03` and `04` shutting it, `05` the game with its HUD.

**What did not suffice in the first pass, and what was done:**

1. Nothing said how a character gets a character file; without one there were no numbers and nobody in the picture. The guide has a topic `reaching` with a whole file for the Mannequin, and `no_numbers` names it. The second pass took its file from there.
2. `no_numbers` asked for lines `left_arm` and `left_leg`, which do not exist. Mended.
3. A door 79 cm wide met the body, and the action was broken off; `note` said so and `to_mend` was empty. It is now the first thing in `to_mend`, with what to do.
4. The arm goes through a door that swings towards it unless the hand lets go early (`hand ... from 0 to 0.5`) and one stands beside the swing. That took previews 5 to 13 to find; the topic `fitting` says it now.
5. **A fault of the engine, older than this slice:** the check at the start of a game measured the grip of `close` with the door shut, where nobody shuts it, and reported "it stays 9 cm off". The preview had it right (0.2 cm). The check now has the parts where the action's `when` wants them (`interaction_figure_tests.a_grip_is_measured_where_its_action_finds_it`). With that it also reported the cabinet of `docs/INTERACTIONS.md`: its handle was 5 cm out of reach for who shuts it, and a preview of the same shape showed the forearm in the door while opening. The example is mended; the preview of its numbers on this cupboard has nothing in `to_mend`.
6. `interactions_list` left `problems` out where there are none, while other answers give an empty list. Always there now.

**What the review found.** The reviewer, another agent that had read the code and the guide first, made a chest with a lid and a cupboard on a wall the same way, in a new project. Both were made and the chest was opened, shut and tested (1 passed), but `to_mend` was never empty for opening the chest, and opening the wall cupboard was not fitted. What was mended:

1. **The feet sank into the floor after every low grip**, 5.1 cm standing and 5.5 cm walking off (measured by the new test before the change). Seen by a player, not only by the numbers: the crouch fades for 0.2 s and the feet were given back to the clips in 0.15 s. Now they stay on the floor until it is gone: 0.1 cm and 1.4 cm, the latter being the walk's own clip.
2. **The guide's "let go early" had a door open by itself** where the grip is high: that reach touches at 0.83 s and the hand let go at 0.5 s. The guide gives the times for each height, and `to_mend` says it when no palm is on a grip at the touch.
3. From `above` nothing was seen under a ceiling. The camera now stays below it, with a wider lens.
4. `script_write` named the path it was asked for, not the file it made; `entity_set` with another object file kept states of the old one, and did not say what it broke. All mended, with tests.

`after_review.txt`: a chest and a wall cupboard of the same kind once more, with the mended tools: 27 calls, none refused, nothing in `to_mend` for opening and shutting either, and `done` four times in Play. Made by the agent that did the mending, who had tried other numbers before; `after_review_02.png` is the way up from the chest, `after_review_04.png` the view from above under a ceiling at 2.5 m.

**Time.** A preview with its picture took 98 to 116 ms in the first pass and 78 to 116 ms in the second, as the client sees it; `interaction_use` 8 to 14 ms. All programs were at 70 % of the CPU at one look before the second pass, which was made again on the final code; not measured otherwise.

**Builds:** every .cpp of Engine, Tests and Games was compiled again before the review, `build_windows.txt` and `build_android.txt`; what the corrections changed was compiled in several builds, of which these files have the last. No warning in any (Android built, not run). The full suite on the final code: 1807 of 1807 passed, 112.36 s, the CPU at 37 % just before.
