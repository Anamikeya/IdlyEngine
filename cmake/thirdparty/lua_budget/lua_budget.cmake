# Work Lua does outside its own instructions counts against a script's budget (Milestone 12 fix F2).
#
# The script runtime stops a call after a number of Lua instructions with a count hook, but a hook sees Lua instructions
# only: a C library call such as string.find(string.rep("a", 4000), ".-.-b") ran for 48 s without one, and
# string.rep("", 1 << 62), or table.insert on a table whose __len says it is huge, would never have returned. A single
# instruction can also do a lot of work: comparing two 8 MB strings, copying one, moving a million values. This writes
# copies of the Lua sources below into the build folder in which every place whose work a script decides calls
# engine_lua_charge_work (engine_lua_budget.h) with that work, in about Lua instructions:
#
#   lstrlib.c  pattern matching (find, match, gmatch, gsub): each step of match() 2, and the class it reads 1 per 8
#              bytes; each character '*' and '+' count 1 per 2, and the class read for it 1 per 8 bytes; each
#              repetition '-' tries 1, and the class read for it 1 per 8 bytes; each character %b scans 1 per 8; back
#              references 1 per 128 bytes compared. Plain string.find: 1 per candidate and 1 per 128 bytes read.
#              string.rep: 1 per 4 copies and 1 per 8 bytes written. upper, lower, reverse: 1 per 4 bytes. pack,
#              unpack, packsize: 2 per option of the format.
#   ltablib.c  table.insert, table.remove and table.move 2 per element moved, table.concat 4 per element, table.sort
#              4 per comparison.
#   lutf8lib.c utf8.len: 1 per 4 bytes it decodes; utf8.offset: 1 per 8 bytes it passes.
#   lstring.c  every long string made (string results, '..', tostring, the parser's): 1 per 8 bytes. Comparing two
#              long strings of one length for equality: 1 per 64 bytes, charged at the next instruction (the comparison
#              has no lua_State: table lookups make it too).
#   lvm.c      '<' and '<=' on strings: 1 per 8 bytes of the part that is the same (found to within 4 times); '==' on
#              long strings passes the charge above on at once.
#   ldo.c      returning more than 64 values: 1 per 4 values (table.unpack, string.byte, select and any function).
#   ltm.c      '...' giving more than 64 values: 1 per 4 values.
#   lzio.c     the text load() reads, before it is parsed: 1 per byte.
#
# The weights were set by timing each against plain Lua (4.2 ns an instruction on a Ryzen 7 5800X, Release): with them
# each costs 1 to 9 ns a charged instruction, so the 10 million of one call stay within about 20 to 90 ms.
#
# Work whose size is known before it starts (string.rep, the table functions, a string about to be made, values about
# to be moved) is charged before it runs, so a count of 2^62 stops at once.
#
# The three ways found in which a script could run Lua code with the hook off, so that no budget stopped it, are closed
# here too (Milestone 13, slice gc):
#
#   lvm.c, lapi.c  a table locked with engine_lua_lock_gc (the engine's metatables) refuses any write of its "__gc", a
#                  finalizer Lua runs with hooks off. Its other fields are written as ever. The lock is a spare bit of
#                  the table's flags; a write looks at it where Lua already has the table in hand.
#   lstate.c       a coroutine a budget error stopped inside the hook kept its hooks off, and then ran its pending
#                  __close functions that way when it was closed. Closing turns them on again.
#   engine_lua_raise (engine_lua_budget.c, no patched source)  the budget's error, raised inside the hook, called the
#                  message handler a script gave xpcall. Only the host's own handler is called for it now.
#
# The engine's runtime installs the functions, which add the work to the call's and the tick's counts and raise the
# usual "took too long" error when either is over (Engine/Scripting/src/script_runtime.cpp). Everything else in Lua is
# the original. Resources stay untouched; configuring fails loudly if a source no longer has the text a change
# replaces (each must occur exactly once).

# Replaces `from` by `to` in the variable named `text_var`, which holds `file`'s text.
function(_gameengine_lua_budget_replace text_var file from to)
	set(_text "${${text_var}}")
	string(FIND "${_text}" "${from}" _at)
	if(_at EQUAL -1)
		message(FATAL_ERROR "lua_budget: ${file} no longer contains the text this patch replaces:\n${from}\nUpdate "
			"cmake/thirdparty/lua_budget/lua_budget.cmake for this Lua version.")
	endif()
	string(LENGTH "${from}" _from_length)
	math(EXPR _after "${_at} + ${_from_length}")
	string(SUBSTRING "${_text}" ${_after} -1 _rest)
	string(FIND "${_rest}" "${from}" _again)
	if(NOT _again EQUAL -1)
		message(FATAL_ERROR "lua_budget: the text this patch replaces occurs more than once in ${file}:\n${from}")
	endif()
	string(REPLACE "${from}" "${to}" _text "${_text}")
	set(${text_var} "${_text}" PARENT_SCOPE)
endfunction()

# Written only when it changed, so configuring again does not rebuild Lua.
function(_gameengine_lua_budget_write path text)
	set(_old "")
	if(EXISTS "${path}")
		file(READ "${path}" _old)
	endif()
	if(NOT _old STREQUAL text)
		file(WRITE "${path}" "${text}")
	endif()
endfunction()

# Sets `out_var` to the list of Lua sources with the patched ones replaced by their copies, and adds the patch's own
# source.
function(gameengine_patch_lua_budget out_var lua_dir)
	set(_patched_dir "${CMAKE_BINARY_DIR}/_deps/lua_budget")
	set(_patched_names "")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
	# The library files include lualib.h last, the core files lua.h first.
	set(_library_include [=[#include "lualib.h"
]=])
	set(_core_include [=[#include "lua.h"
]=])
	set(_budget_include [=[

#include "engine_lua_budget.h"  /* GameEngine patch (cmake/thirdparty/lua_budget) */
]=])

	# ---- lstrlib.c ----
	set(_file "${lua_dir}/lstrlib.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_library_include}" "${_library_include}${_budget_include}")

	# string.rep: one step a copy, and the bytes written. Charged before the loop, so a count of 2^62 stops at once.
	_gameengine_lua_budget_replace(_text "${_file}" [=[    char *p = luaL_buffinitsize(L, &b, totallen);
    while (n-- > 1) {  /* first n-1 copies (followed by separator) */]=] [=[    char *p;
    /* GameEngine patch: one step a copy, and the bytes written */
    engine_lua_charge_work(L, (size_t)n / 4 + totallen / 8, 1);
    p = luaL_buffinitsize(L, &b, totallen);
    while (n-- > 1) {  /* first n-1 copies (followed by separator) */]=])

	# reverse, lower, upper: the bytes read and written (the string they make is charged again in lstring.c).
	_gameengine_lua_budget_replace(_text "${_file}" [=[  for (i = 0; i < l; i++)
    p[i] = s[l - i - 1];]=] [=[  engine_lua_charge_work(L, l / 4, 1);  /* GameEngine patch: the bytes */
  for (i = 0; i < l; i++)
    p[i] = s[l - i - 1];]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  for (i=0; i<l; i++)
    p[i] = tolower(uchar(s[i]));]=] [=[  engine_lua_charge_work(L, l / 4, 1);  /* GameEngine patch: the bytes */
  for (i=0; i<l; i++)
    p[i] = tolower(uchar(s[i]));]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  for (i=0; i<l; i++)
    p[i] = toupper(uchar(s[i]));]=] [=[  engine_lua_charge_work(L, l / 4, 1);  /* GameEngine patch: the bytes */
  for (i=0; i<l; i++)
    p[i] = toupper(uchar(s[i]));]=])

	# %b: the characters it scans.
	_gameengine_lua_budget_replace(_text "${_file}" [=[    int cont = 1;
    while (++s < ms->src_end) {
      if (*s == e) {
        if (--cont == 0) return s+1;
      }
      else if (*s == b) cont++;
    }
  }
  return NULL;  /* string ends out of balance */]=] [=[    int cont = 1;
    const char *start = s;  /* GameEngine patch: charges the characters scanned */
    while (++s < ms->src_end) {
      if (*s == e) {
        if (--cont == 0) {
          engine_lua_charge_work(ms->L, (size_t)(s - start) / 8, 1);
          return s+1;
        }
      }
      else if (*s == b) cont++;
    }
    engine_lua_charge_work(ms->L, (size_t)(s - start) / 8, 1);
  }
  return NULL;  /* string ends out of balance */]=])

	# '*', '+': the characters counted before trying the rest; each try is a match() step.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  while (singlematch(ms, s + i, p, ep))
    i++;
]=] [=[  while (singlematch(ms, s + i, p, ep))
    i++;
  /* GameEngine patch: the characters counted, each read against the class */
  engine_lua_charge_work(ms->L, (size_t)i / 2 + (size_t)i * (size_t)(ep - p) / 8, 1);
]=])

	# '-': each repetition reads the class again (the match() it tries next is a step of its own).
	_gameengine_lua_budget_replace(_text "${_file}" [=[    else if (singlematch(ms, s, p, ep))
      s++;  /* try with one more repetition */]=] [=[    else if (singlematch(ms, s, p, ep)) {
      /* GameEngine patch: a repetition, and the class read for it */
      engine_lua_charge_work(ms->L, 1 + (size_t)(ep - p) / 8, 1);
      s++;  /* try with one more repetition */
    }]=])

	# Back references: the bytes compared.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  len = ms->capture[l].len;
]=] [=[  len = ms->capture[l].len;
  engine_lua_charge_work(ms->L, len / 128, 1);  /* GameEngine patch: the bytes compared */
]=])

	# Each step of match(), its own and each tail call's (the goto), and the class each step reads.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  init: /* using goto to optimize tail recursion */
]=] [=[  init: /* using goto to optimize tail recursion */
  engine_lua_charge_work(ms->L, 1, 2);  /* GameEngine patch: one step of matching */
]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[            ep = classend(ms, p);  /* points to what is next */
]=] [=[            ep = classend(ms, p);  /* points to what is next */
            engine_lua_charge_work(ms->L, (size_t)(ep - p) / 8, 1);  /* GameEngine patch */
]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[        const char *ep = classend(ms, p);  /* points to optional suffix */
]=] [=[        const char *ep = classend(ms, p);  /* points to optional suffix */
        engine_lua_charge_work(ms->L, (size_t)(ep - p) / 8, 1);  /* GameEngine patch */
]=])

	# Plain string.find: each candidate, and the bytes memchr and memcmp read (with "aaaa...b" in "aaaa..." that is
	# every position times the needle).
	_gameengine_lua_budget_replace(_text "${_file}" [=[static const char *lmemfind (const char *s1, size_t l1,
                               const char *s2, size_t l2) {]=] [=[static const char *lmemfind (lua_State *L, const char *s1, size_t l1,
                               const char *s2, size_t l2) {]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[      init++;   /* 1st char is already checked */
]=] [=[      /* GameEngine patch: one step a candidate, and the bytes read */
      engine_lua_charge_work(L, 1 + ((size_t)(init - s1) + l2) / 128, 1);
      init++;   /* 1st char is already checked */
]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[    const char *s2 = lmemfind(s + init, ls - init, p, lp);]=]
		[=[    const char *s2 = lmemfind(L, s + init, ls - init, p, lp);]=])

	# pack, unpack, packsize: each option of the format (spaces and padding included, which take no value).
	_gameengine_lua_budget_replace(_text "${_file}" [=[  int opt = *((*fmt)++);
]=] [=[  int opt = *((*fmt)++);
  engine_lua_charge_work(h->L, 1, 2);  /* GameEngine patch: one option */
]=])
	_gameengine_lua_budget_write("${_patched_dir}/lstrlib.c" "${_text}")
	list(APPEND _patched_names lstrlib)

	# ---- ltablib.c ----
	set(_file "${lua_dir}/ltablib.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_library_include}" "${_library_include}${_budget_include}")
	# Each loop is charged before it starts, so a length of 2^62 (a __len that lies) stops at once.
	_gameengine_lua_budget_replace(_text "${_file}" [=[      for (i = e; i > pos; i--) {  /* move up elements */]=]
		[=[      engine_lua_charge_work(L, (size_t)e - (size_t)pos, 2);  /* GameEngine patch */
      for (i = e; i > pos; i--) {  /* move up elements */]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  for ( ; pos < size; pos++) {]=]
		[=[  if (pos < size)  /* GameEngine patch */
    engine_lua_charge_work(L, (size_t)size - (size_t)pos, 2);
  for ( ; pos < size; pos++) {]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[    n = e - f + 1;  /* number of elements to move */
]=] [=[    n = e - f + 1;  /* number of elements to move */
    engine_lua_charge_work(L, (size_t)n, 2);  /* GameEngine patch */
]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  last = luaL_optinteger(L, 4, last);
]=] [=[  last = luaL_optinteger(L, 4, last);
  if (i <= last)  /* GameEngine patch */
    engine_lua_charge_work(L, (size_t)last - (size_t)i, 4);
]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[static int sort_comp (lua_State *L, int a, int b) {
]=] [=[static int sort_comp (lua_State *L, int a, int b) {
  engine_lua_charge_work(L, 1, 4);  /* GameEngine patch: one step a comparison */
]=])
	_gameengine_lua_budget_write("${_patched_dir}/ltablib.c" "${_text}")
	list(APPEND _patched_names ltablib)

	# ---- lutf8lib.c ----
	set(_file "${lua_dir}/lutf8lib.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_library_include}" "${_library_include}${_budget_include}")
	# utf8.len: the bytes it decodes, charged before.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  while (posi <= posj) {
]=] [=[  if (posi <= posj)  /* GameEngine patch: the bytes decoded */
    engine_lua_charge_work(L, (size_t)(posj - posi) / 4, 1);
  while (posi <= posj) {
]=])
	# utf8.offset: the bytes it passed (at most the string), charged after.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  luaL_argcheck(L, 1 <= posi && --posi <= (lua_Integer)len, 3,
                   "position out of bounds");
  if (n == 0) {]=] [=[  luaL_argcheck(L, 1 <= posi && --posi <= (lua_Integer)len, 3,
                   "position out of bounds");
  const lua_Integer engine_from = posi;  /* GameEngine patch */
  if (n == 0) {]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  if (n == 0)  /* did it find given character? */
]=] [=[  /* GameEngine patch: the bytes passed */
  engine_lua_charge_work(L, (size_t)(posi > engine_from ? posi - engine_from : engine_from - posi) / 8, 1);
  if (n == 0)  /* did it find given character? */
]=])
	_gameengine_lua_budget_write("${_patched_dir}/lutf8lib.c" "${_text}")
	list(APPEND _patched_names lutf8lib)

	# ---- lstring.c ----
	set(_file "${lua_dir}/lstring.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_core_include}" "${_core_include}${_budget_include}")
	# Comparing two long strings of one length reads both: charged later, as there is no lua_State here.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  lua_assert(a->tt == LUA_VLNGSTR && b->tt == LUA_VLNGSTR);
  return (a == b) ||  /* same instance or... */]=] [=[  lua_assert(a->tt == LUA_VLNGSTR && b->tt == LUA_VLNGSTR);
  if (a != b && len == b->u.lnglen)  /* GameEngine patch: the bytes compared */
    engine_lua_charge_later(len / 64);
  return (a == b) ||  /* same instance or... */]=])
	# Every long string is made here, before its bytes are written.
	_gameengine_lua_budget_replace(_text "${_file}" [=[TString *luaS_createlngstrobj (lua_State *L, size_t l) {
  TString *ts = createstrobj(L, l, LUA_VLNGSTR, G(L)->seed);]=] [=[TString *luaS_createlngstrobj (lua_State *L, size_t l) {
  TString *ts;
  engine_lua_charge_work(L, l / 8, 1);  /* GameEngine patch: the bytes written */
  ts = createstrobj(L, l, LUA_VLNGSTR, G(L)->seed);]=])
	_gameengine_lua_budget_write("${_patched_dir}/lstring.c" "${_text}")
	list(APPEND _patched_names lstring)

	# ---- lvm.c ----
	set(_file "${lua_dir}/lvm.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_core_include}" "${_core_include}${_budget_include}")
	# '<' and '<=' on strings: the part both share, which strcoll reads. A doubling window of memcmp finds how long it
	# is to within 4 times, so names that differ early cost nothing.
	_gameengine_lua_budget_replace(_text "${_file}" [=[static int l_strcmp (const TString *ts1, const TString *ts2) {
  const char *s1 = getstr(ts1);
  size_t rl1 = tsslen(ts1);  /* real length */
  const char *s2 = getstr(ts2);
  size_t rl2 = tsslen(ts2);
]=] [=[static int l_strcmp (lua_State *L, const TString *ts1, const TString *ts2) {
  const char *s1 = getstr(ts1);
  size_t rl1 = tsslen(ts1);  /* real length */
  const char *s2 = getstr(ts2);
  size_t rl2 = tsslen(ts2);
  {  /* GameEngine patch: the bytes the two share */
    size_t shorter = rl1 < rl2 ? rl1 : rl2, window = 64;
    while (window < shorter && memcmp(s1, s2, window) == 0) window *= 4;
    if (window > 64) engine_lua_charge_work(L, (window < shorter ? window : shorter) / 8, 1);
  }
]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[    return l_strcmp(tsvalue(l), tsvalue(r)) < 0;]=]
		[=[    return l_strcmp(L, tsvalue(l), tsvalue(r)) < 0;]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[    return l_strcmp(tsvalue(l), tsvalue(r)) <= 0;]=]
		[=[    return l_strcmp(L, tsvalue(l), tsvalue(r)) <= 0;]=])
	# '==' on long strings: what luaS_eqlngstr charged, at once (L is NULL for rawequal, which waits for the hook).
	_gameengine_lua_budget_replace(_text "${_file}" [=[    case LUA_VLNGSTR: return luaS_eqlngstr(tsvalue(t1), tsvalue(t2));
]=] [=[    case LUA_VLNGSTR: {  /* GameEngine patch: charges the comparison now */
      int equal = luaS_eqlngstr(tsvalue(t1), tsvalue(t2));
      if (L != NULL) engine_lua_flush(L);
      return equal;
    }
]=])
	# Writes of a string key: a table locked by engine_lua_lock_gc takes the long way, luaV_finishset, which checks it.
	_gameengine_lua_budget_replace(_text "${_file}" [=[        if (luaV_fastget(L, upval, key, slot, luaH_getshortstr)) {
          luaV_finishfastset(L, upval, slot, rc);]=] [=[        if (luaV_fastget(L, upval, key, slot, luaH_getshortstr)
            && !engine_lua_locked(hvalue(upval))) {  /* GameEngine patch */
          luaV_finishfastset(L, upval, slot, rc);]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[            : luaV_fastget(L, s2v(ra), rb, slot, luaH_get)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]=] [=[            : (luaV_fastget(L, s2v(ra), rb, slot, luaH_get)
               && !engine_lua_locked(hvalue(s2v(ra))))) {  /* GameEngine patch */
          luaV_finishfastset(L, s2v(ra), slot, rc);]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[        if (luaV_fastget(L, s2v(ra), key, slot, luaH_getshortstr)) {
          luaV_finishfastset(L, s2v(ra), slot, rc);]=] [=[        if (luaV_fastget(L, s2v(ra), key, slot, luaH_getshortstr)
            && !engine_lua_locked(hvalue(s2v(ra)))) {  /* GameEngine patch */
          luaV_finishfastset(L, s2v(ra), slot, rc);]=])
	# A locked table comes here with its slot full too: such a write is raw, as the short way's is.
	_gameengine_lua_budget_replace(_text "${_file}" [=[      lua_assert(isempty(slot));  /* slot must be empty */
      tm = fasttm(L, h->metatable, TM_NEWINDEX);  /* get metamethod */]=] [=[      /* GameEngine patch: a locked table refuses its __gc, and may come here with its slot full */
      if (l_unlikely(engine_lua_locked(h))) engine_lua_check_locked(L, key);
      lua_assert(isempty(slot) || engine_lua_locked(h));
      tm = isempty(slot) ? fasttm(L, h->metatable, TM_NEWINDEX) : NULL;  /* get metamethod */]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[    if (luaV_fastget(L, t, key, slot, luaH_get)) {
      /* execute 'luaV_finishfastset', but preserving the original 't']=] [=[    if (luaV_fastget(L, t, key, slot, luaH_get)
        && !engine_lua_locked(hvalue(t))) {  /* GameEngine patch */
      /* execute 'luaV_finishfastset', but preserving the original 't']=])
	_gameengine_lua_budget_write("${_patched_dir}/lvm.c" "${_text}")
	list(APPEND _patched_names lvm)

	# ---- ldo.c ----
	set(_file "${lua_dir}/ldo.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_core_include}" "${_core_include}${_budget_include}")
	# Results moved back to the caller: many only from table.unpack, string.byte, select or a '...'.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  /* move results to proper place */
  moveresults(L, ci->func.p, nres, wanted);]=] [=[  if (l_unlikely(nres > 64))  /* GameEngine patch: the values moved */
    engine_lua_charge_work(L, (size_t)nres / 4, 1);
  /* move results to proper place */
  moveresults(L, ci->func.p, nres, wanted);]=])
	_gameengine_lua_budget_write("${_patched_dir}/ldo.c" "${_text}")
	list(APPEND _patched_names ldo)

	# ---- ltm.c ----
	set(_file "${lua_dir}/ltm.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_core_include}" "${_core_include}${_budget_include}")
	# '...': the extra arguments copied, charged before anything moves.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  int nextra = ci->u.l.nextraargs;
  if (wanted < 0) {]=] [=[  int nextra = ci->u.l.nextraargs;
  {  /* GameEngine patch: the values copied */
    int copied = (wanted < 0 || wanted > nextra) ? nextra : wanted;
    if (l_unlikely(copied > 64)) engine_lua_charge_work(L, (size_t)copied / 4, 1);
  }
  if (wanted < 0) {]=])
	_gameengine_lua_budget_write("${_patched_dir}/ltm.c" "${_text}")
	list(APPEND _patched_names ltm)

	# ---- lzio.c ----
	set(_file "${lua_dir}/lzio.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_core_include}" "${_core_include}${_budget_include}")
	# load(): each piece of text the parser is given, before it reads it.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  if (buff == NULL || size == 0)
    return EOZ;
]=] [=[  if (buff == NULL || size == 0)
    return EOZ;
  engine_lua_charge_work(L, size, 1);  /* GameEngine patch: the text to parse */
]=])
	_gameengine_lua_budget_write("${_patched_dir}/lzio.c" "${_text}")
	list(APPEND _patched_names lzio)

	# ---- lapi.c ----
	set(_file "${lua_dir}/lapi.c")
	file(READ "${_file}" _text)
	_gameengine_lua_budget_replace(_text "${_file}" "${_core_include}" "${_core_include}${_budget_include}")
	# The same writes made by C functions: lua_setfield, lua_setglobal, lua_settable, lua_rawset (rawset, sol2).
	_gameengine_lua_budget_replace(_text "${_file}" [=[  if (luaV_fastget(L, t, str, slot, luaH_getstr)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]=] [=[  if (luaV_fastget(L, t, str, slot, luaH_getstr)
      && !engine_lua_locked(hvalue(t))) {  /* GameEngine patch */
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  if (luaV_fastget(L, t, s2v(L->top.p - 2), slot, luaH_get)) {
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]=] [=[  if (luaV_fastget(L, t, s2v(L->top.p - 2), slot, luaH_get)
      && !engine_lua_locked(hvalue(t))) {  /* GameEngine patch */
    luaV_finishfastset(L, t, slot, s2v(L->top.p - 1));]=])
	_gameengine_lua_budget_replace(_text "${_file}" [=[  luaH_set(L, t, key, s2v(L->top.p - 1));
  invalidateTMcache(t);]=] [=[  if (l_unlikely(engine_lua_locked(t))) engine_lua_check_locked(L, key);  /* GameEngine patch */
  luaH_set(L, t, key, s2v(L->top.p - 1));
  invalidateTMcache(t);]=])
	# lua_getglobal, which only C++ calls: without metamethods. sol2 looks its exception function up inside a catch block, so an
	# __index a script gave _G ran there, and exceptions inside exceptions used up the native stack (Milestone 13, slice crash).
	_gameengine_lua_budget_replace(_text "${_file}" [=[  G = getGtable(L);
  return auxgetstr(L, G, name);]=] [=[  G = getGtable(L);
  {  /* GameEngine patch: a raw read */
    const TValue *value = luaH_getstr(hvalue(G), luaS_new(L, name));
    if (isempty(value)) setnilvalue(s2v(L->top.p));
    else setobj2s(L, L->top.p, value);
    api_incr_top(L);
    lua_unlock(L);
    return ttype(s2v(L->top.p - 1));
  }]=])
	_gameengine_lua_budget_write("${_patched_dir}/lapi.c" "${_text}")
	list(APPEND _patched_names lapi)

	# ---- lstate.c ----
	set(_file "${lua_dir}/lstate.c")
	file(READ "${_file}" _text)
	# An error raised in a hook leaves a coroutine's hooks off, and nothing turned them on before its __close functions.
	_gameengine_lua_budget_replace(_text "${_file}" [=[  L->status = LUA_OK;  /* so it can run __close metamethods */
]=] [=[  L->status = LUA_OK;  /* so it can run __close metamethods */
  L->allowhook = 1;  /* GameEngine patch (cmake/thirdparty/lua_budget): with their hooks */
]=])
	_gameengine_lua_budget_write("${_patched_dir}/lstate.c" "${_text}")
	list(APPEND _patched_names lstate)

	set(_sources ${${out_var}})
	foreach(_name IN LISTS _patched_names)
		set(_original "${lua_dir}/${_name}.c")
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_original}")
		list(FIND _sources "${_original}" _found)
		if(_found EQUAL -1)
			message(FATAL_ERROR "lua_budget: the Lua sources do not include ${_original}.")
		endif()
		list(REMOVE_AT _sources ${_found})
		list(INSERT _sources ${_found} "${_patched_dir}/${_name}.c")
	endforeach()
	list(APPEND _sources "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/engine_lua_budget.c")
	set(${out_var} "${_sources}" PARENT_SCOPE)
endfunction()
