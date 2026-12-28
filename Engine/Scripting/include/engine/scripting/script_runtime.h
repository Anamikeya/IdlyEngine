#pragma once

// One Lua state for one run of a game (Milestone 6, D2 to D4). Scripts are classes: a script returns a table whose
// `properties` declare what Details shows and whose functions the engine calls on each entity's instance, `self`.
//
// The sandbox (D3): scripts get the base functions without dofile, loadfile or bytecode, and math, string, table,
// utf8 and coroutine. No io, os, debug or package: `require "/Game/Scripts/util"` loads another script through the
// loader. Each script has its own globals, which fall back to the shared libraries.
//
// Budgets: a call that runs more than `instructions_per_call` Lua instructions is stopped with an error, and stays
// stopped even if the script catches that error. Work Lua does outside its instructions is counted too, in about the
// instructions it is worth (cmake/thirdparty/lua_budget): the C library's loops (pattern matching, string.rep, the
// table functions, utf8), strings made, compared and copied, many values moved, the text load() parses, and
// collectgarbage. Between two begin_tick() calls all instances together may run `instructions_per_tick`: the call that
// goes over is stopped the same way, and the calls left in that tick are skipped. A script's top level (loading it) is
// spared the tick's budget. The state as a whole may not hold more than `memory_bytes`.
//
// Errors (D4): a failing call disables only that instance and is reported once, with the script, line and traceback.
// The call stopped by the tick's budget alone is reported, naming the instance that ran most that tick, but its
// instance stays enabled: it only happened to cross the line.
// Everything is deterministic: no clock reaches a script, math.random is seeded by the host, string hashing has a
// fixed seed, and instances run in the order of their entity IDs (after any a spent tick skipped).

#include <engine/scripting/script_debug_hook.h>
#include <engine/scripting/script_host.h>
#include <engine/scripting/script_profile.h>
#include <engine/scripting/script_types.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::scripting {

struct RuntimeLimits {
	std::size_t memory_bytes = std::size_t{256} << 20;
	// A safety net, not a frame budget: 36 to 42 ms of a plain Lua loop on a Ryzen 7 5800X, in Release and CI builds.
	std::uint64_t instructions_per_call = 10'000'000;
	// Every call of every instance in one tick, together (fix F2): two calls' worth, about 80 ms on that machine. Counted
	// in instructions, not time, so a run repeats exactly. 0: no limit. Applies only from the first begin_tick().
	std::uint64_t instructions_per_tick = 20'000'000;
};

using PropertyOverride = std::pair<std::string, Value>;

class ScriptRuntime {
public:
	// `host` is the world scripts act on, which must outlive the runtime; without one, what needs a world raises an error
	// in the script that asked (a script's top level, read by Details, has none).
	explicit ScriptRuntime(ScriptLoader loader, RuntimeLimits limits = {}, std::uint64_t random_seed = 1, ScriptHost* host = nullptr);
	~ScriptRuntime();
	ScriptRuntime(const ScriptRuntime&) = delete;
	ScriptRuntime& operator=(const ScriptRuntime&) = delete;

	// Loads a script and what it requires, or gives the one already loaded under its canonical name. A script that
	// fails to load is reported in take_errors() too, and loading it again tries again.
	Result<ScriptInfo> load(std::string_view name);

	// The scripts and modules loaded, by the names their loader gave them, ascending.
	[[nodiscard]] std::vector<std::string> loaded() const;
	// Hot reload (D8): loads a script again from its loader. One that runs and returns a class replaces the old class
	// under every instance: each keeps its `self`, gains the defaults of properties that are new, and calls the new
	// functions from then on. One that fails keeps the old code running, and its error is in take_errors() too. A module
	// is run again when next required, and every script is reloaded so that each requires the new one. Not from inside
	// a call.
	Result<void> reload(std::string_view name);

	// Gives an entity an instance of a script: `self` holds each property, the override when there is one and
	// otherwise the default, and `self.entity`. An override of the wrong type is reported and the default used; one
	// the script does not declare is ignored. Replaces the entity's instance if it has one. Nothing is called: start
	// is the host's call.
	Result<void> attach(EntityId entity, std::string_view script, std::span<const PropertyOverride> overrides = {});
	void detach(EntityId entity);

	[[nodiscard]] bool has_instance(EntityId entity) const;
	// False once a call on it failed.
	[[nodiscard]] bool enabled(EntityId entity) const;
	[[nodiscard]] std::vector<EntityId> instances() const; // Ascending.

	// Starts a tick: the instructions of every call from here to the next begin_tick() count against
	// `instructions_per_tick`. Not from inside a call.
	void begin_tick();
	// True once this tick's calls have run more than `instructions_per_tick`: call() then skips every call, without an
	// error and without disabling the instance, until the next begin_tick(). The caller keeps what must not be lost
	// (ScriptWorld: start and the event callbacks) for the next tick.
	[[nodiscard]] bool tick_spent() const noexcept;
	// The instructions run since begin_tick() (counted a thousand at a time, plus the C library's work).
	[[nodiscard]] std::uint64_t tick_instructions() const noexcept;

	// Calls `callback` on every enabled instance whose script defines it, in entity order, with `args` after self;
	// instances a spent tick skipped go first, longest waiting first. Instances attached meanwhile are not called. Returns how many calls succeeded. Never detach() from inside a call.
	std::size_t call(std::string_view callback, std::span<const Value> args = {});
	// Calls it on one instance. False when it has no such instance or function, is disabled, or the call failed.
	bool call(EntityId entity, std::string_view callback, std::span<const Value> args = {});

	// ---- What scripts cost (script_profile.h, Milestone 13) ----

	// Starts recording from nothing, or stops it and keeps what was recorded. Off until asked. It changes nothing a
	// script or the budget can see. Not from inside a call, nor while a Measuring lives.
	void record(bool on, RecordClock clock = nullptr);
	// What was recorded, with the last `recent_ticks` ticks (at most max_recorded_ticks) one by one.
	[[nodiscard]] ScriptCosts costs(std::size_t recent_ticks = 0) const;
	[[nodiscard]] ScriptCosts costs(const CostsScope& scope) const;
	// Of one script's living instances the `count` heaviest, heaviest first and by entity where they are alike.
	[[nodiscard]] std::vector<InstanceProfile> heaviest_instances(std::string_view script, std::size_t count, CostWeight weight) const;
	// The host's part of the scripts' time, from here to the end of the object. Tick is all of what one tick spends on
	// scripts, in one piece or more (begin_tick() belongs inside the first); Stop is on_stop and what comes with it,
	// begin_tick() included; Apply is putting what scripts changed into the scene, inside either or inside a call.
	enum class HostWork : std::uint8_t { Tick, Apply, Stop };
	class Measuring {
	public:
		Measuring(ScriptRuntime& runtime, HostWork work);
		~Measuring();
		Measuring(const Measuring&) = delete;
		Measuring& operator=(const Measuring&) = delete;

	private:
		ScriptRuntime* runtime_; // Null when nothing is recorded.
		std::uint64_t outer_library_ = 0;
	};

	// ---- Stopping in a script (script_debug_hook.h, Milestone 13) ----

	// Tells a debugger, which must outlive the runtime or take itself out with null. One at a time: the one it replaces is
	// told that the runtime is gone for it. Not from inside a call, but null.
	void set_debug_hook(DebugHook* hook) noexcept;
	// What it is told of besides errors: nothing until asked. From anywhere, inside a call too: the budget's count goes on
	// where it was, and what a debugger is told charges nothing.
	void watch(DebugEvents events);
	// How often the hook came for them so far.
	[[nodiscard]] std::uint64_t debug_events() const noexcept;
	// Ends the call that runs, whatever it catches, and skips every later one until clear_abort(). That is no error of a
	// script's: none is reported, and every instance stays as enabled as it was. What a tick's host had to call meanwhile is
	// lost (ScriptWorld's starts and events): after an abort the world is stopped, not ticked on.
	void abort_calls();
	void clear_abort();
	[[nodiscard]] bool aborting() const noexcept;
	// While a script is stopped (the debugger's pause function runs) the state is as the script left it, and nothing may run
	// or be made in it. Then load(), reload() and attach() fail, call() calls nothing, and detach(), begin_tick() and
	// record() do nothing; what only reads answers, but for field(). The debugger says so around its pause, whose time is
	// then in nothing that is recorded.
	void hold(bool stopped);
	[[nodiscard]] bool held() const noexcept;
	// Keeps the text of what is loaded from here on, for text_of(); off at first, and in the player.
	void keep_texts() noexcept;
	struct RunningText {
		const std::string* text = nullptr; // Null when nothing of the name is loaded, or no texts are kept.
		bool module = false;
	};
	// What a script or module runs: not its file's text once that changed and was not reloaded, or did not load.
	[[nodiscard]] RunningText text_of(std::string_view name) const;
	// Grows whenever a text_of() changes.
	[[nodiscard]] std::uint64_t texts_revision() const noexcept;
	// For the debugger, while it is told of something: puts an instance's `self` on the state's stack, making nothing. False,
	// and nothing put there, for an entity with no instance.
	bool push_self(EntityId entity) const;

	// A field of an instance's `self`, when it holds a value of one of the plain types. Nothing while a script is stopped, as
	// asking takes memory of the state's: ScriptDebugger::field() answers then.
	[[nodiscard]] std::optional<Value> field(EntityId entity, std::string_view name) const;
	// What `self.name` gives a script, so its class's fields and those of the class's base too: the value when it is of one of the
	// plain types, and Lua's name for what it is ("nil", "number", "table", "function"...). An __index that is a function is
	// not asked. Nothing ("nil") while a script is stopped, as field().
	struct FieldNow {
		std::optional<Value> value;
		const char* type = "nil";
	};
	[[nodiscard]] FieldNow field_now(EntityId entity, std::string_view name) const;
	// The script an instance runs, by its canonical name; empty for an entity with no instance.
	[[nodiscard]] std::string script_of(EntityId entity) const;
	// The properties the instance's script declares, in its text's order, with their defaults; empty for an entity with
	// no instance. field() gives what each holds now.
	[[nodiscard]] std::vector<PropertyDecl> properties(EntityId entity) const;

	// Errors and printed lines since the last take, oldest first.
	std::vector<ScriptError> take_errors();
	std::vector<ScriptOutput> take_output();

	[[nodiscard]] std::size_t memory_used() const noexcept;
	[[nodiscard]] const RuntimeLimits& limits() const noexcept;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// What a script declares, read without a game: its top level runs in a throwaway runtime with small budgets.
Result<ScriptInfo> inspect_script(std::string_view name, const ScriptLoader& loader);

// In the script's text, the order its properties are first named in, for Details. Names the text never names in
// `name =` form keep their relative order after the others.
void order_by_source(std::vector<PropertyDecl>& properties, std::string_view text);

} // namespace engine::scripting
