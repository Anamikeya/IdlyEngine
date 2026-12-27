#pragma once

// What a ScriptRuntime tells a debugger (Milestone 13, part 3). The runtime, and with it the player, has only this: a
// pointer that is null, and events that come only once a debugger asked for them (ScriptRuntime::watch). Breakpoints,
// steps and stopping are engine_script_debug's (script_debugger.h), which the player does not link.
//
// Told only where a script may be stopped: inside a callback of a tick, on the state's main thread. Not in a script's top
// level (loading, reloading, the first spawn of a script), not in on_stop, not in a coroutine, and not once the calls are
// aborted. A module that a callback requires runs inside that callback and is told of.

#include <engine/scripting/script_types.h>

#include <cstdint>

struct lua_State;
struct lua_Debug;

namespace engine::scripting {

// What the runtime's hook looks at besides the budget. Lines: every new line of a script. Calls: every call of a
// function too, for steps that must know when the function they began in is gone.
enum class DebugEvents : std::uint8_t { None, Lines, LinesAndCalls };

// Where a script is as it is told of. Its functions, stack and values may be read, raw; nothing may be run on the state or
// made in it, or the run would no longer be the one it is without a debugger.
struct DebugPlace {
	lua_State* state = nullptr;
	lua_Debug* at = nullptr;    // The event's, with the line; null for an error.
	EntityId entity = 0;        // The instance whose callback runs...
	const char* callback = "";  // ...and the callback, one of callback_names.
};

// A function of it may leave the thread's stack and come back later (a stop). None may throw, and none may call the
// runtime but watch(), abort_calls(), set_debug_hook() and what only reads: push_self() and what is no script's value.
class DebugHook {
public:
	virtual ~DebugHook() = default;
	virtual void on_line(const DebugPlace& place) noexcept = 0;
	// A function is about to run, called or in the place of the one that ran (a tail call).
	virtual void on_call(const DebugPlace& place) noexcept = 0;
	// An error no pcall of a script's will catch, before the stack unwinds: its message is the state's first value, the
	// function that failed is at level 1. Not told of an error there was no memory for.
	virtual void on_error(const DebugPlace& place) noexcept = 0;
	// The outermost callback returned, failed or not.
	virtual void on_call_end() noexcept = 0;
	// The runtime ends, or another debugger took this one's place: it must not be used again.
	virtual void on_runtime_gone() noexcept = 0;
};

} // namespace engine::scripting
