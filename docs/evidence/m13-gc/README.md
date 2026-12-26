# Milestone 13, slice gc: finalizers and the instruction budget

Decision 10 of the plan was read and reasoned, never run. It is true: a script's `__gc` function with a plain loop hung
the player for good. Measured 2026-12-26 on a Ryzen 7 5800X, Release, with `probe.py`: each case is a project of its own
played by `engine_player.exe --headless --ticks 5` (no window), killed after 5 s.

| File | What it is |
|---|---|
| `probe.py` | The cases, and how to run them. Nothing in it can hang: it kills what it started |
| `before.txt` | Built from `8886570`, before the slice: 25 of the 34 cases hang |
| `after.txt` | This slice: none hangs |
| `bench.py`, `Stores.lua`, `benchmark.txt` | What scripts cost before and after, with every run |

**What hung before.** 19 of the 23 tries at a `__gc`, two at a `__close` and four at a message handler (both below): `setmetatable` (also under `pcall`, in a coroutine, in loaded text,
with a placeholder replaced later, with a library function that calls back into the script), a write into the metatable of
an `Asset`, a `Vec3` or an `Entity`, `Asset.__gc = f` on the type itself, the storage sol2 keeps as a global userdata, and
the metatable an instance shares with the other instances of its script. Some hang at the collection, some only when the
run ends and the Lua state closes.

**What did not.** A `__gc` added to a metatable already in use is never called: Lua looks for it when the metatable is
put on the object (`lgc.c`, `luaC_checkfinalizer`). The string metatable's is never called for strings, but the table
could be put on a table. A `coroutine.wrap` function as `__gc` was stopped: a coroutine keeps its own hook. `Asset(...).__gc = f`, on the value and not its metatable, is refused by sol2.

**`__close` is counted, but for one case, which hung too.** In a plain call, and after the budget stopped that call, a
`__close` function is stopped like any other. In a **coroutine** the budget had stopped it was not: the error is raised
inside the hook, Lua turns hooks off while one runs, and nothing turned the coroutine's on again before
`coroutine.wrap` or `coroutine.close` ran its `__close` functions (`lstate.c`, `luaE_resetthread`). Closed in the same slice.

**A message handler given to `xpcall` hung too** (found in the slice's review). The budget's error is raised inside the
hook, and Lua called the script's handler there, hooks off (`ldebug.c`, `luaG_errormsg`). An ordinary error with a loop in
its handler was enough: the loop ran out of budget, and that error called the handler again, uncounted. Now the budget's
error calls only the engine's own handler (`engine_lua_raise`).

**The tests fail when a fix is taken out** (each tried once on the final tests, then put back; every test ended by itself):

| Taken out | What failed |
|---|---|
| The check in `setmetatable` | `scripts_cannot_set_a_finalizer`: names the 9 ways that opened, and counts 9 finalizers run |
| The handler check in `engine_lua_raise` | `message_handlers_are_stopped_by_the_budget`: all 7 cases, in 0.9 s |
| The locks | `scripts_cannot_set_a_finalizer` (tried before the review) |
| The lock of an instance's metatable | the same (tried before the review) |
| The line in `lstate.c` | `closing_functions_are_stopped_by_the_budget` (tried before the review) |
