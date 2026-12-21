/*
** GameEngine patch (cmake/thirdparty/lua_budget): the definitions behind engine_lua_budget.h.
*/
#include <string.h>

#include "engine_lua_budget.h"

#include "ldebug.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"

engine_lua_charge_fn engine_lua_charge = NULL;
engine_lua_later_fn engine_lua_later = NULL;

/* As luaG_runerror, which may be raised from the same places: the message takes one slot of EXTRA_STACK. */
void engine_lua_raise (lua_State *L, const char *message, int *raising) {
  TString *text;
  *raising = 1;
  text = luaS_newlstr(L, message, strlen(message));
  setsvalue2s(L, L->top.p, text);
  L->top.p++;
  *raising = 0;
  luaG_errormsg(L);
}
