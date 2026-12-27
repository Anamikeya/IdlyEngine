# Milestone 13, slice 3b: parts of the reading broken on purpose, one at a time, to see that a test fails for each, as
# mutations.py did for slice 3a. Each change is made, script_debug_tests is built and run, and the file is put back.
#   python -I docs/evidence/m13-debug/reading_mutations.py <build log> [a word of a part's name]...       from the repository's root
import ctypes, re, subprocess, sys

# Some of these may end in a crash: no dialog for it, here or in what is started from here.
ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)

log = sys.argv[1]
build = "build-m8-windows-msvc-release"
runtime, debugger = "Engine/Scripting/src/script_runtime.cpp", "Engine/Scripting/src/script_debugger.cpp"
reader, values = "Engine/Scripting/src/debug_reader.cpp", "Engine/Scripting/src/debug_values.cpp"
budget = "cmake/thirdparty/lua_budget/engine_lua_budget.c"
compare = "default: push_first([&](std::size_t) { return lua_type(L, -2) == LUA_TSTRING && string_at(L, -2) == step.text; }); return;"
parts = [
	("a field is found by pushing its name", reader, compare, "default: lua_pushlstring(L, step.text.data(), step.text.size()); lua_rawget(L, -2); return;"),
	("a long text is made while one is described", reader, "	void describe(DebugValue& out, const std::optional<std::string>& own = std::nullopt)\n	{\n", "	void describe(DebugValue& out, const std::optional<std::string>& own = std::nullopt)\n	{\n		lua_pushstring(L, \"0123456789012345678901234567890123456789012345\"); lua_pop(L, 1);\n"),
	("the reading is a call of Lua's own", budget, "  what->look(L, what->data);\n", "  lua_pushlightuserdata(L, what);\n  lua_pushcclosure(L, NULL, 1);\n  L->top.p--;\n  what->look(L, what->data);\n"),
	("the debt is not put back", budget, "  if (g->GCdebt != debt) luaE_setdebt(g, debt);\n", ""),
	("the collector may run meanwhile", budget, "  g->gcstp |= GCSTPGC;\n", ""),
	("the stack is left as the look had it", budget, "  L->top.p = restorestack(L, top);\n", ""),
	("room on the stack is not asked for", budget, "  if (L->stack_last.p - L->top.p <= room) return 0;\n", ""),
	("a number is converted where it lies", reader, "out.text = number_text(L, -1); break;", "{ std::size_t n = 0; out.text = lua_tolstring(L, -1, &n); } break;"),
	("__index functions are taken for nothing there", reader, "if (lua_type(L, -1) != LUA_TTABLE) return false;\n			lua_replace", "if (lua_type(L, -1) != LUA_TTABLE) { lua_pop(L, 1); lua_pushnil(L); lua_replace(L, -2); return true; }\n			lua_replace"),
	("__index tables are not followed", reader, "|| raw || step.kind", "|| true || step.kind"),
	("a field follows the metatable", reader, "		l.raw = true;\n", ""),
	("values are compared as the script would", reader, "return failed(path + what_it_is(value.type", "return lua_pushinteger(L, 0), lua_compare(L, -2, -1, LUA_OPLT) != 0; return failed(path + what_it_is(value.type"),
	("the first of two locals of one name", reader, "if (its == name) found = n;", "if (its == name && !found) found = n;"),
	("a hidden local has the name for its path", reader, "last(names[n - 1]) == n ? names[n - 1]", "true ? names[n - 1]"),
	("temporary places are read", reader, "name && is_name(name)) return true;", "name) return true;"),
	("the globals of a function that uses none", reader, "if (runtime_.push_self(place_.entity) && lua", "if (false && lua"),
	("the sandbox's functions are listed", reader, "			if (is_sandbox({at.source, at.srclen})) continue;\n", ""),
	("Lua's pcall is listed", reader, "			if (!is_sandbox({caller.source, caller.srclen})) return true;\n", "			return true;\n"),
	("a type is known by what it says", reader, "types_.metatables[static_cast<std::size_t>(found - std::begin(names))] = lua_topointer(L, -1);", "types_.metatables[0] = lua_topointer(L, -1);"),
	("types stay of the last runtime", debugger, "	if (runtime_ != runtime) *types_ = {};\n", ""),
	("tables are listed in their own order", reader, "if (a.number != b.number) return a.number < b.number;", ""),
	("a page has no end", reader, "		page.more = full = true;\n", "		full = true;\n"),
	("texts are cut within a character", reader, "while (end > 0 && most - end < 3 &&", "while (false &&"),
	("a condition always holds", debugger, "	bool holds = first == last;\n", "	bool holds = true;\n"),
	("only the first condition of a line", debugger, "condition != last && !holds; ++condition", "condition != last && condition == first && !holds; ++condition"),
	("a problem is forgotten when the line is reached again", debugger, "	std::string why_not;\n", "	std::string why_not;\n	use->problem.clear(), use->failed = 0;\n"),
	("a problem stays with new breakpoints", debugger, "			marks.lines.back().failed = 0;\n			marks.lines.back().problem.clear();\n", ""),
	("a stop that cannot come is counted", debugger, "if (holds && can_pause()) ++", "if (holds) ++"),
	("a name that is nothing here is a nil", reader, "if (unknown && condition.path.steps.size() == 1 &&", "if (false &&"),
	("a name that is nothing here is not said to be", reader, "		out.unknown = l.unknown;\n", ""),
	("a value's first name is not said to be a global", reader, "			found_in = DebugValue::Kind::Globals;\n			if (!push", "			if (!push"),
	("the script's message handler hears of a look's error", budget, "  L->errfunc = 0;", "  "),
	("the message handler is not put back", budget, "  L->errfunc = errfunc;\n", ""),
	("on_stop is a function like any other", budget, "in_field || goes_into_field(p, i, field)", "0"),
	("every function counts as on_stop", budget, "ttisstring(key) && strcmp(getstr(tsvalue(key)), field) == 0", "ttisstring(key)"),
	("a word of Lua's is a name", values, "if (!is_keyword(out.text)) return true;", "return true;"),
	("counts start again with every list", debugger, "marks.lines.push_back(old != before.end() ? *old : BreakpointUse{line});", "marks.lines.push_back(BreakpointUse{line});"),
	("the runtime answers field() while stopped", runtime, "	if (impl_->looked_at) return std::nullopt;", "	if (false) return std::nullopt;"),
	("field() stays silent after a stop", runtime, "			impl.looked_at = false;\n", ""),
	("the first instruction of '...' counts as a line", budget, "if (i > 0 || !p->is_vararg) visit", "visit"),
	("lines kept in full are read as differences", budget, "line = p->lineinfo[i] != ABSLINEINFO ? line + p->lineinfo[i] : luaG_getfuncline(p, i);", "line = line + p->lineinfo[i];"),
	("inner functions' lines are left out", budget, "    if (GET_OPCODE(p->code[i]) == OP_CLOSURE)", "    if (0)"),
	("a top level counts as possible", values, "const int possible = module ?", "const int possible = module || true ?"),
	("a condition may name what no script can", values, "	if (!as_a_script(out.path.steps.front()) ||", "	if ("),
	("what follows a condition is passed over", values, "	if (!parser.end()) return failed();\n", ""),
]
def run():
	built = subprocess.run(f'cmd /c "tools\\msvc.cmd cmake --build {build} --target script_debug_tests > {log} 2>&1"').returncode
	if built: return "DOES NOT BUILD"
	try: out = subprocess.run(["script_debug_tests.exe"], cwd=f"{build}/bin", executable=f"{build}/bin/script_debug_tests.exe", capture_output=True, text=True, errors="replace", timeout=25)
	except subprocess.TimeoutExpired: return "HANGS (killed after 25 s)"
	failed = re.findall(r"^\[FAIL\] (\w+)", out.stdout + out.stderr, re.M)
	if failed: return ", ".join(failed)
	return "NOT NOTICED" if out.returncode == 0 else f"the program ended with {out.returncode & 0xffffffff:#x}"
for name, path, old, new in parts:
	with open(path, encoding="utf-8", newline="") as file: assert file.read().count(old) == 1, name
for name, path, old, new in parts:
	if len(sys.argv) > 2 and not any(word in name for word in sys.argv[2:]): continue
	with open(path, encoding="utf-8", newline="") as file: text = file.read()
	try:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text.replace(old, new))
		result = run()
	finally:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text)
	print(f"{name} -> {result}", flush=True)
print(f"all put back, no test may fail -> {run()}")
