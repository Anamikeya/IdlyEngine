# Milestone 13 plan: tools for scripts

**Status: parts 1 and 2 approved** (2026-12-26, the user: "start milestone 13"), with the recommended options of section 7's
decisions 1, 2, 4, 8, 9, 10, 13 and 14: slices 0, 0b, 1a to 1c and 2a to 2c, and before them the small `__gc` fix of
decision 10. Hot lines (1d) are left out. **Part 3, the debugger, was approved at the checkpoint** later the same day
("do all of it because I guess we will need a debugger"), with the recommended options of decisions 3, 5, 6, 7, 11 and 12.
Before it, the two possible crashes of the report's question 4 are run and closed. Branch `milestone-13`, from `milestone-12`'s tip `8886570`. No merge
and no push without the user's approval.

The order, changed by the user on 2026-12-26: Milestone 14 is interactions, Milestone 15 the story system
(`docs/MILESTONE_15_PLAN.md`, a draft), Milestone 16 one very detailed house. Procedural generation and open worlds come
later, if they are needed.

## Why and the target

The engine keeps Lua. What is missing is help in writing it. Today a person or an agent cannot see which script is slow,
learns of a misspelled function only when that line runs (some misspellings never give an error at all), and can look
inside a running script only with `print`. Three parts, in the order the user confirmed on 2026-12-26:

1. **A speed view:** what each script costs, in an editor panel and over MCP.
2. **A checker:** misspelled names, wrong arguments and similar, found before Play, in the editor and over MCP.
3. **A step debugger:** breakpoints, pause, step and values, in the editor and over MCP.

The target:
- after a run, one MCP call or one look at a panel names the costliest script, its callbacks and its heaviest instances;
- `engine.gmae.win()` inside `tick` is reported with line, column and a suggestion before Play, and **no shipped script
  gets a false warning**;
- a breakpoint stops the game inside any callback of a tick (not inside a coroutine, 2.3), the editor stays usable,
  and a run that was stopped and continued ends in the same state as one that was not;
- a game that uses none of it runs as before: same results, same budget stops, no measurable cost in the player.

There is no language of our own and no visual node editor.

## 1. Audit: what is there now

Three read-only passes on 2026-12-26 over `milestone-12` at `3cf26ba` with uncommitted work present. **Line numbers will
move; look them up again when work starts.** No engine code was built or run. The labels:
- **Measured:** a number from this repo's evidence files (this PC, Ryzen 7 5800X, Release), or from a text probe the
  audit ran over the scripts. No timing was taken for this plan.
- **Read:** in the code at the cited line. The scripting runtime, play session, MCP and Lua hook lines were read
  twice, by the audit and again while writing this. Those marked *(once)* were read by the audit only.
- **Reasoned:** inferred, not run. Slices test these.
- **Web:** public pages, read once through a summary; check again before relying on them.

Short names: `RT` = `Engine/Scripting/src/script_runtime.cpp`, `SW` = `Engine/Scripting/src/script_world.cpp`,
`PS` = `Engine/Runtime/src/play_session.cpp`, `ES` = `Engine/Editor/src/EditorSession.cpp`,
`REM` = `Engine/Editor/src/RemoteTools.cpp`, `lua/` = `D:\AI\GameEngine\resources\lua` (5.4.9, read-only).

### 1.1 Running and counting

| Fact | Basis |
|---|---|
| Every callback goes through one function, `Impl::call`; script top levels go through `build_class` | read, RT:1122-1159, 988-1003 |
| One hook, `count_instructions`, runs every 1,000 Lua instructions and charges the call and the tick | read, RT:62, 225, 715-741 |
| Limits: 10 million instructions a call, 20 million a tick, 256 MB | read, `script_runtime.h:39-46` |
| Work inside C library functions is charged too, but only while the hook **is** `count_instructions` | read, RT:745-749 |
| `lua_sethook` is called in four places, always with the count mask alone, and restarts the count | read, RT:225, 738, 761, 833; `lua/ldebug.c:134-145` |
| Per script or per callback, nothing is kept. Per entity a count is kept for one tick, for an error text | read, RT:1139, 1162-1174, 1224-1230 |
| Only the time of all scripts together is measured, and it includes applying their moves and deletes | read, PS:221-231, 267-286; SW:233-250 |
| That total runs on from one Play to the next: no reset of `timing_` was found | read, ES:2179; `EditorSession.hpp:138, 537` |
| Memory is one number for the whole Lua state | read, RT:88-107, 1288 |

**What this means for a view per script** (reasoned from those lines):
- The count moves in steps of 1,000 and lands on whichever script is running when it wraps, so a short `tick` shows 0
  most of the time and 1,000 now and then. It is good enough for a budget, not for comparing two versions of a script.
- Lua already counts down every instruction (`lua/ldebug.c:940`). Reading that countdown before and after a call gives
  the exact number, with no new hook, for a script with no coroutine and no `__gc` function (2.1).
- `engine.find`, raycasts and spawns cost time and almost no instructions, so time and instructions are both needed.

**Existing times** (measured, `docs/evidence/m6-performance/script_benchmark.txt`, 500 instances, before Milestone 12's
library charges): an empty `tick` 0.148 ms a tick, Mover 1.358 ms, and 500 moves through the command bus alone 0.456 ms.
So "applying changes" is a visible part and needs its own row. The file holds **one run and no spread**, so it cannot say
what counts as "no measurable cost"; slice 0 records that.

### 1.2 Checking

- **The check compiles the text and runs its top level** in a throwaway runtime (read, RT:1292-1296; ES:3436-3458). It
  finds syntax errors, a missing class table and bad properties. It never looks inside functions, and stops at the
  first error.
- The Script Editor runs it 0.4 s after typing stops, on the UI thread (read, `ScriptPanel.cpp:244`). `script_check`
  and `script_write` use the same path; `script_write` refuses to save on a failure (read, REM:1389-1413, 1482-1489,
  *once*).
- **Several mistakes give no message at all** (read, *once*): a misspelled field read (`entity.postion`) is nil, and a
  misspelled callback (`on_triger_enter`) is never called, because only known names are looked up (RT:1038-1043).
- `docs/lua/engine.lua` (503 lines) describes every binding with types. Its test compares **names only**
  (read, `script_stub_tests.cpp:183-216`), so its argument types are unproven. One gap is known: `number * Vec3` works
  (RT:258-259) and is not in the stub (*once*).
- **The probe** (measured; regular expressions, not a parser) found no unknown `engine.*` name in the 7 shipped
  scripts, 3 evidence scripts and 59 scripts inside tests. Nearly all of its other reports were its own mistakes,
  which is the case for a real parser.
- Packaging finds only `require`, `Asset` and `load_scene` with literal names, by regular expression
  (read, `cook.cpp:189-212`).

### 1.3 Stopping a running script

- Scripts run in the middle of `PlaySession::tick()`, before and after physics, never inside the physics step
  (read, PS:212-300). `ticks_` goes up at the start of the tick, so a moved counter does not mean a finished tick
  (read, PS:213).
- The editor has one loop on one thread: `pump_mcp()`, then `session.update()` (read, `Main.cpp:452, 468`). MCP's `step`
  and `game_input` run ticks **inside** the pump (read, REM:1562-1579), which keeps the message at the front of its
  queue until the answer is made (read, `McpServer.cpp:77-92`).
- The scene, the ECS and the command bus refuse other threads (read, `Engine/ECS/src/World.cpp:7-11`; scene, bus and
  physics *once*).
- One Lua hook can take count and line events together, count first (read, `lua/ldebug.c:950-960`). A new coroutine
  copies its parent's hook; an old one keeps its own (read, `lua/lstate.c:306-309`). `docs/SCRIPTING.md:218` offers
  coroutines to scripts; no shipped script uses them (searched).
- Lua does not call hooks inside a hook (read, `lua/ldo.c:376`, *once*), so Lua code run from there would have **no
  instruction budget** and could hang the editor. The same is true today of a `__gc` function (decision 10).
- The file watch (every 500 ms) and saving a script both reload running scripts at once (read, ES:2270, 3330).
- A script's top level at Play start, a reload and `on_stop` run outside `tick()` (read, SW:103, 207-213). A spawn runs
  only a new script's top level at once; the copy's `start` waits for the next tick (read, SW:116-129, 147-153, 386-402).
- Any failed call but one stopped by the tick's budget switches its instance off, and a switched-off instance gets no
  `on_stop` (read, RT:1124, 1147-1154).
- Lua is built as C++ here, so a Lua error is a C++ exception (read, `GameEngineDependencies.cmake:145-163`,
  `lua/ldo.c:53-61`).
- The Script Editor's widget can draw a column beside the line numbers, a hover text and a line's context menu
  (read, `TextEditor.h:425, 502, 510`). It has one marker a line, already used for errors (*once*).
- **Found while writing this** (reasoned from RT:711, 754-763, 822-826): while a script is stopped, the runtime stays
  the thread's `running` one. Checking a script in the meantime compiles text before it makes a protected call of its
  own, and long-string work done there would be charged to the **stopped** script. `running` must be cleared on a stop
  and put back on continue, with a test.

### 1.4 The interfaces

- A new MCP tool is a row in `Engine/Remote/src/tools.cpp`, a line in `RemoteTools::dispatch` and a row in
  `docs/MCP.md`. Two tests hold fixed lists and a count of 33 tools (read, `remote_mcp_tests.cpp:299-316, 406`): they
  are extended on purpose, not weakened. Slices of Milestone 12 may change the count first.
- A tool that changes something waits while the user is busy; a read-only one is always answered (read, REM:1716,
  1766-1775).
- A new panel touches about eight places, among them two copies of `panel_keys` and an array of 12
  (read, `CommandUI.cpp:768, 810, 1039`; `EditorUI.hpp:514`). No test compiles the panels, so logic goes in
  `EditorSession` and panels only draw it.
- `state_json` promises "never a time, path or timing, so it repeats byte for byte" (read, `headless.h:118-119`).

## 2. Design

### 2.1 The speed view (slices 1a-1c, 1d opt-in)

**The recorder** is plain C++ inside `ScriptRuntime`, at `Impl::call` and `build_class`. For each call it adds up: calls,
failures, skipped calls, time (sum and longest, with its tick), Lua instructions, library work, bytes allocated and
freed. It keeps:
- totals for each script and callback since Play;
- totals for each living instance. A removed instance is folded into one row "removed" for its script, and past 10,000
  living instances new ones go into one row "others", so a game that spawns for hours does not grow the recorder;
- the last 300 ticks (5 s) for each script, for "now" and a small graph.

`Instance` and `LoadedScript` hold an index into it, so a call needs no map lookup.

**Own and total.** A spawn applies waiting moves and may load a new script **inside** the calling script (SW:386-402),
and an inner call's instructions are added to the outer one's (RT:821-830). So each row has two numbers: *total*, and
*own*, which leaves out the loading and applying done inside it. Shares are made from *own*, so nothing counts twice. A
script that calls another script's function directly (`Button` calls `other:press()`, `Button.lua:51-53`) pays for that
work itself, because no engine code runs in between; the panel and the docs say so.

**Exact instructions.** A helper in `cmake/thirdparty/lua_budget/engine_lua_budget.c` reads what is left of the main
state's countdown. The recorder adds the remainder at each end of a call, and what each `lua_sethook` throws away. The
budget keeps its own count unchanged. **The count is exact only for scripts with no coroutine and no `__gc` function**
(reasoned): a coroutine has a countdown of its own that carries over between calls, and a `__gc` function runs in
whichever call the collector starts. A script whose text, or whose modules' text, names `coroutine` is marked "about"; if
any loaded text names `__gc`, every row is. (The engine's own finalizer, `Asset`'s, is C and runs no Lua instruction.)

**Rows that are not callbacks:**

| Row | Measured how | In the tick's total? |
|---|---|---|
| Applying changes | `ScriptWorld::apply()` timed directly | yes |
| Loading during a tick (spawns) | `build_class` | yes |
| Unexplained rest | total minus all rows, shown as itself; its size is tested | yes |
| Loading at Play start, reloads, `on_stop` | timed where they run (SW:103; ES:3459-3477; SW:207-213) | **no**, shown apart |

**Garbage collection** runs in whichever call crosses the threshold. A call in which bytes were freed is marked "may
include clearing memory". Timing the collector itself needs another patched Lua source: only if real scenes need it.

**When it records:** in the editor's Play always; in the player only with `--perf-log`; in the editor's `--perf-run`
only when asked, so older numbers stay comparable (decision 1).

**What it must never do:** allocate in the Lua state, call `lua_sethook`, be readable by Lua, appear in `game_state` or
`--state`, or influence any decision of the engine. Reports keep the **repeatable** part (calls, instructions of rows
not marked "about", library work) apart from the **measured** part (time **and bytes**). Bytes are not repeatable:
showing an entity's script values in the editor pushes strings into the game's Lua state (RT:1263-1268).

**After Stop** the session keeps the last run's report until the next Play. A hot reload starts that script's totals
again and the report says so.

**MCP: `script_profile`**, read-only. `by` script, callback or instance; `sort` time, instructions or allocations;
`ticks` 1-300 for a recent window (scripts only); `script`; `limit` (20). The answer says which run it is, what was left
out, the heaviest tick against the budget, and memory against the limit.

**Panel: Script Performance.** One sortable table: script, instances, calls a tick, ms a tick (own mean, total mean,
longest), share, instructions, KB, skipped, errors. A row opens to its callbacks and heaviest instances. A click on an
instance selects it, on a script opens it. Refreshed four times a second.

**Hot lines** (slice 1d, only if the user asks for it, decision 8): the existing hook notes script and line each time it
comes at its full interval. Coarse, repeatable, and blind to time inside engine functions.

### 2.2 The checker (slices 2a-2c)

**Our own, in C++, with nothing to download.** A Lua 5.4 lexer and parser that keeps a syntax tree, and a light type
pass whose knowledge of the engine is `docs/lua/engine.lua`, put into the library when it is built. Lua's own compiler
stays the judge of syntax: ours runs only on text Lua accepted, and if it fails there it says "not analysed", never an
error. It runs on the UI thread after each typing pause, and a script may be 1 MB (`script_types.h:98`), so text over a
fixed size (256 KB, *provisional* until slice 2b measures the parser) is "not analysed: too large" too. A size, not a
time, so the answer is the same on every PC. It is a library of its own (`engine_script_check`) that the player does not link.

| Option | Why not |
|---|---|
| LuaLS `--check` (web, unverified: 4.5 MB, MIT) | A download and a second program; checks folders, not typed text; many false warnings on `self.<property>` expected (reasoned, not run) |
| luacheck (web, unverified: 0.8 MB, MIT) | A download; does not check argument types, half of what was asked for |
| Luau, Teal | Another language or a build step; the user keeps Lua |

LuaLS keeps working in VS Code for those who have it.

**The rule against false warnings:** a value whose type is not certain is *unknown*, and unknown never gives a finding.

| Finding, first version | Kind |
|---|---|
| Unknown name under `engine`, `log` or an engine type, also through a local alias; with "did you mean" | warning |
| A global that is read and never set in the file, or that the sandbox removed | warning |
| Unknown member on a value of known type; assigning a read-only field | warning |
| Missing or extra argument, wrong type, a fraction where a whole number is needed | warning |
| `.` written for `:`, or the reverse | warning |
| A function whose name is close to a callback's but is not one | warning |
| A literal `require`, `Asset`, `load_scene`, action or axis the project does not have | warning |
| `self.x` read and never set anywhere in the class | hint |

Not in it: possible nil, unused locals, `string.format` counts. What it must allow, all from our own scripts or tests:
another script's function through `Entity.script` (`Button.lua:51-53`), a field read in a method above the one that
sets it, `x and y or z`, `number * Vec3`, a global only compared with nil. Writes through `_G`, `_ENV` or `load` turn
the affected rule off for that file.

**In the editor:** amber markers beside the red ones, a list whose rows jump to the line, and one line in the Message
Log when Play starts. **Over MCP:** `script_check` and `script_write` gain
`findings: [{line, column, code, severity, message, suggestion}]`; `ok` means what it means today. A new read-only
`scripts_check` runs over the whole project. **Package Project** lists findings as warnings.

**Findings never block** a save, Play or a package (decision 2). A line is silenced with
`---@diagnostic disable-next-line: <code>`, the form LuaLS uses.

The stub becomes something the checker relies on, so its test grows: every function is called with a wrong type and with
a required argument missing, and must refuse. Where a binding accepts what the stub forbids, the stub is corrected.
**Extra arguments are the exception:** the checker reports them whatever the binding does, since they are never meant. sol2
refuses them for functions with several forms (`call.hpp:180, 238`) and is expected to ignore them for plain ones (from
knowledge of sol2, not run). Slice 2b first records what each binding does.

**0 false findings is tested over three sets,** because our own scripts are few (7 files, 316 lines, no coroutine):
1. every `.lua` in `Samples`, `Games` and `Templates`, and the New Script text: no finding at all;
2. the 3 evidence scripts and the 59 scripts inside tests, with a written list of the findings expected, as some are wrong
   on purpose;
3. a new set of correct but unusual code: coroutines, varargs, closures, inheritance by metatable, `goto`, integer and
   bit operators, `<close>`, long strings, tables of functions, names shadowing `engine`: no finding at all.

### 2.3 The debugger (slices 0b, 3a-3e)

**One hook.** `count_instructions` stays the only hook function and also handles line events, told apart by the event's
kind: a line event charges nothing. The line mask is added only while a breakpoint, a step or a break request exists.
A small set of line numbers is tested first; the script's name is asked for only on a match.

**The budget must not move.** `lua_sethook` always restarts the countdown (`lua/ldebug.c:134-145`), so adding or dropping
the line mask with it would lose up to 999 instructions each time, and a budget stop could land on another entity.
`arm_hook()` therefore saves the state's countdown and puts it back, through the helper in `engine_lua_budget.c`. The
three resets that exist today (RT:738, 761, 833) keep doing what they do, so games run as before.

**What is in the player.** The runtime (`engine_scripting`) is linked by the player and Android too, so it gets only: a
null `ScriptDebugger` pointer, `arm_hook()`, and one test in the hook for a line event that never comes there. Stepping,
conditions, stack and value reading are in a library of their own, `engine_script_debug`, which only the editor links;
a test looks for a named symbol of it, and of the checker, in the player's file and must not find it.

**How it pauses** (decision 3):

| Way | Verdict |
|---|---|
| **The tick on its own stack (a Windows fiber), same thread** | **Recommended, if trial 0b passes.** A break switches back to the editor's normal loop: one loop, one MCP pump, thread checks still pass, works inside C functions such as `table.sort` |
| A second editor loop inside the hook | The fallback. The loop must be taken out of `main()`, and MCP's pump would run the same message twice unless guarded |
| Yielding from Lua | Rejected: impossible across C functions such as `table.sort` and `string.gsub`, and across `require` |
| Another thread | Rejected: the scene and physics refuse other threads |
| Simply blocking | Rejected: the window freezes and nothing can say "continue" |

**The fiber stays out of `Engine/Runtime`,** which Android builds. `PlaySession` gets an optional "run this tick" function;
without one it calls the tick directly, as today. The editor supplies one that uses the fiber, only while the debugger is
armed. Rules for it:
- its stack reserves at least what the editor's main thread has (no `/STACK` setting was found, so the linker's default);
- a catch-all at its base hands a C++ exception over to the main stack, where it is thrown again;
- it never stops inside a C++ `catch` block. Lua is built as C++ here, so its errors are C++ exceptions
  (`lua/ldo.c:53-61`), but its message handler runs before the throw, and sol2 raises its error after leaving its
  `catch` (`trampoline.hpp:103-127`). The stop checks this with `std::current_exception()` and does not stop if one is set;
- a stopped fiber is always run to its end, never deleted.

**Trial 0b** is a small test program using Lua and sol2 directly, with no engine change: Lua errors, C++ errors through
sol2, an abort through `pcall`, a break inside `table.sort`, inside a function called from C++ called from Lua, and in an
error's message handler. If one fails, the fallback is proposed. Its result is known before the user is asked decision 3.

**What it can do:** breakpoints by script and line, with an optional comparison of a path and a constant
(`self.hp < 10`); break at the next script line; continue, step into, over and out; break on an uncaught script error,
before the stack unwinds; the call stack; locals, upvalues, `self` and the script's globals, read raw and in pages.

**Not in version 1:**
- running Lua typed by the user, and changing values;
- stopping in a script's top level (`loading > 0`: Play start, reload, the first spawn of a script) or in `on_stop`. A
  module's top level reached by `require` **inside a callback** runs with `loading == 0` (RT:941-964) and is on the
  tick's stack like any function, so stopping there is allowed;
- **coroutines.** Hooks belong to one Lua state: an old coroutine keeps its own hook, a new one copies its parent's
  (`lua/lstate.c:293-317`). Breakpoints, steps and stacks cover the main state only. A step over a line that resumes a
  coroutine works; a line inside one is never stopped at. A new coroutine that copied the line mask drops it at its first
  line event, by the same countdown-keeping helper. An error inside a coroutine is shown at the line that resumed it, as
  its own stack has ended by then. `debug_breakpoints` and the panel say all this in one sentence.

**Which lines can be hit.** The text is compiled, not run, in a throwaway Lua state, and the helper walks the compiled
functions and their inner ones. (Lua's own query needs a live function and makes a table in the game's state,
`lua/ldebug.c:293-321`.) A breakpoint on a line without code moves to the next line that has some, and the answer says
so. It is judged against the text **running** during Play and the **saved** text otherwise, and judged again at Play and
after a reload. When the two texts differ, the answer and the panel say "the running text is older".

**Reading values: nothing is allocated in the game's Lua state.** Pushing a new string may start the collector, which
runs `__gc` functions with hooks off (`lua/lapi.c:526-552`, `lua/lgc.c:907-937`). Pausing the collector is not enough:
while it is paused, such a push still sets its debt to a new value (`lua/lgc.c:1695-1698`), which moves later collections.
So:
- tables are walked with `lua_next`; keys are compared with the text in C++, never by pushing a string;
- numbers and strings are copied into C++; no value is converted in place and no metamethod is called;
- each read runs as a protected C function with its stack room checked first, so nothing is thrown over the stopped
  fiber's stack. As a second guard the collector's stop flag and debt are saved, set and put back by the helper;
- `ScriptRuntime::field()`, which pushes a string today, answers "nothing" while stopped; the editor's fields use the new
  path then. A test compares memory in use, countdown and collector debt before and after reading everything;
- engine values read in C++: Vec3, Color, Quat, Entity and Asset, with their fields, also in a condition
  (`self.rest.x < 1`). `to_value` lacks Quat today (RT:679-693). Any other object shows its type's name only;
- a value is named by its path from a stack frame (`frame 0, self, target`), never by a reference held in Lua.

**While stopped.** `EditorSession` has a "stopped" state beside `PlayState`, not a second meaning of Paused. Today the
session hands out changeable objects (`game()`, `animation()`, `shown_particles()`: `EditorSession.hpp:591, 893, 996`) and
`play()` on a running game resumes it (ES:2166-2171), so a gate in the session alone does not hold. Slice 3c gives readers
const accessors, moves the few changes panels make into session functions, and refuses or gives null while stopped:

| Entry | While stopped |
|---|---|
| Reading, selection, editor camera, frames, captures, `script_check` | allowed |
| `stop()`, `restart()`, closing the editor | allowed: the abort below, then as today |
| `play()` (Play, Resume), `pause()`, `step()`, `simulate()`, `set_ejected()` | refused: "stopped at Gate:12; continue or stop first". The toolbar's Play button reads Continue and runs the debugger's continue |
| Esc | frees the mouse if held, else Stop, as today; it does not pause |
| `execute()` and all built on it, undo, redo, history, drags, transactions | refused |
| Opening or making a scene or project, asset and material changes, packaging | refused |
| `start_ragdoll`, `stop_ragdoll`, `spawn_debris`, animation controls, `game()` for changing | refused, or null |
| `set_game_input()` | dropped: it would merge into the input of the tick that is half done (SW:134-139) |
| Saving a script | allowed (decision 12); the reload waits until the tick is finished |
| The file watch's reload | waits until the tick is finished |

`running` is cleared on the stop and put back on continue (1.3). Drawing uses the scene as it stands, without blending
between ticks. Stopped time is taken out of `SimulationTiming` and of the speed view.

**After an unfinished tick.** Today every caller takes a returned `tick()` for a finished one: `PlaySession::update` goes
on to the next tick and counts slow motion (PS:159-180), `step` moves particles (PS:201-208), the session takes events and
may replace the whole run (ES:2228-2233, 2275-2328), and the editor loop calls `update_view()` (`Main.cpp:472`). So:
- the tick answers Finished or Stopped, and `PlaySession` keeps who asked for it (`update` or `step`);
- on Stopped every caller returns at once and does none of its after-work;
- continuing runs the tick to its end, or to the next stop. Then **one** function does the after-work the caller owed:
  particles and the error check for `step`; for `update`, time left over is dropped and not counted as slow motion; then
  `after_ticks()`, `update_view()` and the return to Paused if the caller had asked for that;
- `play_` is never reset or replaced while a fiber is live; one checked function does both;
- a scene change asked for in an aborted tick is thrown away;
- a step that reaches the end of the tick leaves the game Paused and says "tick finished". The next step runs one tick up
  to its first script line.

**Stop, Restart and closing** set an `aborting` state in the runtime. The hook raises, and raises again at every later
look. `over_budget()` answers true for it, also while `loading > 0`, because that is what makes a script's own `pcall`,
`xpcall` and `coroutine.resume` pass the error on (RT:122-132, 704-707). `call()` skips every further call; **no error is
recorded and no instance is switched off** (today any failure but a spent tick does that, RT:1147-1154, and `on_stop`
would then be skipped, RT:1124). `aborting` is cleared before `on_stop`, which runs with breakpoints off.

**MCP:**

| Tool | Does |
|---|---|
| `debug_breakpoints` | Replaces **the agent's** list for one script (a person's stay), and sets break on error; says for each the line it will stop at, or why it cannot |
| `debug_state` | Running or stopped; reason, script, line, entity, callback, stack, the top frame's values |
| `debug_variables` | The children of one path, in pages |
| `debug_continue` | `into`, `over`, `out`: **answers with the new place, or "tick finished"**, since the tick runs on the same thread. `continue` and `break` (at the next script line) return at once; then ask `debug_state` |

`play`, `step` and `game_input` also say `stopped` and how many ticks were finished; `run_ticks` stops there. Stops,
continues and who asked for them go to the Message Log.

**Panel: Script Debugger.** Stack, values and the buttons, with the stopped script shown read-only, so unsaved text in
the Script Editor is never lost. A click column for breakpoints in the Script Editor. Keys: F5 continue, F9 breakpoint,
F10 over, F11 into and Shift+F11 out in these two panels only (F11 is Maximize Viewport in the viewport).

**VS Code** is not in this milestone (decision 4). It would need its own named pipe for the Debug Adapter Protocol and an
extension installed outside the repo.

## 3. Slices

Each slice is one commit on `milestone-13`, built in the working folder with no warnings, with its tests and the full
suite passing. Evidence goes under `docs/evidence/`. Every time below is a **target, not a measurement**, on this PC
in Release, with nothing else running.

| # | Slice | Main files | Tests | Evidence | Done when |
|---|---|---|---|---|---|
| 0 | **Baseline.** `script_benchmark` run at least 5 times; the cost of a clock read; the reference JSON of the three games | `Tests/Performance/` | none new | `m13-baseline/` | Medians **and spread** recorded with exact commands; the limits marked *provisional* below set from them |
| 0b | **Fiber trial**, outside the engine (2.3) | `Tests/Scripting/fiber_trial_tests.cpp` (new, Windows) | itself | `m13-debug/` | Each case passes or fails in writing. A failure does not stop parts 1 and 2 |
| 1a | **Recorder and exact counts** | `script_runtime.*`, `engine_lua_budget.*`, `script_world.cpp`, `script_benchmark.cpp` (recording on or off) | `script_runtime_tests`, `script_world_tests` | `m13-profile/` | A call's count is the same whatever ran before it (no coroutine, no `__gc`); on or off gives the same game; at most 100 ns a recorded call, on the empty script and on Mover (set by slice 0) |
| 1b | **Report:** kept after Stop, `script_profile`, perf-log lines, `stat timings` for the current run | `EditorSession.*`, `RemoteTools.cpp`, `tools.cpp`, `run_logs.cpp`, `docs/MCP.md`, `PLAYER.md` | `editor_script_tests`, `editor_remote_tests`, `remote_mcp_tests` | `m13-profile/` | In a scene with one script made slow, one call names it, the callback and the entity; the unexplained rest is under 10 % on the Mover scene (set by slice 0); a spawn's work is counted once |
| 1c | **Panel** Script Performance | `ScriptProfilePanel.cpp` (new), `CommandUI.cpp`, `EditorCommands.cpp`, `EditorUI.*`, `Tests/Performance/make_script_profile_scene.py` (new) | `editor_ux_tests` (shortcuts file) | `m13-profile/` captures | Under 0.5 ms a frame in the generated scene: 50 scripts, 10 instances each |
| 1d | **Hot lines** (only if chosen, decision 8) | `script_runtime.cpp`, panel, tool | `script_runtime_tests` | `m13-profile/` | A loop on a known line comes first; two runs give the same list |
| 2a | **Parser** | `Engine/Scripting/src/lua_syntax.cpp` (new) | `script_check_tests` (new) | `m13-check/` | Reads every shipped script and every file of `lua/testes` that Lua accepts; deep nesting, 1 MB and cut-off text neither crash nor hang |
| 2b | **Rules** and the stub's stronger test | `api_model.cpp`, `script_check.cpp` (new), `docs/lua/engine.lua` | `script_check_tests`, `script_stub_tests` | `m13-check/` | **0 false findings** over the three sets of 2.2; one broken script a rule found at its exact line and column; under 5 ms for 500 lines and under 50 ms at the size limit (serial) |
| 2c | **Editor, MCP, package**, and a short report on parts 1 and 2 | `EditorSession.*`, `ScriptPanel.cpp`, `RemoteTools.cpp`, `tools.cpp`, `package.*` | `editor_script_tests`, `editor_remote_tests`, `remote_mcp_tests`, `package_tests` | `m13-check/` | `engine.gmae.win()` in `tick` reported with "did you mean game" in all three places; saving still works |
| | **Checkpoint: the user approves part 3**, with 0b's result and the report | | | | Nothing of part 3 is started before |
| 3a | **Stopping in the runtime:** `arm_hook()`, breakpoints, steps, break on error, abort | `script_runtime.*`, `engine_lua_budget.*`, `script_debugger.*` (new library) | `script_debug_tests` (new) | `m13-debug/` | Arming and disarming at many points leaves `tick_instructions()` as it was; no measurable cost unarmed; cost armed recorded |
| 3b | **Reading:** stack, values, conditions, lines that can be hit | `script_debugger.*`, `engine_lua_budget.*` | `script_debug_tests` | `m13-debug/` | Reading everything leaves memory, countdown and collector debt unchanged, also with a `__gc` waiting to run |
| 3c | **Stopping a run** safely in the editor: the fiber, unfinished ticks, the table of 2.3 | `play_session.*` (the "run this tick" function), `EditorSession.*`, `tick_fiber.cpp` (new, editor), the panels that change the run | `editor_debug_tests` (new) | `m13-debug/` | 100 breaks, each continued: the same `game_state` as without; Stop, Restart and closing while stopped each end cleanly, `on_stop` included; the table holds row by row |
| 3d | **MCP** | `RemoteTools.cpp`, `tools.cpp`, `docs/MCP.md` | `editor_remote_tests` (hidden editor, end to end), `remote_mcp_tests` | `m13-debug/` | An agent sets a breakpoint, plays, reads a value, steps with the answer in the same call, and stops, with no window shown |
| 3e | **Panel**, breakpoint column, keys | `ScriptDebugPanel.cpp` (new), `ScriptPanel.cpp`, `EditorCommands.cpp` | `editor_ux_tests`; a real-input script | `m13-debug/` | The same session by mouse and keys; unsaved text kept; editor frame at most 16.7 ms while stopped |
| 4 | **Docs, Android build, report** | `SCRIPTING.md`, `EDITOR_GUIDE.md`, `MCP.md`, `PLAYER.md`, `CLAUDE.md`, `MILESTONE_13_REPORT.md` | full suite; device tests if paired | `m13-builds/` | Report written against section 8 |

**14 commits**, 15 with hot lines: 2 to prepare, 3 for part 1, 3 for part 2, 5 for part 3, 1 to finish. Parts 1 and 2 do
not depend on each other. Part 3 comes after part 1, because both change the hook and the timing.

**"No measurable cost"** everywhere means: the median of 5 runs differs from slice 0's by no more than the spread slice 0
recorded for 5 runs (`docs/evidence/m13-baseline/README.md`: 0.0045 ms a tick on the empty script, 0.0436 on Mover). The
difference is given beside what two medians of one program showed by chance (0.0005 and 0.0103), the finer check. 100 ns a
call is 0.05 ms a tick for 500 instances, 3.5 % of Mover's 2.9 us a call (from slice 0's medians).

## 4. Tests

- No existing test is removed or weakened. The fixed tool lists in `remote_mcp_tests` gain the new names in the slice
  that adds them.
- Recorder times are tested with a clock the test supplies, so no test depends on the machine. The few that assert a
  real time go in `SERIAL_CASES`.
- **The same game, three ways:** recording on and off, breakpoints hit and continued, and none of it. Scene, state JSON,
  `tick_instructions()` and the entity a budget error names must be identical. A line hook may make Lua's stack grow
  earlier and so move a collection (reasoned); scripts with `__gc` or weak tables are outside this promise, and the docs
  say so.
- **The hook:** arm and disarm at many points of a call and compare `tick_instructions()`; a breakpoint still hits after
  heavy library work (RT:761 sets the hook again); library work is still charged while a line hook is on.
- **Abort:** Stop at a breakpoint inside `pcall`, inside `xpcall`, inside a `table.sort` comparison, in a module's top level
  reached by `require`, and in a script that would resume a coroutine or spawn a new script later in the same tick. Each
  time no error is logged, no instance is switched off and `on_stop` runs on every instance, the stopped one included.
- **Spawns:** a breakpoint in `start` of a spawned entity hits one tick after the spawn (SW:147-153). One in its top level
  is reported as not possible.
- **Coroutines:** a breakpoint inside one, made before or after arming, never hits; a coroutine made while armed has no
  line events left after its first.
- **Stopped, over MCP:** every tool of the table must be in one of two written lists, *works while stopped* (the read-only
  tools, `stop`, `debug_continue`, `debug_breakpoints`, `script_write`, `select`, `camera_focus`) or *refused*. A new tool in
  neither fails the test. `command_run` is tried with every command id; a command is refused unless marked as allowed.
- **Stopped, in the session:** the table of 2.3 row by row, and checking a script while stopped charges nothing to the
  stopped one (1.3).
- **The checker** runs over every `.lua` in `Samples`, `Games` and `Templates` as a test, so a new script or binding
  cannot bring a false warning unseen.
- Parts are broken on purpose, as in Milestone 12, to see that a test fails for each.
- No run shows a window or dialog. Real input only through `Tests/RealInput/InputDriver.psm1`.

## 5. Rules that hold

| Rule | How it is held |
|---|---|
| Games run as before | Reference JSON of the three games identical after every slice; the budget's own count is not touched |
| No time reaches a script or the state | The recorder has no Lua binding; `state_json` unchanged; the existing byte-for-byte tests |
| Runs repeat | The debugger reads values raw and allocates nothing in the game's Lua state, tested (3b) |
| A Lua mistake never harms the editor | Budget and sandbox stay; no C++ error leaves the hook; the debugger runs no Lua of its own. One older gap is known: decision 10 |
| The player and phone pay nothing measurable | They hold a null debugger pointer and one test in the hook; the debugger's library and the checker are linked by the editor only; the recorder is off without `--perf-log` |
| Scene changes go through the command bus | None of the three parts changes a scene |
| Nothing new is reachable from outside | MCP stays off by default, for this Windows user only; no TCP port |
| No new dependency, download or install | None is needed for the recommended options; `resources` stays read-only |
| No merge or push | Only with the user's approval |

## 6. Risks

| Risk | What we do |
|---|---|
| The fiber fails with Lua or C++ errors | Trial 0b, before anything rests on it and before the user decides; the fallback is known |
| Part 3 is bigger than planned: many places take a finished tick or a changeable game for granted | Its own approval at the checkpoint; the table of 2.3 is the list of work; parts 1 and 2 stand alone |
| Part 3 undoes part 1: line events and `lua_sethook` disturb the count | `arm_hook()` keeps the countdown; the "three ways" test |
| Reading a stopped script disturbs it | Nothing allocated; tested with a `__gc` waiting |
| The recorder costs more than its limit | Then it records only while the panel is open or a tool asked for it (decision 1's alternative) |
| False warnings make people ignore the checker | Unknown never reports; 0 false findings is a gate, over more than our own few scripts |
| Our parser differs from Lua | Lua's own test files as input; "not analysed" instead of an error |
| The stub is wrong and so are the warnings | The stub's calls are tested against the live bindings |
| People take instructions for time | Both shown side by side, with one line of explanation in the panel and the docs |
| Milestone 12 still changes the same files | Start after it is closed; read the cited lines again |
| Coroutines, other scripts' functions and untyped modules are covered little | The docs say plainly what is not covered, and that no findings does not mean no mistakes |

## 7. Decisions for the user

Decisions 1, 2, 4, 8, 9, 10, 13 and 14 are needed before the milestone starts. 3, 5, 6, 7, 11 and 12 belong to part 3 and
are asked at the checkpoint, with the trial's result.

1. **When does the speed view record?**
   - **Recommended:** always in the editor's Play, if it stays within slice 1a's limit; in the player only with
     `--perf-log`. The answer is there when someone asks.
   - Alternative: only while the panel is open or an agent switched it on. No cost otherwise, but a slow moment has to
     be played again.
2. **May the checker block anything?**
   - **Recommended:** no. Findings are warnings; only what fails today still fails.
   - Alternative: `script_write` refuses on warnings unless told otherwise. Stricter for agents, but one false warning
     then stops work.
3. **How does the debugger pause?** (checkpoint)
   - **Recommended:** a Windows fiber if trial 0b passes, else the second editor loop.
   - Alternative: the second loop from the start. Better known, but it needs the main loop reworked and MCP guarded.
4. **Debugging from VS Code.**
   - **Recommended:** not in this milestone; a later one if wanted. It would install an extension outside the repo, so it
     needs its own yes, and it must need no fetched packages.
   - Alternative: never.
5. **Limits of version 1:** values are only read, conditions only compare a path with a constant, and coroutines are not
   covered. (checkpoint)
   - **Recommended:** yes. Running typed Lua in a stopped game can change the world in mid-tick and has no budget there.
     No shipped script uses a coroutine.
   - Alternative: add typed Lua with a budget of its own, or coroutines; about one more slice each (reasoned).
6. **Break on script errors:** on or off at first? (checkpoint)
   - **Recommended:** off, with a switch in the panel and over MCP. Otherwise every error stops Play for people who did
     not ask for a debugger. When on, it means **uncaught** errors only: an error a script catches itself never reaches
     the engine's handler (RT:788-838).
7. **Are breakpoints remembered between sessions?** (checkpoint)
   - **Recommended:** yes for a person's, in the user's own editor settings, never in the project or a scene. An agent's
     are gone when the editor closes.
8. **Hot lines** (slice 1d)?
   - **Recommended:** leave them out for now; the speed view by script and callback comes first.
   - Alternative: add slice 1d, one more commit.
9. **The coroutine gap in the budget** (exists today): a coroutine that ends within 1,000 instructions is never charged
   for them, and one resumed over many ticks charges each 1,000 to whichever call it wraps in.
   - **Recommended:** leave it, and report it. Closing it changes when scripts are stopped, so it should be its own small
     fix with its own approval.
10. **An endless loop in a `__gc` function** (exists today; read and reasoned, not run). Scripts may use `setmetatable`,
    and Lua runs `__gc` functions with hooks off (`lua/lgc.c:920-927`), so the instruction budget never stops a plain loop
    there: it could hang the editor or a game.
    - **Recommended:** a small fix of its own, approved apart from this plan and before part 1: scripts cannot set a `__gc`.
      It must close both ways in: `setmetatable` with a `__gc`, and writing one into the metatable `getmetatable` gives for
      an `Asset` (`script_runtime_tests.cpp:440` reads it so today). No shipped script uses either.
    - Alternative: leave it and write it in `SCRIPTING.md`.
11. **Who is in charge when a person and an agent both debug?** (checkpoint)
    - **Recommended:** one shared stop that either may continue; the Message Log says who did. Each keeps its own
      breakpoints, an agent waits while the person is busy, as today (REM:1716), and the person's Stop always works.
    - Alternative: only the one whose breakpoint hit may continue.
12. **May a script be saved while stopped?** (checkpoint)
    - **Recommended:** yes. The running code changes only after the tick is finished, and the panel says that the running
      text is older until then.
    - Alternative: refuse until continued. Simpler, but it blocks the usual "found it, fix it".
13. **One approval or two?**
    - **Recommended:** two: parts 1 and 2 with the fiber trial now, part 3 at the checkpoint.
    - Alternative: all at once.
14. **What is Milestone 14?** Answered by the user on 2026-12-26, and changed the same day: interactions. The story system is
    Milestone 15, one very detailed house Milestone 16; procedural generation and open worlds later, if needed.

## 8. Acceptance

| # | Criterion | How it is measured |
|---|---|---|
| 1 | Windows and Android build with no warnings | logs in `m13-builds/` |
| 2 | Every earlier test passes, none removed or weakened | full `ctest`, list compared with Milestone 12's last |
| 3 | The three reference games give the same JSON as in slice 0 | `headless_tests` |
| 4 | The costliest script, callback and entity are named over MCP and in the panel, also after Stop | `editor_remote_tests`; capture |
| 5 | The same run gives the same calls, instructions and library work twice (scripts with no coroutine and no `__gc`) | `script_world_tests` |
| 6 | Recording costs at most the limit set by slice 0: 100 ns a call | `script_benchmark`, on and off, median of 5, on its empty script and on Mover, each |
| 7 | Every rule of 2.2 finds its broken script at the exact place, and the three sets of correct scripts give 0 false findings | `script_check_tests` |
| 8 | Checking 500 lines takes under 5 ms, and a script at the size limit under 50 ms | serial test |
| 9 | Breakpoint, step into, over and out, values and break on error work in every callback of a tick, also inside a sort, in a module's top level reached by `require`, and in a spawned entity's `start` one tick later | `script_debug_tests` |
| 10 | A run stopped 100 times and continued ends as one that was not | `editor_debug_tests` |
| 11 | While stopped the editor draws, MCP answers, the table of 2.3 holds, and Stop, Restart and closing work with `on_stop` | `editor_debug_tests`, `editor_remote_tests` |
| 12 | The unarmed debugger costs nothing measurable, and the player's file holds no symbol of the debugger's library or the checker | `script_benchmark`; symbol test |
| 13 | An agent finds and fixes a planted bug and a planted slow script with the MCP tools alone | recorded run in `m13-agent/` |
| 14 | The docs cover all three parts, limits included | slice 4 |

Criteria 9 to 12 hold only if part 3 is approved at the checkpoint; without it, 13 is done with the first two parts.

## 9. Cut list, in order

1. Findings in Package Project. The editor and MCP keep them.
2. Conditions on breakpoints.
3. The "never set `self.x`" hint.
4. The graph and per-instance rows in the panel; MCP keeps the instances (criterion 4 then holds over MCP only).

Not cut: 1a-1c, 2a-2c (but for item 1) and, once approved, 3a-3e. If part 3 is not approved or time runs out, parts 1 and
2 stand on their own.

## 10. Out of scope

- a language of our own, Luau, Teal, and any visual node editor;
- debugging from VS Code (decision 4);
- changing code or values in a stopped script; stepping backwards;
- debugging the packaged player, the phone, or C++ code;
- stopping inside a coroutine, in a script's top level or in `on_stop`;
- live memory per script: all scripts share one Lua state;
- a profiler screen in the player;
- renaming, go to definition and completion in the Script Editor (the syntax tree would help later);
- the story system.

## 11. Progress

Started 2026-12-26, after Milestone 12's last slice (`8886570`). Each slice adds its entry here.

**Slice gc, scripts cannot set a `__gc` (decision 10): done 2026-12-26.** Evidence in `docs/evidence/m13-gc/`.
- **It did hang** (measured, Ryzen 7 5800X, Release, a headless player killed after 5 s): 25 of 34 probe cases. More ways
  in than decision 10 names: also a type's own table (`Asset.__gc = f`), sol2's storage (a userdata among the globals),
  and the metatable the instances of a script share (`getmetatable(self)`). After the slice none hangs.
- **Refused:** `setmetatable` with a metatable that has a `__gc`, whatever it holds, and any write of `__gc` into the
  engine's metatables and types, from Lua, `rawset` or sol2: "scripts cannot set __gc: Lua runs a finalizer outside the
  instruction budget, so a loop in it would never be stopped". A `__gc` added to a metatable in use is no error; Lua never
  calls it (`lua/lgc.c`, `luaC_checkfinalizer`; tested).
- **How:** `Asset`'s metatable has a real `__gc`, so Lua's own assignment never asks anyone. The patched Lua sources
  (`cmake/thirdparty/lua_budget`) can now lock a table's `__gc` (`engine_lua_lock_gc`, a spare bit of its flags), and the
  runtime locks its metatables once they are made. Their other fields stay writable.
- **A second hole, closed too:** `__close` functions count against the budget, but not in a coroutine the budget had
  stopped: its hooks stayed off while it was closed (`lua/lstate.c`, `luaE_resetthread`), and a loop there hung as well.
- **A third, found in the review and closed:** the budget's error, raised inside the hook, called the message handler a
  script gave `xpcall`, with hooks off. `xpcall(function() error("x") end, function() while true do end end)` was enough
  to hang. The budget's error no longer calls a script's handler; every other error does. Both holes go beyond decision
  10's wording. They are of the same kind, and part 1's counts rely on the hook as well.
- **Cost:** within a few per cent either way (`script_benchmark`, Ryzen 7 5800X, 7 runs each way, load 31 to 40 % from
  other programs: Mover 1.417 ms a tick before, 1.412 after; reads +2.7 %, stores -4.3 %). A cost of a few per cent
  cannot be ruled out: a new build of the interpreter moves the numbers as much.
- Tests: four in `script_runtime_tests.cpp`, one in `lua_smoke_tests.cpp`. Each fix was taken out once, and its test
  failed by name and ended. Full suite 1,196 of 1,196, no warnings; the Android build has none either (not run on a
  device).
- **Left open, both older than the slice** (read, not run: they may crash): a script can call `Asset`'s own finalizer by
  hand (`getmetatable(Asset("a")).__gc(...)`), which would destroy its name twice, and can set sol2's storage globals to
  nil. A crash, not a hang; for the user to decide. **Run and closed by slice crash,** below.
- For slices 1a and later: no script can have a `__gc` now, so the exact count's exception for it (2.1) falls away.

**Slices 0 and 0b, the baseline and the fiber trial: done 2026-12-26.** Evidence in `docs/evidence/m13-baseline/` and
`docs/evidence/m13-debug/`. Measured on a Ryzen 7 5800X (no GPU work), Release; 6 to 7 % of the CPU was used by others.
- **What scripts cost now** (`script_benchmark`, 500 instances, ms a tick, median and spread, max - min, of 10 runs): empty
  0.205 (0.008), reading 0.426 (0.010), arithmetic 0.718 (0.035), moving 0.995 (0.023), Mover 1.435 (0.052). A sixth script
  with no `tick` is new: 0.023, the work around the calls.
- **The clock:** 19.8 ns a read; two reads and adding to a row 40.3 ns; it moves in steps of 100 ns, so one short call's
  time is coarse, while sums are not.
- **Limits, none made looser.** *Recording a call:* stays 100 ns, of which 40 ns is the clock; asked of the empty script and
  of Mover, where two medians of 5 of one program differed by 1 and 21 ns a call. *The unexplained rest:* stays under 10 %;
  the work around the calls is 4.4 % of the Mover scene today. *"No measurable cost":* the spread of 5 runs, script by script
  (0.0045 on empty, 0.0436 on Mover), with the chance difference beside it; a new build of the interpreter can move the
  numbers as much (slice gc), so a slice near it compares with a program built from this commit. *The checker's 256 KB:*
  still provisional, since nothing here measures a parser.
- **Reference JSON:** the six runs give Milestone 12's bytes, so `m12-baseline/reference_json` stays the reference.
- **The fiber trial passes in every case** listed in 2.3 (`fiber_trial_tests`, 12 cases, Lua and sol2 only): Lua errors, C++
  errors through sol2, an abort through `pcall`, stops inside `table.sort`, inside a call from C++, and in an error's message
  handler. Six more cases cover what the design rests on. Calls nested to Lua's limit used 504 KB of the stack's 1,024 in the
  costliest of the four shapes tried (`string.gsub`).
- **Found for part 3:** a new fiber starts with the default floating-point mode, not its caller's, so slice 3c must **copy the
  caller's floating-point control state into the fiber at each tick**, or a changed mode on the editor's thread would give
  other results; nothing in the engine sets it today. The hook must raise at every look (once is swallowed by `pcall`),
  `thread_local` variables are shared with the main stack (1.3's `running`), and the main thread should become a fiber once
  and stay one.
- The editor's own loop, the scene and physics on a fiber were not tried. **So for decision 3, at the checkpoint, the fiber
  stands.**
- Full suite 1,208 of 1,208 (1,196 before, 12 new), no warnings. On Android the benchmark builds without warnings (not run on a
  device); the trial is Windows only.

**Slice 1a, the recorder and exact counts: done 2026-12-26.** Evidence in `docs/evidence/m13-profile/`. Measured on a Ryzen 7
5800X (no GPU work), Release; the load of each series is beside its numbers there (8 % before the ones quoted here).
- **What there is:** `ScriptRuntime::record()` and `costs()`, `ScriptWorld::Setup::record`, the report's plain data in
  `script_profile.h` and the adding in `src/script_recorder.h`. `script_benchmark --record` prints it. **Nothing turns it on
  yet:** the editor's Play and `--perf-log` do that in slice 1b, with the report.
- **A call's count is exact** and the same whatever ran before it (tested at 60 places of the hook's thousand, after library
  work, long-string lookups and failing calls). The budget's count, its hook and its stops are untouched.
- **An older gap in the budget, found by this:** each time long strings compared in table lookups set the hook again, the
  budget forgets up to 999 instructions. A script made for it ran 12.0 million (5.4 of them instructions) in one call under the
  limit of 10. Without such lookups and coroutines the two counts stay within a thousand. Left as it was, since no stop may
  move here; whether to close it is **the user's to decide**.
- **On or off gives the same game:** scene, `tick_instructions()`, errors with their entities, printed lines. The three
  reference games give the same JSON, off, and on in a trial that was taken out again (`recording_on.txt`).
- **Cost of recording a call** (medians of 5, target 100 ns): **57 ns** on the empty script, **94 ns on Mover**. The same call
  code gave 41 and 98 in another series of 5 and 43 and 71 in one of 20: chance moves Mover by about 20. Two earlier versions
  missed it on Mover (119, whose series was not kept, and 124) and were made cheaper. Not recording costs nothing measurable:
  every script is faster than with slice 0's program.
- **Unexplained rest** on the Mover scene: 4.8 % (slice 1b's limit is 10 %).
- **Choices.** In `tick` and `late_tick` a call's time begins where the one before ended, so the step between two instances
  is in it. `on_stop` is counted, but outside the ticks. "May include clearing memory" is said of any call that freed bytes, as
  2.1 has it, so a table that grew earns it too. Coroutines are marked by the texts, and also when a step of the count ends
  in one; a script that only calls another's function which runs a short one is not known. A hot reload's restart is in already.
- **For slice 1b:** a script's share is `ScriptProfile::in_ticks().own.time` of `ScriptProfile::tick_time`, the time of the
  ticks since its totals began: after a hot reload that is not `ScriptCosts::tick`. `budget_used` must not be shown as if it
  were the sum of the rows (the gap above). `Entity.script` calls are paid by the caller; fetching a script's text for a spawn
  is in the caller's `own`; library work of `collectgarbage` follows the memory in use, so it is the one repeatable number an
  editor reading values can move.
- Eleven new tests; each of nineteen parts was broken once, and a test failed for it. No warnings; the Android library
  builds without any (not run on a device). **Full suite 1,219 of 1,219** on the final code. Before the review, two of three full runs
  failed 1 and 3 time-limited tests that run no script (`editing_` and `opening_and_saving_twenty_thousand_pieces_meets_its_times`,
  `a_thousand_agents_step_quickly`) while other sessions' programs used the CPU; the third, on a quiet PC, passed 1,218 of 1,218.

**Slice 1b, the report: done 2026-12-26.** Evidence in `docs/evidence/m13-profile/` (its second part). Ryzen 7 5800X, Release,
on a PC that was not quiet (load 20 to 79 % in the files; what is compared was run in turn).
- **What there is:** the MCP tool `script_profile`, `EditorSession::script_report()` behind it, `script_cost` lines in the
  perf logs, and `stat timings` for the current Play. The editor records in every Play and Simulate, in a timed run only with
  the new switch `--perf-scripts`; the player only with `--perf-log`, its timed runs included, as decision 1 has it.
- **One call names the slow script, its callback and its entity: met,** in tests and in `slow_script.txt`, while paused and
  after Stop.
- **The unexplained rest on the Mover scene: 5.19 %** (median of 10, 5.10 to 5.36; limit 10 %): **met**. A test asks it of every run.
- **A spawn's work is counted once: met:** the parts add up to the whole, and the load a spawn makes is in the spawner's total only.
- **What recording costs is not settled (criterion 6, 100 ns a call).** `script_benchmark` gave 55 to 57 ns on the empty script in
  every series, but on Mover 109, 135 (the reviewer's) and 121 ns in series of 5 rounds, and 68 in one of 15, whose single rounds run
  from -75 to 256; slice 1a had 94 on a quiet PC. In the editor on the Mover scene the medians say 120 to 145 ns a scripted entity,
  one pair of runs anything from -200 to 332. **Criterion 6 is not met until it is measured again on a quiet PC, before the
  milestone ends.**
- **Choices.** The numbers are those of the last scene of the last run: a scene a script loads starts them again, and the answer says
  how many came before. `on_stop` comes last, with no share, and an entity's part of it is beside its cost, not in it. `ticks`
  looks back by script only, as callbacks and entities are not kept tick by tick. Instructions of a script with coroutines are given
  as measured, not as repeating.
- **After the review:** after Stop an entity slow only in `on_stop` was named as the costliest; its `on_stop` is now recorded apart, and
  an entity that `on_stop` destroys stays in the report with its name. The player's perf log is about the last run that was played, not the one
  waiting behind the start screen. It says a hot reload (`reloads`, `since_tick`), and marks `about` on entities too.
- **For slice 1c:** `script_report()` has the names and the limits, `ScriptProfile::share()` the share.
- Twelve new tests; of the parts broken on purpose, one at a time, each is noticed by a test but one, a check without effect, now
  gone (`mutations.txt`). No warnings on Windows or Android; one that slice 1a left in the Android build of
  `script_runtime_tests.cpp` is gone. **Full suite 1,231 of 1,231** (1,219 before) in 58 s, the reference JSON and Dead Signal in it.
  Nothing ran on a device.

**Slice 1c, the panel: done 2026-12-26.** Evidence in `docs/evidence/m13-profile/` (its third part). Ryzen 7 5800X, RTX 3080,
Release; load sampled at 47 and 50 % around the runs.
- **What there is:** Window > Script Performance: a line that names the costliest script, its callback and its entity; the
  sortable table of 2.1, whose rows open to the callbacks and the five heaviest entities; applying, loading and the rest as rows
  of their own; the last 5 seconds instead of the whole run (also a command); a graph of the last 300 ticks. `ScriptProfileView`
  makes all of it without a window, `EditorSession::select_script_instance` does the selecting, `ScriptProfilePanel.cpp` only draws.
- **Under 0.5 ms a frame, 50 scripts with 10 instances each: missed by one frame of 72,094,** which took 0.673 ms; in the
  other nine of ten runs the longest was 0.322 to 0.442 ms. Means: 0.06 ms over all frames, 0.24 ms (whole run) and 0.27 ms (last
  5 seconds) over the four a second that make the rows again. Before the review every run missed it, with a longest frame of
  0.61 to 0.88 ms, on a busier PC.
- `ScriptRuntime::costs(CostsScope)` can leave out the ticks and the instances or only add the ticks up, and
  `heaviest_instances()` has a few of one script's. Of what a call records, one thing is new: whether the longest call freed
  memory. Its cost was not measured (criterion 6 is open since 1b anyway).
- **After Stop** an entity is selected only if the run ended in the scene that is open and the entity has the row's id, name and
  script: two scenes made from one another share ids, and the id of a spawned entity is given again.
- **Choices.** The costliest script opens by itself once in an editor session, after a second of ticks, until the person opens or
  closes a row. An entity's numbers are divided by its script's ticks, so an entity's and a callback's rows compare with their
  script's. `on_stop` has no numbers a tick and stays last in every order. The `*` is on a longest call that itself freed memory.
  The panel floats, closed at first, like Horde. The two copies of `panel_keys` are one. `--run` works in every timed run, where
  it was passed over without `--perf-edit`; `--panel-size` is new, for captures.
- Six new tests, and three cases that ask more; each of 25 parts was broken once, and a test failed for it. No warnings on
  Windows or Android. **Full suite 1,237 of 1,237** (1,231 before) in 55 s, the reference JSON and Dead Signal in it.
- **Not tried:** clicking in the panel with a real mouse.

**Slice 2a, the checker's lexer and parser: done 2026-12-26.** Evidence in `docs/evidence/m13-check/`. Ryzen 7 5800X (no GPU
work), Release, 6 to 8 % of the CPU used by others.
- **What there is:** `parse()` in `lua_syntax.h` reads a script into a tree with the place of every name, operator and comment,
  or says "not analysed" and why. A library of its own, `engine_script_check`, with neither Lua nor the engine in it.
  **Nothing links it yet** but its tests, and there are no rules and no findings.
- **Reads every shipped script and every file of `lua/testes` that Lua accepts: met.** The 7 scripts, the stub file and all 33
  test files. More than read: each tree is written out as Lua again and compiles to the same code as the original. The same holds for
  scripts cut off after every byte, 6,000 damaged ones and 200,000 texts of random words, and what Lua refuses for its form is
  refused here too.
- **Deep nesting, 1 MB and cut-off text neither crash nor hang: met.** Nesting has Lua's own limit of 200 levels, for which the
  parser needs 320 KB of stack for the worst of the 27 shapes measured. Lua's test files are read in the resources folder; nothing of them is copied (MIT).
- **A gap:** a chain of more than about 500 links (`a + b + ...`, `f()()...`) is Lua, but "nested too deeply" here, since the rules will
  walk the tree by recursion and it may be 500 high. Nesting and suffixes add up: so is `f(f(...).a.b).a.b` from about 170 levels.
- **Choices.** What Lua refuses for its meaning only (a goto without its label, a `<const>` assigned to) is read, as Lua
  has judged it before. Which local a name means is not in the tree: that is slice 2b's. Columns count bytes, from 1.
- **For slice 2b:** parsing takes 0.28 ms for 660 lines, 2.8 ms just under 256 KB and 10.0 ms for 1 MB (medians of 101), so the
  rules have most of the 5 and 50 ms. Comments are kept with their places, for `disable-next-line` and for reading the stub.
- **After the review:** `0.5` is read under a decimal-comma locale, as Lua reads it (no `setlocale` in the engine today); a message is
  one line of printable ASCII, for JSON and the Message Log; the test of zero bytes, which had tested nothing, does.
- Nineteen new tests; each of 43 parts was broken once, and a test failed for it. No warnings on Windows, nor for this library on Android
  (not run on a device). **Full suite 1,256 of 1,256** (1,237 before) in 56 s, the reference JSON and Dead Signal in it.

**Slice 2b, the checker's rules and the stub's stronger test: done 2026-12-26.** Evidence in `docs/evidence/m13-check/`
(second half of its README). Ryzen 7 5800X (no GPU work), Release, 6 to 9 % of the CPU used by others.
- **What there is:** `check_script()` in `script_check.h` gives the findings of a script's text: every row of 2.2's table, with line,
  column, code, severity, message and suggestion, and `---@diagnostic disable-next-line`. Its knowledge of the engine is
  `docs/lua/engine.lua`, which the build puts into the library. **Nothing shows them yet**: the editor, MCP and Package Project are slice 2c.
- **0 false findings over the three sets: met.** Set 1 (7 scripts and the New Script text): none. Set 2: none in the 4 evidence
  scripts, 3 in the 181 scripts the test finds inside tests, all in its written list. Set 3 (17 new files,
  `Tests/Scripting/unusual`): none, and each runs. One of the three is a true mistake: `self.step()` in the script `Other` of `script_runtime_tests.cpp`
  reads what nothing sets. It never runs, so the test is right; left as it is.
- **None over these sets is not none ever.** A review found seven kinds of correct script outside them that got a false finding (listed in the README):
  properties assigned after the class is made, a field read before it is set, a script's own objects with an `entity`, `self` handed on, a question asked through a
  local, plausible additions to Lua's tables, and `self.target = false`. All are fixed, with tests. The price is fewer findings: nothing about `self` in a class whose
  objects the script makes or whose functions it gives away, and in Lua's own tables only slips that make no word.
- **A broken script for each rule, at its exact line and column: met.** 82 of them, `engine.gmae.win()` with "did you mean 'game'?" the first; and beside
  them a list of what each rule must leave alone.
- **Under 5 ms for 500 lines, under 50 ms at the size limit: met.** 0.68 ms for 558 lines and 7.8 ms for 260,818 bytes
  (medians, parsing included; a serial test holds both). The slowest text made for it at the limit took 30 ms. **256 KB stays the limit.**
- **The stub against the bindings:** every parameter, field and operator with every kind of value, and every result. Nothing in the file's types was
  wrong. **Two things the bindings let pass:** extra arguments, ignored by all 69 functions and refused by the 4 constructors; and, **not
  as 2.2 expected, an optional argument of a wrong type**, which counts as not given. The bindings stay, so games run as before; the stub keeps its types,
  the test holds that exactly these pass, and the checker reports them ("it is ignored, as if it were not given").
- **Choices.** A variable has one type for the whole file, so one used for two things is unknown, which loses findings.
  A name the script asks for anywhere (`if engine.sound then`) is not reported, also when it asks through a variable. The hint `unset-field` comes only in classes with a callback.
  For Lua's own tables only slips and old names are reported, as another script may add to them. The stub file got
  three aliases (`engine.ScriptName`, `AssetName`, `SceneName`) that mark the texts naming something of the project.
- **Limits, in `docs/SCRIPTING.md`:** one file at a time, so a field that only another script sets is a hint, and a name another
  script adds to `engine` is a finding. A project name is looked at only when the caller gives the project's names, which 2c does.
- **For slice 2c:** the checker needs 320 KB of stack for the worst of 27 shapes (640 KB unoptimised), and the editor's main thread has 1 MB.
- Twenty-three new tests; each of 108 parts was broken once, and a test failed for it. No warnings on Windows, nor for this library on Android
  (not run on a device). The player, Dead Signal and the phone's packages do not link it; a test looks for it in the first two. **Full suite 1,279 of 1,279** (1,256 before) in 57 s, the reference JSON and Dead Signal in it.

**Slice 2c, the checker in the editor, over MCP and in Package Project; the report: done 2026-12-26.** Evidence in `docs/evidence/m13-check/` (third
part of its README), `m13-profile/` (last part), `m13-agent/` and `m13-builds/`. Ryzen 7 5800X, RTX 3080 (it draws the hidden editor), Release, 6 to 16 % of the CPU in use beside the timed runs.
- **`engine.gmae.win()` in `tick` is reported with "did you mean 'game'?" in all three places, and saving still works: met.** The Script Editor lists the findings
  above the text and marks their lines amber (an error's line stays red); `script_check` and `script_write` have `findings`, and the new read-only `scripts_check`
  goes over the project; Package Project logs them and `--package` prints them. Play says in one line of the Message Log how many warnings its scripts have. Nothing is refused for a finding.
- **How:** `EditorSession` asks the checker for the panel, MCP and Play; `plan_cook` asks it for a package. `engine::package::script_names` tells both which scripts, assets, scenes, actions and axes the project has,
  as the runtime looks them up: a test runs 15 lines and compares what Play says of each. `ScriptCheckView` makes the rows and marks without a window. The shipped projects give no finding with their names known.
- **Criterion 6 is settled: 79 ns a recorded call on Mover** (95 % interval 72 to 85) **and 64 on the empty script, limit 100: met.** 100 rounds in a drawn order on a quiet PC; two runs without recording differ by about 0.
- **Criterion 12, the checker's half: met.** Three words of it, from its rules, its parser and the stub, are in the test program and not in `engine_player.exe` and `dead_signal.exe`.
- **Criterion 13: done once** (`m13-agent/`): in 23 MCP calls a drawn slip (`self.entity.dynamci`, which gives no error in Play) and a drawn slow script (48 % of the scripts' time)
  were found and mended. The agent had written the program that plants them, but did not see the draw.
- **Opening a script from the Script Performance panel** (left by 1c) goes through `EditorSession::script_named`, tested without a window: a script renamed since is found where it went, a deleted one, or another asset of its name, is an error.
- **Found in the captures and fixed:** the list hid the text in the panel's usual low place. It takes at most a third of the room now.
- **Choices.** `ok` keeps its meaning. At most 100 findings a script over MCP, and `scripts_check` stops listing at `limit` (200), the counts never. Play's line leaves hints out and is not said again by Restart, nor by a scene a script loads.
  Text that is no Lua gets Lua's error and no finding. Findings of an animation graph do not exist. New for captures and tests: `--open-script <path in Assets>[:<line>]`; new in `script_benchmark`: `--only <name>`.
- **Times:** `script_check` 1.5 ms for 52 lines with the way over MCP (1.0 ms of it), `scripts_check` 134 ms for 200 scripts, during which the editor stands still. No target was set.
- **The review found two defects, both fixed.** `scripts_check` counted findings it did not list (over 100 of one script) against `limit`, and left scripts out while there was room. The Script Editor
  checked again only when the text changed, so findings about the project's names went stale: it now asks once a second whether the catalogue, `Game.project` or a scene the text names has changed
  (`EditorSession::script_findings_stale`; seen in a hidden editor, `project_before.png` and `project_after.png`). The report now also names the builds' folders, the 134 ms and what was not measured.
- Twelve new tests, and two that ask more; each of 40 parts was broken once, and a test failed for it (one only after its test was made stricter). No warnings on Windows or Android (not run on a
  device). **Full suite 1,291 of 1,291** (1,279 before) in 58 s, the reference JSON and Dead Signal in it.
- **Not tried:** clicks with a real mouse (a row of the list, a link of the log, Package Project's own dialog); the phone.

**Slice crash, scripts and the engine's finalizers (question 4 of the report): done 2026-12-27.** Evidence in `docs/evidence/m13-gc/` (second part of its README). Ryzen 7 5800X, no GPU work, Release.
- **Run first, on `e2aa61b`'s player: 22 of 61 cases crashed** (16 of 52 before the review added its cases)**.** `Asset`'s finalizer by hand crashes when given anything but an `Asset`; twice on the same one does not, on Windows. sol2's storage globals at
  nil do not crash, but `Vec3` and the others stop working in every script from the next collection.
- **The same hole elsewhere, five more ways, closed too:** the finalizers of the storages behind all five types; the exception function sol2 keeps among the globals; an engine method held while a script writes over it; a
  type written to in a coroutine that ends; a table with a failing `__eq` as the key of a type's field. A sweep that calls every C function a script reaches (233) crashed 6 before and none now.
- **Two more found by the review, run on both players and closed:** a nil written in a coroutine through a value (`self.entity.target = nil`) to a field scripts added, which is ordinary code; and an `__index`
  on `_G` that raises an engine error, which ran inside sol2's C++ `catch` until the native stack ended. The first had two more forms (`__newindex`, and the type's own).
- **How:** finalizers ask Lua who called them (`engine_lua_finalizing` in the patched sources) and refuse a script; a storage stays until the state closes; writes to a type go through `set_type_field()`,
  and later writes to that field through a value go through `assign_type_field()`; `lua_getglobal` is raw (`lapi.c`), for C++ alone calls it.
- **What scripts see:** "scripts cannot call __gc: only Lua's garbage collector ends a value", and tables and engine values refused as keys of a type's fields. Everything else on a type can be written as before.
- **Counts unchanged:** instructions, library work and bytes of 28 scripts are the same, and Lua's heap to the byte. Times within the spread: Mover 1.411 ms a tick before, 1.415 after (load 6 to 7 %). A write to a type
  itself costs 11.8 % more (1,182 ms and 1,322 for 2,000,000; medians of 5 runs).
- **Choices.** The globals stay visible and writable in `_G`, as scripts may loop over them. An engine method written over is kept until the run ends; a script's own is not (the first version kept those too, and a script could fill
  the memory with them: found and fixed).
- Six new tests; each of fifteen parts was taken out once, and a test noticed (one only after its test was made stricter). No warnings on Windows or Android (not run on a device). **Full suite 1,297 of 1,297** (1,291 before) in 58 s, on a quiet PC (five runs
  while other programs kept it busy each failed one to four of the tests that assert a time),
  the reference JSON and Dead Signal in it.
- **Left, older and no crash:** `require` in a coroutine of a module that fails loses the module's message and is not caught by the coroutine's `pcall`; sol2's copies of field names are outside the limit on scripts' memory.
- **For a type bound later:** it needs `guard_type<T>()`, and one that owns memory a finalizer like `finalize_asset`; `scripts_cannot_call_a_finalizer` fails for a finalizer that lets a script in.

**Slice 3a, stopping in the runtime: done 2026-12-27.** Evidence in `docs/evidence/m13-debug/` (second part of its README). Ryzen 7 5800X, no GPU work, Release.
- **What there is:** `ScriptDebugger` (`script_debugger.h`) in the new library `engine_script_debug`: breakpoints by script and line, break at the next line, into, over, out, break on an uncaught error
  before the stack unwinds, abort. The runtime has a `DebugHook` pointer, null in the player, `watch()` and `abort_calls()` (`script_debug_hook.h`). **Nothing links the library yet** but tests and `script_benchmark`; the editor is as it was.
- **Arming and disarming leaves `tick_instructions()` as it was: met,** at 40 places of a call in calls of eight lengths, with library work and long lookups between; both budgets stop at the same place and name the same
  entity. The world test's run, stopped over 200 times, has the scene, counts, errors, printed lines and `self` fields of the run without a debugger, recording on or off, and the recorder's calls, instructions and library work
  of every instance and callback are the same with stops as without. The state JSON of section 4 is left to 3c (criterion 10): it needs a play session.
- **One known difference (measured):** a script that overflows Lua's stack. Each look at a line needs 20 free places of the stack, so with a breakpoint anywhere "stack overflow" comes some calls earlier (10 of 500,000 in one script)
  and names a line of the called function, not the call. A test holds it. Break on error alone changes nothing. To remove it an unarmed run would need the same places free, which changes shipped behaviour: not done.
- **No measurable cost unarmed: met.** 100 rounds against the program before the slice: -7 ns a call on the empty script and -47 on Mover, within the 9 and 87 that count as none. Faster only because a new build lies elsewhere in
  memory; the cost of the new tests alone is not known. **Armed** (recorded, no target): about 30 to 45 ns a line that runs, 10 % on Mover; 18 % when the line numbers are breakpoints of another script.
- **Criterion 12, the debugger's half: met** (`the_player_does_not_hold_the_debugger`, with `engine_player.exe` and `dead_signal.exe`).
- **Abort:** at a breakpoint in 15 shapes (`pcall`, `xpcall`, a sort, a module's top level, before a coroutine or a spawn, `__close`...) and at two uncaught errors no error is reported, no instance is switched off, and `on_stop` runs on every one. `ScriptWorld::stop()` clears it.
- **Criterion 9, but for values (3b):** breakpoints, the three steps and break on error are tried in every callback, in a sort, a module's top level reached by `require` and a spawned entity's `start` one tick later.
- **Choices.** Besides the one test in the hook, a call asks twice (is there a debugger, is it aborted), as a stop must say its entity and callback. Steps over and out also ask Lua for call events, to know when their function
  is gone: `f() g()` and `return g()` do not stop in `g`. At a callback's end a step goes on to the next line of any script, so into the next instance. No stop in the sandbox's own `pcall`. Not told of: an error there was no
  memory for. A pause function that throws lets the script go on. A coroutine made before arming hears of an abort only at its next thousand instructions; that matters only if a `__close` resumes it.
- **For slice 3b:** breakpoints are taken as given, not moved to a line with code. **For 3c:** the pause function is where to leave the stack, with the floating-point mode; stopped time still counts in the recorder and `SimulationTiming`;
  the runtime does not itself refuse a call or a reload while stopped; a new `ScriptWorld` (Restart, `load_scene`) needs `attach()` again, as the old one detaches; one debugger a runtime, a second takes the first's place;
  after an abort only `ScriptWorld::stop()` may follow, as starts and events that come meanwhile are lost; a step still open when the tick ends waits for
  the next tick's first line. **For 3d:** one list of breakpoints a script, no owner yet.
- The world of `script_world_tests` moved to `script_world_fixture.h`, which `script_debug_tests` shares; no test changed. Thirty new tests; each of 30 parts was broken once, and a test failed for it. No warnings on Windows or
  Android (not run on a device). **Full suite 1,327 of 1,327** (1,297 before) in 58 s, the reference JSON and Dead Signal in it.

**Slice 3b, reading a stopped script: done 2026-12-27.** Evidence in `docs/evidence/m13-debug/` (third part of its README). Ryzen 7 5800X, no GPU work, Release.
- **What there is:** while a script is stopped, `ScriptDebugger` answers `stack()`, `children()` (a function's locals, `...`, variables from outside and globals, or what is in a value; in pages), `value()` by path and `field()`. Breakpoints take
  conditions (`self.rest.x < 1`), and `uses()` says how often a line was reached and why a condition could not be compared. `ScriptLines` says which lines of a text can be hit. Types in `debug_values.h`. The editor is as it was.
- **Reading everything leaves memory, countdown and collector debt unchanged: met.** 908,074 values at 900 stops (about 1,000 each) in five phases of the collector, 50 of them with a `__gc` waiting; every number equal before and after each stop, and the
  script's own `collectgarbage("count")` the same as in a run that read nothing. The ways to a value that this does not take (`field()`, another entity, `__index`, conditions...) have tests of their own.
- **Not as section 2.3 has it: a reading is no protected C function of Lua's,** as such a call may itself allocate (a `CallInfo`; read in `ldo.c`). `engine_lua_look` runs it under Lua's own `try` without a call: no
  error, Lua's or C++'s, gets out, the stack is not grown, the collector is off and its debt put back.
- **Unarmed cost, a miss for the slice alone:** the debugger as a whole against the last program without one is within none: 3.8 ns a call on the empty script (limit 9) and -9.9 on Mover (87). **This slice against 3a: 12.1 on the empty script, 3.1 over the limit,** and
  28.7 on Mover. The code of a call is the same to the instruction (`call_code.py`), and moving the same code in memory alone changes a call by -7.9 to +5.8 ns (`placement.py`), so this is where the new build puts it (reasoned from those two). A condition costs about 570 ns each time its line is reached,
  and more on large tables: 263 us for a key that is not in a table of 10,000 (no target).
- **Choices.** A path reads as the script would: it follows an `__index` that is a table; one that is a function is an error, never a call. `field()` is raw. Pages also use names no script has: `(local 2)` for a hidden local, `(vararg 1)`,
  `(globals)`, `list[#4]` for a key that is a table, `(entity 12)` for another entity's `self`. A table of up to 1,000 entries is listed in the order of its keys. A text is cut at 4,096 bytes. The sandbox's `pcall` is not in the stack. A condition that cannot be
  compared does not stop and leaves its reason. A line may have several; one that holds is enough. A name that is nothing in the function, `DebugValue::unknown`, is not compared as if it were nil, but for `== nil`. `uses()` counts the times a condition could not be compared and keeps the last reason. `Entity` gives its `id` only and `Asset` its `name`: the rest is the host's.
- **Limits:** a local of the script that the stopped function does not use is not there to read (Lua keeps none). Lines of a script's top level, `function S:tick()` itself among them, are "not possible"; a line without code goes to the next one a stop can be at.
  A global that has the name of a script's local the function does not use is what is read (`DebugValue::kind` says so). Lines of `on_stop` have code but are not stopped in when the engine calls it: `ScriptLines::Place::on_stop` says so when it is written as one (`function S:on_stop()`,
  `on_stop = function`). That a function runs only in a coroutine or while loading cannot be seen in the text, so its lines count as possible.
- **For slice 3c, left over from 2.3:** judging breakpoints against the running text, again at Play and after a reload, and saying "the running text is older". `ScriptLines` wants the text that runs, which the host has to keep from its loader (at Play, a reload and a `require`). `ScriptRuntime::field()` gives nothing while stopped: Details asks `ScriptDebugger::field()` then. **For 3d:** texts may
  hold any byte; `debug_breakpoints` must pass on `on_stop` and `unknown`; `uses()` is what `debug_breakpoints` can say of a condition; conditions of a person and an agent on one line can stand side by side, but one without a condition always stops.
- Fifteen new tests, and three that ask more; each of 45 parts was broken once, and a test failed for it (four only after a test was made stricter). No warnings on Windows or Android (not run on a device). **Full suite 1,342 of 1,342**
  (1,327 before) in 58 s, the reference JSON and Dead Signal in it.

**Slice 3c, stopping a run in the editor: done 2026-12-27.** Evidence in `docs/evidence/m13-debug/` (its fourth part). Ryzen 7 5800X, Release; the editor only with `--hidden`.
- **What there is:** `TickFiber` (editor only) runs a tick on its own stack while the debugger is armed, with the caller's floating-point mode copied at each tick; otherwise a tick is called as before. `PlaySession` has the seam
  (`Options::tick_runner`) and knows an unfinished tick: who asked for it, what is owed after it, and a clock that leaves stopped time out. `EditorSession` has `script_stop()`, `continue_script()`, `break_script()`, `not_stopped()` and
  breakpoints judged by the running text. There is no panel, key or MCP tool for it yet (3d, 3e); `engine_editor --break-at <script>:<line>` sets a breakpoint for tests.
- **100 breaks, each continued, the same state: met.** The Physics Shooter (300 ticks, twice, once with steps between) and Third Person (200 ticks): state JSON and entities equal, with a frame, an update and a full reading at every stop. Criterion 10 is settled.
- **Stop, Restart, closing: met,** `on_stop` included, with no error counted; closing also with the real editor, hidden (exit code 0). **The table of 2.3: met in the session,** 51 calls refused with the place, the state the same after them. Over MCP every tool is in one of two lists, works or refused (16), but `command_run`, whose test with every command id is left for 3d. The panels' part was only seen in captures; nobody clicked.
- **Unarmed cost: none.** -7.0 ns a call on the empty script (limit 9), -52.3 on Mover (87), against 3b: faster by where the build puts the code (reasoned).
- **Choices.** `game()` and `animation_controls()` are null while stopped; `shown_game()` and `animation()` are for reading. The runtime keeps the texts it runs, only where a host asks (never the player). A step forgets itself at the tick's end, a break waits for the next tick.
  What an update had left is dropped, and drawing starts anew as after Resume. Input given while stopped is dropped, and everything held is let go at the tick's end. A frame drawn while stopped changes nothing in the run, not even the selection's tags. A drag open in the run ends at a stop.
  Of two breakpoints that go to one line, one without a condition always stops. Finished imports wait. An animation graph cannot be saved while stopped: it is an asset the run reads. Breakpoints go when another project is opened.
  `play`, `step` and `game_input` answer `stopped_at` already.
- **For 3d:** breakpoints have no owner yet, and `set_script_breakpoints` replaces all of a script's; MCP refuses every changing tool at a stop but those named in `RemoteTools::call`, so the `debug_*` tools go in that list; `step` and `game_input` answer `ticks`, those that ended, and `runtime_ticks` has the unfinished one in it.
  **For 3e:** the Inspector shows a script's declared properties as they are at a stop, for one selected entity; its other values are in no panel. Nothing is remembered between sessions; the Script Editor saves while stopped and says that the running scripts wait. **Not measured:** what running a tick on the fiber costs.
- **After the review:** a module whose new text fails as it runs keeps the old text as the running one (its breakpoints went to lines of a text that did not run); breakpoints of a deleted script can be taken away; what a script destroyed earlier in the tick
  is not selected at a stop; Step writes one line in the Message Log again; the game's own Restart starts the game at a stop too. **Older, not changed here:** after such a failed reload the module is no longer in the runtime's `loaded()`, so the editor takes its next text only when a
  script that requires it is saved too, or at the next Play (read in the code). **Not solved:** a module that runs while the script requiring it then fails is judged by its new text, and that script still has the old functions.
- Thirty-one new tests; each of 54 parts was broken once, and a test failed for it (five only after a test was made stricter). `editor_animation_tests` calls `animation_controls()` where it called `animation()` to change something; its checks are the same.
  No warnings on Windows or Android (not run on a device). **Full suite 1,373 of 1,373** (1,342 before) in 62 s, the reference JSON and Dead Signal in it.

**Slice 3d, the debugger over MCP: done 2026-12-27.** Evidence in `docs/evidence/m13-debug/` (its fifth part). Ryzen 7 5800X, Release; the editor only with `--hidden`.
- **What there is:** `debug_breakpoints`, `debug_state`, `debug_variables` and `debug_continue` (39 tools now; `docs/MCP.md`, "Debugging a script"). `play`, `step` and `game_input` also answer `stopped`, with the reason, script, line, entity and callback; `editor_status` has `stopped_at`.
- **The target: met.** In a hidden editor, through the relay: a breakpoint, Play, a value read, a step answered with the new place in the same call, Stop. A step takes one frame, at most 16 ms in each of five runs (no target; the PC's load was 6 to 8 %).
- **Owners.** `EditorSession` keeps a list for each script and owner, `Person` or `Agent`, and a break-on-error switch for each; `stopped_by()` and `script_stop_line()` say who asked for a stop: on a line both have, whose breakpoint has no condition or one that holds; who breaks on errors; who asked for a break.
  What an agent set stays when its client leaves (it may only be restarting) and goes when MCP control is turned off or another project is opened (`forget_debugging`: breakpoints, switch, a break not come to yet): nobody could take it away then.
- **Choices.** `debug_breakpoints` without arguments lists, `[]` without a script takes all of the agent's away, and the person's are in the answer apart. A refused call changes nothing, its switch included. `debug_variables` also gives the value at the path itself.
  `debug_breakpoints` and `debug_continue` count as changing something, so they wait while the user is busy.
- **Any byte:** a byte that is no UTF-8 is written `\255`; in names and paths that is Lua's own way, so a path given works as it is; in texts every backslash is then doubled, and `escaped` names the text. The session writes a stop's place so itself, for refusals, the lists and the log. Texts end at 4,096 bytes, never within a character (`cut`).
- **`command_run` at a stop** has a list of what may run, 56 of 154 commands, which look or select; the rest is refused with the place, which `commands_list` says too. A new command is refused until it is put in that list, and in the test's.
- **Message Log:** each breakpoint change, step and stop, with who asked and an error's message. A stop that a tool's line tells of is not logged a second time (`RemoteHost::stop_logged`); the window now knows a new stop by `script_stops()`, not by its text.
- **For 3e:** `set_script_breakpoints` and `set_break_on_script_error` are the person's by default; `PlacedBreakpoint::owner` says whose to draw. Only the person's are to be remembered (decision 7). `debug_reader`'s names and paths hold raw bytes from 0x80 on.
- **Found, older, not changed:** in a script, `load(text, name)` without its fourth argument gives a function with no globals at all ("attempt to index a nil value (upvalue '_ENV')"), as the sandbox passes the missing environment on (`script_runtime.cpp`, `load`). Lua itself would give it the globals.
- **From the review:** a stop was credited to everyone with a breakpoint on its line; the log did not say who broke on an error, nor what the error was; raw bytes were in refusals and the log; an agent's switch outlived its project, and its break MCP control. All fixed, with tests.
  `failed` and `problem` still start anew when anyone changes the script's breakpoints, which `docs/MCP.md` now says: kept, they would tell of a text that was since replaced.
- Twelve new tests; each of 49 parts was broken once, and a test failed for it (three only after a test was made stricter or added). No warnings on Windows or Android (not run on a device). **Full suite 1,385 of 1,385** (1,373 before) in 62 s, the reference JSON and Dead Signal in it.

**Slice 3e, the panel, the breakpoint column and the keys: done 2026-12-27.** Evidence in `docs/evidence/m13-debug/` (its sixth part). Ryzen 7 5800X, RTX 3080, Release; the editor only with `--hidden`.
- **What there is:** the Script Debugger panel (the stopped script as it runs, stack, values that open, breakpoints, buttons), the column beside the Script Editor's line numbers, `F5`, `F9`, `F10`, `F11` and `Shift+F11` in these two panels, conditions by the
  right mouse button, break on errors. `ScriptDebugView` makes what they show, without a window; `RememberedBreakpoints` keeps the person's in `breakpoints.txt` of their settings folder, the last 20 projects.
- **The same session by mouse and keys, unsaved text kept: met by clicks and keys given to ImGui in a hidden editor** (`--ui-steps`, new, for tests). **Not yet with a real mouse:** `Tests/RealInput/milestone13_scripts.ps1` is written, for all three panels of this milestone, and not run.
- **A frame at most 16.7 ms while stopped: met,** the longest of 30,587 was 5.11 ms; the panel takes 0.046 ms. The PC's load was 46 to 62 %.
- **The list of findings** has three rows where it had one: functions, properties and the count of warnings take fewer lines, and the list may take 0.4 of the height.
- **Choices.** A person's breakpoints follow their lines when a text changes, found by comparing the two texts; one whose line is deleted goes, with a line in the Message Log; an agent's stay where it put them. A click where no code is sets the next line that has some.
  A typed line that is not saved cannot have one. The keyboard decides whose `F11` it is, before the mouse over the viewport. The panel does not open for a stop that only an agent asked for. A person may remove an agent's breakpoints. The switch for errors is not remembered.
  `command_run` refuses every `Debug.` command: they act as the user. `--break-at` takes a condition too.
- **Found while testing:** the counts of the breakpoints were read every frame once there had been a stop (fixed). A stop puts the panel in front of the Inspector, in the same dock; a capture of a named panel (`--panel`) brings that one back.
- **Mended after the review:** a script changed by another program or a client in Play ran its first ticks with the breakpoints at the old lines (they now move before a tick runs the new text, `on_script_texts_changed`); the panel stayed closed when a client's step ran into the
  person's own breakpoint; the remembered breakpoints of a script that is gone could not be removed, and were not set when it came back; the column compared the sum of two revisions. The real-input script and the hidden session now press `Shift+F11`; 3d's `mcp_mutations.py` runs again.
- Eleven new tests; each of 48 parts was broken once, and a test failed for it (some only after a test was made stricter). No warnings on Windows or Android (not run on a device). **Full suite 1,396 of 1,396** (1,385 before) in 65 s, the reference JSON and Dead Signal in it.

**Slice 4, the phone and the report: done 2026-12-27.** Evidence in `docs/evidence/m13-phone/` (its README has every number) and `m13-builds/slice4.txt`. Phone: Xiaomi 24116RNC1I (SM4635, Adreno 611).
- **The district's budget, accepted by the user, as data of its project:** a new optional line of `Game.project`, `phone_graphics scale 0.5 shadows 0 skinned 16`, written by `tools/district/phone_district.py`. The defaults, then the line, then the intent's extras. Its
  start scene was `district_6000` already. No other project has the line, and one without it is saved as before.
- **Choices.** A line of the project, beside its touch lines, not an option of the APK: the pack already carries the file, and the parser refuses mistakes with their line. The logic moved from the Android host to `Engine/Runtime/phone_graphics.h`, so Windows tests it.
  Dead Signal's host reads the line too. The engine release stays 11. The host now says its `Graphics:` line after the pack is opened, or that it did not open.
- **Measured:** the district 32.6, 32.2 and 32.5 fps, one 10 s line of 18 under 30 (29.8); 12 minutes at 32.1 to 32.6 with the battery at 34 to 35 C; Third Person 59.9 and the shooter 59.8, as before; the most memory 234, 162 and 523 MB.
- **Device tests: 777 passed, 4 failed.** The two known ones are explained: ozz's SSE estimates against its portable maths (the PC gives the phone's numbers when built with the latter), and `stod` throwing where `strtod` reads right. Two of Milestone 12's are new
  there: random numbers drawn in an order that the compiler chooses (a copy of the test with MSVC's order is the same run on the PC and passes on the phone), and the PC's 200 ms. The outputs are in `failures.txt`. Fixes proposed in the report, none made. `run_android_tests.ps1` copies three more folders that the tests read.
- Three new tests; each of 17 parts was broken once, and a test failed for it. No warnings on Windows or Android. **Full suite 1,399 of 1,399** (1,396 before) in 63 s, again after the review, the reference JSON and Dead Signal in it.
- **After the review:** the outputs behind the four causes are kept, three of them from runs made again; a start whose pack does not open logs its settings again (tried on the phone with a pack cut short; by hand, as no test runs the Android host); the 12 minutes' range is 32.1 to 32.6 everywhere;
  Milestone 12's measuring steps name the settings that the District no longer starts with. The final APKs were run once more: 32.5, 59.8 and 59.8 fps.
- **Not done:** the run with a real mouse and keyboard, not yet run; Dead Signal on the phone; nobody watched the screen.

**Slice close, the device tests and the run with a real mouse: done 2026-12-27.** Evidence in `docs/evidence/m13-realinput/`, `m13-phone/` (the README's end) and `m13-builds/slice_close.txt`. Ryzen 7 5800X, RTX 3080, Release; phone: Xiaomi 24116RNC1I.
- **The run with a real mouse and keyboard passed, 23 of 23 checks:** the list of findings, the Script Debugger, breakpoints after a restart of the editor, Script Performance. The first run stopped after 19 passes by a fault of the script, which now brings the Asset Browser forward first. Never clicked in it: Package Project's dialog;
  Script Performance's rows and column heads (only the panel's opening and "Last 5 seconds"); the Message Log's link to a finding; the Script Debugger's Into, Out and Break buttons and "Break on errors" (into and out by keys only).
- **The four corrections of the report's question 7,** approved by the user: a second table of poses for arm64, at the same 1e-6; `strtod` for `stod`; random numbers drawn into variables before the call; the 200 ms of the horde's level asserted on the PC only (`#if !defined(__ANDROID__)`), its time printed everywhere.
- **Device tests: 781 passed, 0 failed** (777 and 4 before).
- **The same fault elsewhere:** seven other places, in seven test files, drew two or more random numbers in one call's arguments, or through an operator of glm or `std::string`, which is a call too. Mended the same way. For all of them a hash of what the numbers made (scenes, placements, cameras, scripts; of the renderer's shared placements in two of its cases) was the same on the PC before and after.
- **Left as they are:** two horde tests and `CoreTests.cpp` draw two numbers on both sides of a plain `+` or `-`. That order is the compiler's too, but it is no call's arguments, which is what was approved.
- **Choices.** The arm64 table was recorded on the PC from the test built with ozz's portable maths, not on the phone, so the phone checks it independently. The same build without that switch gave the old table to the last of its 10 digits.
- **The review found no fault in the tests,** and five in the documents, all mended: the report said more of the real-mouse run than it covered, and `ENGINE_FEATURES.md`'s index, `m13-debug/README.md` and `docs/testing/README.md` did not know of it.
- No engine change, no new test. No warnings on Windows or Android. **Full suite 1,399 of 1,399** in 68 s, the reference JSON and Dead Signal in it.

Not checked while drafting: what a clock read costs on this PC, script costs since Milestone 12's library charges,
fibers in practice, how sol2's plain functions treat extra arguments, how LuaLS does on our scripts, the web claims
(sizes and licences), the lines marked *(once)*, and anything on the phone.
