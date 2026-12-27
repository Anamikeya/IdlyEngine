#include "engine/scripting/script_debugger.h"

#include "debug_reader.h"
#include "engine/scripting/script_runtime.h"

#include <engine_lua_budget.h>
#include <lua.h>

#include <algorithm>
#include <exception>
#include <limits>
#include <utility>

namespace engine::scripting {

namespace {

constexpr std::ptrdiff_t anywhere = std::numeric_limits<std::ptrdiff_t>::max();

// The error in the state's first place, without converting it there.
std::string message_of(lua_State* L)
{
	switch (lua_type(L, 1)) {
	case LUA_TSTRING: {
		std::size_t length = 0;
		const char* text = lua_tolstring(L, 1, &length);
		return std::string(text, length);
	}
	case LUA_TNUMBER: return number_text(L, 1);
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

ScriptDebugger::ScriptDebugger(Pause pause) : pause_(std::move(pause)), types_(std::make_unique<EngineTypes>()) {}

ScriptDebugger::~ScriptDebugger() { attach(nullptr); }

void ScriptDebugger::attach(ScriptRuntime* runtime)
{
	step_ = Step::None;
	if (runtime_ && runtime_ != runtime) {
		runtime_->watch(DebugEvents::None);
		runtime_->set_debug_hook(nullptr);
	}
	if (runtime_ != runtime) *types_ = {};
	runtime_ = runtime;
	if (!runtime_) return;
	runtime_->set_debug_hook(this);
	arm();
}

void ScriptDebugger::set_breakpoints(std::string_view script, std::vector<int> lines, std::multimap<int, DebugCondition> conditions)
{
	std::sort(lines.begin(), lines.end());
	lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
	lines.erase(lines.begin(), std::upper_bound(lines.begin(), lines.end(), 0));
	const std::vector<BreakpointUse> before = uses(script);
	if (lines.empty()) {
		if (const auto known = breakpoints_.find(script); known != breakpoints_.end()) breakpoints_.erase(known);
	} else {
		Breakpoints marks{{}, std::move(conditions)};
		for (const int line : lines) {
			const auto old = std::find_if(before.begin(), before.end(), [line](const BreakpointUse& use) { return use.line == line; });
			marks.lines.push_back(old != before.end() ? *old : BreakpointUse{line});
			marks.lines.back().failed = 0;
			marks.lines.back().problem.clear();
		}
		breakpoints_.insert_or_assign(std::string(script), std::move(marks));
	}
	marked_.reset();
	for (const auto& [name, marks] : breakpoints_)
		for (const auto& use : marks.lines) marked_.set(static_cast<std::size_t>(use.line) % marked_.size());
	arm();
}

std::vector<BreakpointUse> ScriptDebugger::uses(std::string_view script) const
{
	const auto known = breakpoints_.find(script);
	return known == breakpoints_.end() ? std::vector<BreakpointUse>{} : known->second.lines;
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

void ScriptDebugger::step_next() { step_into(); }

void ScriptDebugger::forget_step()
{
	if (!stepping()) return;
	step_ = Step::None;
	arm();
}

void ScriptDebugger::forget_break()
{
	if (step_ != Step::Break) return;
	step_ = Step::None;
	arm();
}

bool ScriptDebugger::armed() const noexcept { return runtime_ && (step_ != Step::None || break_on_error_ || !breakpoints_.empty()); }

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
	try {
		StopReason reason = step_ == Step::Break ? StopReason::Break : StopReason::Step;
		if (marked && is_breakpoint(place, source, line)) reason = StopReason::Breakpoint;
		else if (!stepped) return;
		stop({reason, script_name(*place.at), line, place.entity, place.callback, {}}, place, engine_lua_frame(place.state));
	} catch (...) { // No memory to say where: the script goes on.
	}
}

bool ScriptDebugger::is_breakpoint(const DebugPlace& place, std::string_view source, int line)
{
	if (source.empty() || source[0] != '@') return false;
	const auto known = breakpoints_.find(source.substr(1));
	if (known == breakpoints_.end()) return false;
	auto& [lines, conditions] = known->second;
	const auto use = std::lower_bound(lines.begin(), lines.end(), line, [](const BreakpointUse& a, int b) { return a.line < b; });
	if (use == lines.end() || use->line != line) return false;
	++use->reached;
	const auto [first, last] = conditions.equal_range(line);
	bool holds = first == last;
	std::string why_not;
	for (auto condition = first; condition != last && !holds; ++condition) {
		std::string problem;
		holds = DebugReader(place, *runtime_, *types_).holds(condition->second, problem);
		if (!problem.empty()) why_not = std::move(problem);
	}
	if (holds && can_pause()) ++use->stopped;
	else if (holds) use->problem = "the engine was handling an error of its own, and no script is stopped then";
	else if (!why_not.empty()) ++use->failed, use->problem = std::move(why_not);
	return holds;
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
		stop(failed, place, anywhere);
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

// ---- Reading ----

Result<DebugReader> ScriptDebugger::reader() const
{
	if (!stop_ || !runtime_) return fail(ErrorCode::InvalidState, "no script is stopped");
	return DebugReader(*place_, *runtime_, *types_);
}

Result<DebugStack> ScriptDebugger::stack(std::size_t first, std::size_t count) const
{
	const auto read = reader();
	return read ? read.value().stack(first, count) : read.error();
}

Result<DebugPage> ScriptDebugger::children(int frame, std::string_view path, std::size_t first, std::size_t count) const
{
	const auto read = reader();
	return read ? read.value().children(frame, path, first, count) : read.error();
}

Result<DebugValue> ScriptDebugger::value(int frame, std::string_view path) const
{
	const auto read = reader();
	return read ? read.value().value(frame, path) : read.error();
}

bool ScriptDebugger::holds(const DebugCondition& condition) const
{
	const auto read = reader();
	std::string problem;
	return read && read.value().holds(condition, problem);
}

std::optional<Value> ScriptDebugger::field(EntityId entity, std::string_view name) const
{
	const auto read = reader();
	return read ? read.value().field(entity, name) : std::nullopt;
}

// Leaving the stack of a C++ handler that runs could mix its exception up with those of the host.
bool ScriptDebugger::can_pause() const noexcept { return !stop_ && !std::current_exception(); }

void ScriptDebugger::stop(const DebugStop& stop, const DebugPlace& place, std::ptrdiff_t frame) noexcept
{
	if (!can_pause()) return;
	step_ = Step::None;
	stop_ = &stop;
	place_ = &place;
	resume_ = Resume::Continue;
	runtime_->hold(true);
	try {
		pause_(stop);
	} catch (...) { // Not over Lua's stack.
	}
	if (runtime_) runtime_->hold(false);
	stop_ = nullptr;
	place_ = nullptr;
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
