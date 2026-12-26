#pragma once

// What scripts cost, call by call (Milestone 13, slice 1a): the report of ScriptRuntime's recorder. Plain data: no Lua,
// and nothing here is ever read by a script, saved, or used to decide anything.
//
// Two kinds of number. Calls, instructions and library work repeat: the same run gives them again, exactly, but for a
// script marked `about`. Time and bytes are measured: showing a script's values in the editor allocates in the same Lua
// state, and the collector runs in whichever call crosses its threshold.
//
// `total` is all that happened inside, `own` leaves out the loading and applying done inside it (a script that spawns an
// entity). Every piece of a tick is in exactly one `own`, so shares are made from those: the scripts' callbacks, removed
// instances included, loading, applying, and the rest. They add up to ScriptCosts::tick until a hot reload, which drops
// what the script's old code took: a script's share is therefore in_ticks().own.time of ScriptProfile::tick_time. In a
// callback made on one instance after another (tick, late_tick), a call's time runs from the end of the one before, so
// the step between two instances is in it. Loading is running a script's top level; asking the ScriptLoader for its
// text, which every spawn of a scripted entity does, comes before that and is in the `own` of the call that spawned.

#include <engine/scripting/script_types.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::scripting {

// Where the recorder's time comes from; null is std::chrono::steady_clock. A test supplies its own.
using RecordClock = std::chrono::nanoseconds (*)();

struct WorkSum {
	std::chrono::nanoseconds time{0};
	std::uint64_t instructions = 0; // Lua's own, counted one by one, with what `about` says.
	std::uint64_t library = 0;      // Work outside them, in the instructions it is charged as (RuntimeLimits); saturates.
	std::uint64_t allocated = 0;    // Bytes the Lua state grew by, and shrank by.
	std::uint64_t freed = 0;

	WorkSum& operator+=(const WorkSum& other) noexcept
	{
		time += other.time;
		instructions += other.instructions;
		library = other.library > std::numeric_limits<std::uint64_t>::max() - library ? std::numeric_limits<std::uint64_t>::max() : library + other.library;
		allocated += other.allocated;
		freed += other.freed;
		return *this;
	}
	friend bool operator==(const WorkSum&, const WorkSum&) = default;
};

struct CallCost {
	// What every call writes comes first, together: recording one is to touch as little memory as it can.
	std::uint64_t calls = 0;   // Made, the failed ones included.
	std::uint64_t freeing = 0; // Calls in which bytes were freed: their time may include clearing memory.
	WorkSum own;
	std::chrono::nanoseconds longest{0}; // One call, all that happened inside it, and the tick it was in.
	std::uint64_t longest_tick = 0;
	bool longest_freed = false; // Bytes were freed in that call.
	std::uint64_t failures = 0; // Ended in an error.
	std::uint64_t skipped = 0;  // Not made: the tick's budget was spent.
	WorkSum total;

	CallCost& operator+=(const CallCost& other) noexcept
	{
		calls += other.calls;
		failures += other.failures;
		skipped += other.skipped;
		freeing += other.freeing;
		total += other.total;
		own += other.own;
		if (other.longest > longest) longest = other.longest, longest_tick = other.longest_tick, longest_freed = other.longest_freed;
		return *this;
	}
	friend bool operator==(const CallCost&, const CallCost&) = default;
};

struct CallbackProfile {
	std::string callback; // One of callback_names.
	CallCost cost;
	friend bool operator==(const CallbackProfile&, const CallbackProfile&) = default;
};

struct ScriptProfile {
	std::string script;
	// Its instructions are not exact: it uses coroutines, which count for themselves. What they ran is included in steps
	// of 1,000, in the call each step ended in. Known from its text and its modules', or by such a step; not known: a
	// script that calls a function of another script's which runs less than a step in one.
	bool about = false;
	std::uint64_t restarted_tick = 0;       // A hot reload started its totals again after this tick...
	std::uint64_t restarts = 0;             // ...and how often one did. The loading rows are of the whole recording.
	std::uint64_t ticks = 0;                // Recorded since its totals began (again),
	std::chrono::nanoseconds tick_time{0};  // and the time all scripts took in them; 0 until such a tick is over.
	std::size_t instances = 0;              // Living.
	std::vector<CallbackProfile> callbacks; // Those called or skipped, in callback_names' order. `on_stop` is outside the ticks.
	CallCost loading;                       // Running its top level during a tick, for a spawn; not in its callbacks.
	CallCost loading_apart;                 // At the start of the run, in on_stop, and for a hot reload.
	// Instances that are gone, and their part of `callbacks`; what one of ScriptCosts::others cost stays there instead.
	std::uint64_t removed_instances = 0;
	CallCost removed;
	std::vector<CallCost> recent; // Its callbacks in each of ScriptCosts::recent's ticks; may be left out (CostsScope).
	CallCost recent_sum;          // Those together, when asked for.

	// Its callbacks together, but on_stop, which is outside the ticks: what a share of ScriptCosts::tick is made from.
	[[nodiscard]] CallCost in_ticks() const
	{
		CallCost sum;
		for (const auto& callback : callbacks)
			if (callback.callback != "on_stop") sum += callback.cost;
		return sum;
	}
	// The part of all the scripts' time in the ticks since its totals began that a cost of its own took, 0 to 1.
	[[nodiscard]] double share(const CallCost& cost) const
	{
		return tick_time.count() > 0 ? double(cost.own.time.count()) / double(tick_time.count()) : 0;
	}
	friend bool operator==(const ScriptProfile&, const ScriptProfile&) = default;
};

// What a report is to hold. Every script tick by tick is most of its size, and of the time it takes, and every instance
// most of the rest: one asked for several times a second (the editor's panel) leaves both out.
struct CostsScope {
	std::size_t ticks = 0;     // ScriptCosts::recent, at most max_recorded_ticks.
	bool every_script = true;  // ScriptProfile::recent of all scripts; else of `script` alone.
	std::string_view script{};
	bool sums = false;         // ScriptProfile::recent_sum.
	bool instances = true;     // ScriptCosts::instances. ScriptRuntime::heaviest_instances() has a few of one script's.
};
// What makes one instance heavier than another.
using CostWeight = double (*)(const CallCost&);

struct InstanceProfile {
	EntityId entity = 0;
	std::string script;
	CallCost cost;    // All its callbacks but on_stop.
	CallCost on_stop; // Outside the ticks, once the run is over.
	friend bool operator==(const InstanceProfile&, const InstanceProfile&) = default;
};

struct TickProfile {
	std::uint64_t tick = 0;
	std::chrono::nanoseconds time{0}, applying{0}, loading{0}, rest{0};
	// ScriptRuntime::tick_instructions() at its end: the budget's own count of instructions and library work, in
	// thousands. With long strings looked up in tables it can be far below the rows' sum, by up to 999 instructions for
	// each time that work reaches a thousand (docs/architecture/010-scripting.md).
	std::uint64_t budget_used = 0;
	friend bool operator==(const TickProfile&, const TickProfile&) = default;
};

// Everything recorded since recording started. ScriptWorld measures the ticks, applying and stopping: a runtime with no
// world has none of them.
struct ScriptCosts {
	bool recording = false;
	std::uint64_t ticks = 0;             // Recorded.
	WorkSum tick;                        // All that scripts took in them.
	WorkSum applying;                    // Sending what scripts changed to the scene.
	WorkSum rest;                        // Of `tick`, what no script's callback, loading or applying explains.
	WorkSum stopping;                    // on_stop and applying what it changed: outside the ticks.
	std::uint64_t heaviest_tick = 0;     // The tick that used most of the budget, and how much.
	std::uint64_t heaviest_budget_used = 0;
	std::uint64_t longest_tick = 0;      // The tick that took longest.
	std::chrono::nanoseconds longest_time{0};
	std::vector<ScriptProfile> scripts;     // In the order they were loaded, with those that failed to; by name if recording started later.
	std::vector<InstanceProfile> instances; // Living, or living as on_stop began; by entity.
	// Past max_recorded_instances living ones, new instances share one row: how many live now, and what all of them cost,
	// the gone ones included, on_stop too, and what they cost before their script's hot reload.
	std::size_t other_instances = 0;
	CallCost others;
	std::size_t instance_rows = 0; // Held for instances, in use or free: the recorder's size, never above the limit.
	std::vector<TickProfile> recent; // The last ticks asked for, oldest first.
	friend bool operator==(const ScriptCosts&, const ScriptCosts&) = default;
};
inline constexpr std::size_t max_recorded_instances = 10'000;
inline constexpr std::size_t max_recorded_ticks = 300;

} // namespace engine::scripting
