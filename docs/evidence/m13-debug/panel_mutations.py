# Milestone 13, slice 3e: parts of the Script Debugger broken on purpose, one at a time, to see that a test fails for each, as
# mcp_mutations.py did for slice 3d. Each change is made, the test program is built and run, and the file is put back.
#   python -I docs/evidence/m13-debug/panel_mutations.py <build log> [a word of a part's name]...       from the repository's root
import ctypes, re, subprocess, sys

ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002) # No dialog for a crash, here or in what is started from here.

log = sys.argv[1]
build = "build-m8-windows-msvc-release"
view, commands, tools, session = (f"Engine/Editor/src/{name}.cpp" for name in ("ScriptDebugView", "EditorCommands", "RemoteTools", "EditorSession"))
panel, script, ui, window = (f"Engine/Editor/src/ui/{name}.cpp" for name in ("ScriptDebugPanel", "ScriptPanel", "CommandUI", "EditorUI"))
debug, keys, work = ["editor_debug_tests"], ["editor_ux_tests"], ["editor_debug_tests", "--run", "a_debugging_session_by_clicks_and_keys_keeps_unsaved_text"]
shared = ["editor_remote_tests", "--run", "the_users_breakpoint_reached_by_an_agents_step_opens_the_debugger"]
parts = [
	("a changed line is a new one", debug, view, "            if (last + 1 < next) map[i] = ++last;", "            if (false) map[i] = ++last;"),
	("line ends count", debug, view, "        if (!line.empty() && line.back() == '\\r') line.remove_suffix(1);\n", ""),
	("breakpoints do not follow", debug, view, "        if (moved != had) (void)", "        if (false) (void)"),
	("an agent's follow too", debug, view, "        const auto had = session.wanted_breakpoints(script, Owner::Person);\n        if (had.empty()) continue;", "        const auto had = session.wanted_breakpoints(script, Owner::Agent);\n        if (had.empty()) continue;"),
	("a line that is gone is not told", debug, view, "                    notes_.push_back(", "                    (void)("),
	("made again every frame", debug, view, "    if (stop != stop_seen_ || ", "    if (session.script_stop() || stop != stop_seen_ || "),
	("the running text is never older", debug, view, "            older_ = texts.running && texts.running != texts.saved;\n        }", "        }"),
	("the saved text is shown", debug, view, "        if (texts.running) text = std::move(*texts.running);", "        if (texts.saved) text = std::move(*texts.saved);"),
	("the caller has the top's values", debug, view, "children(frame_, path,", "children(0, path,"),
	("self comes first", debug, view, 'return value.name != "self"; });', 'return !value.name.empty(); });'),
	("self is closed", debug, view, "    if (!stopped_) {\n        headline_.clear();", "    open_.erase(\"self\");\n    if (!stopped_) {\n        headline_.clear();"),
	("a text keeps its line ends", debug, view, "        if (c == '\\n') out += \"\\\\n\";", "        if (c == '\\n') out += c;"),
	("a long text is not cut", debug, view, "            if (text.size() > row_text || value.cut) {", "            if (value.cut) {"),
	("more does not come", debug, view, "    shown += page;\n", "    shown += 0;\n"),
	("no row offers more", debug, view, "    if (!more && first <= wanted) return;", "    if (first <= wanted) return;"),
	("a refused line keeps its breakpoint", debug, view, "        (void)session.set_script_breakpoints(script, had);\n", ""),
	("one asked for at a comment stays there", debug, view, "    if (goes == line) return Toggled{true, line};", "    if (goes) return Toggled{true, goes};"),
	("a condition is put beside the one there", debug, view, "    std::erase_if(wanted, [&](const auto &point) { return at_line.contains(point.line); });\n    wanted.push_back({line, condition});", "    wanted.push_back({line, condition});"),
	("a click takes the agent's", debug, view, "            remove(session, script, line, Owner::Person);", "            remove(session, script, line, Owner::Agent);"),
	("a condition marks the whole line", debug, view, "(first || mark.conditional) && !row.condition.empty()", "((void)first, mark.conditional || !row.condition.empty())"),
	("counts are not looked at", debug, view, "                point.use = *use;\n", ""),
	("counts are looked at every frame", debug, view, "(now >= use_at_ || stop != stop_seen_ || ", "(true || "),
	("an agent's are remembered", debug, view, "        for (auto &point : session.wanted_breakpoints(script, Owner::Person)) all.push_back", "        for (auto &point : session.wanted_breakpoints(script, Owner::Agent)) all.push_back"),
	("those of a missing script are dropped", debug, view, "        for (auto &point : points) missing_.push_back({script, std::move(point)});\n", ""),
	("one file for one project", debug, view, "    auto projects = read();\n    const auto folder", "    std::vector<Project> projects;\n    const auto folder"),
	("another file is read as one", debug, view, "    if (lines.front() != \"ENGINE_BREAKPOINTS 1\") return projects;\n", ""),
	("an agent runs the user's commands", debug, tools, '"Help.", "Play.", "Debug."};', '"Help.", "Play."};'),
	("breakpoints do not say they changed", debug, session, "    ++breakpoints_revision_;\n    std::vector<int> lines;", "    std::vector<int> lines;"),
	("the keys are the Script Debugger's alone", keys, commands, "    if (focused == context::script_editor || focused == context::script_debugger) stack", "    if (focused == context::script_debugger) stack"),
	("the view under the mouse comes first", keys, commands, "    if (hovered == context::viewport) stack.push_back(context::viewport);\n    if (!focused.empty()", "    if (hovered == context::viewport) stack.insert(stack.begin(), context::viewport);\n    if (!focused.empty()"),
	("the keys work everywhere", keys, commands, "    if (focused == context::script_editor || focused == context::script_debugger) stack", "    stack"),
	("a key does not work while typing", keys, commands, '"Script debugger", debugger, {chord(Key::F10)}, false, false, true}', '"Script debugger", debugger, {chord(Key::F10)}}'),
	("a new text is run before the breakpoints follow", debug, session, "    if (on_script_texts_changed) on_script_texts_changed();\n", ""),
	("the window does not let them follow in time", shared, window, "    session.on_script_texts_changed = [this] { script_debug.follow(session); };", "    session.on_script_texts_changed = {};"),
	("a stop an agent's step ran into opens nothing", shared, ui, "    if (const auto by = session.stopped_by(); by.empty() ? ", "    if (const auto by = session.stopped_by(); logged ? false : by.empty() ? "),
	("the end of an agent's step opens the panel", shared, ui, "by.empty() ? !logged : ", "by.empty() ? true : "),
	("an agent's own stop opens the panel", shared, ui, "by.empty() ? !logged : std::ranges::find(by, EditorSession::BreakpointOwner::Person) != by.end()", "by.empty() ? !logged : true"),
	("those of a script that is back are not set", debug, view, "    if (!missing_.empty() && catalogue_ != session.catalogue_revision()) (void)set_missing(session);", ""),
	("those of a missing script cannot be forgotten", debug, view, "    write_ |= !missing_.empty();\n    missing_.clear();", "    missing_.clear();"),
	("Out steps into", work, panel, "go_on_from_stop(scripting::Resume::Out)", "go_on_from_stop(scripting::Resume::Into)"),
	("a stop does not open the panel", work, ui, "        show_debugger = true;\n", ""),
	("Into continues", work, panel, "go_on_from_stop(scripting::Resume::Into)", "go_on_from_stop()"),
	("Over goes into nothing", work, panel, 'bind("Debug.StepOver", [this] { go_on_from_stop(scripting::Resume::Over); }', 'bind("Debug.StepOver", [this] { go_on_from_stop(); }'),
	("a typed line is taken for a saved one", work, panel, "    const int line = line_before(e.lines, typed_line);", "    const int line = typed_line;"),
	("clicks in the column do nothing", work, panel, "column_clicked = line;\n", ";\n"),
	("the condition is not taken", work, panel, "menu_line, menu_condition.data());", "menu_line, {});"),
	("the x removes nothing", work, panel, "        script_debug.remove(session, removed->script, removed->line, removed->owner);\n", ""),
	("the stopped script is opened over the typed text", work, panel, "        const bool another = debug_text_from != view.source();\n", "        const bool another = debug_text_from != view.source();\n        if (script_edit.text) script_edit.text->SetText(view.source());\n"),
]
def run(test):
	extra = " engine_editor engine_mcp" if test is shared else " engine_editor" if test is work else ""
	if subprocess.run(f'cmd /c "tools\\msvc.cmd cmake --build {build} --target {test[0]}{extra} > {log} 2>&1"').returncode: return "DOES NOT BUILD"
	only = test[1:]
	try: out = subprocess.run([test[0] + ".exe", *only], cwd=f"{build}/bin", executable=f"{build}/bin/{test[0]}.exe", capture_output=True, text=True, errors="replace", timeout=180)
	except subprocess.TimeoutExpired: return "HANGS (killed after 180 s)"
	failed = re.findall(r"^\[FAIL\] (\w+)", out.stdout + out.stderr, re.M)
	if failed:
		step = re.search(r"--ui-steps, (.*)", out.stdout + out.stderr) if test is work else None
		return ", ".join(failed) + (f" ({step.group(1).strip()})" if step else "")
	return "NOT NOTICED" if out.returncode == 0 else f"the program ended with {out.returncode & 0xffffffff:#x}"
bad = False
for name, test, path, old, new in parts:
	with open(path, encoding="utf-8", newline="") as file: count = file.read().count(old)
	if count != 1: print(f"{name}: found {count} times in {path}"); bad = True
if bad: sys.exit(1)
for name, test, path, old, new in parts:
	if len(sys.argv) > 2 and not any(word in name for word in sys.argv[2:]): continue
	with open(path, encoding="utf-8", newline="") as file: text = file.read()
	try:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text.replace(old, new))
		result = run(test)
	finally:
		with open(path, "w", encoding="utf-8", newline="") as file: file.write(text)
	print(f"{name} -> {result}", flush=True)
print(f"all put back, no test may fail -> {run(debug)}, {run(keys)}, {run(shared)}", flush=True)
