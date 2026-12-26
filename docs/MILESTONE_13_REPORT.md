# Milestone 13 report, parts 1 and 2: what scripts cost, and the checker

Branch `milestone-13`, plan `docs/MILESTONE_13_PLAN.md`, on `milestone-12`'s tip `8886570`. Parts 1 and 2, the fiber trial and the `__gc` fix were
approved and done on 2026-12-26. Nothing is pushed or merged.

**Part 3, the step debugger, awaits your approval** (the plan's checkpoint, with decisions 3, 5, 6, 7, 11 and 12). Nothing of it was started but the trial
0b that was approved with the rest. Hot lines (1d) were left out by your decision.

Every time below was measured on this PC, an AMD Ryzen 7 5800X with an NVIDIA RTX 3080, Release build; the GPU took part only where the editor draws.

## In short

- **You can see which script is slow.** Window > Script Performance and the MCP tool `script_profile` name the costliest script, its callback and its
  entity, in Play and after Stop.
- **Misspellings are found before Play.** `engine.gmae.win()` is shown with "did you mean 'game'?" in the Script Editor, over MCP and by Package Project. It is advice: nothing is refused for it.
- **Scripts can no longer hang the engine through `__gc`,** and two more ways to do it that were found on the way are closed.
- **One target was missed:** one frame of the panel in 72,094 took 0.673 ms; the target was 0.5.
- **Nobody has clicked in the new panels with a real mouse, and nothing ran on the phone.**

## Acceptance

The criteria are the plan's section 8. "E/" is `docs/evidence/`.

| # | Criterion | Result |
|---|---|---|
| 1 | Windows and Android build with no warnings | **Met.** No warning in either build (E/m13-builds). These were the working folders, with every source this slice changed compiled again, not builds from an empty folder. Not run on a device |
| 2 | Every earlier test passes, none removed or weakened | **Met.** 1,291 of 1,291 in 58 s (1,191 at Milestone 12's end). Every test name of Milestone 12's end is still there. A few tests were changed because they list something that grew (the MCP tools, 33 to 35; the findings expected in scripts inside tests) |
| 3 | The three reference games give the same JSON as in slice 0 | **Met** (`headless_tests`) |
| 4 | The costliest script, callback and entity are named over MCP and in the panel, also after Stop | **Met** (`editor_remote_tests`; captures in E/m13-profile) |
| 5 | The same run gives the same calls, instructions and library work twice | **Met** (`script_world_tests`), for scripts without coroutines |
| 6 | Recording costs at most 100 ns a call | **Met: 79 ns on Mover** (95 % interval 72 to 85) **and 64 on the empty script,** 100 rounds, 14 % of the CPU in use. Shorter series before had said 68 to 135 on Mover |
| 7 | Each rule finds its broken script at the exact place; 0 false findings over the three sets | **Met:** 82 broken scripts; 0 false over the sets. That is what was tried, not a proof: a review of the first version found seven kinds of correct script outside the sets with a false finding, all fixed |
| 8 | 500 lines in under 5 ms, a script at the size limit in under 50 ms | **Met:** 0.68 ms for 558 lines, 7.8 ms for 260,818 bytes; the slowest text made for it 30 ms |
| 9 to 11 | The debugger | **Not judged:** part 3 |
| 12 | The unarmed debugger costs nothing; the player holds neither debugger nor checker | **The checker's half is met** (`the_player_does_not_hold_the_checker`, with `engine_player.exe` and `dead_signal.exe`). The rest is part 3 |
| 13 | An agent finds and fixes a planted bug and a planted slow script with the MCP tools alone | **Done once,** in 23 calls (E/m13-agent). The agent did not see what was drawn, but had written the program that draws, so it is weaker than a run by a stranger |
| 14 | The docs cover all three parts, limits included | **Parts 1 and 2 are covered** (`SCRIPTING.md`, `MCP.md`, `EDITOR_GUIDE.md`, `PLAYER.md`, `architecture/010-scripting.md`). `CLAUDE.md` is not changed: see the end |

**Targets of the slices beside these:**

| Slice | Target | Result |
|---|---|---|
| 1b | The unexplained rest under 10 % on the Mover scene | **Met:** 5.19 % (5.10 to 5.36) |
| 1c | The panel under 0.5 ms a frame, 50 scripts with 10 instances each | **Missed by one frame of 72,094: 0.673 ms.** In the other nine of ten runs the longest was 0.322 to 0.442. Mean 0.06 ms. The PC was about 50 % busy; what that frame did is not known |
| 2a | Reads every shipped script and every file of Lua's own tests that Lua accepts | **Met:** all 33 files, each compiling to the same code |
| 2c | `engine.gmae.win()` with "did you mean 'game'" in all three places; saving still works | **Met** |

## What was built

| Slice | Commit | What |
|---|---|---|
| gc | `7edad12` | Scripts cannot set a `__gc`; two more ways past the instruction budget closed (a `__close` in a stopped coroutine, the handler of `xpcall`) |
| 0, 0b | `460d20f` | The baseline with its spread; the fiber trial |
| 1a | `75e887c` | The recorder: exact instructions, time and memory of every call |
| 1b | `c013811` | `script_profile`, the perf logs' `script_cost` lines |
| 1c | `49f0199` | The Script Performance panel |
| 2a | `a5f4f96` | The checker's own Lua 5.4 parser |
| 2b | `7e828cc` | Its rules, from `docs/lua/engine.lua`; that file tested against every binding |
| 2c | `3fd56fa` | The findings in the Script Editor, over MCP (`scripts_check` is new), at Play's start and in Package Project; this report |
| crash | the commit after `e2aa61b` | Question 4 below: a script can no longer crash the game in the ways found: the engine's finalizers, sol2's own values, and writes to the engine's types |

## The fiber trial (for part 3)

**All 12 cases pass:** a script can be stopped in the middle of a tick on a Windows fiber and carried on, also inside `table.sort`, inside a call from C++ and in an error's handler, and
ended there. One finding: a new fiber starts with the default floating-point mode, so the debugger would have to copy the caller's at each tick, or a changed mode would give
other results. It was tried with Lua and sol2 only: the editor's loop, the scene and physics on a fiber were not. Nothing speaks against the plan's recommended way.

## What the checker does not do

It says only what it is sure of, so no finding does not mean no mistake. It reads one file at a time: a field that only another script sets gives a hint, and a name another script adds to `engine` a warning.
A line can be silenced with a comment. The whole list is in `docs/SCRIPTING.md`, "What the checker finds".

## Not done, not tried

- **Clicks with a real mouse** in the Script Performance panel, the Script Editor's list and Package Project's dialog. What the clicks call is tested without a window.
- **The phone:** no device test and no measurement. The phone never records script costs, and its packages do not hold the checker.
- **`scripts_check` holds the editor still** while it works: about 134 ms with 200 scripts. No target was set.
- **What the checker adds to the start of Play** was not measured on its own. Play of a scene that runs 200 scripts takes 80 ms in all.
- **A script or asset another program adds** is unknown to the editor, and so to the checker there, until Rescan.
- **A second run of criterion 13** by an agent that did not write the planting program.
- The `on`/`off` cost of recording inside the editor stays rough: 120 to 145 ns a scripted entity with a wide spread.

## Questions for you

1. **Part 3, the debugger: yes or no,** and its decisions 3, 5, 6, 7, 11 and 12? The trial supports decision 3's recommendation, the fiber.
2. **The instruction budget forgets up to 999 instructions each time long strings are compared in a table lookup** (`t[b]` with `b` of tens of thousands of bytes). A script
   made for it ran 12.0 million in one call; the limit is 10. Older than this milestone. Closing it would move where such scripts are stopped. Close it, or leave it?
3. **A coroutine counts for itself,** in steps of a thousand, so what it runs since its last full thousand is not in the budget. A script that makes many short ones runs more than its limit
   says; by how much was not measured (read, not run). The same question.
4. **Two possible crashes** (`Asset`'s own finalizer called by hand; sol2's storage globals set to nil): **run and closed 2026-12-27, no answer needed.** The finalizer did crash the game, given
   anything but an `Asset`; twice on the same `Asset` did not, on Windows. The globals at nil did not crash, but the engine's types stopped working in every script. Looking for the same hole elsewhere found
   five more ways, and the slice's review two more, one of them ordinary code (a shared field on `Entity` set to nil in a coroutine); all closed. 61 cases were run: 22 crashed before and none does now. That is
   what was looked for and found, not a proof that no other way exists. Scripts see two differences: calling a `__gc` is an error, and a table or an engine value cannot be the key of a field of a type (`docs/SCRIPTING.md`; E/m13-gc).
5. **An extra or a wrong optional argument** (`add_score(5, 5)`) is passed over by the engine, and games run with that. The checker reports it now. Keep it so, or make the engine refuse it one day?

## For CLAUDE.md

Not changed, as the slices were told. It should say:

- **Current milestone and branch:** Milestone 13, `milestone-13`; `milestone-13 now` in the working rules.
- **`Engine/Scripting`:** `script_profile.h` and `src/script_recorder.h` (what scripts cost); `engine_script_check`, a library without Lua or the engine: `lua_syntax.h` (parser), `script_check.h` (rules), `src/api_model.cpp`.
  The checker knows the engine from `docs/lua/engine.lua`, built into it. **The player and games must not link it** (`script_check_tests` looks).
- **`Engine/Package`:** `script_names.h`, a project's names as the checker needs them. **`Engine/Editor`:** `ScriptProfileView`, `ScriptCheckView` (what the panels show, testable without a window).
- **Rules:** a changed binding needs its stub, and `script_stub_tests` now tries every parameter, field and operator; the stub's aliases `engine.ScriptName`, `AssetName` and `SceneName` mark texts that name something of the project.
  A shipped script, or one in a test, with a finding fails `script_check_tests`: mend it, or add a planted mistake to the list there. Scripts cannot set `__gc`.
- **Editor switches:** `--perf-scripts` (record script costs in a timed run), `--panel-size <width> <height>` (with `--panel`), `--open-script <path in Assets>[:<line>]` (with `--screenshot`); `--run` works in every timed run.
- **MCP:** `script_profile` and `scripts_check`; `findings` in `script_check` and `script_write`.
- **`script_benchmark`:** `--record`, `--only <name>`; for a small difference `docs/evidence/m13-profile/record_series.py`, as 5 rounds cannot tell.
- **Test programs:** `script_check_tests` and `fiber_trial_tests` (Windows) are new.
