#pragma once

// Stops a running script at a breakpoint, a step or an uncaught error (Milestone 13, part 3; docs/MILESTONE_13_PLAN.md, 2.3).
// A library of its own, engine_script_debug, for the editor: the player does not hold it.
//
// A stop is a call of the function the debugger was made with, made from inside the script, between two of its lines. The
// script goes on when it returns, the way resume() said. How the host waits meanwhile is its own business: the editor
// leaves the tick's stack for its loop.
//
// Where it can stop, and where not: script_debug_hook.h. A run with stops is the run without them: same results, same
// instructions counted, same budget stops. Not promised, once lines are looked at (a breakpoint, a step or a break asked
// for), for a script that
//   - overflows Lua's stack: each look needs 20 free places of it, so the error comes some calls earlier and at another
//     line (measured: script_debug_tests, a_stack_overflow_comes_earlier_when_armed);
//   - asks for memory in use, or has weak tables: the stack can grow, and a garbage collection comes, earlier (reasoned).

#include <engine/scripting/debug_values.h>
#include <engine/scripting/script_debug_hook.h>

#include <bitset>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting {

class DebugReader;
class ScriptRuntime;
struct EngineTypes;

enum class StopReason : std::uint8_t { Breakpoint, Step, Break, Error };
[[nodiscard]] const char* to_string(StopReason reason) noexcept;

struct DebugStop {
	StopReason reason = StopReason::Breakpoint;
	std::string script; // "/Game/Scripts/Gate"; a chunk made with load() has the name it got there.
	int line = 0;       // The line about to run; for an error the one that failed, 0 when it is not known.
	EntityId entity = 0;
	std::string callback;
	std::string message; // An error's, without the place in front.
	friend bool operator==(const DebugStop&, const DebugStop&) = default;
};

// How a stopped script goes on. The three steps stop again at a script's next line: Into at any, Over at one that is not
// inside a function this line called, Out at one after the function returned. When the callback ends first, as it does
// after an error: at the next line of any script that runs. A breakpoint on the way still stops.
// Abort ends this call and skips every later one, of later ticks too, until the world is stopped (ScriptWorld::stop, or
// ScriptRuntime::clear_abort). Only a stop may follow: entities whose start or event came meanwhile never get it.
enum class Resume : std::uint8_t { Continue, Into, Over, Out, Abort };

class ScriptDebugger final : private DebugHook {
public:
	// `pause` must not throw; the script goes on if it does. While it runs the runtime refuses calls and reloads
	// (ScriptRuntime::hold), and its time is not recorded.
	using Pause = std::function<void(const DebugStop& stop)>;
	explicit ScriptDebugger(Pause pause);
	~ScriptDebugger() override;
	ScriptDebugger(const ScriptDebugger&) = delete;
	ScriptDebugger& operator=(const ScriptDebugger&) = delete;

	// The runtime whose scripts it stops, or null. A step or a break asked for is forgotten, breakpoints stay. A runtime that
	// ends first detaches itself, and so does one that another debugger is attached to. Not from inside a call, but null.
	void attach(ScriptRuntime* runtime);

	// The lines of one script or module to stop at, in place of those it had. By canonical name, loaded or not, and as given:
	// ScriptLines says where code is. A line of `lines` that has conditions stops only when one of them holds.
	// These four may be called at any time, from inside a call and while stopped too.
	void set_breakpoints(std::string_view script, std::vector<int> lines, std::multimap<int, DebugCondition> conditions = {});
	void clear_breakpoints();
	// Of each breakpoint of a script, by line. A line that stays when the breakpoints are set again keeps `reached` and `stopped`.
	[[nodiscard]] std::vector<BreakpointUse> uses(std::string_view script) const;
	// Off at first.
	void set_break_on_error(bool on) noexcept { break_on_error_ = on; }
	// Stops at the next line of any script.
	void break_next();
	// The same as a step: for a host that steps a run that is not inside a callback.
	void step_next();
	// A step that goes on, past the end of its tick too. forget_step() ends it, so nothing stops for it; a break_next() stays.
	[[nodiscard]] bool stepping() const noexcept { return step_ != Step::None && step_ != Step::Break; }
	void forget_step();
	// Takes a break_next() back that has not stopped a script yet.
	void forget_break();
	// Whether anything could stop a script: a breakpoint, a step, a break asked for, or break on error.
	[[nodiscard]] bool armed() const noexcept;

	// While stopped, how to go on once the pause function returns; Continue when it is not called. Else it does nothing.
	void resume(Resume how) noexcept;
	[[nodiscard]] bool attached() const noexcept { return runtime_ != nullptr; }
	// Null while no script is stopped.
	[[nodiscard]] const DebugStop* stopped() const noexcept { return stop_; }

	// ---- Reading a stopped script (debug_values.h) ----
	// Each fails when no script is stopped. The state's memory, count and collector stay as they are. At most max_debug_page of
	// anything at once, and none of it is kept: ask again after the script went on.

	// The functions that run, from the one that stopped, which is the first of a script for an error too.
	[[nodiscard]] Result<DebugStack> stack(std::size_t first = 0, std::size_t count = 100) const;
	// What is in the value at `path`, seen from a function of the stack; without a path, what the function sees: its locals and
	// '...', its variables from outside, and "(globals)", which hold the script's own and not the engine's. A table of at most
	// 1,000 entries comes in the order of its keys, a larger one in its own. Something that has nothing in it gives an empty page.
	[[nodiscard]] Result<DebugPage> children(int frame, std::string_view path = {}, std::size_t first = 0, std::size_t count = 100) const;
	[[nodiscard]] Result<DebugValue> value(int frame, std::string_view path) const;
	// Whether a condition holds where the script stopped; not when it cannot be compared, or no script is stopped.
	[[nodiscard]] bool holds(const DebugCondition& condition) const;
	// What ScriptRuntime::field() answers while no script is stopped.
	[[nodiscard]] std::optional<Value> field(EntityId entity, std::string_view name) const;

private:
	enum class Step : std::uint8_t { None, Break, Into, Over, Out };
	void on_line(const DebugPlace& place) noexcept override;
	void on_call(const DebugPlace& place) noexcept override;
	void on_error(const DebugPlace& place) noexcept override;
	void on_call_end() noexcept override;
	void on_runtime_gone() noexcept override;
	struct Breakpoints {
		std::vector<BreakpointUse> lines; // By line, never empty.
		std::multimap<int, DebugCondition> conditions;
	};
	// Does the line that runs, of `source`, have a breakpoint whose condition holds?
	bool is_breakpoint(const DebugPlace& place, std::string_view source, int line);
	[[nodiscard]] Result<DebugReader> reader() const;
	[[nodiscard]] bool can_pause() const noexcept;
	void stop(const DebugStop& stop, const DebugPlace& place, std::ptrdiff_t frame) noexcept;
	void step_into();
	void arm();

	Pause pause_;
	ScriptRuntime* runtime_ = nullptr;
	std::unique_ptr<EngineTypes> types_; // Of runtime_.
	std::map<std::string, Breakpoints, std::less<>> breakpoints_;
	std::bitset<1024> marked_; // Every script's lines, by their last ten bits: what every line that runs is asked first.
	bool break_on_error_ = false;
	Step step_ = Step::None;
	// Of a step: the furthest function up the stack it may stop in, by engine_lua_frame().
	std::ptrdiff_t limit_ = 0;
	const DebugStop* stop_ = nullptr;
	const DebugPlace* place_ = nullptr; // Of the stop.
	Resume resume_ = Resume::Continue;
};

} // namespace engine::scripting
