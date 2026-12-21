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
** message, so the host can tell a charge made for the message itself, and clears it before raising. */
void engine_lua_raise (lua_State *L, const char *message, int *raising);

#endif
