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

# Slice crash: finalizers called by hand, and sol2's own values

Question 4 of the Milestone 13 report named two possible crashes, read and not run. Run 2026-12-27 on a Ryzen 7 5800X, Release, with
`crash_probe.py`: each case in a headless player of its own, Windows' crash dialogs off.

| File | What it is |
|---|---|
| `crash_probe.py` | 61 cases (9 of them from the review), and `sweep`, which finds every C function a script reaches and calls each with many kinds of arguments |
| `crash_before.txt` | The player of `e2aa61b`: 22 of the 61 cases crash, and 6 of the 233 functions the sweep calls |
| `crash_after.txt` | This slice: none crashes |
| `crash_counts.txt` | Instructions, library work and bytes of 28 scripts, before and after: the same |
| `crash_benchmark.txt` | What scripts cost before and after |

**The two of the question.**
- *`Asset`'s finalizer by hand.* Given its own `Asset`, once or twice, it did **not** crash on Windows: the name became empty, and MSVC's
  destroyed text happens to be harmless. (The phone's library promises nothing there; not run.) Given nothing, a table, a `Vec3`, an
  entity or a bare address it did crash, also as an `__index` or a `__close`.
- *sol2's storage globals set to nil* did **not** crash in these runs, but the storage was destroyed while its type still used it, and
  from the next collection `Vec3(1, 2, 3).x` was an error in every script of the game.

**What else crashed, found by looking for the same hole elsewhere:**
- the finalizer of the storage behind each of the five types (`Vec3`, `Color`, `Quat`, `Entity`, `Asset`);
- the function sol2 calls with each C++ exception, a bare address among the globals: a script could put another address there;
- `Entity.children = f` while a script still held the old `children`: sol2 frees what the old one uses;
- `Vec3.f = g` in a coroutine that ended: sol2 remembers the coroutine and uses it later;
- `Color[key] = 1` with a table that has an `__eq` which raises an error: that error leaves a function that may not throw.

**Two more, found by the review of the slice and run before their fix, on both players:**
- `self.entity.target = nil` in a coroutine that ended, where a script had added `target` to `Entity`: ordinary code. A write through a
  value does not pass where a write to the type does, and of a nil sol2 keeps only the coroutine. The two fields that catch every
  other write (`__newindex`, and `__sol.static_new_index` for the type itself) had the same hole.
- an `__index` on `_G` that raises an engine error, with sol2's exception function set to nil: sol2 looks that global up inside a C++
  `catch`, so exceptions nested in each other until the native stack ended (0xc00000fd), before Lua's own limit.

**How it is closed.** The finalizers ask Lua who called them (`engine_lua_finalizing`) and refuse a script. `Asset`'s leaves an empty
`Asset`, as the key of a weak table is seen once more after its finalizer. A storage stays until the Lua state closes, whatever a script
does to the global. The bare addresses in the types' tables are gone, so a script has none to put in the exception function's
place. A write to a type goes through the engine's own function, which keeps the old method, stores under the main thread and refuses
tables and engine values as keys; it also puts the engine's function in the place of sol2's for later writes to that field through a
value. `lua_getglobal`, which only C++ calls, reads without metamethods (the patched `lapi.c`).

**The tests notice each part** (each taken out once on the code as it was then, and put back; all 56 tests of `scripting_tests` run each time):

| Taken out | What failed |
|---|---|
| The refusal of a call by hand | `scripts_cannot_call_a_finalizer` crashes |
| The storages' new finalizer | that one and `scripts_cannot_take_sol2s_own_values_away` crash |
| `Asset`'s new finalizer | `scripts_cannot_call_a_finalizer` crashes, `a_finalized_asset_a_script_still_finds_is_an_empty_one` fails |
| The empty `Asset` left behind | `a_finalized_asset_a_script_still_finds_is_an_empty_one` fails |
| The storage waiting for the state to close | `scripts_cannot_take_sol2s_own_values_away` crashes |
| Its metatable set again, so that it is asked again | the same (only after the test was made stricter) |
| The addresses taken out of the tables | the same test fails |
| The old method kept | `a_type_can_be_written_to_in_any_way` crashes |
| Only the engine's own kept, not a script's | the same test fails |
| The main thread in place of the writer's coroutine | the same test crashes |
| The refused keys | the same test crashes |
| The main thread for a write through a value | the same test crashes |
| That for `__newindex` | the same test crashes |
| That for a type's own `__sol.static_new_index` | the same test crashes |
| The raw `lua_getglobal` | `an_index_on_the_globals_is_not_called_for_an_engine_error` crashes |

The last four were taken out after the review, on the final code, and only the two tests they name were run.

**A fault of the slice's own, found and fixed before its end.** The first version kept everything written over, also a script's own values. A script that
wrote `Vec3.f` 2,000,000 times a tick filled the memory and ended the program (0xc0000409). Now only the engine's own methods are kept, a
number that cannot grow. The same script then peaks at 657 MB in 13 ticks, as before the slice.

**Cost.** Lua's heap is the same to the byte at the start and after a collection (116,924 and 113,022), and so are all counts. Times are within the
spread, or near it: Mover 1.411 ms a tick before and 1.415 after, reads +0.6 %, stores +3.3 % (load 6 to 7 %). **A write to a type itself costs more:** at
2,000,000 a tick, 1,182 ms before and 1,322 after (+11.8 %, medians of 5 runs each, load 6 to 11 %), so about 0.07 µs a write.

**Left as it was,** the same before and after:
- sol2 copies a field's name at each write to a type, outside the limit on scripts' memory (the 657 MB above).
- `require` in a coroutine, of a module that fails or yields, runs on the main thread: the coroutine's `pcall` does not catch it and the
  module's own message is lost. An error, not a crash.
- Running out of memory inside sol2's functions was tried with three scripts only.
- Nothing ran on a device; the Android build has no warnings.
