/*
** GameEngine patch (cmake/thirdparty/lua_budget): lets the host charge work Lua does outside its own instructions
** against the budget it keeps for Lua instructions.
**
** Lua's count hook sees only Lua instructions, so a call into the C library (string.find with a pathological
** pattern, string.rep of an empty string a billion billion times, table.insert on a table whose __len lies) ran for
** as long as it liked, and so could one instruction that compares or copies a long string. The copies of Lua's sources
** the engine builds (made at configure time; the Lua sources stay untouched) call engine_lua_charge_work where a script
** decides how much work is done, with that work in about Lua instructions. The host installs engine_lua_charge and
** engine_lua_later once; engine_lua_charge may raise a Lua error (with engine_lua_raise) to stop the call. With no host
** installed, or for a state the host does not budget, nothing happens.
**
** It also closes the three ways known in which Lua code could run with the hook off, outside any budget (Milestone 13,
** slice gc): a finalizer a script puts into one of the engine's metatables (engine_lua_lock_gc below), the __close
** functions of a coroutine the budget stopped (lstate.c), and a script's xpcall message handler, called for the budget's
** own error (engine_lua_raise).
**
** Lua is compiled as C++ here (cmake/GameEngineDependencies.cmake), as is everything that includes this header.
*/
#ifndef engine_lua_budget_h
#define engine_lua_budget_h

#include <stddef.h>

#include "lua.h"

typedef void (*engine_lua_charge_fn) (lua_State *L, size_t work);
typedef void (*engine_lua_later_fn) (size_t work);

/* Null until the host installs its functions. engine_lua_later takes work done where there is no lua_State (a table
** lookup comparing long strings); the host charges it at the next charge or hook of the call that runs. */
extern engine_lua_charge_fn engine_lua_charge;
extern engine_lua_later_fn engine_lua_later;

/* Charges `count` times `weight`, saturating, so a count of 2^63 is never charged as a small number. */
inline void engine_lua_charge_work (lua_State *L, size_t count, size_t weight) {
  if (engine_lua_charge == NULL || count == 0 || weight == 0) return;
  engine_lua_charge(L, count > (size_t)-1 / weight ? (size_t)-1 : count * weight);
}

/* Work to charge at the next chance. */
inline void engine_lua_charge_later (size_t work) {
  if (engine_lua_later != NULL && work != 0) engine_lua_later(work);
}

/* Charges what engine_lua_charge_later left, now. */
inline void engine_lua_flush (lua_State *L) {
  if (engine_lua_charge != NULL) engine_lua_charge(L, 0);
}

/* Raises `message` as a Lua error from anywhere Lua itself may raise one (inside a library function, an instruction or
** a hook), without location: the host's message handler finds the script's line. Sets *raising while it makes the
** message, so the host can tell a charge made for the message itself, and clears it before raising.
** The message handler in force is called only if it is `handler`, the host's own C function. Any other is a script's
** (xpcall): the count hook raises from inside itself, where hooks are off, and a loop in that handler would never be
** stopped. */
void engine_lua_raise (lua_State *L, const char *message, int *raising, lua_CFunction handler);

/* The Lua instructions `L` has counted since its count hook last fired or was last set (lua_sethook starts the count
** again): what the count hook will only report once its whole interval is over. Reading it changes nothing. Added to
** the intervals that did end, and to what each lua_sethook threw away, it gives the instructions a state ran, exactly
** (Milestone 13, slice 1a). `L` alone: a coroutine counts for itself. */
int engine_lua_counted (const lua_State *L);

/* Sets which events `L`'s hook comes for (LUA_MASK...), as lua_sethook does, but the count goes on where it was. With
** lua_sethook every change would forget up to an interval of instructions, and a budget could end somewhere else
** (Milestone 13, slice 3a). `L` alone, with the hook it has. */
void engine_lua_set_events (lua_State *L, int mask);

/* Which function of `L`'s stack runs, from inside a hook: a place in the stack, the same for as long as the function runs
** and greater for whatever it calls. Another function may have it once this one is gone. */
ptrdiff_t engine_lua_frame (const lua_State *L);

/* For reading a stopped script's values (Milestone 13, slice 3b). Runs `look` with `data`, not as a Lua function, as a call may take
** memory for itself. It may use `room` places of the stack, which must be free: the stack is not grown. Nothing it raises gets out, neither a Lua
** error nor a C++ exception, no message handler is called, and what it left on the stack is taken off. `look` may only read, raw. As a second guard
** the collector does not run meanwhile, and its debt is put back. Returns whether `look` ran to its end. */
int engine_lua_look (lua_State *L, int room, void (*look) (lua_State *L, void *data), void *data);

/* Makes `at`, a function of `L`'s stack, the one that called it; 0 when none did. lua_getstack counts from the top each time. */
int engine_lua_caller (const lua_State *L, lua_Debug *at);

/* Calls `visit` for every instruction a line hook can come for, of the Lua function at `index` and the functions written in it: with
** its line, how many functions deep it is (0: the one at `index`), and whether it is in a function written straight into a table's field
** named `field`. (Not seen for one whose function has over 255 constants before that name.) lua_getinfo's "L" makes a table, and needs each function to exist. */
void engine_lua_lines (lua_State *L, int index, const char *field, void (*visit) (void *data, int line, int depth, int in_field), void *data);

/* Where `L`'s garbage collector stands, to check that something did not move it. */
typedef struct engine_lua_collector_state {
  ptrdiff_t debt;  /* it takes its next step when this is over 0 */
  size_t bytes;  /* in use */
  int phase;
  int finalizers;  /* objects whose __gc waits to run */
} engine_lua_collector_state;
engine_lua_collector_state engine_lua_collector (const lua_State *L);

/* What a script is told when it sets a finalizer, here or by the host's own setmetatable. */
#define ENGINE_LUA_NO_GC "scripts cannot set __gc: Lua runs a finalizer outside the instruction budget, so a loop in it " \
  "would never be stopped"

/* Locks the "__gc" of the table at `index`, as it is or absent, for the life of the table: every later write of that
** field, from Lua or C, raw or not, raises ENGINE_LUA_NO_GC. Its other fields stay as writable as they were. For
** metatables the engine puts on values itself, which scripts can reach with getmetatable. */
void engine_lua_lock_gc (lua_State *L, int index);

/* For a finalizer in C: who called the function that runs. A script (or anyone but Lua), the collector, or lua_close. */
#define ENGINE_LUA_BY_HAND 0
#define ENGINE_LUA_COLLECTING 1
#define ENGINE_LUA_CLOSING 2
int engine_lua_finalizing (const lua_State *L);

/* For the patched sources: the lock, a bit of Table's flags Lua 5.4 leaves alone (0 to 5 cache absent metamethods, 7 is
** the array size's), and the check of a write into a locked table. `key` is a TValue. */
#define ENGINE_LUA_GC_LOCK (1u << 6)
#define engine_lua_locked(t) ((t)->flags & ENGINE_LUA_GC_LOCK)
void engine_lua_check_locked (lua_State *L, const void *key);

#endif
