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
