# Milestone 13, slice 3d: parts of the debugger's MCP tools broken on purpose, one at a time, to see that a test fails for each,
# as stopping_mutations.py did for slice 3c. Each change is made, the test program is built and run, and the file is put back.
#   python -I docs/evidence/m13-debug/mcp_mutations.py <build log> [a word of a part's name]...       from the repository's root
import ctypes, re, subprocess, sys

# Some of these may end in a crash: no dialog for it, here or in what is started from here.
ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)

log = sys.argv[1]
build = "build-m8-windows-msvc-release"
session, tools, server = (f"Engine/Editor/src/{name}.cpp" for name in ("EditorSession", "RemoteTools", "McpServer"))
view = "Engine/Editor/src/ScriptDebugView.cpp" # Since slice 3e: why a breakpoint stops elsewhere, for the tools and the panel.
commands, ui = "Engine/Editor/src/ui/CommandUI.cpp", "Engine/Editor/src/ui/EditorUI.cpp"
writer, table = "Engine/Remote/src/json_writer.cpp", "Engine/Remote/src/tools.cpp"
debug, hidden, remote = ["editor_debug_tests"], ["editor_remote_tests", "--run", "an_agent_debugs_a_script_in_a_hidden_editor"], ["remote_tests"]
parts = [
	("an agent's list replaces the person's", debug, session, "    breakpoints_[name][std::size_t(owner)] = std::move(wanted);", "    breakpoints_[name] = {}; breakpoints_[name][std::size_t(owner)] = std::move(wanted);"),
	("an empty list takes everyone's away", debug, session, "            known->second[std::size_t(owner)].clear();", "            for (auto &list : known->second) list.clear();"),
	("only the person's stop the run", debug, session, "    for (const auto &[wanted, place, use, owner] : report.points) {", "    for (const auto &[wanted, place, use, owner] : report.points) {\n        if (owner != BreakpointOwner::Person) continue;"),
	("one switch for break on error", debug, session, "    break_on_error_[std::size_t(owner)] = on;", "    break_on_error_ = {on, on}; (void)owner;"),
	("the last to ask decides on errors", debug, session, "    debugger_.set_break_on_error(std::ranges::find(break_on_error_, true) != break_on_error_.end());", "    debugger_.set_break_on_error(on);"),
	("a stop does not say whose it is", debug, session, "        if (by[owner]) stopped_by_.push_back(BreakpointOwner(owner));\n", "        (void)owner;\n"),
	("stops are not counted", debug, session, "    ++script_stops_;\n", ""),
	("the agent's stay when MCP goes off", debug, session, "    clear_script_breakpoints(owner);\n", ""),
	("its break on errors stays when MCP goes off", debug, session, "    set_break_on_script_error(false, owner);\n", ""),
	("MCP goes off and nothing goes with it", debug, server, "        session_.forget_debugging(EditorSession::BreakpointOwner::Agent);\n", ""),
	("whose condition holds is not asked", debug, session, "(condition && debugger_.holds(condition.value()))", "bool(condition)"),
	("who breaks on errors is not told", debug, session, "StopReason::Error) by = break_on_error_;", "StopReason::Error) by = {};"),
	("who asked for a break is not told", debug, session, "StopReason::Break) by = break_asked_;", "StopReason::Break) by = {};"),
	("a stop's line lacks the error", debug, session, "    if (!stop->message.empty()) line += ", "    if (false) line += "),
	("the place has raw bytes", debug, session, 'return remote::escape_bytes(stop->line > 0 ? name + ":" + std::to_string(stop->line) : name, false);', 'return stop->line > 0 ? name + ":" + std::to_string(stop->line) : name;'),
	("the line has the error's raw bytes", debug, session, "remote::escape_bytes(remote::cut_text(stop->message, scripting::max_debug_text), false)", "std::string(remote::cut_text(stop->message, scripting::max_debug_text))"),
	("another project keeps the agent's switch", debug, session, "        forget_debugging(BreakpointOwner::Agent);", "        "),
	("a break asked for stays when MCP goes off", debug, session, " == break_asked_.end()) debugger_.forget_break();", " == break_asked_.end()) {}"),
	("the person's break goes too", debug, session, "    if (std::ranges::find(break_asked_, true) == break_asked_.end()) debugger_", "    debugger_"),
	("command_run is not refused", debug, tools, "        if (auto free = s.not_stopped(); !free && !runs_while_stopped(id)) return ToolResult::error(free.error().message);\n", ""),
	("commands_list does not say so", debug, tools, "            else if (auto free = s.not_stopped(); !free && !runs_while_stopped(info.id)) entry", "            else if (auto free = s.not_stopped(); false) entry"),
	("a command more is allowed", debug, tools, '"Window.ScriptPerformanceRecent", "Window.ScriptDebugger",\n    };', '"Window.ScriptPerformanceRecent", "Window.ScriptDebugger", "Edit.HideSelected", "Edit.Duplicate", "Edit.Delete",\n    };'),
	("debug_continue is refused at a stop", debug, tools, '"debug_breakpoints", "debug_continue"};', '"debug_breakpoints"};'),
	("debug_breakpoints is refused at a stop", debug, tools, '"command_run", "debug_breakpoints", ', '"command_run", '),
	("into steps over", debug, tools, 'how == "into" ? Resume::Into', 'how == "into" ? Resume::Over'),
	("out steps over", debug, tools, 'how == "out" ? Resume::Out', 'how == "out" ? Resume::Over'),
	("a finished tick is not told", debug, tools, '? "tick finished" : "goes on"', '? "goes on" : "goes on"'),
	("a step's answer has no place", debug, tools, "        const Json state = debug_json(0);", "        const Json state = Json::object();"),
	("the frame is not used", debug, tools, "const auto page = debugger.children(frame, path, cursor, limit);", "const auto page = debugger.children(0, path, cursor, limit);"),
	("a page starts at the front", debug, tools, "debugger.children(frame, path, cursor, limit)", "debugger.children(frame, path, 0, limit)"),
	("the stack starts at the front", debug, tools, "debugger.stack(cursor, 100)", "debugger.stack(0, 100)"),
	("a misspelt name is not told", debug, tools, '            result.set("unknown", true);\n', ""),
	("bytes are not escaped in texts", debug, tools, "    const bool plain = remote::is_utf8(text);", "    const bool plain = true;"),
	("bytes are not escaped in paths", debug, tools, '{"path", remote::escape_bytes(value.path, false)}', '{"path", value.path}'),
	("a text is cut within a character", debug, writer, "0xc0) == 0x80) --end;", "0xc0) == 0x100) --end;"),
	("a cut is not told", debug, tools, '    if (cut) note("cut");\n', ""),
	("a line that moved is not told", debug, view, "point.place.spot == Spot::Moved)", "false)"),
	("on_stop is not told", debug, view, "    if (point.place.on_stop) why", "    if (false) why"),
	("a condition's failures are not told", debug, tools, '        if (point.use.failed) result.set("failed", point.use.failed);\n', ""),
	("why a condition failed is not told", debug, tools, "        if (!point.use.problem.empty()) put_text", "        if (false) put_text"),
	("the older running text is not told", debug, tools, '            if (report.running_text_older) entry.set("running_text_older", true);\n', ""),
	("the stop does not say it either", debug, tools, "        if (s.script_breakpoints(s.script_stop()->script).running_text_older) result", "        if (false) result"),
	("a refused call sets the switch", debug, tools, "        std::string script;\n        if (arguments.find(\"script\")) {", "        std::string script;\n        if (on_error) s.set_break_on_script_error(on_error->as_bool(), Owner::Agent);\n        if (arguments.find(\"script\")) {"),
	("a stop is in no tool's log line", debug, tools, '        return ", stopped at " + s.script_stop_line();', "        return {};"),
	("a stop in a tool's line is logged again", hidden, ui, "    void stop_logged() override { ui.stops_logged = ui.session.script_stops(); }\n", ""),
	("a stop between frames is not logged", hidden, commands, "    if (!logged) log(Severity::Info, \"Stopped at \"", "    if (false) log(Severity::Info, \"Stopped at \""),
	("the last backslash is not doubled", remote, writer, "if (backslashes && u == '\\\\') out += '\\\\';", ""),
	("bytes are cut out", remote, writer, "        if (!length) out += '\\\\', out += std::to_string(u);", "        if (!length) out += '\\\\';"),
	("a tool is said to only read", remote, table, 'R"(},"required":["how"],"additionalProperties":false})",\n             true, true}', 'R"(},"required":["how"],"additionalProperties":false})",\n             false, true}'),
]
def run(test):
	extra = " engine_editor engine_mcp" if test is hidden else ""
	if subprocess.run(f'cmd /c "tools\\msvc.cmd cmake --build {build} --target {test[0]}{extra} > {log} 2>&1"').returncode: return "DOES NOT BUILD"
	try: out = subprocess.run([test[0] + ".exe", *test[1:]], cwd=f"{build}/bin", executable=f"{build}/bin/{test[0]}.exe", capture_output=True, text=True, errors="replace", timeout=120)
	except subprocess.TimeoutExpired: return "HANGS (killed after 120 s)"
	failed = re.findall(r"^\[FAIL\] (\w+)", out.stdout + out.stderr, re.M)
	if failed: return ", ".join(failed)
	return "NOT NOTICED" if out.returncode == 0 else f"the program ended with {out.returncode & 0xffffffff:#x}"
for name, test, path, old, new in parts:
	with open(path, encoding="utf-8", newline="") as file: assert file.read().count(old) == 1, name
for name, test, path, old, new in parts:
	if len(sys.argv) > 2 and not any(word in name for word in sys.argv[2:]): continue
	with open(path, encoding="utf-8", newline="") as file: text = file.read()
	try:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text.replace(old, new))
		result = run(test)
	finally:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text)
	print(f"{name} -> {result}", flush=True)
print(f"all put back, no test may fail -> {run(debug)}, {run(hidden)}, {run(remote)}")
