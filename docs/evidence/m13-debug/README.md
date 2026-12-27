# Milestone 13, trial 0b: a script stopped on a fiber

**Result: every case of the plan passes.** Nothing found speaks against the fiber as the way the debugger pauses (decision 3).
One thing differs on a fiber and has to be handled: the floating-point mode (below).

`Tests/Scripting/fiber_trial_tests.cpp`, Windows only, on Lua 5.4.9 and sol2 3.5.0 as the engine builds them; no engine code
is used or changed. A script runs on a Windows fiber whose stack reserves what the main thread's does (1,024 KB). At a
stop, in the Lua hook or in an error's message handler, the thread switches to its own stack; there the test reads the
stopped script's stack and locals and does what an editor would do between frames: throws and catches C++ exceptions, and
runs another Lua state with errors of its own. Then it switches back.

Run 2026-12-26, Ryzen 7 5800X, Release, MSVC: `output.txt` (`fiber_trial_tests.exe`; its last line counts 30 more runs in a row, all passing).

| Case of the plan | Result | What was seen |
|---|---|---|
| Lua errors | **passes** | Stopped on the failing line itself: the error thrown right after the continue is caught by the script's `pcall`, and an uncaught one by the caller, with the same messages as a run that never stopped |
| C++ errors through sol2 | **passes** | Also when stopped inside the C++ function that then throws; objects on the fiber's stack are destroyed |
| An abort through `pcall` | **passes** | Stop pressed in seven places: `pcall`, nested, in an endless loop, `xpcall` with a handler that never ends, nested, a sort, a C++ caller. The script ends each time, with the sandbox's `pcall` and with Lua's plain one. The hook has to raise **again at every look**, as the plan says: raising once was tried, and the script ran on |
| A break inside `table.sort` | **passes** | 187 stops inside one sort, same result; both arguments of the comparison read each time |
| Inside a function called from C++ called from Lua | **passes** | Through a protected call and through one that lets errors pass; the whole stack (script, C++, script) can be read |
| In an error's message handler | **passes** | The failing function's locals can still be read, before anything unwinds; five kinds of error, three of Lua's and two of C++. `std::current_exception()` is empty there each time, so the plan's rule never forbids this stop. Stop pressed there, with one script waiting below in C++ and one in `pcall`: neither goes on; without the abort both do |

Beyond the list, because the design in 2.3 rests on it:

| Case | Result | What was seen |
|---|---|---|
| A C++ exception that leaves the tick | **passes** | The catch-all at the fiber's base hands it over; the caller catches it with its own type |
| A stop inside a C++ `catch` block | **harmless here** | `std::current_exception()` tells it, as the design wants. When done anyway nothing broke: each fiber has its own current exception. The rule not to stop there can stay as a caution |
| The same thread | **passes** | Same thread id, `thread_local` variables **shared** with the main stack. So the runtime's `running` really must be cleared on a stop (the plan's 1.3) |
| The floating-point mode | **differs: a finding** | A new fiber starts with the default mode (MXCSR 0x1F80), **not** its caller's. With the caller set to round toward zero, 1/3 came out different on the fiber. Once the tick copies the caller's mode the results are equal, and each side keeps its own over a stop and a continue |
| Calls nested to Lua's limit | **passes** | 199 levels and their unwinding, in the four shapes tried: 504 KB of the 1,024 with `string.gsub`, which keeps a buffer on the C stack at every level; 272 KB for script, sol2, C++, script; 184 KB with `table.sort`, 188 KB with `pcall`. The same "C stack overflow" as on the main stack. Not a bound: another C function may use more a level, as it would on the main stack, which is as large |
| 500 ticks with 2,452 stops | **passes** | The same results as without stops. Making, running and deleting a fiber takes about 4.6 us, a stop with its continue about 0.05 us, so a new fiber for each tick would do |

**For slice 3c: copy the caller's floating-point mode into the fiber at the start of each tick** (`_mm_getcsr` before the
switch, `_mm_setcsr` as the fiber's first act). Nothing in `Engine`, `Games` or `cmake` sets the mode today (searched), so
the two would agree now; but a driver or library that changes it on the editor's main thread would make a debugged tick
compute other numbers than a plain one, and "the same `game_state` as without" would fail.

**Also for slice 3c, learned the hard way:** the main thread should become a fiber once and stay one. The first version turned it
back after each fiber; a second fiber alive at that moment lost its caller, and the program crashed.

**Not tried:** the real editor's loop, its window and message handling, the scene, flecs and Box3D on a fiber (the thread
is the same, so their checks should pass: reasoned), coroutines (outside version 1), access violations and a debugger
such as Visual Studio's attached, a Debug build.

# Slice 3a: stopping in the runtime

Measured 2026-12-27 on an AMD Ryzen 7 5800X (8 cores, 16 threads; no GPU work), Windows 10 19045, Release,
`build-m8-windows-msvc-release`. No window was shown.

| File | What it is |
|---|---|
| `debug_series.py`, `debug_series.txt` | What the debugger costs a call: unarmed against the program before the slice (100 rounds), and armed (30 rounds) |
| `mutations.py`, `mutations.txt` | Thirty parts broken on purpose, one at a time, and the tests that failed for each |

```
python -I docs\evidence\m13-debug\debug_series.py <folder of 45fa954's script_benchmark.exe> <folder of the slice's> 100 30
    which run, in a drawn order:  script_benchmark --entities 500 --ticks 600 --only <script> [--debug attached|armed|same_line]
```

**Unarmed: no measurable cost.** Median of the rounds' differences, 95 % interval, ns a call; 1 ns is 0.0005 ms a tick here. The
load was 7 to 8 % before and after, 14 % (median) while running, of which this program is about 6 and `syncthing` most of the rest. The
series was run again after the review's fixes, on the final code; the one before them gave -7.3 and -56.2.

| Script | After less before | Before again less before (no change) | "Not measurable" is within |
|---|---|---|---|
| empty | -6.9 (-8.2 to -6.0) | -0.5 (-1.8 to 0.6) | 9 (0.0045 ms a tick) |
| Mover | -47.2 (-55.2 to -38.8) | -3.9 (-12.4 to 7.1) | 87 (0.0436 ms a tick) |

The slice's program is *faster*, which nothing in it explains: a new build puts the code elsewhere, and that moves these numbers
as much (slice gc saw it too). So what the new test in the hook, two in a call and one in `over_budget()` cost by themselves is not
known, only that it is less than such a shift.

**Armed** (a debugger that never stops; no target was set), ns a call more than none:

| | empty (1 line a call) | Mover (7 lines a call) |
|---|---|---|
| Attached, no breakpoint | 5.4 (4.3 to 7.4) | 7.3 (-5.5 to 24.7) |
| A breakpoint on a line number no script here has | 30.5 (26.6 to 32.6) | 309 (290 to 322), 10 % |
| Breakpoints on the same line numbers of another script | 76 (73 to 79) | 570 (562 to 580), 18 % |

So a line that runs costs about 30 to 45 ns while anything is armed (up to 55 in the series before the fixes), and about 35 to 45 more where its
number is a breakpoint's in some script.
A script that runs many short lines pays more in proportion; that was not measured.

**The count does not move.** Tested, not timed: `arming_anywhere_in_a_call_moves_no_count` arms and disarms at 40 places of a call, in
calls of eight lengths, between library work and long lookups; `a_budget_ends_at_the_same_place_armed_or_not` compares the stops of both budgets.

**Broken on purpose:** all 30 are noticed. After the review's fixes five were run again (a top level, the stopped script still running, the end of a callback, a runtime that ends, a debugger whose place is taken); the other 25 lines
are from before them, so a few of the five newest tests may be missing there. Five were not at first, and made a test stricter: a coroutine's count set back by one
instruction, two ways of an abort that only a coroutine made before arming shows, calls after an abort, a runtime that ends without a word.
Four more, not in the list, changed nothing a
script can see: three showed code that was not needed, which is gone; the fourth is the level a step over begins with, which the call events
would find by themselves.

**Not tried here:** leaving the tick's stack during a stop (slice 3c; the trial above did, without the engine), the editor, a device. The
Android build has no warnings.

# Slice 3b: reading a stopped script

Measured 2026-12-27 on the same PC (Ryzen 7 5800X, no GPU work), Release, `build-m8-windows-msvc-release`. No window was shown.

| File | What it is |
|---|---|
| `reading_series.txt` | `debug_series.py` again: slice 3b's program against 3a's, and against the last one without a debugger (`45fa954`); armed, with a condition on every line; and a condition on large tables |
| `call_code.py`, `call_code.txt` | The machine code of the script runtime, function by function, against 3a's (`0fb8e55`) |
| `placement.py`, `placement.txt` | What moving the same code in memory does to a call's time |
| `reading_mutations.py`, `reading_mutations.txt` | Forty-five parts of the reading broken on purpose, one at a time, and the tests that failed for each |

**Reading leaves the state as it was: met.** `reading_everything_leaves_memory_count_and_collector_as_they_were` stops a wasteful script 900 times and reads
908,074 values, about 1,000 a stop (its cap), each once in a page and once by its path. Before and after each stop's reading these are equal: the bytes in use by our allocator and by Lua's own count, the
collector's debt and phase, the finalizers that wait, the hook's countdown, the height of the stack and the tick's instructions. The stops lie in five phases of the collector, and at 50 of them
assets waited for their `__gc`. The run then ends with the memory and the instructions of one that stopped as often and read nothing, and `collectgarbage("count")` gave the script the same numbers on the way.
`every_way_to_a_value_leaves_memory_count_and_collector_as_they_were` checks the same numbers after each way that reading does not take, at 900 stops more (17 with a `__gc` waiting, four phases): `field()`, another entity's `self`, an `__index` that is a
table and one that is a function, the globals from a function that uses none, pages of 1,000. `conditions_leave_the_collector_where_it_was` does it for conditions: at 300 places, the numbers of a run without one.

**Two runs are not always the same to the byte,** with or without a debugger: in 1 to 4 % of them attaching a script leaves 66 or 68 bytes more until the collector comes by. They are one of sol2's names, made once more (measured: the
strings made were written down in 3,000 runs); Lua keeps the last C strings it was given by their address (read in `luaS_new`), which differs from run to run (that this is why is reasoned). The first test above failed for it in 3 of 500 runs, so the tests that compare runs now try a
pair again, up to five times; what a reading does it would do each time.

**How that is known to be a real check:** finding a field by pushing its name, making one long text while describing a value, and a reading that makes a function of its own were each
tried, and each time these tests failed. The second guard (the collector off, its debt put back, no message handler) is not needed by any reading there is; looks that make 2 MB or raise an error on purpose test it.

**The unarmed cost: over the limit for this slice alone.** Median of 60 rounds' differences, 95 % interval, ns a call. Load 6 to 8 % before and after, 14 % while running, `syncthing` most of what is not this program:

| Script | 3b less 3a | 3b less `45fa954`, no debugger at all | "Not measurable" is within |
|---|---|---|---|
| empty | **12.1** (10.6 to 13.8) | 3.8 (2.4 to 5.6) | 9 |
| Mover | 28.7 (19.0 to 34.2) | -9.9 (-15.9 to -3.4) | 87 |

So the debugger as a whole stays within what counts as none, and this slice alone is 3.1 ns over it on the empty script (9.5 ns, 0.5 over, before the review's changes, none of which is in the runtime). It is not the code of a call: `Impl::call` and `protected_call` are the same to the
instruction as 3a's (`call_code.txt`: 14,159 of 14,166 functions are; the others are the hook's, the message handler, `field()` and the constructor). Where the code lies is enough to explain it: `placement.py` links the same objects with some unused
bytes in front, and the empty script's call then takes between 7.9 ns less and 5.8 ns more (measured; 40 rounds), a range of 13.7 ns. That this is what happened between 3a and 3b is reasoned.

**A condition** (recorded, no target): with `self.entity.id == 0` on every line, 568 ns a call more on the empty script (1 line) and 4,053 on Mover (7 lines): about 570 ns each time a line
that has one is reached. **It grows with the tables on its path:** a text key is found by going through the table, as making the key could take memory. For a key that is not there: 0.6 us with 10 entries, 21 with 1,000, **263 with 10,000**, each time the line
is reached. A line without a condition costs about what it did in 3a (43 to 46 ns).

**Broken on purpose:** all 45 are noticed; four were not at first, and made a test stricter (the later of two locals of one name, places of the stack that are no variable, the types of an earlier runtime, a text cut within
a character). Seven of them ran again after the tests that compare runs were changed. In 3a's `mutations.py` two lines name the new code; those parts and two others were run again.

**Not tried here:** reading from another stack than the script's (3c; trial 0b did it without the engine), a device (the Android build has no warnings).

# Slice 3c: stopping a run in the editor

Measured 2026-12-27 on the same PC (Ryzen 7 5800X), Release, `build-m8-windows-msvc-release`. No window was shown: the editor ran with `--hidden`.

| File | What it is |
|---|---|
| `stopping_output.txt` | `editor_debug_tests`, all 31 cases |
| `stopping_mutations.py`, `stopping_mutations.txt` | Fifty-four parts of the stopped run broken on purpose, one at a time, and the tests that failed for each |
| `stopping_series.txt` | `debug_series.py` again: slice 3c's program against 3b's (`219311e`), and what it costs armed |
| `stopped_editor.png` | The hidden editor, stopped at line 56 of the sample's Gate: `engine_editor --hidden --config-dir <scratch> --project Samples/PhysicsShooter --scene .../physics_shooter.scene --break-at /Game/Scripts/Gate:56 --run Play.Play --screenshot <file.ppm> --game-log <file>` |

**100 breaks, each continued, the same state: met.** The Physics Shooter for 300 ticks with input, 100 breaks at `Gate:56`: the state JSON (19,681 bytes) and every entity equal those of the run without a break.
Again with breakpoints at lines 15 and 56 and every other time a step into: the same. Third Person for 200 ticks, 100 breaks in `Goal`: the same (6,572 bytes). At every stop a frame was made, an update given, and the stack, the locals and the whole state read.

**Stop, Restart and closing end cleanly: met.** `on_stop` ran each time, no error was counted, and the scene the stopped script had asked for was not loaded. The real editor, hidden, was closed at a stop: exit code 0, and its game log
holds `closed_while_stopped=ok errors=0` and what `on_stop` printed. That `on_stop` also runs when only the session's destructor ends the run is read, not seen: it is the function that Stop uses; the test shows that the stopped tick ran to its end.

**The table of 2.3 holds in the session: met,** row by row: 51 calls are refused with the place, and the state is the same after them; imports wait, drafts and poses stay, a drag has ended. **Over MCP, all but `command_run`:** every other tool is in one of
two lists, works or refused, and a tool in neither fails the test; the 16 refused ones give the place. A tool that changes something is refused unless it is named as working. `command_run` with every command id is left for slice 3d.
What the panels do (buttons greyed, Continue, Esc, the mouse let go, the game's own Restart) was seen only in captures or read; nobody clicked. A hidden editor's map of its panels shows that the Inspector has the running value of a property at a stop.

**Stopped time:** after two stops of 300 ms in one tick the tick's script time in `SimulationTiming`, its gameplay time and the recorder's longest instance were each below the test's limit of 150 ms.

**The unarmed cost: none.** 60 rounds, median of the differences, 95 % interval, ns a call; load 7 % before and after, 14 % while running:

| Script | 3c less 3b | "Not measurable" is within |
|---|---|---|
| empty | -7.0 (-8.3 to -5.6) | 9 |
| Mover | -52.3 (-61.0 to -43.0) | 87 |

Faster than before is where the build puts the code, as in slice 3b (reasoned); before the review's changes, none of which is in a call, it was -1.4 and -19.4. Armed (5 rounds only): 30 ns more on the empty script, 308 on Mover. What running the tick on the other stack costs was not measured.

**Broken on purpose:** all 54 are noticed. Of the first 42, five were not at first (the game handed out, a frame changing the run, the view not written at the tick's end, breakpoints not judged after a reload, frames blending) and made a test
stricter; one did not build and was written anew. Two more showed code that was not needed, which is gone. The 34 others ran before those changes. Twelve were added after the review, with the tests for them, and `MCP plays on past a stop` ran again.

**Not tried here:** a person at the editor (no real input), a device (the Android build has no warnings), a stop with a debugger of the C++ kind attached.

# Slice 3d: the debugger over MCP

Run 2026-12-27 on the same PC (Ryzen 7 5800X, RTX 3080), Release, `build-m8-windows-msvc-release`. No window was shown: the editor ran with `--hidden`, its discovery file in a scratch folder.

| File | What it is |
|---|---|
| `mcp_output.txt` | `editor_debug_tests`, all 40 cases; the two new cases of `remote_tests`; an agent's session in the hidden editor, five times, with the PC's load before and after |
| `mcp_mutations.py`, `mcp_mutations.txt` | Forty-nine parts of the tools broken on purpose, one at a time, and the tests that failed for each |

**An agent sets a breakpoint, plays, reads a value, steps with the answer in the same call, and stops, with no window shown: met.** `an_agent_debugs_a_script_in_a_hidden_editor` does it with the real `engine_editor` and the real relay, one
JSON-RPC line at a time: a breakpoint at `S:5` if `self.count == 3`; a second client finds it still there; Play stops there at the third look; `self.count` is 3; `over` answers with `S:6`, where it is 4; `out` answers that the tick finished; `into` runs the
next tick to `S:4`; Stop. The Message Log then has each of these once, with who asked.

**Time a call takes, with the relay and the pipe:** the longest `debug_continue` of each of five runs was 16 ms, and every other tool's 15 to 16 ms but `debug_breakpoints` (28 to 45 ms, the first call, in which the relay finds the editor). That is one frame at 60 a second: calls run
between frames (reasoned). No target. The PC was quiet: its load was 6 to 8 % in five samples before and five after.

**`command_run` with every command at a stop:** of the 154 commands 56 may run and 98 are refused. In the hidden editor 43 ran and 111 did not, 13 of them because they had nothing to act on; `game_state` was the same after each one, and nothing was unsaved.

**Broken on purpose:** all 49 are noticed. Ten were added after the review, with the tests for them, and the five whose code had changed ran again; the 34 others ran before those changes. Three were not at first (who decides on errors, `out` as `over`, a text cut within a character) and made a test stricter or a new one; two did not build and were written anew. `mcp_mutations.txt` has the later result of those that ran twice.

**Not tried here:** Claude Code itself as the client (the test speaks its protocol), a person and an agent at one stop (tested in the session only), a device (the Android build has no warnings).

# Slice 3e: the panel, the breakpoint column and the keys

Run 2026-12-27 on the same PC (Ryzen 7 5800X, RTX 3080), Release, `build-m8-windows-msvc-release`. No window was shown: the editor ran with `--hidden`. Nobody's mouse or keyboard was used.

| File | What it is |
|---|---|
| `panel_output.txt` | `editor_debug_tests`, all 49 cases, the test of the debugger's keys in `editor_ux_tests`, and that of a shared stop in `editor_remote_tests` |
| `panel_mutations.py`, `panel_mutations.txt` | Forty-eight parts broken on purpose, one at a time, and the tests that failed for each |
| `panel_bench.py`, `panel_bench.txt` | What a frame of the editor takes while a script is stopped, beside the same scene playing |
| `panel_capture.py` | Makes the captures below, at the window's 2160x1350 with the default dock sizes |
| `debugger_stopped.png`, `debugger_error.png`, `debugger_older.png`, `debugger_not_stopped.png` | The panel at a breakpoint; at an error; with the script saved again meanwhile and an MCP client's breakpoints (blue); with nothing stopped |
| `findings_room.png` | The Script Editor's list of findings: three rows and six lines of text, where `../m13-check/editor_findings.png` had one row |

**The same session by mouse and keys, unsaved text kept: met with clicks and keys given to ImGui alone, in a hidden editor; not yet with a real mouse and keyboard.** `a_debugging_session_by_clicks_and_keys_keeps_unsaved_text` opens the script, types a line above and
does not save, sets a breakpoint by a click in the column, Simulates, and is stopped; steps with F10 in the Script Editor and F11 in the panel, there also into a function and out of it with Shift+F11; goes on with F5 and the buttons; gives a condition by the right button; removes the breakpoint; and stops. The
typed text is still there and unsaved after each part, and the file is as it was, byte for byte. This shows what the panels do with a click or a key. That Windows delivers them is for `Tests/RealInput/milestone13_scripts.ps1`, which was **written and
not run**; its steps were tried once the same hidden way, all but closing the editor and starting it again.
**Run since, later on 2026-12-27, with a real mouse and keyboard: 23 of 23 checks passed** (`../m13-realinput/`). It did not click Into, Out, Break or "Break on errors".

**A frame at most 16.7 ms while stopped: met, the longest was 5.11 ms** of 30,587 in five runs of 10 s, stopped at line 56 of the Physics Shooter's Gate with both panels open. Medians: 1.63 ms a frame, 3.28 for the 99th percentile; the same scene playing took
1.70 and 3.42, the longest 5.31. The debugger's panel takes 0.046 ms of it, at most 0.252. The PC was not quiet: its load was 46 % before and 62 % after. (A series before the review's fixes, at 19 to 40 %: the longest 4.33 of 29,852.) A hidden window does not wait for the screen.

**The captures were looked at.** At first the panel was a little taller than its dock and scrolled as a whole, with its last line cut; the text and the values now share exactly what the rows leave. The stopped line's number could not be read on bright yellow. `self`, open and long, hid the
function's own values, which now come first. Left as it is: with five tabs in the right dock each title is cut short ("Scri...").

**Broken on purpose:** all 48 are noticed. Eight were added after the review, with the tests for them, and two whose code or test had changed ran again. Eight others were not at first, or did not build, and made a test stricter or were written anew. Three more lines were found on the way: two were not needed and are gone, and the third read the breakpoints' counts every frame, once there had been a stop, instead of four times a
second. `mcp_mutations.py` was adapted to the code this slice moved or changed: four of its parts, which ran again and are noticed.

**After the review** three things were mended. A script changed by another program or a client while the game runs took its breakpoints along only when the next frame was drawn, so ticks of that same update could stop at the old line (seen in the hidden editor: a stop
at `S:7`, whose breakpoint was then at `S:10`); now they move before a tick runs the new text. The Script Debugger stayed closed when a client's step ran into the person's own breakpoint. The remembered breakpoints of a script that is gone could not be removed; now Remove All Breakpoints
forgets them, and they are set when the script is back. A fourth has no test of its own: the column compared the sum of two revisions, which can stay the same while both change (reasoned), and now compares each.

**Not tried here:** a real mouse and keyboard (run since, see above), a script with thousands of values open while frames are timed (the list ends at 5,000 rows and is read again only at a stop or a click), another window size.
