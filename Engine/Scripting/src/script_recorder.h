#pragma once

// ScriptRuntime's recorder (script_profile.h): adds up what each call costs. The runtime opens a frame around a call, a
// script's top level, and the host's work, and hands in its readings; what is measured inside a frame is taken out of
// the `own` of the frame around it. Scripts and instances hold an index into its rows, so a call looks nothing up.
// It never touches the Lua state.

#include <engine/scripting/script_profile.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::scripting {

class Recorder {
public:
	static constexpr std::size_t callback_count = std::size(callback_names);
	static constexpr int no_row = -1; // An instance past max_recorded_instances: it goes to `others`.
	enum class Kind : std::uint8_t { Call, Load, Apply, Tick, Stop };

	[[nodiscard]] bool on() const noexcept { return on_; }
	void start(RecordClock clock)
	{
		*this = {};
		clock_ = clock;
		on_ = true;
		frames_.reserve(16);
	}
	// `budget_used` closes the tick that runs: what comes after is no part of it.
	void stop(std::uint64_t budget_used)
	{
		end_tick(budget_used);
		on_ = false;
	}

	// ---- Rows ----

	int script(const std::string& name)
	{
		for (std::size_t i = 0; i < scripts_.size(); ++i)
			if (scripts_[i].name == name) return static_cast<int>(i);
		scripts_.emplace_back().name = name;
		return static_cast<int>(scripts_.size()) - 1;
	}
	void about(int script, bool about) noexcept { at(script).about = about; }

	int attach(EntityId entity, int script)
	{
		++at(script).living;
		if (rows_.size() - free_.size() >= max_recorded_instances) {
			++others_living_;
			return no_row;
		}
		int row = static_cast<int>(rows_.size());
		if (free_.empty()) {
			rows_.emplace_back();
		} else {
			row = free_.back();
			free_.pop_back();
		}
		rows_[std::size_t(row)] = {{}, entity, script, 1, {}};
		if (std::size_t(row) < stop_costs_.size()) stop_costs_[std::size_t(row)] = {};
		return row;
	}
	// Not one that on_stop removes: the report is of the run as it ended, whoever cleans up after it.
	void detach(int script, int row)
	{
		if (stopping_) return;
		--at(script).living;
		++at(script).removed_instances;
		if (row == no_row) { // Its part of `others` is not known apart.
			--others_living_;
			return;
		}
		Row& gone = rows_[std::size_t(row)];
		at(script).removed += gone.cost;
		at(script).removed += stop_cost_of(row);
		gone.living = 0;
		free_.push_back(row);
	}
	// A hot reload: the numbers of the old code would only blur the new one's. `others_` is no one script's, and stays.
	void restart(int script)
	{
		Script& s = at(script);
		s.callbacks = {};
		s.removed = {};
		s.removed_instances = 0;
		s.recent.clear();
		s.blocks = {};
		s.restarted_tick = tick_;
		s.ticks_before = ticks_;
		s.tick_time_before = tick_total_.time;
		++s.restarts;
		for (Row& row : rows_)
			if (row.living && row.script == script) row.cost = {}; // on_stop comes after the last reload.
	}

	// ---- Ticks ----

	void begin_tick(std::uint64_t tick, std::uint64_t budget_used)
	{
		end_tick(budget_used);
		if (stopping_) return; // on_stop's budget is its own: no tick of the run.
		tick_ = tick;
		tick_open_ = true;
		++ticks_;
		if (recent_.empty()) recent_.resize(max_recorded_ticks);
		slot_ = static_cast<std::size_t>(tick % max_recorded_ticks);
		recent_[slot_] = {};
		recent_[slot_].tick = tick;
	}

	// ---- Frames ----

	// `reading` as of now, but its time, which is read here, last.
	void open(Kind kind, const WorkSum& reading)
	{
		in_turn_ = false;
		if (kind == Kind::Stop) stopping_ = true;
		if (kind == Kind::Call) ++calls_open_;
		Frame& frame = frames_.emplace_back(Frame{kind, reading, {}, false});
		frame.start.time = now();
	}
	// A call made on one instance after another (tick, late_tick) begins where the one before ended, if nothing came
	// between them (break_turn): the step from one instance to the next is in it, and one read of the clock is saved.
	[[nodiscard]] bool open_in_turn()
	{
		if (!in_turn_) return false;
		in_turn_ = false;
		++calls_open_;
		frames_.push_back(Frame{Kind::Call, last_end_, {}, false});
		return true;
	}
	void break_turn() noexcept { in_turn_ = false; }
	// The instance's row counts its call as it begins, not as it ends: writing to it starts bringing it into the cache,
	// and by the end of the call it is there. Waiting for it then was a good part of what recording a call cost.
	void count(int row) { ++cost_of(row).calls; }
	[[nodiscard]] std::chrono::nanoseconds now() const
	{
		return raw_now() - left_out_;
	}
	// A debugger stops the script that runs: the time until go_on() is in no number. Nothing is measured meanwhile.
	void hold() { held_since_ = raw_now(); }
	void go_on() { left_out_ += raw_now() - held_since_; }

	// A closing `reading` is as of now too, its time read first, but for its library work: that is what the frame did
	// itself, since the runtime starts that sum again for each frame. It saturates, so it cannot be a running total that
	// readings are subtracted from.
	void close_call(const WorkSum& reading, int script, std::size_t callback, int row, bool failed)
	{
		const Measured m = close(reading);
		--calls_open_;
		in_turn_ = true;
		last_end_ = reading;
		Script& s = at(script);
		++s.callbacks[callback].calls;
		add(s.callbacks[callback], m, failed);
		add(cost_of(row), m, failed); // Counted already.
		if (!stopping_ && tick_) {
			CallCost& recent = recent_of(s);
			++recent.calls;
			add(recent, m, failed);
		}
	}
	void close_load(const WorkSum& reading, int script, bool failed)
	{
		const Measured m = close(reading);
		const bool in_tick = calls_open_ > 0 && !stopping_;
		CallCost& loading = in_tick ? at(script).loading : at(script).loading_apart;
		++loading.calls;
		add(loading, m, failed);
		if (in_tick && tick_) slot().loading += m.own.time;
	}
	void close_host(const WorkSum& reading)
	{
		const Kind kind = frames_.back().kind;
		const Measured m = close(reading);
		if (kind == Kind::Stop) {
			stopping_ = false;
			stop_total_ += m.own;
			stop_total_ += m.inner;
		} else if (kind == Kind::Tick) {
			tick_total_ += m.own;
			tick_total_ += m.inner;
			rest_ += m.own;
			if (tick_) slot().time += m.own.time + m.inner.time, slot().rest += m.own.time;
		} else if (!stopping_) { // What on_stop changed is in `stopping`.
			applying_ += m.own;
			if (tick_) slot().applying += m.own.time;
		}
	}
	void skip(int script, std::size_t callback, int row)
	{
		Script& s = at(script);
		++s.callbacks[callback].skipped;
		++cost_of(row).skipped;
		if (!stopping_ && tick_) ++recent_of(s).skipped;
	}

	// ---- The report ----

	[[nodiscard]] ScriptCosts report(const CostsScope& asked, std::uint64_t budget_used) const
	{
		ScriptCosts out;
		out.recording = on_;
		out.ticks = ticks_;
		out.tick = tick_total_;
		out.applying = applying_;
		out.rest = rest_;
		out.stopping = stop_total_;
		// The running tick counts as it stands.
		TickProfile running;
		if (tick_open_) running = recent_[slot_], running.budget_used = budget_used;
		Peaks peaks = peaks_;
		peaks.take(running);
		out.heaviest_tick = peaks.heaviest_tick;
		out.heaviest_budget_used = peaks.heaviest_budget_used;
		out.longest_tick = peaks.longest_tick;
		out.longest_time = peaks.longest_time;
		const std::uint64_t wanted = std::min<std::uint64_t>({asked.ticks, max_recorded_ticks, ticks_, tick_});
		for (std::uint64_t tick = tick_ - wanted + 1; tick <= tick_ && wanted; ++tick) {
			const TickProfile& past = tick == running.tick ? running : recent_[tick % max_recorded_ticks];
			if (past.tick == tick) out.recent.push_back(past);
		}

		for (const Script& s : scripts_) {
			ScriptProfile& script = out.scripts.emplace_back();
			script.script = s.name;
			script.about = s.about;
			script.restarted_tick = s.restarted_tick;
			script.restarts = s.restarts;
			script.ticks = ticks_ - s.ticks_before;
			script.tick_time = tick_total_.time - s.tick_time_before;
			script.instances = s.living;
			for (std::size_t c = 0; c < callback_count; ++c)
				if (s.callbacks[c].calls || s.callbacks[c].skipped) script.callbacks.push_back({callback_names[c], whole(s.callbacks[c])});
			script.loading = whole(s.loading);
			script.loading_apart = whole(s.loading_apart);
			script.removed_instances = s.removed_instances;
			script.removed = whole(s.removed);
			const bool each = asked.every_script || s.name == asked.script;
			if (each) script.recent.resize(out.recent.size());
			if (s.recent.empty() || out.recent.empty()) continue;
			for (std::size_t i = 0; i < script.recent.size(); ++i)
				if (const TickCost& cost = s.recent[out.recent[i].tick % max_recorded_ticks]; cost.tick == out.recent[i].tick) script.recent[i] = whole(cost.cost);
			if (asked.sums) script.recent_sum = whole(sum_since(s, out.recent.front().tick));
		}
		if (asked.instances) {
			out.instances.reserve(rows_.size() - free_.size());
			for (const Row& row : rows_)
				if (row.living) out.instances.push_back(instance_of(row));
		}
		std::sort(out.instances.begin(), out.instances.end(), [](const auto& a, const auto& b) { return a.entity < b.entity; });
		out.other_instances = others_living_;
		out.others = whole(others_);
		out.instance_rows = rows_.size();
		return out;
	}
	[[nodiscard]] std::vector<InstanceProfile> heaviest(std::string_view script, std::size_t count, CostWeight weight) const
	{
		const auto named = std::find_if(scripts_.begin(), scripts_.end(), [&](const Script& s) { return s.name == script; });
		std::vector<std::pair<double, const Row*>> found;
		if (named != scripts_.end())
			for (const Row& row : rows_)
				if (row.living && row.script == named - scripts_.begin()) found.emplace_back(weight(whole(row.cost)), &row);
		count = std::min(count, found.size());
		std::partial_sort(found.begin(), found.begin() + std::ptrdiff_t(count), found.end(),
			[](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second->entity < b.second->entity; });
		std::vector<InstanceProfile> out;
		for (std::size_t i = 0; i < count; ++i) out.push_back(instance_of(*found[i].second));
		return out;
	}

private:
	[[nodiscard]] std::chrono::nanoseconds raw_now() const
	{
		return clock_ ? clock_() : std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch());
	}

	struct TickCost {
		std::uint64_t tick = 0;
		CallCost cost;
	};
	// The sum of a run of ticks that are over, kept from one report to the next: adding up every script's 300 anew was
	// most of what a report of the last seconds took.
	static constexpr std::uint64_t block_ticks = 15;
	struct Block {
		std::uint64_t number = 0; // From 1; 0: none.
		CallCost sum;
	};
	struct Peaks {
		std::uint64_t heaviest_tick = 0, heaviest_budget_used = 0, longest_tick = 0;
		std::chrono::nanoseconds longest_time{0};
		void take(const TickProfile& tick)
		{
			if (tick.budget_used > heaviest_budget_used) heaviest_budget_used = tick.budget_used, heaviest_tick = tick.tick;
			if (tick.time > longest_time) longest_time = tick.time, longest_tick = tick.tick;
		}
	};
	struct Script {
		std::string name;
		bool about = false;
		std::uint64_t restarted_tick = 0, restarts = 0, ticks_before = 0; // Ticks recorded when its totals began again,
		std::chrono::nanoseconds tick_time_before{0};                     // and the time of tick_total_ then.
		std::size_t living = 0;
		std::array<CallCost, callback_count> callbacks;
		CallCost loading, loading_apart, removed;
		std::uint64_t removed_instances = 0;
		std::vector<TickCost> recent; // By tick % max_recorded_ticks; empty until its first call in a tick.
		mutable std::array<Block, max_recorded_ticks / block_ticks> blocks;
	};
	// An instance's is not in the cache when its call ends, so what every call writes of it shares one line.
	struct alignas(64) Row {
		CallCost cost;
		EntityId entity = 0;
		int script = 0;
		int living = 0;
		std::uint64_t spare[5]{}; // To a whole number of lines; said, since MSVC warns when it adds them itself.
	};
	static_assert(sizeof(Row) == 192 && offsetof(CallCost, longest_tick) == 64);
	struct Frame {
		Kind kind = Kind::Call;
		WorkSum start, inner;
		bool nested = false; // Something was measured inside.
	};
	struct Measured {
		WorkSum own, inner; // `inner` is what the frames inside took: nothing, for most calls.
		bool nested = false;
	};

	CallCost& cost_of(int row)
	{
		if (row == no_row) return others_;
		if (!stopping_) return rows_[std::size_t(row)].cost;
		if (stop_costs_.size() < rows_.size()) stop_costs_.resize(rows_.size());
		return stop_costs_[std::size_t(row)];
	}
	[[nodiscard]] CallCost stop_cost_of(int row) const { return std::size_t(row) < stop_costs_.size() ? stop_costs_[std::size_t(row)] : CallCost{}; }
	// What a script cost from this tick on, one of the last max_recorded_ticks. `total` as in add().
	[[nodiscard]] CallCost sum_since(const Script& s, std::uint64_t from) const
	{
		const auto add_ticks = [&](CallCost& sum, std::uint64_t first, std::uint64_t end) {
			for (std::uint64_t tick = first; tick < end; ++tick)
				if (const TickCost& cost = s.recent[tick % max_recorded_ticks]; cost.tick == tick) sum += cost.cost;
		};
		CallCost sum;
		for (std::uint64_t tick = from; tick <= tick_;) {
			const bool whole_block = tick % block_ticks == 0 && tick + block_ticks <= tick_; // Without the running tick.
			if (!whole_block) {
				add_ticks(sum, tick, tick + 1);
				++tick;
				continue;
			}
			const std::uint64_t number = tick / block_ticks + 1;
			Block& block = s.blocks[number % s.blocks.size()];
			if (block.number != number) {
				block = {number, {}};
				add_ticks(block.sum, tick, tick + block_ticks);
			}
			sum += block.sum;
			tick += block_ticks;
		}
		return sum;
	}
	[[nodiscard]] InstanceProfile instance_of(const Row& row) const
	{
		return {row.entity, scripts_[std::size_t(row.script)].name, whole(row.cost), whole(stop_cost_of(static_cast<int>(&row - rows_.data())))};
	}
	Script& at(int script) { return scripts_[std::size_t(script)]; }
	TickProfile& slot() { return recent_[slot_]; }
	CallCost& recent_of(Script& s)
	{
		if (s.recent.empty()) s.recent.resize(max_recorded_ticks);
		TickCost& cost = s.recent[slot_];
		if (cost.tick != tick_) cost = {tick_, {}};
		return cost.cost;
	}

	Measured close(const WorkSum& reading)
	{
		in_turn_ = false;
		const Frame frame = frames_.back();
		frames_.pop_back();
		const Measured m{{reading.time - frame.start.time - frame.inner.time, reading.instructions - frame.start.instructions - frame.inner.instructions,
							 reading.library, reading.allocated - frame.start.allocated - frame.inner.allocated,
							 reading.freed - frame.start.freed - frame.inner.freed},
			frame.inner, frame.nested};
		if (!frames_.empty()) {
			Frame& outer = frames_.back();
			outer.inner += m.own;
			if (m.nested) outer.inner += m.inner;
			outer.nested = true;
		}
		return m;
	}
	// Until the report, a cost's `total` holds only what was inside, `own` apart: most calls have nothing to add to it.
	// Not the call itself: its caller counts that.
	void add(CallCost& cost, const Measured& m, bool failed)
	{
		const bool freed = (m.own.freed | m.inner.freed) != 0;
		cost.freeing += freed;
		cost.own += m.own;
		const auto time = m.own.time + m.inner.time;
		if (time > cost.longest) cost.longest = time, cost.longest_tick = tick_, cost.longest_freed = freed;
		if (failed) ++cost.failures;
		if (m.nested) cost.total += m.inner;
	}
	static CallCost whole(CallCost cost)
	{
		cost.total += cost.own;
		return cost;
	}
	void end_tick(std::uint64_t budget_used)
	{
		if (!tick_open_) return;
		tick_open_ = false;
		slot().budget_used = budget_used;
		peaks_.take(slot());
	}

	bool on_ = false, stopping_ = false, tick_open_ = false;
	RecordClock clock_ = nullptr;
	std::chrono::nanoseconds left_out_{0}, held_since_{0}; // Of stops.
	std::uint64_t tick_ = 0, ticks_ = 0; // The tick being recorded, 0 before the first; how many were.
	std::size_t slot_ = 0;               // tick_ % max_recorded_ticks.
	int calls_open_ = 0;
	bool in_turn_ = false; // The last thing measured was a call, which ended at `last_end_`.
	WorkSum last_end_;
	std::vector<Frame> frames_; // Innermost last.
	std::vector<Script> scripts_;
	std::vector<Row> rows_;
	std::vector<CallCost> stop_costs_; // What on_stop cost each of rows_, apart from the ticks; as long as it needs to be.
	std::vector<int> free_; // Rows of removed instances, for new ones.
	std::size_t others_living_ = 0;
	CallCost others_;
	WorkSum tick_total_, applying_, rest_, stop_total_;
	Peaks peaks_;
	std::vector<TickProfile> recent_; // By tick % max_recorded_ticks.
};

} // namespace engine::scripting
