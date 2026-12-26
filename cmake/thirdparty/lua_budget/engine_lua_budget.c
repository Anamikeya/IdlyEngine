/*
** GameEngine patch (cmake/thirdparty/lua_budget): the definitions behind engine_lua_budget.h.
*/
#include <string.h>

#include "engine_lua_budget.h"

#include "ldebug.h"
#include "ldo.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"
#include "ltm.h"

/* The lock must stay clear of the bits Lua uses: invalidateTMcache clears maskflags, setrealasize BITRAS. */
static_assert((ENGINE_LUA_GC_LOCK & (maskflags | BITRAS)) == 0, "Lua uses the bit of engine_lua_lock_gc");

engine_lua_charge_fn engine_lua_charge = NULL;
engine_lua_later_fn engine_lua_later = NULL;

/* As luaG_runerror, which may be raised from the same places: the message takes one slot of EXTRA_STACK. */
void engine_lua_raise (lua_State *L, const char *message, int *raising, lua_CFunction handler) {
  TString *text;
  *raising = 1;
  text = luaS_newlstr(L, message, strlen(message));
  setsvalue2s(L, L->top.p, text);
  L->top.p++;
  *raising = 0;
  if (L->errfunc != 0) {
    const TValue *errfunc = s2v(restorestack(L, L->errfunc));
    if (ttislcf(errfunc) && fvalue(errfunc) == handler) luaG_errormsg(L);  /* calls it, and throws */
  }
  luaD_throw(L, LUA_ERRRUN);  /* a script's handler (xpcall) is not called: the hook may be off here */
}

int engine_lua_counted (const lua_State *L) {
  return L->basehookcount - L->hookcount;
}

void engine_lua_set_events (lua_State *L, int mask) {
  int left = L->hookcount;
  lua_sethook(L, L->hook, mask, L->basehookcount);  /* also makes the functions that run look at their hooks */
  L->hookcount = left;
}

ptrdiff_t engine_lua_frame (const lua_State *L) {
  return L->ci->func.p - L->stack.p;
}

void engine_lua_lock_gc (lua_State *L, int index) {
  if (lua_type(L, index) != LUA_TTABLE) return;
  /* lua_topointer gives a table's own address; the state owns it, so writing its flags is ours to do. */
  ((Table *)lua_topointer(L, index))->flags |= ENGINE_LUA_GC_LOCK;
}

int engine_lua_finalizing (const lua_State *L) {
  if (!(L->ci->previous->callstatus & CIST_FIN)) return ENGINE_LUA_BY_HAND;  /* lgc.c marks the caller for that one call */
  return (G(L)->gcstp & GCSTPCLS) ? ENGINE_LUA_CLOSING : ENGINE_LUA_COLLECTING;
}

void engine_lua_check_locked (lua_State *L, const void *key) {
  const TValue *k = (const TValue *)key;
  if (ttisshrstring(k) && eqshrstr(tsvalue(k), G(L)->tmname[TM_GC])) luaG_runerror(L, "%s", ENGINE_LUA_NO_GC);
}
