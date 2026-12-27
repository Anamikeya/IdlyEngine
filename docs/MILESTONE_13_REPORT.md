# Milestone 13 report: what scripts cost, the checker and the debugger

Branch `milestone-13`, plan `docs/MILESTONE_13_PLAN.md`, on `milestone-12`'s tip `8886570`. Parts 1 and 2, the fiber trial and the `__gc` fix were
approved and done on 2026-12-26. Part 3, the step debugger, was approved the same day, with the recommended options, and done on 2026-12-27. Nothing is pushed or merged.

Hot lines (1d) were left out by your decision. **Still open: the run with a real mouse and keyboard** (`Tests/RealInput/milestone13_scripts.ps1`, written, not run) and `CLAUDE.md` (see the end).

Every time below was measured on this PC, an AMD Ryzen 7 5800X with an NVIDIA RTX 3080, Release build; the GPU took part only where the editor draws.

## In short

- **You can see which script is slow.** Window > Script Performance and the MCP tool `script_profile` name the costliest script, its callback and its
  entity, in Play and after Stop.
- **Misspellings are found before Play.** `engine.gmae.win()` is shown with "did you mean 'game'?" in the Script Editor, over MCP and by Package Project. It is advice: nothing is refused for it.
- **Scripts can no longer hang the engine through `__gc`,** and two more ways to do it that were found on the way are closed.
- **You can stop a script and look inside.** Breakpoints, steps, values and a stop at errors, in the Script Debugger panel and over MCP; the editor stays usable, and the run ends as if it had not been stopped.
- **Two targets were missed.** One frame of the Script Performance panel in 72,094 took 0.673 ms; the target was 0.5. And slice 3b alone made a call that no debugger looks at 12.1 ns dearer, where 9 counts as none; the whole debugger met it (3.8).
- **Nobody has clicked in the new panels with a real mouse, and nothing ran on the phone.**

## Acceptance

The criteria are the plan's section 8. "E/" is `docs/evidence/`.

| # | Criterion | Result |
|---|---|---|
| 1 | Windows and Android build with no warnings | **Met.** No warning in either build (E/m13-builds), at the end of part 2 and again after part 3. These were the working folders, with every source this slice changed compiled again, not builds from an empty folder. Not run on a device |
| 2 | Every earlier test passes, none removed or weakened | **Met.** 1,396 of 1,396 in 65 s at the end of part 3; 1,291 at the end of part 2 (1,191 at Milestone 12's end). In part 3 `editor_animation_tests` calls a function by its new name, and one list grew by the new panel's command. At the end of part 2: every test name of Milestone 12's end is still there. A few tests were changed because they list something that grew (the MCP tools, 33 to 35; the findings expected in scripts inside tests) |
| 3 | The three reference games give the same JSON as in slice 0 | **Met** (`headless_tests`) |
| 4 | The costliest script, callback and entity are named over MCP and in the panel, also after Stop | **Met** (`editor_remote_tests`; captures in E/m13-profile) |
| 5 | The same run gives the same calls, instructions and library work twice | **Met** (`script_world_tests`), for scripts without coroutines |
| 6 | Recording costs at most 100 ns a call | **Met: 79 ns on Mover** (95 % interval 72 to 85) **and 64 on the empty script,** 100 rounds, 14 % of the CPU in use. Shorter series before had said 68 to 135 on Mover |
| 7 | Each rule finds its broken script at the exact place; 0 false findings over the three sets | **Met:** 82 broken scripts; 0 false over the sets. That is what was tried, not a proof: a review of the first version found seven kinds of correct script outside the sets with a false finding, all fixed |
| 8 | 500 lines in under 5 ms, a script at the size limit in under 50 ms | **Met:** 0.68 ms for 558 lines, 7.8 ms for 260,818 bytes; the slowest text made for it 30 ms |
| 9 | Breakpoints, the three steps, values and break on error in every callback, in a sort, in a module's top level and in a spawned entity's `start` a tick later | **Met** (`script_debug_tests`, 30 cases). Not in a coroutine, while a script loads, or in an `on_stop` the engine calls: by design |
| 10 | A run stopped 100 times and continued ends as one that was not | **Met** (`editor_debug_tests`): the Physics Shooter for 300 ticks, twice, and Third Person for 200, state JSON and entities equal |
| 11 | While stopped the editor draws, MCP answers, the table of 2.3 holds, and Stop, Restart and closing work with `on_stop` | **Met** (`editor_debug_tests`, `editor_remote_tests`): 51 calls refused in the session with nothing changed; every MCP tool in one of two lists; `command_run` tried with every command |
| 12 | The unarmed debugger costs nothing; the player holds neither debugger nor checker | **The checker's half is met** (`the_player_does_not_hold_the_checker`, with `engine_player.exe` and `dead_signal.exe`). **The debugger's half too** (`the_player_does_not_hold_the_debugger`). **The unarmed cost: met by the whole debugger, missed by slice 3b alone.** Against the program without a debugger, 60 rounds, 14 % of the CPU in use: 3.8 ns a call more on the empty script (95 % interval 2.4 to 5.6; 9 counts as none) and 9.9 less on Mover (87). Slice by slice: 3a -6.9 and -47.2; **3b 12.1 (3.1 over the 9)** and 28.7; 3c -7.0 and -52.3. The code of a call is the same in 3a and 3b to the instruction (measured), so where the build put it is enough to explain it (reasoned) |
| 13 | An agent finds and fixes a planted bug and a planted slow script with the MCP tools alone | **Done once,** in 23 calls (E/m13-agent). The agent did not see what was drawn, but had written the program that draws, so it is weaker than a run by a stranger |
| 14 | The docs cover all three parts, limits included | **Met** (`SCRIPTING.md`, `MCP.md`, `EDITOR_GUIDE.md`, `PLAYER.md`, `architecture/010-scripting.md`). `CLAUDE.md` is not changed: see the end |

**Targets of the slices beside these:**

| Slice | Target | Result |
|---|---|---|
| 1b | The unexplained rest under 10 % on the Mover scene | **Met:** 5.19 % (5.10 to 5.36) |
| 1c | The panel under 0.5 ms a frame, 50 scripts with 10 instances each | **Missed by one frame of 72,094: 0.673 ms.** In the other nine of ten runs the longest was 0.322 to 0.442. Mean 0.06 ms. The PC was about 50 % busy; what that frame did is not known |
| 2a | Reads every shipped script and every file of Lua's own tests that Lua accepts | **Met:** all 33 files, each compiling to the same code |
| 2c | `engine.gmae.win()` with "did you mean 'game'" in all three places; saving still works | **Met** |
| 3a | Arming and disarming leaves the count of instructions as it was | **Met,** at 40 places of a call. Armed, a line that runs costs 30 to 45 ns: 10 % on Mover (no target) |
| 3b | Reading everything leaves memory, countdown and collector as they were | **Met,** 908,074 values at 900 stops. The unarmed cost of this slice alone: **missed,** 12.1 ns against 9 (criterion 12) |
| 3c | 100 breaks the same state; Stop, Restart and closing end cleanly; the table holds | **Met** |
| 3d | An agent sets a breakpoint, plays, reads a value, steps with the answer in the same call, and stops, with no window shown | **Met;** a step answers within one frame, at most 16 ms |
| 3e | The same session by mouse and keys; unsaved text kept | **Met in a hidden editor,** by clicks and keys given to its interface alone. **Not yet with a real mouse and keyboard** |
| 3e | A frame at most 16.7 ms while stopped | **Met:** the longest of 30,587 was 5.11 ms, the mean 1.63; the panel takes 0.046 ms of it (Physics Shooter; Ryzen 7 5800X, RTX 3080; the PC 46 to 62 % busy) |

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
| crash | `45fa954` | Question 4 below: a script can no longer crash the game in the ways found: the engine's finalizers, sol2's own values, and writes to the engine's types |

| 3a | `0fb8e55` | Stopping in the script runtime: breakpoints, steps, break on error, abort |
| 3b | `219311e` | Reading a stopped script: stack, values, conditions, lines that can be hit |
| 3c | `f17eaf3` | Stopping a run safely in the editor, on a stack of its own |
| 3d | `05d1e9a` | `debug_breakpoints`, `debug_state`, `debug_variables` and `debug_continue` over MCP |
| 3e | the commit after `05d1e9a` | The Script Debugger panel, the breakpoint column, the keys; this report's part 3 |

## The fiber trial (for part 3)

**All 12 cases pass:** a script can be stopped in the middle of a tick on a Windows fiber and carried on, also inside `table.sort`, inside a call from C++ and in an error's handler, and
ended there. One finding: a new fiber starts with the default floating-point mode, so the debugger copies the caller's at each tick (3c), or a changed mode would give
other results. The trial was with Lua and sol2 only; the editor's loop, the scene and physics on a fiber came with 3c.

## What the debugger does not do

- **It does not stop** in a coroutine, while a script loads, or in an `on_stop` that the engine calls. Values can only be read, and a condition compares one value with a constant.
- **It is the editor's, on Windows.** The player and the phone do not hold it.
- **A script that overflows Lua's stack** does so some calls earlier while a breakpoint is set anywhere (10 of 500,000 in one script). Break on errors alone changes nothing.
- **A condition on a large table** is slow: 263 us each time the line is reached, for a name that is not among 10,000.
- **A module that runs while the script requiring it then fails** is judged by its new text, and that script still has the old functions.
- What running a tick on the other stack costs was not measured.

## What the checker does not do

It says only what it is sure of, so no finding does not mean no mistake. It reads one file at a time: a field that only another script sets gives a hint, and a name another script adds to `engine` a warning.
A line can be silenced with a comment. The whole list is in `docs/SCRIPTING.md`, "What the checker finds".

## Not done, not tried

- **Clicks with a real mouse** in the Script Performance panel, the Script Editor's list, the Script Debugger and Package Project's dialog. The script for the first three is `Tests/RealInput/milestone13_scripts.ps1`; it waits for a free desktop. What the clicks call is tested without a window.
- **The phone:** no device test and no measurement. The phone never records script costs, and its packages do not hold the checker.
- **`scripts_check` holds the editor still** while it works: about 134 ms with 200 scripts. No target was set.
- **What the checker adds to the start of Play** was not measured on its own. Play of a scene that runs 200 scripts takes 80 ms in all.
- **A script or asset another program adds** is unknown to the editor, and so to the checker there, until Rescan.
- **A second run of criterion 13** by an agent that did not write the planting program.
- The `on`/`off` cost of recording inside the editor stays rough: 120 to 145 ns a scripted entity with a wide spread.

## Questions for you

1. **Part 3, the debugger: answered 2026-12-26, yes,** with the recommended options of decisions 3, 5, 6, 7, 11 and 12. Done.
2. **The instruction budget forgets up to 999 instructions each time long strings are compared in a table lookup** (`t[b]` with `b` of tens of thousands of bytes). A script
   made for it ran 12.0 million in one call; the limit is 10. Older than this milestone. Closing it would move where such scripts are stopped. Close it, or leave it?
3. **A coroutine counts for itself,** in steps of a thousand, so what it runs since its last full thousand is not in the budget. A script that makes many short ones runs more than its limit
   says; by how much was not measured (read, not run). The same question.
4. **Two possible crashes** (`Asset`'s own finalizer called by hand; sol2's storage globals set to nil): **run and closed 2026-12-27, no answer needed.** The finalizer did crash the game, given
   anything but an `Asset`; twice on the same `Asset` did not, on Windows. The globals at nil did not crash, but the engine's types stopped working in every script. Looking for the same hole elsewhere found
   five more ways, and the slice's review two more, one of them ordinary code (a shared field on `Entity` set to nil in a coroutine); all closed. 61 cases were run: 22 crashed before and none does now. That is
   what was looked for and found, not a proof that no other way exists. Scripts see two differences: calling a `__gc` is an error, and a table or an engine value cannot be the key of a field of a type (`docs/SCRIPTING.md`; E/m13-gc).
5. **An extra or a wrong optional argument** (`add_score(5, 5)`) is passed over by the engine, and games run with that. The checker reports it now. Keep it so, or make the engine refuse it one day?

6. **`load(text, name)` in a script, without its fourth argument, gives a function with no globals at all.** Older than this milestone, found by 3d; Lua itself would give it the script's. Mend it?

## For CLAUDE.md

**It has the points of parts 1 and 2 up to slice 2c since `e2aa61b`** (the first list below). What the slices crash and 3a to 3e add is the second list; it was not changed, as the slices were told.

From parts 1 and 2:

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

From the slices crash and 3a to 3e:

- **`Engine/Scripting`:** `engine_script_debug`, a library of its own: `script_debugger.h` (breakpoints, steps, the stop) and `debug_reader` (stack and values, read without making anything in the scripts' Lua state). The runtime has only the
  null pointer of `script_debug_hook.h`. **The player and games must not link it** (`script_debug_tests` looks). `cmake/thirdparty/lua_budget` also patches how finalizers and hooks work: scripts cannot call a `__gc`, and a table or an engine value cannot be the key of a type's field.
- **`Engine/Editor`:** `TickFiber.hpp` (a tick on its own stack while the debugger is armed), `ScriptDebugView.hpp` (what the Script Debugger shows, without a window; `RememberedBreakpoints`), `src/ui/ScriptDebugPanel.cpp`, `src/UiSteps.hpp`. `EditorSession::on_script_texts_changed` moves the person's breakpoints before a tick runs a new text.
- **Rules for a stopped run:** `EditorSession::not_stopped()` is asked by everything that would change the run, the scene, the project or its assets. `game()` and `animation_controls()` are null while stopped; `shown_game()` and `animation()` are for reading.
  A new MCP tool goes in one of the two lists of `editor_debug_tests` (works or refused while stopped), and a new command that only looks in `runs_while_stopped` (`RemoteTools.cpp`) and the test's list. Breakpoints have an owner, `Person` or `Agent`.
- **Editor switches:** `--break-at "<script>:<line>[ if <condition>]"` (repeatable; `/Game/Scripts/Gate:12`); `--ui-steps <file>` (tests, with `--hidden` and `--ui-map`: clicks and keys given to ImGui alone; format in `UiSteps.hpp`). It does not replace a real-input run.
- **MCP:** `debug_breakpoints`, `debug_state`, `debug_variables`, `debug_continue`; `play`, `step` and `game_input` also answer `stopped`. `command_run` refuses `Debug.*`.
- **Settings folder:** `breakpoints.txt`, the person's breakpoints by project; never in a project.
- **Keys:** a context is asked in the order of `context_stack()`; the debugger's keys come before the viewport's when the Script Editor or the Script Debugger has the keyboard.
- **`script_benchmark`:** `--debug attached|armed|same_line`; for a small difference `docs/evidence/m13-debug/debug_series.py`.
- **Test programs:** `script_debug_tests` and `editor_debug_tests` are new. **Real input:** `Tests/RealInput/milestone13_scripts.ps1`, not run yet.
