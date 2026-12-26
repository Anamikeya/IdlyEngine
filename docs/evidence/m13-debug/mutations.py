# Milestone 13, slice 3a: parts of the debugger broken on purpose, one at a time, to see that a test fails for each.
# Each change is made, script_debug_tests is built and run, and the file is put back as it was.
#   python -I docs/evidence/m13-debug/mutations.py <build log> [a word of a part's name]...       from the repository's root
import ctypes, re, subprocess, sys

# Some of these may end in a crash: no dialog for it, here or in what is started from here.
ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)

log = sys.argv[1]
build = "build-m8-windows-msvc-release"
runtime, debugger = "Engine/Scripting/src/script_runtime.cpp", "Engine/Scripting/src/script_debugger.cpp"
budget, world = "cmake/thirdparty/lua_budget/engine_lua_budget.c", "Engine/Scripting/src/script_world.cpp"
parts = [
	("arming starts the count again", budget, "  L->hookcount = left;\n", "  (void)left;\n"),
	("the hook set again for a lookup drops the lines", runtime, "&count_instructions, lua_gethookmask(L), every);", "&count_instructions, LUA_MASKCOUNT, every);"),
	("the hook set back to its interval drops the lines", runtime, "&count_instructions, lua_gethookmask(L), hook_interval);", "&count_instructions, LUA_MASKCOUNT, hook_interval);"),
	("a line is charged as a thousand", runtime, "if (event->event != LUA_HOOKCOUNT) return debug_event(L, event);", "if (event->event != LUA_HOOKCOUNT) { debug_event(L, event); return charge(L, 1000); }"),
	("a coroutine keeps its line events", runtime, "engine_lua_set_events(L, LUA_MASKCOUNT); // A cor", "// A cor"),
	("a coroutine's count starts again", runtime, "engine_lua_set_events(L, LUA_MASKCOUNT); // A cor", "lua_sethook(L, &count_instructions, LUA_MASKCOUNT, hook_interval); // A cor"),
	("a top level is stopped in", runtime, "debug_call->can_stop && loading == 0 &&", "debug_call->can_stop &&"),
	("on_stop is stopped in", runtime, "std::string_view(callback_names[index]) != \"on_stop\"};", "true};"),
	("the stopped script still counts as running", runtime, "Impl* const was = std::exchange(running, nullptr);", "Impl* const was = running;"),
	("the end of a callback is not told", runtime, "if (!outer && impl.debugger) impl.debugger->on_call_end();", ""),
	("an abort raises at lines no more", runtime, "		if (self.aborting) raise_abort(L);\n	}\n\n	// Around", "	}\n\n	// Around"),
	("an abort raises once, not at later looks of the budget", runtime, "		if (self.aborting) raise_abort(L);\n		if (self.instructions", "		if (self.instructions"),
	("lines are not looked at while aborting", runtime, "if (watched != DebugEvents::None || aborting) mask", "if (watched != DebugEvents::None) mask"),
	("pcall does not pass an abort on", runtime, "return aborting || instructions", "return instructions"),
	("calls go on after an abort", runtime, "		if (aborting) return false;\n", ""),
	("an aborted call is an error", runtime, "if (status != LUA_OK && !aborting) {", "if (status != LUA_OK) {"),
	("an aborted load is an error", runtime, "if (!aborting) errors.push_back", "errors.push_back"),
	("on_stop is skipped after an abort", world, "	runtime_->clear_abort(); // A tick the debugger ended: on_stop runs all the same.\n", ""),
	("a runtime that ends does not say so", runtime, "	if (impl_->debugger) impl_->debugger->on_runtime_gone();\n", ""),
	("a debugger whose place is taken is not told", runtime, "	if (was && hook && was != hook) was->on_runtime_gone();\n", ""),
	("a breakpoint does not ask for its script", debugger, "breakpoints_.find(source.substr(1));", "breakpoints_.begin();"),
	("a breakpoint stops 1,024 lines further too", debugger, "return lines != breakpoints_.end() && std::binary_search(lines->second.begin(), lines->second.end(), line);", "return lines != breakpoints_.end();"),
	("a step ends in the sandbox's pcall", debugger, "	if (is_sandbox(source)) return;\n", ""),
	("over is out", debugger, "step_ = Step::Over, limit_ = frame;", "step_ = Step::Over, limit_ = frame - 1;"),
	("out is over", debugger, "limit_ = frame - 1; break;", "limit_ = frame; break;"),
	("calls are not told to a step", debugger, "runtime_->watch(DebugEvents::LinesAndCalls);", "runtime_->watch(DebugEvents::Lines);"),
	("a step stays after a stop", debugger, "	step_ = Step::None;\n	stop_ = &stop;", "	stop_ = &stop;"),
	("break on error is on at first", debugger, "	if (!break_on_error_) return;\n", ""),
	("it stops inside a catch block", debugger, "if (stop_ || std::current_exception()) return;", "if (stop_) return;"),
	("a debugger that goes stays armed", debugger, "		runtime_->watch(DebugEvents::None);\n", ""),
]
failures = 0
def run():
	built = subprocess.run(f'cmd /c "tools\\msvc.cmd cmake --build {build} --target script_debug_tests > {log} 2>&1"').returncode
	if built: return "DOES NOT BUILD"
	try: out = subprocess.run(["script_debug_tests.exe"], cwd=f"{build}/bin", executable=f"{build}/bin/script_debug_tests.exe", capture_output=True, text=True, timeout=15)
	except subprocess.TimeoutExpired: return "HANGS (killed after 15 s)"
	failed = re.findall(r"^\[FAIL\] (\w+)", out.stdout + out.stderr, re.M)
	if failed: return ", ".join(failed)
	return "NOT NOTICED" if out.returncode == 0 else f"the program ended with {out.returncode & 0xffffffff:#x}"
for name, path, old, new in parts:
	if len(sys.argv) > 2 and not any(word in name for word in sys.argv[2:]): continue
	with open(path, encoding="utf-8", newline="") as file: text = file.read()
	assert text.count(old) == 1, (name, text.count(old))
	try:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text.replace(old, new))
		result = run()
	finally:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text)
	print(f"{name} -> {result}", flush=True)
print(f"all put back, no test may fail -> {run()}")
