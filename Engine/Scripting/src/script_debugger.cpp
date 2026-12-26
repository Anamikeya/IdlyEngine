#include "engine/scripting/script_debugger.h"

#include "engine/scripting/script_runtime.h"

#include <engine_lua_budget.h>
#include <lua.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <limits>
#include <utility>

namespace engine::scripting {

namespace {

constexpr std::ptrdiff_t anywhere = std::numeric_limits<std::ptrdiff_t>::max();

// The sandbox's own pcall, xpcall...: no line of a script.
bool is_sandbox(std::string_view source) { return source == "=sandbox"; }

// As the runtime names scripts: "@/Game/Scripts/Gate" is one's; a text given to load() has only its short name.
std::string script_name(const lua_Debug& at)
{
	const std::string_view source(at.source, at.srclen);
	if (!source.empty() && (source[0] == '@' || source[0] == '=')) return std::string(source.substr(1));
	return at.short_src;
}

// The error in the state's first place, without converting it there.
std::string message_of(lua_State* L)
{
	switch (lua_type(L, 1)) {
	case LUA_TSTRING: {
		std::size_t length = 0;
		const char* text = lua_tolstring(L, 1, &length);
		return std::string(text, length);
	}
	case LUA_TNUMBER: {
		char text[40];
		if (lua_isinteger(L, 1)) std::snprintf(text, sizeof text, "%lld", static_cast<long long>(lua_tointeger(L, 1)));
		else std::snprintf(text, sizeof text, "%.14g", static_cast<double>(lua_tonumber(L, 1)));
		return text;
	}
	default: return std::string("(the error is a ") + lua_typename(L, lua_type(L, 1)) + " value, not a message)";
	}
}

} // namespace

const char* to_string(StopReason reason) noexcept
{
	switch (reason) {
	case StopReason::Breakpoint: return "breakpoint";
	case StopReason::Step: return "step";
	case StopReason::Break: return "break";
	case StopReason::Error: return "script error";
	}
	return "unknown";
}

ScriptDebugger::ScriptDebugger(Pause pause) : pause_(std::move(pause)) {}

ScriptDebugger::~ScriptDebugger() { attach(nullptr); }

void ScriptDebugger::attach(ScriptRuntime* runtime)
{
	step_ = Step::None;
	if (runtime_ && runtime_ != runtime) {
		runtime_->watch(DebugEvents::None);
		runtime_->set_debug_hook(nullptr);
	}
	runtime_ = runtime;
	if (!runtime_) return;
	runtime_->set_debug_hook(this);
	arm();
}

void ScriptDebugger::set_breakpoints(std::string_view script, std::vector<int> lines)
{
	std::sort(lines.begin(), lines.end());
	lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
	lines.erase(lines.begin(), std::upper_bound(lines.begin(), lines.end(), 0));
	if (lines.empty()) {
		if (const auto known = breakpoints_.find(script); known != breakpoints_.end()) breakpoints_.erase(known);
	} else {
		breakpoints_.insert_or_assign(std::string(script), std::move(lines));
	}
	marked_.reset();
	for (const auto& [name, marks] : breakpoints_)
		for (const int line : marks) marked_.set(static_cast<std::size_t>(line) % marked_.size());
	arm();
}

void ScriptDebugger::clear_breakpoints()
{
	breakpoints_.clear();
	marked_.reset();
	arm();
}

void ScriptDebugger::break_next()
{
	step_ = Step::Break;
	limit_ = anywhere;
	arm();
}

void ScriptDebugger::resume(Resume how) noexcept
{
	if (stop_) resume_ = how;
}

void ScriptDebugger::arm()
{
	if (!runtime_) return;
	if (step_ == Step::Over || step_ == Step::Out) runtime_->watch(DebugEvents::LinesAndCalls);
	else runtime_->watch(step_ != Step::None || !breakpoints_.empty() ? DebugEvents::Lines : DebugEvents::None);
}

void ScriptDebugger::on_line(const DebugPlace& place) noexcept
{
	const int line = place.at->currentline;
	const bool marked = line > 0 && marked_[static_cast<std::size_t>(line) % marked_.size()];
	const bool stepped = step_ != Step::None && (limit_ == anywhere || engine_lua_frame(place.state) <= limit_);
	if (!marked && !stepped) return;
	if (!lua_getinfo(place.state, "S", place.at)) return;
	const std::string_view source(place.at->source, place.at->srclen);
	if (is_sandbox(source)) return;
	const auto is_breakpoint = [&] {
		if (!marked || source.empty() || source[0] != '@') return false;
		const auto lines = breakpoints_.find(source.substr(1));
		return lines != breakpoints_.end() && std::binary_search(lines->second.begin(), lines->second.end(), line);
	};
	StopReason reason = step_ == Step::Break ? StopReason::Break : StopReason::Step;
	if (is_breakpoint()) reason = StopReason::Breakpoint;
	else if (!stepped) return;
	try {
		stop({reason, script_name(*place.at), line, place.entity, place.callback, {}}, engine_lua_frame(place.state));
	} catch (...) { // No memory to say where: the script goes on.
	}
}

// Of a step over or out: a function called where the one it began in was, or further up, means that one is gone, though no
// line of its caller has run since (g() of "f(); g()" after a step at f's end, and f's "return g()"). From then on only
// what is above this call will do.
void ScriptDebugger::on_call(const DebugPlace& place) noexcept
{
	if (step_ != Step::Over && step_ != Step::Out) return;
	if (const std::ptrdiff_t frame = engine_lua_frame(place.state); frame <= limit_) limit_ = frame - 1;
}

void ScriptDebugger::on_error(const DebugPlace& place) noexcept
{
	if (!break_on_error_) return;
	try {
		DebugStop failed{StopReason::Error, {}, 0, place.entity, place.callback, message_of(place.state)};
		lua_Debug at{};
		for (int level = 1; lua_getstack(place.state, level, &at); ++level) {
			if (!lua_getinfo(place.state, "Sl", &at) || at.currentline <= 0 || is_sandbox({at.source, at.srclen})) continue;
			failed.script = script_name(at);
			failed.line = at.currentline;
			const std::string where = std::string(at.short_src) + ":" + std::to_string(at.currentline) + ": ";
			if (failed.message.starts_with(where)) failed.message.erase(0, where.size());
			break;
		}
		stop(failed, anywhere);
	} catch (...) {
	}
}

void ScriptDebugger::on_call_end() noexcept
{
	// The function the step began in is gone, and the next call begins at the same place of the stack.
	if (step_ == Step::Over || step_ == Step::Out) step_into();
}

void ScriptDebugger::step_into()
{
	step_ = Step::Into;
	limit_ = anywhere;
	arm();
}

void ScriptDebugger::on_runtime_gone() noexcept
{
	runtime_ = nullptr;
	step_ = Step::None;
}

void ScriptDebugger::stop(const DebugStop& stop, std::ptrdiff_t frame) noexcept
{
	// Leaving the stack of a C++ handler that runs could mix its exception up with those of the host.
	if (stop_ || std::current_exception()) return;
	step_ = Step::None;
	stop_ = &stop;
	resume_ = Resume::Continue;
	try {
		pause_(stop);
	} catch (...) { // Not over Lua's stack.
	}
	stop_ = nullptr;
	// A break asked for meanwhile stays, unless resume() says how to go on.
	switch (resume_) {
	case Resume::Continue: break;
	case Resume::Over: step_ = Step::Over, limit_ = frame; break;
	case Resume::Out: step_ = Step::Out, limit_ = frame - 1; break;
	case Resume::Into: step_into(); break;
	case Resume::Abort:
		step_ = Step::None;
		if (runtime_) runtime_->abort_calls();
		break;
	}
	arm();
}

} // namespace engine::scripting
