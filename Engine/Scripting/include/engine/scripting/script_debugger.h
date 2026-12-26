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

#include <engine/scripting/script_debug_hook.h>

#include <bitset>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting {

class ScriptRuntime;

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
	// `pause` must not throw; the script goes on if it does.
	using Pause = std::function<void(const DebugStop& stop)>;
	explicit ScriptDebugger(Pause pause);
	~ScriptDebugger() override;
	ScriptDebugger(const ScriptDebugger&) = delete;
	ScriptDebugger& operator=(const ScriptDebugger&) = delete;

	// The runtime whose scripts it stops, or null. A step or a break asked for is forgotten, breakpoints stay. A runtime that
	// ends first detaches itself, and so does one that another debugger is attached to. Not from inside a call, but null.
	void attach(ScriptRuntime* runtime);

	// The lines of one script or module to stop at, in place of those it had. By canonical name, loaded or not. These
	// four may be called at any time, from inside a call and while stopped too.
	void set_breakpoints(std::string_view script, std::vector<int> lines);
	void clear_breakpoints();
	// Off at first.
	void set_break_on_error(bool on) noexcept { break_on_error_ = on; }
	// Stops at the next line of any script.
	void break_next();

	// While stopped, how to go on once the pause function returns; Continue when it is not called. Else it does nothing.
	void resume(Resume how) noexcept;
	[[nodiscard]] bool attached() const noexcept { return runtime_ != nullptr; }
	// Null while no script is stopped.
	[[nodiscard]] const DebugStop* stopped() const noexcept { return stop_; }

private:
	enum class Step : std::uint8_t { None, Break, Into, Over, Out };
	void on_line(const DebugPlace& place) noexcept override;
	void on_call(const DebugPlace& place) noexcept override;
	void on_error(const DebugPlace& place) noexcept override;
	void on_call_end() noexcept override;
	void on_runtime_gone() noexcept override;
	void stop(const DebugStop& stop, std::ptrdiff_t frame) noexcept;
	void step_into();
	void arm();

	Pause pause_;
	ScriptRuntime* runtime_ = nullptr;
	std::map<std::string, std::vector<int>, std::less<>> breakpoints_; // Sorted, none empty.
	std::bitset<1024> marked_; // Every script's lines, by their last ten bits: what every line that runs is asked first.
	bool break_on_error_ = false;
	Step step_ = Step::None;
	// Of a step: the furthest function up the stack it may stop in, by engine_lua_frame().
	std::ptrdiff_t limit_ = 0;
	const DebugStop* stop_ = nullptr;
	Resume resume_ = Resume::Continue;
};

} // namespace engine::scripting
