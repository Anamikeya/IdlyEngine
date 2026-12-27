# Milestone 13, slice 3c: parts of the stopped run broken on purpose, one at a time, to see that a test fails for each, as
# mutations.py did for slice 3a. Each change is made, editor_debug_tests is built and run, and the file is put back.
#   python -I docs/evidence/m13-debug/stopping_mutations.py <build log> [a word of a part's name]...       from the repository's root
import ctypes, re, subprocess, sys

# Some of these may end in a crash: no dialog for it, here or in what is started from here.
ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)

log = sys.argv[1]
build = "build-m8-windows-msvc-release"
session, fiber, tools, main = (f"Engine/Editor/src/{name}.cpp" for name in ("EditorSession", "tick_fiber", "RemoteTools", "Main"))
play, runtime = "Engine/Runtime/src/play_session.cpp", "Engine/Scripting/src/script_runtime.cpp"
inspector, commands = "Engine/Editor/src/ui/InspectorPanel.cpp", "Engine/Editor/src/ui/CommandUI.cpp"
recorder, debugger = "Engine/Scripting/src/script_recorder.h", "Engine/Scripting/src/script_debugger.cpp"
def ungated(name, function, answer="free"):
	return (f"{name} is not refused", session, f"EditorSession::{function} {{\n    if (auto free = not_stopped(); !free) return {answer};\n", f"EditorSession::{function} {{\n")
parts = [
	("the fiber keeps its own floating-point mode", fiber, "_mm_setcsr(", "(void)("),
	("the refusal is never given", session, "    if (script_stop()) return fail(ErrorCode::InvalidState, \"stopped at", "    if (false) return fail(ErrorCode::InvalidState, \"stopped at"),
	ungated("play", "play()"),
	ungated("pause", "pause()"),
	ungated("step", "step()"),
	ungated("a command", "execute(commands::Command cmd, std::string_view label)", "free.error()"),
	ungated("a group of commands", "execute(std::span<const commands::Command> batch, std::string_view label)", "free.error()"),
	ungated("a transaction", "begin_transaction(std::string name)"),
	ungated("what only editing allows", "editing_only(const char *action) const"),
	ungated("a rescan", "rescan_assets()"),
	ungated("packaging", "begin_package(const std::filesystem::path &folder)"),
	ungated("another project", "open_project(const std::filesystem::path &root)"),
	("the game is handed out", session, "return play_ && !script_stop() ? play_->game() : nullptr;", "return play_ ? play_->game() : nullptr;"),
	("a frame changes the run", session, "const bool stopped = script_stop() != nullptr;", "const bool stopped = false;"),
	("input reaches the stopped tick", session, "    if (script_stop()) input_dropped_ = true;\n    else if (play_)", "    if (play_)"),
	("what was held stays held", session, "    if (release) play_->set_input({});", "    if (release && !play_) play_->set_input({});"),
	("a saved script waits for nothing and is forgotten", session, "        reload_waits_ = true;\n", ""),
	("fields are asked of the runtime", session, "    if (script_stop()) return debugger_.field(id, name);\n", ""),
	("a stopped tick is not run to its end", session, "    while (play_ && play_->tick_unfinished()) {", "    while (false) {"),
	("it goes on instead of being aborted", session, "        debugger_.resume(scripting::Resume::Abort);\n", ""),
	("the session's end forgets the stopped tick", session, "    if (script_stop()) replace_run(nullptr); // Nothing", "    // Nothing"),
	("a new run has no debugger", session, "    play_ = std::move(started.value());\n    attach_debugger();\n", "    play_ = std::move(started.value());\n"),
	("a loaded scene has no debugger", session, "    play_ = std::move(next);\n    attach_debugger();\n", "    play_ = std::move(next);\n"),
	("a step at the tick's end plays on", session, "const bool pause = debugger_.stepping() || ", "const bool pause = "),
	("a step goes on into the next tick", session, "    debugger_.forget_step();\n    const bool release", "    const bool release"),
	("a pause asked for is forgotten", session, "std::exchange(pause_after_, false)", "false"),
	("the view is not written at the tick's end", session, "    if (auto *running = play_->game()) running->update_view();\n", ""),
	("breakpoints are not judged again", session, "texts_revision() != texts_placed_) place_breakpoints();", "texts_revision() != texts_placed_) {}"),
	("breakpoints are judged by the saved text", session, "const std::string text = running.text ? *running.text : saved", "const std::string text = saved"),
	("the running text is never older", session, "report.running_text_older = running.text &&", "report.running_text_older = false && running.text &&"),
	("breakpoints outlive their project", session, "    if (project_ != root) clear_script_breakpoints();", "    if (false) clear_script_breakpoints();"),
	("time left over is played", play, "    accumulated_ = {};\n    slow_updates_in_row_ = 0;\n    slow_time", "    slow_updates_in_row_ = 0;\n    slow_time"),
	("a stopped update goes on with the next tick", play, "        if (!run_tick(Owed::Update)) return;\n", "        run_tick(Owed::Update);\n"),
	("frames blend while it is stopped", play, "if (paused_ || tick_unfinished()) return 1;", "if (paused_) return 1;"),
	("stopped time is the tick's", play, "    stopped_for_ += std::chrono::steady_clock::now() - stopped_since_;\n", ""),
	("stopped time is recorded", recorder, "left_out_ += raw_now() - held_since_;", ""),
	("the runtime may be called while stopped", runtime, "	if (impl_->held) return 0;\n", ""),
	("one instance may be called while stopped", runtime, "	if (impl_->held) return false;\n", ""),
	("a script may be reloaded while stopped", runtime, "	if (impl_->held) return stopped_error(\"cannot reload a script\");\n", ""),
	("an instance may go while stopped", runtime, "	if (impl_->held) return;\n	if (const auto found", "	if (const auto found"),
	("MCP plays on past a stop", tools, "            if (s.script_stop()) { // In a script", "            if (false) { // In a script"),
	("MCP refuses nothing by itself", tools, "        if (auto free = session_.not_stopped(); !free) return ToolResult::error(free.error().message);\n", "        {}\n"),
	("an animation graph may be saved", session, "        if (auto free = not_stopped(); !free) return free; // An asset the run reads", "        // An asset the run reads"),
	("finished imports do not wait", session, "    if (script_stop()) return finished;", "    if (false) return finished;"),
	("a drag goes on past a stop", session, "    transaction_depth_ = 0; drag_start_.clear(); // A drag in the run", "    // A drag in the run"),
	("a pose may be set", session, "    if (script_stop()) return;\n    if (pose)", "    if (pose)"),
	("a material's draft may be dropped", session, "    if (script_stop()) return;\n    if (material_drafts_", "    if (material_drafts_"),
	("an effect's draft may be dropped", session, "if (!script_stop()) effect_drafts_.erase(id);", "effect_drafts_.erase(id);"),
	("what is gone stays selected", session, "    reconcile(); // Entities may have gone earlier in the tick.\n", ""),
	("a deleted script keeps its breakpoints", session, "    if (wanted.empty()) { // Also", "    if (wanted.empty() && source) { // Also"),
	("a module that failed is the running text", runtime, "				if (!r.keep_texts || ran) return;", "				return;"),
	("the Inspector has no running value", inspector, "if (stopped() && details_targets.size() == 1)", "if (false)"),
	("a step writes an empty line in the log", commands, "log(Severity::Success, \"Stepped one tick\");", "log(Severity::Success, \"\"), log(\"Stepped one tick\"), log(Severity::Success, \"\");"),
	("the window's end does not stop the run", main, "        if (session.script_stop()) {\n", "        if (false) {\n"),
]
def run():
	built = subprocess.run(f'cmd /c "tools\\msvc.cmd cmake --build {build} --target editor_debug_tests > {log} 2>&1"').returncode
	if built: return "DOES NOT BUILD"
	try: out = subprocess.run(["editor_debug_tests.exe"], cwd=f"{build}/bin", executable=f"{build}/bin/editor_debug_tests.exe", capture_output=True, text=True, errors="replace", timeout=90)
	except subprocess.TimeoutExpired: return "HANGS (killed after 90 s)"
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
