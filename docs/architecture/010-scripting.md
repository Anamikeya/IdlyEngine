# Scripting (Milestone 6)

Lua scripts for game behavior: how they are run, where Lua stops, and what keeps a run the same every time. The decisions
are in `../MILESTONE_6_PLAN.md` (D1 to D11); results are in `../MILESTONE_6_REPORT.md`; what script authors need is in
`../SCRIPTING.md`.

```text
Engine/Scripting
  engine::scripting      ScriptRuntime     one Lua state: sandbox, budgets, script classes, instances, hot reload
                         script_types.h    Value (7 types), PropertyDecl, ScriptInfo, ScriptError, ScriptLoader
                         script_loader.h   package_loader: "/Game/Scripts/Gate" through the VirtualFileSystem
                         scene_values.h    ScriptValue (scene) <-> Value (runtime)
                         script_host.h     ScriptHost: what scripts can do, as plain types; no Lua
  engine::script_check   lua_syntax.h      Lua text -> a syntax tree, for the script checker (Milestone 13); no Lua, no
                                           engine; only its tests link it yet, and the player must not
                         api_model.h       docs/lua/engine.lua, put into the library by the build, as types
                         script_check.h    check_script: a script's text -> findings
  engine::script_world   ScriptWorld : ScriptHost, over a play session's Scene, CommandBus, ScenePhysics and Game
Engine/Scene             ScriptComponent (the script and the values that differ from its defaults), format 8
Engine/Editor            EditorSession: play() makes the ScriptWorld, tick() calls it, Stop throws it away;
                         Details (inspect_script), the Script Editor (ImGuiColorTextEdit), reload of changed files
```

## Where Lua is

Lua 5.4.9 and sol2 3.5.0 are compiled into `script_runtime.cpp` and nowhere else; no public header includes a Lua or sol2
header, so sol2's templates are compiled once. Lua is compiled as C++ (`/TP`), so a Lua error is a C++ exception that runs
destructors as it unwinds, instead of a `longjmp` over them. `cmake/thirdparty/engine_lua_user.h` fixes the string hash
seed through `LUA_USER_H` (see Determinism).

The runtime does not know the scene. It binds `ScriptHost`, an abstract interface of plain types (`EntityId`, `Vector3`,
`Quaternion`, `RayHit`), as the methods of `Entity` and the `engine`, `engine.input`, `engine.game` and `log` tables. A
host call that cannot be carried out throws, and the script sees a Lua error at its line. `ScriptWorld` is the host for a
play session; tests give the runtime other hosts, and the standalone player of Milestone 7 can use `ScriptWorld` as the
editor does, since nothing in it depends on the editor.

## A script is a class

A script's top level runs once, with its own globals (a table whose metatable falls back to the shared libraries, set as
the chunk's `_ENV`), and must return a table: the class. Its `properties` table maps names to defaults of seven types
(number, boolean, text, `Vec3`, `Color`, `Entity()`, `Asset(...)`), at most 64. Callbacks are found by name when the class
is loaded, so an instance whose script has no `tick` costs a lookup, not a call.

An instance is a table, `self`: each property's value (the scene's override when its type matches, the default
otherwise) and `self.entity`, with a metatable whose `__index` is the class. Instances are kept by entity ID and called
in ID order; one attached during a call (a spawned copy) waits for the next.

**Details reads a script without a game:** `inspect_script` runs its top level in a throwaway runtime with 32 MB and a
million instructions, and `order_by_source` lists the properties in the order the text first assigns them, as Lua
tables keep none.

## The tick

The session's fixed tick, 60 a second, with scripts at two points after the game's own:

```text
Game::pre_physics()
ScriptWorld::pre_physics()    start() on instances that have not started, then tick(dt); apply()
ScenePhysics::fixed_update()  the step
animation, Game::hear(), ragdoll poses
Game::post_physics()          the game's rules, damage, deaths
ScriptWorld::post_physics()   on_hit, on_trigger_enter/_exit (both entities), on_damage, on_death, on_clip_event,
                              on_interact and on_object_state (Milestone 14), then late_tick(dt); apply()
the session carries out what scripts asked of clips, ragdolls and effects
```

**Writes go through the command bus, once a phase.** A script's change to a transform, or a destroy, goes into an
overlay (`moved_`, `destroyed_`) that every read sees at once, and `apply()` sends it as `SetTransform` and
`DeleteEntity` commands at the end of the phase: the moves first, then the removals, each in transactions of the bus's
maximum size. So physics sees what the ticks
before it moved, the next frame draws it, and Stop throws it away with the session's copy of the scene, as it does the
game's changes. `spawn` applies first, so the copy is of the entity as scripts see it, then duplicates the subtree to the
root and attaches its scripts for the next tick.

**Events go to both entities,** each as `other` to the other, and not at all when the game removed one of them in the same
tick, as the game's own sensors ignore them. Damage and deaths are the game's, from the tick's `post_physics`.

**Entity handles** hold an ID and check it on every use: a destroyed entity is an error at the line that used it, never a
dangling pointer.

## The sandbox and budgets

- **Libraries:** the base functions without `dofile`, `loadfile` or `warn`; `load` takes text only; `math`, `string`
  (without `dump`), `table`, `utf8` and `coroutine`; `collectgarbage` with `count`, `collect` and `step` only. No `io`,
  `os`, `debug` or `package`. `require` loads through the host's loader, once per canonical name, and reports missing
  modules and cycles.
- **Instructions:** a count hook every 1,000 instructions stops a call past 10 million (about 40 ms of a plain loop here).
  `pcall`, `xpcall`, `coroutine.resume`, `coroutine.close` and `load` pass that error on while the call is over budget,
  so a script cannot catch it and carry on.
- **Code Lua runs with hooks off** (Milestone 13, slice gc; `docs/evidence/m13-gc`). A loop there was never stopped and
  hung the engine. Three ways were found, and are closed:
  - *Finalizers.* Scripts cannot set `__gc`. `setmetatable` is the engine's own C function, with the base library's checks,
    and refuses a metatable that has one. The metatables the engine puts on objects itself (sol2's types, the string
    metatable, the one a script's instances share) are locked with `engine_lua_lock_gc`: a spare bit in the table's flags,
    which the patched `lvm.c` and `lapi.c` look at, so every write of that one field is refused, raw or not. A wrapper or
    `__newindex` could not do it: `Asset`'s metatable has a real `__gc`, and Lua writes an existing field without asking.
    `lock_finalizers()` locks what exists when the runtime is set up; a metatable C++ makes later, and scripts can reach,
    needs its own call. A `__gc` added to a metatable already in use is let be, since Lua never calls it.
    The engine's own finalizers are plain C functions that ask first whether the collector called them
    (`engine_lua_finalizing`: the mark `lgc.c` puts on the caller) and refuse a script, which crashed the game by calling
    sol2's by hand. `Asset`'s leaves an empty `Asset` behind, since a weak table's key outlives its finalizer by a cycle.
  - *`__close` in a coroutine the budget stopped.* The error left the coroutine's hooks off while it was closed; the
    patched `lstate.c` turns them on again.
  - *A message handler given to `xpcall`.* The budget's error is raised inside the hook, and Lua called the handler there.
    `engine_lua_raise` now calls only the engine's own handler, which is C; a script's handler is called for ordinary
    errors alone.
- **sol2's internals** (Milestone 13, slice crash; `docs/evidence/m13-gc`). Scripts reach sol2's types, so what they can do to
  them must not crash:
  - *Its names among the globals.* Scripts have the globals as `_G` and may set any to nil. The storage behind each type is
    held only there, while the type's functions use it through bare pointers, so its finalizer puts itself off until the
    state closes. The function sol2 calls with every C++ exception is there too, a bare address: a script can write that
    global, but finds no other address to put there, since `guard_type()` takes those sol2 leaves in a type's tables.
    sol2 looks that global up inside a C++ `catch` block, where an `__index` on `_G` must not run (exceptions inside exceptions
    end the native stack before Lua's own limit), so the patched `lapi.c` makes `lua_getglobal` a raw read. Only C++ calls it.
    C++ that reads a global after the runtime is made (`lua["name"]`, a `sol::protected_function` without a handler of its
    own) still finds the value a script left there.
  - *Writes to a type* (`Vec3.sum = f`) go through `set_type_field()`. It keeps an engine method that is written over, which
    functions taken from the type still use, stores the value under the main thread and not a coroutine that may end first,
    makes later writes to that field through a value (`Vec3().sum = nil`) do so too (`assign_type_field()`; sol2 has a second
    path for those),
    and refuses keys that can have an `__eq`, whose error would leave a `noexcept` function and end the program.
  - A type bound later needs `guard_type<T>()`, and one that owns something a finalizer of its own like `finalize_asset`.
    `scripts_cannot_call_a_finalizer` walks everything a script reaches and fails for a finalizer that lets it.
- **Work outside the instructions** (Milestone 12, fix F2): the hook sees Lua instructions only, so the configure step
  builds patched copies of `lstrlib.c`, `ltablib.c`, `lutf8lib.c`, `lstring.c`, `lvm.c`, `ldo.c`, `ltm.c` and `lzio.c`
  (`cmake/thirdparty/lua_budget`; the Lua sources stay untouched; `lapi.c` and `lstate.c` are patched for the item above). Each place where a script decides how much work is
  done calls `engine_lua_charge` with that work in about Lua instructions: the C library's loops (pattern matching,
  plain `find`, `string.rep`, `upper`, `lower`, `reverse`, `pack`, the table functions, `utf8.len` and `offset`), every
  long string made (so every copy: `..`, `sub`, `tostring`, any library result), `<` and `<=` on strings, results and
  `...` of more than 64 values, and the text the parser reads. Comparing two long strings for equality has no
  `lua_State` (a table lookup does it), so it is charged later through `engine_lua_later`: the runtime keeps it and sets
  the main thread's hook to the next instruction (in a coroutine it waits for the coroutine's next hook). The host
  charges `print` and `collectgarbage` itself. The runtime adds all of it to the same counts, only inside a call and only
  for states that carry its hook, and raises the same error with `engine_lua_raise` (as `luaG_runerror` does, so it is
  safe inside an instruction; the location comes from the message handler). Patching was chosen over wrapping the
  functions in Lua because a wrapper cannot see inside one C call: `string.find` with a backtracking pattern is one call,
  and neither can it see inside one instruction (`a < b` on two 8 MB strings). Not charged: the engine's own bindings,
  and the incremental collector, whose work follows allocation.
- **Per tick** (fix F2): `ScriptRuntime::begin_tick()` (every `ScriptWorld::pre_physics`, and before `on_stop`)
  starts a second count over every call until the next one, 20 million instructions by default. The call that crosses it
  is stopped like a runaway one, but its instance stays enabled (it only crossed the line) and the error names the
  instance that ran most that tick. Later calls in that tick are skipped, not failed. `ScriptWorld` keeps a skipped
  `start` and skipped event callbacks (hits, triggers, damage, death, clip events; at most 4,096) for the next tick, and
  an instance with events waiting outlives its entity until they are delivered. `ScriptRuntime::call(callback)` (on
  every instance: `tick`, `late_tick`) runs the instances a spent tick skipped, and the one it stopped, first, longest
  waiting first, so under a steady overload every instance takes its turn; with nothing skipped the order is the entity
  order. A script's top level (`build_class`) is spared the tick's budget, so loading and hot reload work after a tick
  ran over. Instruction counts, not time, so runs stay deterministic; for the same reason `table.sort` takes a fixed
  pivot (`l_randomizePivot` in `engine_lua_user.h`), where Lua would mix in `clock()` and `time()`. A call inside
  another (a script's top level run by a spawn) adds its count to the outer call's.
- **Memory:** the state's allocator refuses to hold more than 256 MB; Lua collects and retries before it fails.
- **Errors:** a message handler records the first Lua frame's script and line and a traceback before the stack unwinds.
  The failing instance is disabled (unless the tick's budget alone stopped it); the others and the game go on. The editor shows it as a toast and a Message Log entry
  whose link opens the Script Editor at the line.

## Determinism

A run repeats exactly, which the equivalence tests rely on. No clock, frame time or render state reaches a script; `dt`
is the fixed step. `math.random` is seeded by the host (the same seed every Play), and `math.randomseed` needs a number.
Lua seeds its string hash from the time and addresses unless told not to, which would change the order of `pairs` between
runs: the fixed seed keeps it. Instances run in ID order, and scripts run at fixed points of the fixed tick.

## Scenes and assets

`.lua` files are `AssetType::Script` assets, catalogued and copied as text. An entity's `ScriptComponent` names one and
keeps only the values that differ from its defaults, each with its type, so a changed default reaches every entity that
kept it. Scene format 8 stores it as `SCRIPT <entity> <script> <count> [<name> <type> <value>]...`; formats 1 to 7 still
load (`006-scene-format.md`). An entity value is a stable ID, pointed at the copy when its target is duplicated or pasted
with it. An asset value is an ID and a path in the scene and a package name in the script; the host says how to go from
one to the other (`AssetNamer`). A value the script no longer declares is kept, dimmed in Details with Remove.

## Editing and hot reload

The Script Editor is goossens' ImGuiColorTextEdit in a docked tab beside the Asset Browser. Typed text is compiled 0.4 s
after typing stops, with the `require`s it names read from disk, and its error is marked at its line before anything is
saved. While Play runs, the session looks at the loaded scripts' files twice a second, so a save from any editor is seen.
`ScriptRuntime::reload` runs the script's top level again; if it returns a class, that class replaces the old one under
every instance, each keeping its `self` and gaining the defaults of new properties. A failure keeps the last good class. A
changed module is dropped from the `require` cache and every script is reloaded, so each requires the new one.

## The C++ behaviors

The 17 C++ behaviors stay, and scripts and behaviors can be on the same entity. The sample's `Mover`, `Pickup` and
`BonusZone` scripts are those behaviors written step for step: the same `std::hypot` for a vector's length (which
`Vec3:length` is), `fmod` along the path and whole numbers toward zero. Played side by side with the C++ versions, every
transform and the HUD agree to the bit after every tick (`Tests/Gameplay/scripted_behavior_tests.cpp`). The one
difference left is the order within a tick: a C++ behavior acts during the game's `post_physics`, before it decides that
time has run out, and a script after it.

## Performance

Measured in slice 6 (the report has the numbers). A tick of a scripted entity costs what its script does: the call
(0.3 µs), the values it makes and the engine calls it makes (0.1 to 0.5 µs each through sol2, with all its safety checks
on), and its moves at the end of the phase. Three things cost more than that, in proportion to the scene rather than to
what the scripts did, until slice 6 removed them:

- **The command bus** copied, validated and committed the whole scene for every transaction, and physics, gameplay and
  scripts each send at least one a tick. A batch that only renames, moves or sets components now runs in place (see
  `001-core-milestone.md`), so a tick's moves cost what was moved.
- **Physics** copied the whole scene every tick to find what has a body. It now mirrors components only when
  `Scene::structure_revision()` has moved, which moves alone never do.
- **sol2 gives every type a finalizer.** Lua keeps each object with one on a list it walks every cycle and frees it only
  in the next, so the thousands of `Vec3`s a tick of movers makes came in pauses of 36 to 51 ms. `Vec3`, `Color`, `Quat`
  and `Entity` own nothing and have none (`without_finalizer`); `Asset`, which holds a name, keeps its own.

Scripts read a transform or a parent from the scene without copying the entity, and send their moves in transactions of
their own, apart from removals, so they take the bus's path for moves.

**Vec3's operators** (`+`, `-`, `*`, `/`, unary `-`, `==`) are what scripts use most, and sol2's checks and overload
resolution made each cost 0.25 to 0.35 µs. They are plain Lua C functions now (`quick_vector_operators`), with Vec3's
metatable and sol2's own function as upvalues: two Vec3 values, or a value and a number, are computed there with the same
arithmetic, and anything else goes to sol2's function, so other operands work or fail as they did. sol2's safety checks
stay on everywhere else; turned off they would have saved another fifth, but they are what turns a wrong argument from a
script into a Lua error instead of a crash.

`Tests/Performance/script_benchmark.cpp` times this without a window; `Tests/Performance/milestone6_performance.ps1` in the
Release editor, where the perf log keeps scripts apart from gameplay.

## What each script costs (Milestone 13)

`ScriptRuntime::record(true)` (or `ScriptWorld::Setup::record`, from the loading on) adds up what every call costs, and
`costs()` reports it: by script and callback, by living instance, and for the last 300 ticks (`script_profile.h`, which
says what each number means; `src/script_recorder.h` does the adding).

- **Who records:** the editor in every Play and Simulate, so the answer is there when someone asks, but in a timed run
  (`--perf-run`) only with `--perf-scripts`, whose times are compared with older ones; the player only with `--perf-log`; the
  phone and the headless player never. `PlaySessionOptions::record_scripts` says so to the run, and a scene a script loads
  records as the one before did, from the start again.
- **Who reads:** `EditorSession::script_report()`, which keeps the last run's numbers after Stop until the next Play; the
  MCP tool `script_profile` (`docs/MCP.md`, "What scripts cost"); the perf log's `script_cost` lines (`docs/PLAYER.md`).

- **Instructions are exact**, where the budget counts in thousands. Lua counts down to its hook every instruction;
  `engine_lua_counted` (`cmake/thirdparty/lua_budget`) reads how far it is, and `restart_hook` keeps what each
  `lua_sethook` would throw away. The budget's own count is not touched, so a call is stopped where it always was. A
  coroutine counts down for itself, so scripts that use one are marked `about`.
- **The budget's count can be far lower.** Without coroutines and long-string lookups the two stay within a thousand.
  But looking up a long string in a table (`t[b]`, tens of thousands of bytes) is charged later, by setting the hook
  to come at once, and the budget has always lost the up to 999 instructions counted before that, each time. A script
  that does it in a loop runs more than its limit says: 12.0 million in one call under the limit of 10 million, when
  measured. So `budget_used` beside the rows of such a script does not match them; the rows are right. Older than the
  recorder, and left as it was.
- **Own and total.** A spawn applies waiting moves and may load a script inside the script that asked. That is in the
  caller's `total` and not in its `own`; applying and loading have rows of their own, so the `own` numbers and the
  unexplained rest add up to the scripts' time in the ticks, as long as no script was reloaded. Loading at the start or
  for a reload and `on_stop` are outside the ticks. Fetching a script's text for a spawn is in the spawning call's `own`.
- **Calls, instructions and library work repeat**, run after run. Time and bytes do not. One exception: the library work of
  `collectgarbage` is charged by the memory in use, which reading a script's values from outside changes.
- **A script that calls another's function** (`Entity.script`) pays for it itself: no engine code runs in between.
- **The recorder never touches the Lua state**, has no binding, and nothing reads it to decide anything. A removed
  instance's numbers are folded into its script's, and past 10,000 living instances new ones share one row, so it does not
  grow with the length of a game (its cost stays in that row, also over a reload).
- **A hot reload starts that script's numbers again**, and `ScriptProfile::ticks` and `tick_time` with them: the ticks since,
  and the time of all scripts in those. A share is `in_ticks().own.time` of that `tick_time`, not of the whole run's.
- **Cost:** 64 ns a call while recording in `script_benchmark --record` with an empty script and 79 with the Mover script (medians of
  100 rounds on a quiet PC, slice 2c; shorter series had said 68 to 135 for Mover), and 120 to 145 in the editor on the Mover scene, with much spread (Ryzen 7 5800X,
  `docs/evidence/m13-profile`). About 20
  of it is the one read of the clock; the rest was not measured apart; on scripts that touch much memory it is more,
  as the recorder's rows then have to come back into the cache (reasoned). In `tick` and `late_tick` a call begins
  where the one before ended, which saves one read; the step from one instance to the next is then in the call's time.

## Stopping in a script (Milestone 13, part 3)

The runtime's half first (slices 3a and 3b), then the editor's (3c to 3e).

- **Two halves.** `engine_scripting`, which the player links, has a pointer to a `DebugHook` that is null
  (`script_debug_hook.h`), `watch()` and `abort_calls()`. `ScriptDebugger` (`script_debugger.h`), with the breakpoints, the
  steps and the stop, is `engine_script_debug`, a library of its own. `script_debug_tests` looks for it in the player's file.
- **One hook.** `count_instructions` stays the only hook function. Line events are added only while there is a breakpoint, a
  step or a break asked for, and call events only during a step over or out. They charge nothing. `arm_hook()` adds and drops
  them through `engine_lua_set_events` (`cmake/thirdparty/lua_budget`), which keeps Lua's countdown where it was; plain
  `lua_sethook` would forget up to 999 instructions each time, and a budget would end somewhere else.
- **A stop** is a call of the function the debugger was made with, from inside the hook or, for an uncaught error, from the message
  handler before the stack unwinds. When it returns the script goes on. While it runs, `running` is cleared, so another
  script compiled on this thread is not charged to the stopped one. Nothing is made in the scripts' Lua state for it.
- **Where not:** a script's top level, `on_stop`, coroutines (one made while armed copies the events and drops them at its
  first), the sandbox's own `pcall`, and inside a C++ `catch` block.
- **Steps** compare places in Lua's stack (`engine_lua_frame`): over stops in the same function or above it, out above it. A call
  event at that place or above means the function is gone, so `f() g()` and `return g()` do not stop in `g`. At the end of a
  callback, and after an error, a step goes on to the next line of any script.
- **Aborting** (Stop at a breakpoint): the hook raises at every look, `over_budget()` is true so that `pcall`, `xpcall` and
  `coroutine.resume` pass the error on, and every later call is skipped. No error is reported and no instance is switched off.
  `ScriptWorld::stop()` clears it, so `on_stop` runs on every instance. Nothing else may follow an abort: it lasts into later
  ticks, and an entity whose `start` or event came meanwhile never gets it.
- **One debugger a runtime.** Attaching a second tells the first that the runtime is gone for it.
- **Same run with stops as without**, but for two kinds of script, once lines are looked at. One that overflows Lua's stack: each look needs 20
  free places of the stack, so "stack overflow" comes some calls earlier and names a line of the called function, not the call
  (measured; `a_stack_overflow_comes_earlier_when_armed` holds the difference). So look at an endless recursion with break on
  error, which looks at no line. And one that asks for the memory in use (`collectgarbage`) or has weak tables: the stack can
  grow earlier, which moves a collection (reasoned).
- **The editor stops on a stack of its own** (slice 3c). While the debugger is armed a tick runs on a Windows fiber (`TickFiber.hpp`,
  editor only) with its caller's floating-point mode; at a stop the thread goes back to the editor's stack, which draws and answers
  as ever, and everything that would change the run is refused (`EditorSession::not_stopped`).
- **Breakpoints have an owner** (3d), the person or an agent: a list each for every script, one stop for both. The session keeps the lines as they were
  given and places them by the text that runs.
- **What the panel shows is `ScriptDebugView`** (3e), which needs no window. It reads the stop again only when there is another, or when something is opened. It
  also moves the person's breakpoints with their lines when a text changes: by comparing the two texts line by line, not by watching what is
  typed, so a change by another program counts too. The session calls it before it
  places breakpoints by a new text (`on_script_texts_changed`), so no tick runs that text with the breakpoints at the old lines. An agent's stay where it put them, as it can count lines itself. `RememberedBreakpoints` keeps the person's in their settings folder.
- **The debugger's keys** are a context of their own, asked before the viewport's when the Script Editor or the Script Debugger has the keyboard (`context_stack`).

## The checker

`check_script` (Milestone 13, slice 2b; what it finds is in `../SCRIPTING.md`) is built to say nothing where it is not sure. That is a design and not a proof: a review of the first version found
seven kinds of correct script with a false finding, now in `script_check_tests`.

- **One source for the API.** It knows the engine only from `docs/lua/engine.lua`, whose bytes the build puts into the
  library (`cmake/scripts/embed_text.cmake`). `script_stub_tests` calls every function with every kind of value for each
  parameter, reads and writes every field and tries every operator against the live bindings, so a type in the file that is not
  what the binding does fails there. The names of Lua's own libraries are a table in `api_model.cpp`, compared with the sandbox by the same tests.
- **Types do not follow the program's flow.** A variable has one type: the join of everything written to it, solved by
  passes until nothing changes (10 at most; else all are unknown). Two different types make it unknown, and unknown
  gives no finding. That loses findings (a variable used for two things) and needs no reasoning about branches.
  A field of `self` may in addition always be nil: it can be read before it is set.
- **What makes a name uncertain is collected first**, over the whole file: an API table or `self` that goes where it cannot be followed,
  a name that is tested, also through another variable, a write through a key that is worked out, a class whose objects the script makes itself. Solving and collecting repeat until nothing is new, and only then
  a last walk reports. The same walk does both, so a rule cannot look at a place the other did not.
- **What the bindings let pass.** Every required argument of a wrong type, and every missing one, is refused. sol2 ignores
  arguments after the last one of a plain function (a type's constructors refuse them), and an optional argument of a wrong
  type (`add_score(5, 5)`) counts as not given. Both stay as they are, since games run with them; the checker reports both.
- **It ends, whatever the text:** the parser limits size and depth, passes and rounds are limited, and so is the search for
  names to suggest. The same text always gives the same findings: no clock and no order of a hash table decides.
- **Where it runs** (slice 2c). `EditorSession` asks it, so the Script Editor, MCP and the tests see one answer, and so does `plan_cook`;
  the player links neither. The names of a project come from `engine::package::script_names` for both, looked up as the
  runtime looks them up, and the lists of names to suggest from are made only when a name is missing. Its findings are
  kept apart from Lua's errors all the way: `ok`, a save, Play and a package go by Lua alone. MCP, Play and Package Project check afresh each time. The
  Script Editor keeps its findings, with a note of what of the project they went by (`FindingsAsked`: the catalogue's scan count, the time of `Game.project`, each scene the
  text names), and asks once a second whether that still holds (`script_findings_stale`).

## Not built

Node graphs (Blueprints), construction scripts that run while editing, networked
scripts and scripted editor tools (D11). One Lua state runs every script of a session on the main thread.
