/*
** GameEngine patch (cmake/thirdparty/lua_budget): the definitions behind engine_lua_budget.h.
*/
#include <string.h>

#include "engine_lua_budget.h"

#include "ldebug.h"
#include "ldo.h"
#include "lgc.h"
#include "lobject.h"
#include "lopcodes.h"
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

struct engine_look {
  void (*look) (lua_State *L, void *data);
  void *data;
};

static void run_look (lua_State *L, void *ud) {
  struct engine_look *what = (struct engine_look *)ud;
  what->look(L, what->data);
}

int engine_lua_look (lua_State *L, int room, void (*look) (lua_State *L, void *data), void *data) {
  global_State *g = G(L);
  struct engine_look what = {look, data};
  CallInfo *ci = L->ci;
  ptrdiff_t top = savestack(L, L->top.p);
  l_mem debt = g->GCdebt;
  lu_byte stopped = g->gcstp, emergency = g->gcstopem;
  ptrdiff_t errfunc = L->errfunc;
  int status;
  if (L->stack_last.p - L->top.p <= room) return 0;
  g->gcstp |= GCSTPGC;
  g->gcstopem = 1;
  L->errfunc = 0;  /* luaG_errormsg would call the stopped script's message handler */
  status = luaD_rawrunprotected(L, &run_look, &what);  /* catches C++ exceptions too: Lua is built as C++ */
  g->gcstp = stopped;
  g->gcstopem = emergency;
  L->errfunc = errfunc;
  if (g->GCdebt != debt) luaE_setdebt(g, debt);
  L->ci = ci;
  L->top.p = restorestack(L, top);
  return status == LUA_OK;
}

int engine_lua_caller (const lua_State *L, lua_Debug *at) {
  CallInfo *caller = at->i_ci->previous;
  if (caller == NULL || caller == &L->base_ci) return 0;
  at->i_ci = caller;
  return 1;
}

/* Whether the function made at `pc` goes straight into a field of this name: "function S:name()", "S.name = function", "{name = function". */
static int goes_into_field (const Proto *p, int pc, const char *field) {
  Instruction next;
  const TValue *key;
  if (pc + 1 >= p->sizecode) return 0;
  next = p->code[pc + 1];
  if (GET_OPCODE(next) != OP_SETFIELD || TESTARG_k(next) || GETARG_C(next) != GETARG_A(p->code[pc])) return 0;
  key = &p->k[GETARG_B(next)];
  return ttisstring(key) && strcmp(getstr(tsvalue(key)), field) == 0;
}

typedef void (*engine_visit_line) (void *data, int line, int depth, int in_field);

/* As collectvalidlines (ldebug.c) finds them. */
static void visit_lines (const Proto *p, int depth, int in_field, const char *field, engine_visit_line visit, void *data) {
  int line = p->linedefined;
  int i;
  for (i = 0; i < p->sizelineinfo; i++) {
    line = p->lineinfo[i] != ABSLINEINFO ? line + p->lineinfo[i] : luaG_getfuncline(p, i);
    if (i > 0 || !p->is_vararg) visit(data, line, depth, in_field);  /* no hook comes for OP_VARARGPREP, the first of a function with '...' */
  }
  for (i = 0; i < p->sizecode; i++)  /* each inner function is made by one instruction */
    if (GET_OPCODE(p->code[i]) == OP_CLOSURE)
      visit_lines(p->p[GETARG_Bx(p->code[i])], depth + 1, in_field || goes_into_field(p, i, field), field, visit, data);
}

void engine_lua_lines (lua_State *L, int index, const char *field, engine_visit_line visit, void *data) {
  if (lua_type(L, index) != LUA_TFUNCTION || lua_iscfunction(L, index)) return;
  visit_lines(((const LClosure *)lua_topointer(L, index))->p, 0, 0, field, visit, data);
}

engine_lua_collector_state engine_lua_collector (const lua_State *L) {
  const global_State *g = G(L);
  engine_lua_collector_state state;
  const GCObject *o;
  state.debt = (ptrdiff_t)g->GCdebt;
  state.bytes = (size_t)gettotalbytes(g);
  state.phase = g->gcstate;
  state.finalizers = 0;
  for (o = g->tobefnz; o != NULL; o = o->next) state.finalizers++;
  return state;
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
