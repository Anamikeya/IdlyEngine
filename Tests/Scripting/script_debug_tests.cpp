// The script debugger (Milestone 13, part 3): stopping at breakpoints, steps and errors, and ending a stopped tick. Here a
// stop is a plain call of the pause function; leaving the tick's stack is the editor's part.
#include "engine/test/test.h"
#include "script_world_fixture.h"
#include "stub_host.h"

#include <engine/scripting/script_debugger.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

using namespace engine;
using namespace engine::scripting;
using namespace script_test;

namespace {

using Lines = std::vector<std::string>;

struct TalkingHost final : StubHost {
	std::function<void(std::string_view)> hear;
	Lines said;
	void announce(std::string_view text) override
	{
		said.emplace_back(text);
		if (hear) hear(text);
	}
};

std::string short_name(const std::string& script)
{
	return script.starts_with("/Game/Scripts/") ? script.substr(14) : script;
}

// The line of `text` that has `mark` in it, from 1.
int line_of(const std::string& text, std::string_view mark)
{
	const auto at = text.find(mark);
	ENGINE_REQUIRE(at != std::string::npos);
	return 1 + static_cast<int>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
}

// A runtime under a debugger that writes down its stops and goes on as `then` says, stop by stop, and then as `after`.
struct Session {
	Sources sources;
	RuntimeLimits limits;
	TalkingHost host;
	std::unique_ptr<ScriptRuntime> runtime;
	std::vector<DebugStop> stops;
	std::vector<Resume> then;
	Resume after = Resume::Continue;
	std::function<void(const DebugStop&)> at_stop;
	ScriptDebugger debugger{[this](const DebugStop& stop) {
		ENGINE_CHECK(debugger.stopped() == &stop);
		stops.push_back(stop);
		const std::size_t index = stops.size() - 1;
		debugger.resume(index < then.size() ? then[index] : after);
		if (at_stop) at_stop(stop);
	}};

	void script(const std::string& name, std::string text) { sources["/Game/Scripts/" + name] = std::move(text); }
	void begin()
	{
		runtime = std::make_unique<ScriptRuntime>(memory_loader(sources), limits, 1, &host);
		debugger.attach(runtime.get());
	}
	void add(EntityId entity, const std::string& name) { ENGINE_REQUIRE(static_cast<bool>(runtime->attach(entity, "/Game/Scripts/" + name))); }
	void breakpoint(const std::string& name, std::vector<int> lines) { debugger.set_breakpoints("/Game/Scripts/" + name, std::move(lines)); }
	// "S:12" for each stop, and "S:12@7" where the entity is asked for.
	[[nodiscard]] Lines places(bool entities = false) const
	{
		Lines out;
		for (const auto& stop : stops) out.push_back(short_name(stop.script) + ":" + std::to_string(stop.line) + (entities ? "@" + std::to_string(stop.entity) : ""));
		return out;
	}
	void again()
	{
		stops.clear();
		then.clear();
		after = Resume::Continue;
		at_stop = nullptr;
		host.said.clear();
	}
};

std::string joined(const Lines& lines)
{
	std::string out;
	for (const auto& line : lines) out += (out.empty() ? "" : " ") + line;
	return out;
}

std::string described(const std::vector<ScriptError>& errors)
{
	std::string out;
	for (const auto& e : errors) out += std::to_string(e.entity) + "|" + e.callback + "|" + e.located() + "|" + e.traceback + "\n";
	return out;
}

} // namespace

// ---- The budget ----

// Arming and disarming sets the hook, which used to start its count again; here from inside a call, at many places of the
// hook's thousand, with library work and lookups that set the hook themselves.
ENGINE_TEST(arming_anywhere_in_a_call_moves_no_count)
{
	const auto run = [](bool arm, int shift) {
		Session s;
		s.script("S", "local S = { properties = { shift = " + std::to_string(shift) + R"lua( } }
local a, b = string.rep('a', 80000), string.rep('a', 80000)
local t = { [a] = 1 }
local function pass(...) return select('#', ...) end
function S:tick()
	local sum = 0
	for i = 1, 40 do
		for k = 1, self.shift do sum = sum + k end
		engine.game.announce('arm')
		sum = sum + pass(i, i, i)
		if i % 9 == 0 then sum = sum + t[b] end
		if i % 7 == 0 then sum = sum + #string.rep('ab', 4000) end
	end
	self.sum = sum
end
return S
)lua");
		s.begin();
		s.runtime->record(true);
		s.add(1, "S");
		s.add(2, "S");
		int turn = 0;
		if (arm) s.host.hear = [&](std::string_view) {
			const DebugEvents events[] = {DebugEvents::Lines, DebugEvents::None, DebugEvents::LinesAndCalls, DebugEvents::Lines, DebugEvents::None};
			s.runtime->watch(events[turn++ % 5]);
		};
		Lines out;
		for (int tick = 0; tick < 4; ++tick) {
			s.runtime->begin_tick();
			ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{2});
			out.push_back(std::to_string(s.runtime->tick_instructions()));
		}
		const auto costs = s.runtime->costs();
		for (const auto& instance : costs.instances) out.push_back(std::to_string(instance.cost.own.instructions) + "+" + std::to_string(instance.cost.own.library));
		out.push_back(std::to_string(std::get<double>(*s.runtime->field(2, "sum"))));
		ENGINE_CHECK_EQ(s.runtime->debug_events() > 0, arm);
		ENGINE_CHECK(s.runtime->take_errors().empty());
		return joined(out);
	};
	for (const int shift : {0, 1, 7, 24, 57, 133, 250, 411}) {
		const std::string plain = run(false, shift), armed = run(true, shift);
		ENGINE_CHECK_EQ(plain, armed);
	}
}

// Where a budget ends a call, and whom it names, is the same however the hook was armed on the way there.
ENGINE_TEST(a_budget_ends_at_the_same_place_armed_or_not)
{
	const auto run = [](bool arm, std::uint64_t per_call, std::uint64_t per_tick) {
		Session s;
		s.limits.instructions_per_call = per_call;
		s.limits.instructions_per_tick = per_tick;
		s.script("S", R"lua(local S = {}
function S:tick()
	local turns = 1500 * self.entity.name:len()
	for i = 1, turns do
		if i % 101 == 0 then
			engine.game.announce(tostring(i))
		end
	end
end
return S
)lua");
		s.begin();
		for (EntityId id = 1; id <= 5; ++id) s.add(id, "S");
		int turn = 0;
		if (arm) s.host.hear = [&](std::string_view) { s.runtime->watch(++turn % 2 ? DebugEvents::LinesAndCalls : DebugEvents::None); };
		std::string out;
		for (int tick = 0; tick < 3; ++tick) {
			s.runtime->begin_tick();
			s.runtime->call("tick");
			out += std::to_string(s.runtime->tick_instructions()) + "\n" + described(s.runtime->take_errors());
		}
		return out + joined(s.host.said);
	};
	const std::string call = run(false, 9'000, 1'000'000), tick = run(false, 1'000'000, 40'000);
	ENGINE_CHECK(contains(call, "instructions in one call"));
	ENGINE_CHECK(contains(tick, "the most this tick: entity"));
	ENGINE_CHECK_EQ(call, run(true, 9'000, 1'000'000));
	ENGINE_CHECK_EQ(tick, run(true, 1'000'000, 40'000));
}

// The hook set again by library work (a long lookup makes it look at the next instruction) keeps its line events, and the
// work is charged as ever.
ENGINE_TEST(a_breakpoint_hits_after_heavy_library_work)
{
	const std::string text = R"lua(local S = {}
local a, b = string.rep('a', 200000), string.rep('a', 200000)
local t = { [a] = 1 }
function S:tick()
	for i = 1, 20 do self.x = t[b] end
	string.rep('abc', 100000):find('d')
	self.done = true -- here
	for i = 1, 3000 do end
	self.done = false -- and here
end
return S
)lua";
	const auto run = [&](bool armed) {
		Session s;
		s.script("S", text);
		s.begin();
		s.runtime->record(true);
		s.add(1, "S");
		if (armed) s.breakpoint("S", {line_of(text, "-- here"), line_of(text, "-- and here")});
		s.runtime->begin_tick();
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
		if (armed) ENGINE_CHECK_EQ(joined(s.places()), std::string("S:7 S:9"));
		const auto cost = s.runtime->costs().instances.front().cost.own;
		ENGINE_CHECK(cost.library > 20 * 200000 / 64);
		return std::vector<std::uint64_t>{s.runtime->tick_instructions(), cost.instructions, cost.library};
	};
	ENGINE_CHECK(run(false) == run(true));
}

// ---- Breakpoints ----

ENGINE_TEST(a_breakpoint_stops_in_every_callback_of_a_tick_but_not_in_on_stop)
{
	std::string text = "local S = {}\n";
	std::vector<int> lines;
	for (const char* callback : callback_names) {
		text += std::string("function S:") + callback + "()\n\tengine.game.announce('" + callback + "')\nend\n";
		lines.push_back(static_cast<int>(std::count(text.begin(), text.end(), '\n')) - 1);
	}
	Session s;
	s.script("S", text + "return S\n");
	s.script("Other", text + "return S\n");
	s.begin();
	s.add(3, "S");
	s.add(8, "S");
	s.add(5, "Other"); // The same lines of another script.
	s.breakpoint("S", lines);
	s.at_stop = [&](const DebugStop& stop) { s.host.said.push_back("stop " + stop.callback); };
	for (std::size_t i = 0; i < std::size(callback_names); ++i) {
		const std::string callback = callback_names[i];
		s.stops.clear();
		s.host.said.clear();
		ENGINE_CHECK_EQ(s.runtime->call(callback), std::size_t{3});
		if (callback == "on_stop") {
			ENGINE_CHECK(s.stops.empty());
			continue;
		}
		ENGINE_REQUIRE(s.stops.size() == 2);
		const DebugStop expected{StopReason::Breakpoint, "/Game/Scripts/S", lines[i], 8, callback, {}};
		ENGINE_CHECK(s.stops[1] == expected);
		ENGINE_CHECK_EQ(s.stops[0].entity, EntityId{3});
		// Before the line runs.
		ENGINE_CHECK_EQ(joined(s.host.said), "stop " + callback + " " + callback + " " + callback + " stop " + callback + " " + callback);
	}
	ENGINE_CHECK(s.debugger.stopped() == nullptr);
	ENGINE_CHECK(s.runtime->take_errors().empty());
	// Taken away, nothing stops and nothing is looked at.
	s.breakpoint("S", {});
	s.stops.clear();
	const auto events = s.runtime->debug_events();
	s.runtime->call("tick");
	ENGINE_CHECK(s.stops.empty());
	ENGINE_CHECK_EQ(s.runtime->debug_events(), events);
}

// Inside a sort, a gsub, a module's top level, a function of a module, a metamethod, another script's function; and only in
// the script that was named, at the line that was, not at one 1,024 further.
ENGINE_TEST(a_breakpoint_stops_wherever_the_line_runs)
{
	Session s;
	s.script("util", "local M = {}\nlocal top = 1\nfunction M.half(x)\n\treturn x / 2\nend\nreturn M\n");
	s.script("S", R"lua(local S = {}
function S:tick()
	local list = { 3, 1, 2 }
	table.sort(list, function(a, b)
		return a < b
	end)
	string.gsub('ab', '%a', function(c)
		return c
	end)
	local util = require('/Game/Scripts/util')
	util.half(4)
	local sum = setmetatable({}, { __add = function(a, b)
		return 5
	end }) + 1
end
function S:called()
	return 7
end
return S
)lua");
	s.script("Far", "local S = {}\n" + std::string(1024, '\n') + "function S:tick() engine.find('it') end\nreturn S\n");
	s.begin();
	s.add(1, "S");
	s.add(2, "Far");
	s.breakpoint("S", {5, 8, 13, 0, -4, 13});
	s.breakpoint("util", {2, 4});
	s.breakpoint("Far", {2, 1025}); // 1026 is the line of its tick.
	s.runtime->call("tick");
	const Lines places = s.places();
	ENGINE_CHECK_EQ(std::count(places.begin(), places.end(), "S:5") >= 2, true);
	ENGINE_CHECK_EQ(std::count(places.begin(), places.end(), "S:8"), std::ptrdiff_t{2});
	ENGINE_REQUIRE(places.size() > 5);
	ENGINE_CHECK_EQ(joined({places.end() - 3, places.end()}), std::string("util:2 util:4 S:13"));
	ENGINE_CHECK(s.runtime->take_errors().empty());
	// The module's top level has run: only its function stops again.
	s.stops.clear();
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()).find("util:2"), std::string::npos);
	s.breakpoint("Far", {1026});
	s.stops.clear();
	s.runtime->call(2, "tick");
	ENGINE_CHECK_EQ(joined(s.places(true)), std::string("Far:1026@2"));
}

ENGINE_TEST(a_top_level_is_not_stopped_in)
{
	Session s;
	s.script("S", "local S = {}\nlocal util = require('/Game/Scripts/util')\nfunction S:tick() end\nreturn S\n");
	s.script("util", "local top = 1\nreturn {}\n");
	s.begin();
	s.breakpoint("S", {1, 2, 3, 4});
	s.breakpoint("util", {1, 2});
	s.debugger.break_next();
	s.debugger.set_break_on_error(true);
	s.add(1, "S");
	ENGINE_CHECK(static_cast<bool>(s.runtime->reload("/Game/Scripts/S")));
	s.sources["/Game/Scripts/S"] = "error('no')\n";
	ENGINE_CHECK(!s.runtime->reload("/Game/Scripts/S"));
	ENGINE_CHECK_EQ(s.runtime->take_errors().size(), std::size_t{1});
	ENGINE_CHECK(s.stops.empty());
	s.runtime->call("tick"); // The break asked for before still waits.
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:3"));
}

// ---- Steps ----

namespace {

const char* const steps_script = R"lua(local S = {}
local function add(a, b)
	local c = a + b
	return c
end
local function tail(n)
	return add(n, 1)
end
local function count(...)
	local n = select('#', ...)
	return add(n, ...)
end
function S:tick()
	local x = add(1, 2)
	local y = tail(x)
	local z = count(x, y, x)
	add(x, y) add(y, x)
	self.sum = x + y + z
end
return S
)lua";

} // namespace

ENGINE_TEST(steps_into_over_and_out_end_where_they_should)
{
	Session s;
	s.script("S", steps_script);
	s.begin();
	s.add(1, "S");
	s.breakpoint("S", {14});
	const auto walk = [&](std::vector<Resume> then, Resume after) {
		s.again();
		s.then = std::move(then);
		s.after = after;
		s.runtime->call("tick");
		return joined(s.places());
	};
	using enum Resume;
	ENGINE_CHECK_EQ(walk({}, Continue), std::string("S:14"));
	// Every line that runs, once each time it is begun.
	ENGINE_CHECK_EQ(walk({}, Into), std::string("S:14 S:3 S:4 S:15 S:7 S:3 S:4 S:16 S:10 S:11 S:3 S:4 S:17 S:3 S:4 S:3 S:4 S:18 S:19"));
	ENGINE_CHECK_EQ(s.stops[1].reason == StopReason::Step, true);
	// Over: the callback's own lines, also where two calls stand on one line.
	s.debugger.clear_breakpoints(); // A step left from the end of the last tick stops at the next one's first line.
	ENGINE_CHECK_EQ(walk({}, Over), std::string("S:14 S:15 S:16 S:17 S:18 S:19"));
	s.runtime->call("tick");
	s.breakpoint("S", {14});
	// Out of a function, and out of one that another ran in the place of (a tail call), with '...' too.
	ENGINE_CHECK_EQ(walk({Into, Out, Continue}, Continue), std::string("S:14 S:3 S:15"));
	ENGINE_CHECK_EQ(walk({Over, Into, Into, Out, Continue}, Continue), std::string("S:14 S:15 S:7 S:3 S:16"));
	// Over a line that returns by a tail call: that function is gone, so on after its caller's line.
	ENGINE_CHECK_EQ(walk({Over, Into, Over, Continue}, Continue), std::string("S:14 S:15 S:7 S:16"));
	ENGINE_CHECK_EQ(walk({Over, Over, Into, Over, Over, Continue}, Continue), std::string("S:14 S:15 S:16 S:10 S:11 S:17"));
	ENGINE_CHECK_EQ(walk({Over, Over, Into, Out, Continue}, Continue), std::string("S:14 S:15 S:16 S:10 S:17"));
	// At the end of the first call of "add(x, y) add(y, x)", over and out do not stop in the second.
	ENGINE_CHECK_EQ(walk({Over, Over, Over, Into, Over, Over, Continue}, Continue), std::string("S:14 S:15 S:16 S:17 S:3 S:4 S:18"));
	ENGINE_CHECK_EQ(walk({Over, Over, Over, Into, Out, Continue}, Continue), std::string("S:14 S:15 S:16 S:17 S:3 S:18"));
	// Into does.
	ENGINE_CHECK_EQ(walk({Over, Over, Over, Into, Into, Into, Continue}, Continue), std::string("S:14 S:15 S:16 S:17 S:3 S:4 S:3"));
	// A breakpoint on the way of a step stops, and ends the step.
	s.breakpoint("S", {4, 14});
	ENGINE_CHECK_EQ(walk({Over, Continue, Continue}, Continue), std::string("S:14 S:4 S:4 S:4 S:4 S:4"));
	ENGINE_CHECK_EQ(s.stops[1].reason == StopReason::Breakpoint, true);
	ENGINE_CHECK(s.runtime->take_errors().empty());
	const auto sum = s.runtime->field(1, "sum");
	ENGINE_CHECK_NEAR(std::get<double>(*sum), 3 + 4 + 6, 0);
}

ENGINE_TEST(steps_keep_to_their_level_in_loops_and_recursion)
{
	Session s;
	s.script("S", R"lua(local S = {}
local function down(n)
	if n == 0 then
		return 0 end
	local below = down(n - 1)
	return below + 1
end
function S:tick()
	for i = 1, 2 do
		self.n = down(3)
	end
end
return S
)lua");
	s.begin();
	s.add(1, "S");
	using enum Resume;
	s.breakpoint("S", {10});
	s.then = {Over, Over, Over, Over};
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:10 S:9 S:10 S:9 S:12"));
	// Two levels down: over keeps to that call, out goes one up.
	s.again();
	s.then = {Into, Over, Into, Over, Over, Out, Continue, Continue};
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:10 S:3 S:5 S:3 S:5 S:6 S:6 S:10"));
}

// The sandbox's own pcall and xpcall are Lua, but no script's: no step ends in them. An error leaves functions without a
// return.
ENGINE_TEST(steps_pass_through_pcall_and_errors)
{
	Session s;
	s.script("S", R"lua(local S = {}
local function fails()
	local a = 1
	error('no')
end
function S:tick()
	pcall(fails) pcall(fails)
	xpcall(fails, function(m)
		return m
	end)
	pcall(function() end)
end
return S
)lua");
	s.begin();
	s.add(1, "S");
	s.breakpoint("S", {7});
	s.after = Resume::Into;
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:7 S:3 S:4 S:3 S:4 S:8 S:10 S:8 S:3 S:4 S:9 S:11 S:11 S:12"));
	for (const Resume step : {Resume::Over, Resume::Out}) {
		s.debugger.clear_breakpoints();
		s.runtime->call("tick");
		s.breakpoint("S", {7});
		s.again();
		s.then = {Resume::Into, Resume::Over, step};
		s.runtime->call("tick");
		ENGINE_CHECK_EQ(joined(s.places()), std::string("S:7 S:3 S:4 S:8"));
	}
	ENGINE_CHECK(s.runtime->take_errors().empty());
}

// The end of a callback: the next line of any script, so of the next instance, callback or tick.
ENGINE_TEST(a_step_goes_on_to_the_next_callback)
{
	Session s;
	const std::string text = "local S = {}\nfunction S:tick()\n\tself.a = 1\nend\nfunction S:late_tick()\n\tself.b = 1\nend\nreturn S\n";
	s.script("S", text);
	s.begin();
	for (const EntityId id : {EntityId{1}, EntityId{2}, EntityId{3}}) s.add(id, "S");
	for (const Resume step : {Resume::Into, Resume::Over, Resume::Out}) {
		s.again();
		s.breakpoint("S", {4});
		s.runtime->call(1, "tick");
		s.debugger.clear_breakpoints();
		s.again();
		s.then = {step, step};
		s.debugger.break_next();
		s.runtime->call("tick");
		s.runtime->call("late_tick");
		const std::string places = joined(s.places(true));
		if (step == Resume::Out) ENGINE_CHECK_EQ(places, std::string("S:3@1 S:3@2 S:3@3"));
		else ENGINE_CHECK_EQ(places, std::string("S:3@1 S:4@1 S:3@2"));
		ENGINE_CHECK_EQ(s.stops[0].reason == StopReason::Break, true);
	}
	s.again();
	s.then = {Resume::Out};
	s.breakpoint("S", {3});
	s.runtime->call(3, "tick");
	s.breakpoint("S", {});
	s.runtime->call("late_tick");
	ENGINE_CHECK_EQ(joined(s.places(true)), std::string("S:3@3 S:6@1"));
}

// Criterion 9: the three steps in every callback of a tick, and break on error too.
ENGINE_TEST(steps_and_break_on_error_work_in_every_callback)
{
	using enum Resume;
	for (const std::string callback : callback_names) {
		Session s;
		s.script("S", "local S = {}\nlocal function twice(x)\n\tlocal y = x * 2\n\treturn y\nend\nfunction S:" + callback
			+ "()\n\tself.a = twice(1)\n\tself.b = twice(2)\n\tself.c = twice(3)\nend\nreturn S\n");
		s.script("Fails", "local S = {}\nfunction S:" + callback + "()\n\tlocal t\n\tt.x = 1\nend\nreturn S\n");
		s.begin();
		s.add(1, "S");
		s.add(2, "Fails");
		s.debugger.set_break_on_error(true);
		s.breakpoint("S", {7});
		s.then = {Over, Into, Over, Out, Continue, Continue};
		ENGINE_CHECK_EQ(s.runtime->call(callback), std::size_t{1});
		ENGINE_CHECK_EQ(callback + " " + joined(s.places(true)), callback + " " + (callback == "on_stop" ? "" : "S:7@1 S:8@1 S:3@1 S:4@1 S:9@1 Fails:4@2"));
		for (std::size_t i = 0; i < s.stops.size(); ++i) {
			ENGINE_CHECK_EQ(s.stops[i].callback, callback);
			const StopReason reason = i == 0 ? StopReason::Breakpoint : i + 1 == s.stops.size() ? StopReason::Error : StopReason::Step;
			ENGINE_CHECK_EQ(std::string(to_string(s.stops[i].reason)), std::string(to_string(reason)));
		}
		ENGINE_CHECK_EQ(s.runtime->take_errors().size(), std::size_t{1});
		ENGINE_CHECK_NEAR(std::get<double>(*s.runtime->field(1, "c")), 6, 0);
	}
}

// And inside what the C library calls (a sort, a gsub) and a module's top level, reached by require.
ENGINE_TEST(steps_work_in_a_sort_a_gsub_and_a_modules_top_level)
{
	using enum Resume;
	const std::string text = R"lua(local S = {}
local function twice(x)
	return x * 2
end
function S:tick()
	table.sort({ 2, 1 }, function(a, b)
		local c = twice(a)
		return c < twice(b)
	end)
	string.gsub('a', '%a', function(c)
		local n = twice(1)
		return c
	end)
	local m = require('/Game/Scripts/Module')
	self.done = m.four
end
return S
)lua";
	const auto walk = [&](const std::string& script, int line, std::vector<Resume> then) {
		Session s;
		s.script("S", text);
		s.script("Module", "local M = {}\nlocal function twice(x)\n\treturn x * 2\nend\nM.four = twice(2)\nM.six = twice(3)\nreturn M\n");
		s.begin();
		s.add(1, "S");
		s.breakpoint(script, {line});
		s.then = std::move(then);
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
		ENGINE_CHECK_NEAR(std::get<double>(*s.runtime->field(1, "done")), 4, 0);
		return joined(s.places());
	};
	// The comparison runs once for two values. Out of it, or over its end: the function that sorts.
	ENGINE_CHECK_EQ(walk("S", 7, {Into, Out, Into, Over, Continue}), std::string("S:7 S:3 S:8 S:3 S:10"));
	ENGINE_CHECK_EQ(walk("S", 7, {Over, Over, Continue}), std::string("S:7 S:8 S:10"));
	ENGINE_CHECK_EQ(walk("S", 7, {Out, Continue}), std::string("S:7 S:10"));
	ENGINE_CHECK_EQ(walk("S", 11, {Into, Out, Over, Continue}), std::string("S:11 S:3 S:12 S:14"));
	ENGINE_CHECK_EQ(walk("S", 11, {Out, Continue}), std::string("S:11 S:14"));
	// Into a module, over it, and out of its top level to the script that required it.
	ENGINE_CHECK_EQ(walk("S", 14, {Into, Continue}), std::string("S:14 Module:1"));
	ENGINE_CHECK_EQ(walk("S", 14, {Over, Continue}), std::string("S:14 S:15"));
	ENGINE_CHECK_EQ(walk("Module", 5, {Into, Out, Over, Over, Continue}), std::string("Module:5 Module:3 Module:6 Module:7 S:15"));
	ENGINE_CHECK_EQ(walk("Module", 5, {Out, Continue}), std::string("Module:5 S:15"));
}

// Breakpoints and a break may be set from inside a call and while stopped, and act at once.
ENGINE_TEST(breakpoints_change_while_a_script_runs_or_is_stopped)
{
	Session s;
	s.script("S", "local S = {}\nfunction S:tick()\n\tengine.game.announce('a')\n\tself.x = 1\n\tself.x = 2\n\tself.x = 3\nend\nreturn S\n");
	s.begin();
	s.add(1, "S");
	s.host.hear = [&](std::string_view) { s.breakpoint("S", {5}); };
	s.at_stop = [&](const DebugStop&) { s.breakpoint("S", {6}); };
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:5 S:6"));
	s.again();
	s.host.hear = nullptr;
	s.at_stop = [&](const DebugStop& stop) { if (stop.line == 6) s.debugger.break_next(); };
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:6 S:7"));
	ENGINE_CHECK(s.stops[1].reason == StopReason::Break);
	// Without anything stopped, resume() says nothing.
	s.again();
	s.debugger.resume(Resume::Abort);
	s.debugger.clear_breakpoints();
	s.runtime->call("tick");
	ENGINE_CHECK(s.stops.empty());
	ENGINE_CHECK(!s.runtime->aborting());
}

// ---- Errors ----

ENGINE_TEST(break_on_error_stops_before_an_uncaught_error_unwinds)
{
	struct Case {
		std::string body, message;
		int line; // Of the script, where the body is line 6.
	};
	const std::vector<Case> cases{
		{"error('boom')", "boom", 6},
		{"local t\n\tt.x = 1", "attempt to index a nil value (local 't')", 7},
		{"error({})", "(the error is a table value, not a message)", 6},
		{"error(5)", "5", 6},
		{"error(5.5)", "5.5", 6},
		{"error()", "(the error is a nil value, not a message)", 6},
		{"error('plain', 0)", "plain", 6},
		{"Entity():destroy()", "this Entity() names no entity", 6},
		{"require('/Game/Scripts/Broken')", "/Game/Scripts/Broken:1: unexpected symbol", 6},
		{"table.sort({ 1, 2 }, function()\n\t\terror('in sort')\n\tend)", "in sort", 7},
		{"coroutine.wrap(function()\n\t\terror('inside')\n\tend)()", "inside", 8}, // Where the coroutine was resumed: its own stack has ended.
		{"while true do end", "took too long", 6},
	};
	for (const Case& c : cases) {
		std::string reported[2];
		for (const bool on : {false, true}) {
			Session s;
			s.limits.instructions_per_call = 20'000;
			s.script("Broken", "return +\n");
			s.script("S", "local S = {}\nlocal function closing() return setmetatable({}, { __close = function() engine.game.announce('closed') end }) end\n"
				"function S:tick()\n\tlocal a = pcall(error, 'caught')\n\tlocal last <close> = closing()\n\t" + c.body + "\nend\nreturn S\n");
			s.begin();
			s.add(4, "S");
			s.debugger.set_break_on_error(on);
			std::size_t closed = 99;
			s.at_stop = [&](const DebugStop&) { closed = s.host.said.size(); };
			const auto events = s.runtime->debug_events();
			ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{0});
			ENGINE_CHECK_EQ(s.runtime->debug_events(), events); // No line is looked at for it.
			ENGINE_CHECK_EQ(joined(s.host.said), std::string("closed"));
			reported[on] = described(s.runtime->take_errors());
			ENGINE_CHECK(!s.runtime->enabled(4));
			ENGINE_CHECK_EQ(s.stops.size(), std::size_t(on));
			if (!on || s.stops.empty()) continue;
			const DebugStop& stop = s.stops[0];
			ENGINE_CHECK_EQ(closed, std::size_t{0});
			ENGINE_CHECK(stop.reason == StopReason::Error);
			ENGINE_CHECK_EQ(stop.script, std::string("/Game/Scripts/S"));
			ENGINE_CHECK_EQ(stop.line, c.line);
			ENGINE_CHECK_EQ(stop.entity, EntityId{4});
			ENGINE_CHECK_EQ(stop.callback, std::string("tick"));
			if (!contains(stop.message, c.message)) ENGINE_CHECK_EQ(stop.message, c.message);
			if (c.message == "boom") ENGINE_CHECK_EQ(stop.message, c.message); // Without the place in front.
		}
		ENGINE_CHECK_EQ(reported[0], reported[1]);
		ENGINE_CHECK(!reported[0].empty());
	}
}

// In a module's top level the error passes through require's own frame: one stop, at the module's line, and none when the
// script catches it.
ENGINE_TEST(break_on_error_stops_in_a_module_a_callback_requires)
{
	for (const bool caught : {false, true}) {
		Session s;
		s.script("Bad", "local M = {}\nlocal t\nt.x = 1\nreturn M\n");
		s.script("S", caught ? "local S = {}\nfunction S:tick()\n\tself.ok = pcall(require, '/Game/Scripts/Bad')\nend\nreturn S\n"
							 : "local S = {}\nfunction S:tick()\n\trequire('/Game/Scripts/Bad')\nend\nreturn S\n");
		s.begin();
		s.add(6, "S");
		s.debugger.set_break_on_error(true);
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t(caught));
		ENGINE_CHECK_EQ(joined(s.places(true)), std::string(caught ? "" : "Bad:3@6"));
		for (const auto& stop : s.stops) {
			ENGINE_CHECK_EQ(stop.message, std::string("attempt to index a nil value (local 't')"));
			ENGINE_CHECK_EQ(stop.callback, std::string("tick"));
		}
		const auto errors = s.runtime->take_errors();
		ENGINE_CHECK_EQ(errors.size(), std::size_t(!caught));
		if (!errors.empty()) ENGINE_CHECK_EQ(errors[0].line, 3);
	}
}

// The one place where a script that reads no memory sees that lines are looked at (script_debugger.h): Lua wants 20 free
// places of the stack for each look, so the stack is full some calls earlier, in the function and not at its call. If this
// fails because there is no difference any more, the docs promise too little. Break on error alone changes nothing.
ENGINE_TEST(a_stack_overflow_comes_earlier_when_armed)
{
	struct Seen {
		double depth = 0;
		std::string caught, uncaught;
		std::size_t stops = 0;
	};
	const auto run = [](bool break_on_error, bool armed) {
		Session s;
		std::string wide = "local p0"; // Fills most of the stack in few calls: many calls take long.
		for (int i = 1; i < 190; ++i) wide += ", p" + std::to_string(i);
		s.script("S", R"lua(local S = {}
local depth
local function down()
	local a = 1
	depth = depth + a
	down()
	return a
end
local function wide(n)
	)lua" + wide + R"lua(
	if n > 0 then wide(n - 1) else down() end
	return n
end
function S:tick()
	depth = 0
	local ok, message = pcall(wide, 5000)
	self.depth, self.message = depth, message
end
function S:late_tick() wide(5000) end
return S
)lua");
		s.begin();
		s.add(1, "S");
		s.debugger.set_break_on_error(break_on_error);
		if (armed) s.breakpoint("Other", {1000});
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
		ENGINE_CHECK_EQ(s.runtime->call("late_tick"), std::size_t{0});
		const auto errors = s.runtime->take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		return Seen{std::get<double>(*s.runtime->field(1, "depth")), std::get<std::string>(*s.runtime->field(1, "message")), errors[0].located(), s.stops.size()};
	};
	const Seen plain = run(false, false), attached = run(true, false), armed = run(true, true);
	ENGINE_CHECK(contains(plain.caught, "S:6: stack overflow"));
	ENGINE_CHECK(contains(plain.uncaught, "S:6: stack overflow"));
	ENGINE_CHECK(plain.depth == attached.depth && plain.caught == attached.caught && plain.uncaught == attached.uncaught);
	ENGINE_CHECK_EQ(attached.stops, std::size_t{1});
	ENGINE_CHECK_EQ(armed.stops, std::size_t{1});
	ENGINE_CHECK(contains(armed.caught, "S:4: stack overflow"));
	ENGINE_CHECK(contains(armed.uncaught, "S:4: stack overflow"));
	ENGINE_CHECK(armed.depth < plain.depth && armed.depth > 0 && armed.depth > plain.depth - 20);
}

// After an error the function is gone and its call with it; what is still to run are its __close functions.
ENGINE_TEST(a_step_after_an_error_goes_on_where_scripts_do)
{
	Session s;
	s.script("S", "local S = {}\nlocal function close()\n\tlocal a = 1\nend\nfunction S:tick()\n\tlocal c <close> = setmetatable({}, { __close = close })\n\terror('no')\nend\n"
		"function S:late_tick()\n\tself.a = 1\nend\nreturn S\n");
	for (const Resume step : {Resume::Into, Resume::Over, Resume::Out}) {
		s.again();
		s.begin();
		s.add(1, "S");
		s.add(2, "S");
		s.debugger.set_break_on_error(true);
		s.then = {step};
		s.runtime->call(1, "tick");
		s.runtime->call("late_tick");
		ENGINE_CHECK_EQ(joined(s.places(true)), std::string(step == Resume::Into ? "S:7@1 S:3@1" : "S:7@1 S:10@2"));
	}
}

ENGINE_TEST(break_on_error_leaves_caught_errors_on_stop_and_later_scripts_alone)
{
	Session s;
	s.script("Catches", "local S = {}\nfunction S:tick()\n\tpcall(error, 'a')\n\tpcall(function() local t = nil; t.x = 1 end)\n\txpcall(error, print, 'b')\n"
		"\tcoroutine.resume(coroutine.create(function() error('c') end))\nend\nfunction S:on_stop() error('late') end\nreturn S\n");
	s.script("Fails", "local S = {}\nfunction S:tick()\n\terror('d')\nend\nreturn S\n");
	s.begin();
	s.add(1, "Catches");
	s.add(2, "Fails");
	s.add(3, "Catches");
	s.debugger.set_break_on_error(true);
	s.then = {Resume::Over}; // Its call is over: the next line that runs.
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places(true)), std::string("Fails:3@2 Catches:3@3"));
	s.stops.clear();
	s.runtime->call("on_stop");
	ENGINE_CHECK(s.stops.empty());
	ENGINE_CHECK_EQ(s.runtime->take_errors().size(), std::size_t{3});
}

// ---- Coroutines ----

ENGINE_TEST(coroutines_are_not_stopped_in_and_a_step_passes_them)
{
	Session s;
	s.script("S", R"lua(local S = {}
local function inner()
	local a = 1
	coroutine.yield(a)
	return a + 1
end
function S:start()
	self.co = coroutine.create(inner)
end
function S:tick()
	local ok, v = coroutine.resume(self.co)
	local w = coroutine.wrap(inner)
	self.sum = v + w()
end
return S
)lua");
	s.begin();
	s.add(1, "S");
	s.add(2, "S");
	s.runtime->call(1, "start"); // Before the hook is armed...
	s.breakpoint("S", {3, 4, 5, 11});
	s.runtime->call(2, "start"); // ...and after.
	for (const Resume step : {Resume::Into, Resume::Over}) {
		s.again();
		s.then = {step, step, step, Resume::Continue, step, step, step, Resume::Continue};
		s.runtime->call("tick");
		ENGINE_CHECK_EQ(joined(s.places(true)), std::string("S:11@1 S:12@1 S:13@1 S:14@1 S:11@2 S:12@2 S:13@2 S:14@2"));
	}
	const auto sum = s.runtime->field(2, "sum");
	ENGINE_CHECK_NEAR(std::get<double>(*sum), 3, 0);
	ENGINE_CHECK(s.runtime->take_errors().empty());
}

// One made while the hook is armed copies its events, and drops them at the first.
ENGINE_TEST(a_coroutine_made_while_armed_has_no_events_after_its_first)
{
	const auto run = [](int turns, DebugEvents events) {
		Session s;
		s.script("S", std::string("local S = {}\nfunction S:tick()\n\tcoroutine.wrap(function()\n\t\t") + (turns % 2 ? "local odd = 1\n" : "") + "for i = 1, " + std::to_string(turns)
			+ " do\n\t\t\tlocal x = i\n\t\tend\n\tend)()\nend\nreturn S\n");
		s.begin();
		s.add(1, "S");
		s.runtime->watch(events);
		s.runtime->begin_tick();
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
		return std::pair{s.runtime->debug_events(), s.runtime->tick_instructions()};
	};
	for (const auto events : {DebugEvents::Lines, DebugEvents::LinesAndCalls}) {
		const auto [few, small] = run(1, events);
		const auto [many, large] = run(20'000, events);
		ENGINE_CHECK_EQ(few, many);
		ENGINE_CHECK(few > 1);
		ENGINE_CHECK_EQ(large, run(20'000, DebugEvents::None).second);
		ENGINE_CHECK(large > small);
		// Its count goes on where it was: whether a loop near the thousand reaches it is the same.
		int reached = 0;
		for (int turns = 470; turns < 510; ++turns) {
			const std::uint64_t count = run(turns, events).second;
			ENGINE_CHECK_EQ(count, run(turns, DebugEvents::None).second);
			reached += count > 0;
		}
		ENGINE_CHECK(reached > 0 && reached < 40);
	}
}

// ---- Ending a stopped tick ----

ENGINE_TEST(an_aborted_tick_ends_every_call_and_is_nobodys_error)
{
	// Each stops at "here" and would say "after" if it ran on.
	const std::vector<std::string> bodies{
		"local a = 1 -- here\n\tengine.game.announce('after')",
		"pcall(function()\n\t\tlocal a = 1 -- here\n\tend)\n\tengine.game.announce('after')",
		"pcall(pcall, function()\n\t\tlocal a = 1 -- here\n\tend) engine.game.announce('after')",
		"while true do pcall(function()\n\t\tlocal a = 1 -- here\n\t\tengine.game.announce('after') end) end",
		"xpcall(function()\n\t\tlocal a = 1 -- here\n\tend, function() engine.game.announce('after') while true do end end) engine.game.announce('after')",
		"table.sort({ 3, 2, 1 }, function(a, b)\n\t\treturn a < b -- here\n\tend) engine.game.announce('after')",
		"pcall(string.gsub, 'abc', '.', function()\n\t\treturn 'x' -- here\n\tend) engine.game.announce('after')",
		"pcall(require, '/Game/Scripts/Module') engine.game.announce('after')",
		"local a = 1 -- here\n\tcoroutine.wrap(function() engine.game.announce('after') end)()",
		"local a = 1 -- here\n\tengine.spawn(self.entity) engine.game.announce('after')",
		"local c <close> = setmetatable({}, { __close = function() engine.game.announce('after') while true do end end })\n\tlocal a = 1 -- here",
		"local co = coroutine.create(function() local c <close> = setmetatable({}, { __close = function() engine.game.announce('after') end }) coroutine.yield() end)\n"
		"\tcoroutine.resume(co)\n\tpcall(function()\n\t\tlocal a = 1 -- here\n\tend) coroutine.close(co)",
		"pcall(stopped) engine.game.announce('after')",
		"xpcall(stopped, print) engine.game.announce('after')",
		"local c <close> = setmetatable({}, { __close = self.waiting })\n\tpcall(stopped)",
		"error('uncaught')",
		"pcall(function() end) table.sort({ 2, 1 }, function() error('uncaught') end)",
	};
	const std::string module = "local a = 1 -- here\nengine.game.announce('after')\nreturn {}\n";
	for (const auto& body : bodies) {
		Session s;
		// `waiting` is a coroutine from before the hook was armed: only the budget's looks come in it.
		const std::string text = "local S = {}\nlocal function stopped()\n\tlocal a = 1" + std::string(contains(body, "stopped") ? " -- here" : "")
			+ "\nend\nfunction S:start()\n\tself.waiting = coroutine.wrap(function() pcall(function() for i = 1, 5000 do end end) engine.game.announce('after') end)\nend\n"
			"function S:tick()\n\t" + body + "\nend\nfunction S:late_tick() engine.game.announce('after') end\n"
			"function S:on_stop()\n\tengine.game.announce('stop')\nend\nreturn S\n";
		s.script("S", text);
		s.script("Module", module);
		s.script("Plain", "local S = {}\nfunction S:tick() engine.game.announce('tick') end\nS.late_tick = print\nfunction S:on_stop() engine.game.announce('stop') end\nreturn S\n");
		s.begin();
		s.add(1, "Plain");
		s.add(2, "S");
		s.add(3, "Plain");
		s.debugger.set_break_on_error(true);
		s.runtime->call("start");
		if (contains(text, "-- here")) s.breakpoint("S", {line_of(text, "-- here"), line_of(text, "engine.game.announce('stop')")});
		if (contains(body, "Module")) s.breakpoint("Module", {1});
		s.after = Resume::Abort;
		s.runtime->begin_tick();
		s.runtime->call("tick");
		s.runtime->call("late_tick");
		s.runtime->call(3, "tick");
		ENGINE_CHECK_EQ(s.stops.size(), std::size_t{1});
		ENGINE_CHECK_EQ(joined(s.host.said), std::string("tick"));
		if (joined(s.host.said) != "tick") ENGINE_CHECK_EQ(body, std::string()); // Says which.
		ENGINE_CHECK(s.runtime->take_output().empty()); // No line of Plain's late_tick could have ended it: it is not called.
		ENGINE_CHECK(s.runtime->aborting());
		ENGINE_CHECK(s.runtime->take_errors().empty());
		for (const EntityId id : {EntityId{1}, EntityId{2}, EntityId{3}}) ENGINE_CHECK(s.runtime->enabled(id));
		s.runtime->clear_abort();
		s.runtime->begin_tick();
		s.host.said.clear();
		ENGINE_CHECK_EQ(s.runtime->call("on_stop"), std::size_t{3});
		ENGINE_CHECK_EQ(joined(s.host.said), std::string("stop stop stop"));
		ENGINE_CHECK_EQ(s.stops.size(), std::size_t{1});
		// The runtime is as usable as before.
		ENGINE_CHECK_EQ(s.runtime->call(1, "tick"), true);
		ENGINE_CHECK(s.runtime->take_errors().empty());
	}
}

ENGINE_TEST(an_aborted_tick_loads_no_script_and_reports_none)
{
	Session s;
	s.script("S", "local S = {}\nfor i = 1, 10 do end\nreturn S\n");
	s.begin();
	s.runtime->abort_calls(); // From outside too, while nothing runs.
	ENGINE_CHECK(!s.runtime->load("/Game/Scripts/S"));
	ENGINE_CHECK(s.runtime->take_errors().empty());
	s.runtime->clear_abort();
	ENGINE_CHECK(static_cast<bool>(s.runtime->load("/Game/Scripts/S")));
}

// ---- In a running world ----

ENGINE_TEST(a_run_that_was_stopped_is_the_run_that_was_not)
{
	struct Run {
		SceneSnapshot scene;
		Lines seen;
		std::vector<std::optional<Value>> fields; // Of every instance's self, after every tick.
		ScriptCosts costs;
		std::size_t stops = 0, errors = 0;
	};
	const auto run = [](bool record, bool debug) {
		World w;
		add_lively_scripts(w);
		w.script("Walker", R"lua(local S = {}
local function wave(...)
	local sum = 0
	for i, v in ipairs({ ... }) do sum = sum + v * i end
	return math.sin(sum)
end
function S:start() self.steps = 0 end
function S:tick(dt)
	self.steps = self.steps + 1
	self.entity.position = self.entity.position + Vec3(wave(self.steps, 1, 2), 0, dt)
	pcall(function() error('caught') end)
end
return S
)lua");
		w.floor();
		const EntityId prefab = w.add("Prefab", at(0, 5, 0));
		w.add("Spark", at(1, 2, 0), World::scripted("Spark"), prefab);
		w.add("Spawner", {}, World::scripted("Spawner"));
		for (int i = 0; i < 4; ++i) w.add("Hog", {}, World::scripted("Hog"));
		w.add("Walker", {}, World::scripted("Walker"));
		w.record = record;
		w.begin();
		Run out;
		ScriptDebugger* self = nullptr;
		ScriptDebugger debugger([&](const DebugStop& stop) {
			if (stop.reason == StopReason::Error) ++out.errors;
			const Resume ways[] = {Resume::Over, Resume::Into, Resume::Into, Resume::Out, Resume::Continue};
			self->resume(ways[out.stops++ % 5]);
		});
		self = &debugger;
		if (debug) debugger.attach(&w.scripts->runtime());
		const auto note = [&] {
			out.seen.push_back(std::to_string(w.scripts->runtime().tick_instructions()));
			out.seen.push_back(described(w.errors()));
			for (const auto& line : w.lines()) out.seen.push_back(line);
			for (const auto& issue : w.scripts->take_issues()) out.seen.push_back(issue);
		};
		for (int tick = 0; tick < 60; ++tick) {
			if (debug && tick % 4 == 1) {
				debugger.set_breakpoints("/Game/Scripts/Spark", {1, 3, 4});
				debugger.set_breakpoints("/Game/Scripts/Spawner", {3, 4, 6});
				debugger.set_breakpoints("/Game/Scripts/Walker", {4, 9, 11});
				debugger.set_break_on_error(true);
			}
			if (debug && tick % 4 == 3) debugger.clear_breakpoints();
			if (debug && tick % 9 == 0) debugger.break_next();
			w.tick();
			note();
			for (const EntityId id : w.scripts->runtime().instances())
				for (const char* name : {"age", "text", "steps"}) out.fields.push_back(w.scripts->runtime().field(id, name));
		}
		w.scripts->stop();
		note();
		out.costs = w.scripts->runtime().costs();
		out.scene = w.scene.snapshot();
		return out;
	};
	const Run plain = run(false, false), recorded = run(true, false), debugged = run(false, true), both = run(true, true);
	for (const Run* other : {&recorded, &debugged, &both}) {
		ENGINE_CHECK(plain.scene == other->scene);
		ENGINE_CHECK_EQ(plain.seen.size(), other->seen.size());
		ENGINE_CHECK(plain.seen == other->seen);
		ENGINE_CHECK(plain.fields == other->fields);
	}
	ENGINE_CHECK(std::count_if(plain.fields.begin(), plain.fields.end(), [](const auto& value) { return value.has_value(); }) > 200);
	// What the recorder charged to whom: times and memory aside, which are not the same twice.
	const auto charged = [](const ScriptCosts& costs) {
		Lines out;
		const auto add = [&](const std::string& whose, const CallCost& c) {
			out.push_back(whose + " " + std::to_string(c.calls) + " calls " + std::to_string(c.failures) + " failed " + std::to_string(c.skipped) + " skipped "
				+ std::to_string(c.own.instructions) + "+" + std::to_string(c.own.library) + " of " + std::to_string(c.total.instructions) + "+" + std::to_string(c.total.library));
		};
		for (const auto& i : costs.instances) add(std::to_string(i.entity) + " " + i.script, i.cost), add(std::to_string(i.entity) + " on_stop", i.on_stop);
		for (const auto& script : costs.scripts)
			for (const auto& c : script.callbacks) add(script.script + " " + c.callback, c.cost);
		return out;
	};
	const Lines charged_recorded = charged(recorded.costs), charged_both = charged(both.costs);
	ENGINE_CHECK(charged_recorded.size() > 20);
	ENGINE_CHECK_EQ(charged_recorded.size(), charged_both.size());
	for (std::size_t i = 0; i < std::min(charged_recorded.size(), charged_both.size()); ++i) ENGINE_CHECK_EQ(charged_recorded[i], charged_both[i]);
	ENGINE_CHECK(debugged.stops > 200);
	ENGINE_CHECK(debugged.errors > 0);
	ENGINE_CHECK_EQ(debugged.stops, both.stops);
	ENGINE_CHECK_EQ(plain.stops, std::size_t{0});
	ENGINE_CHECK(contains(joined(plain.seen), "the most this tick: entity")); // The run did have a budget stop to compare.
}

ENGINE_TEST(a_spawned_entitys_start_is_stopped_in_one_tick_later)
{
	World w;
	const std::string spark = "local top = 1\nlocal S = {}\nlocal function two() return 2 end\nfunction S:start()\n\tself.a = two()\n\tself.b = 1\n\terror('spark')\nend\nreturn S\n";
	w.script("Spark", spark);
	w.script("Spawner", "local S = {}\nfunction S:tick()\n\tif engine.ticks() == 2 then engine.spawn(self.entity:children()[1]) end\n\tself.t = engine.ticks()\nend\nreturn S\n");
	const EntityId spawner = w.add("Spawner", {}, World::scripted("Spawner"));
	const EntityId child = w.add("Child", {}, {}, spawner);
	w.begin();
	const auto scripted = World::scripted("Spark");
	ENGINE_REQUIRE(static_cast<bool>(w.bus.execute(w.context, w.bus.revision(), commands::Command(commands::SetScript{child, scripted.script}))));
	Lines seen;
	ScriptDebugger* self = nullptr;
	ScriptDebugger debugger([&](const DebugStop& stop) {
		if (stop.entity == child) return; // It got its script in this test, and starts in the same tick as its copy.
		seen.push_back(std::to_string(w.scripts->ticks()) + " " + short_name(stop.script) + ":" + std::to_string(stop.line) + " " + stop.callback);
		if (stop.callback == "tick") self->resume(Resume::Into); // Over the spawn, whose top level is not stopped in.
		else if (stop.line != 7) self->resume(stop.line == 5 ? Resume::Into : stop.line == 3 ? Resume::Out : Resume::Over);
		else if (stop.reason == StopReason::Error) seen.push_back(stop.message);
	});
	self = &debugger;
	debugger.attach(&w.scripts->runtime());
	debugger.set_breakpoints("/Game/Scripts/Spark", {1, 5});
	debugger.set_break_on_error(true);
	w.tick();
	debugger.set_breakpoints("/Game/Scripts/Spawner", {3});
	w.tick();
	debugger.set_breakpoints("/Game/Scripts/Spawner", {});
	ENGINE_CHECK_EQ(joined(seen), std::string("2 Spawner:3 tick 2 Spawner:4 tick 2 Spawner:5 tick"));
	seen.clear();
	w.tick();
	ENGINE_CHECK_EQ(joined(seen), std::string("3 Spark:5 start 3 Spark:3 start 3 Spark:6 start 3 Spark:7 start 3 Spark:7 start spark")); // The last is the error.
	ENGINE_CHECK_EQ(w.errors().size(), std::size_t{2}); // The child's too.
}

// The tick goes on to its end with every call skipped, and stop() gives every instance its on_stop, also one that had not
// started and one whose event waited.
ENGINE_TEST(a_world_stops_cleanly_from_an_aborted_tick)
{
	World w;
	w.script("S", "local S = {}\nfunction S:start()\n\tprint('start')\nend\nfunction S:tick()\n\tprint('tick')\n\tself.entity.position = Vec3(1, 2, 3)\nend\n"
		"function S:late_tick() print('late') end\nfunction S:on_stop()\n\tprint('stop', self.entity.name)\nend\nreturn S\n");
	for (const char* name : {"A", "B", "C"}) w.add(name, {}, World::scripted("S"));
	for (const int line : {3, 6, 7}) {
		w.begin();
		int stops = 0;
		ScriptDebugger* self = nullptr;
		ScriptDebugger debugger([&](const DebugStop&) {
			++stops;
			if (stops == 2) self->resume(Resume::Abort);
		});
		self = &debugger;
		debugger.attach(&w.scripts->runtime());
		debugger.set_breakpoints("/Game/Scripts/S", {line, 11, 12});
		w.tick();
		ENGINE_CHECK_EQ(stops, 2);
		ENGINE_CHECK(w.scripts->runtime().aborting());
		const std::string seen = joined(w.lines());
		ENGINE_CHECK_EQ(seen, std::string(line == 3 ? "start" : line == 6 ? "start start start tick" : "start start start tick tick"));
		w.scripts->stop();
		ENGINE_CHECK(!w.scripts->runtime().aborting());
		ENGINE_CHECK_EQ(joined(w.lines()), std::string("stop\tA stop\tB stop\tC"));
		ENGINE_CHECK_EQ(stops, 2);
		ENGINE_CHECK(w.errors().empty());
		ENGINE_CHECK(w.scripts->take_issues().empty());
		w.scripts.reset(); // Before its debugger.
	}
}

// ---- The host's side ----

// Another script compiled and run while one is stopped, as the Script Editor's check does, is not charged to the stopped one:
// the parser compares long constants before anything is called.
ENGINE_TEST(checking_a_script_while_stopped_charges_the_stopped_one_nothing)
{
	const std::string constant(100'000, 'x');
	const Sources checked{{"/Game/Scripts/New", "local S = {}\nlocal a, b = '" + constant + "', '" + constant + "'\nfor i = 1, 5000 do end\nreturn S\n"}};
	const auto run = [&](bool check) {
		Session s;
		s.script("S", "local S = {}\nfunction S:tick()\n\tlocal t = { a = 1 }\n\tfor i = 1, 5000 do t.a = i end\nend\nreturn S\n");
		s.begin();
		s.runtime->record(true);
		s.add(1, "S");
		s.breakpoint("S", {3, 4});
		if (check) s.at_stop = [&](const DebugStop&) { // The loop stops thousands of times: a few are enough.
			if (s.stops.size() <= 4) ENGINE_CHECK(static_cast<bool>(inspect_script("/Game/Scripts/New", memory_loader(checked))));
		};
		s.runtime->begin_tick();
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
		ENGINE_CHECK(s.stops.size() >= 2);
		const auto cost = s.runtime->costs().instances.front().cost.own;
		return std::vector<std::uint64_t>{s.runtime->tick_instructions(), cost.instructions, cost.library};
	};
	ENGINE_CHECK(run(false) == run(true));
}

// While C++ handles an exception a stop would leave the handler's stack, so there is none; it comes at the next line after.
ENGINE_TEST(nothing_is_stopped_inside_a_catch_block)
{
	Session s;
	s.script("S", "local S = {}\nfunction S:tick()\n\tself.n = 1\nend\nreturn S\n");
	s.begin();
	s.add(1, "S");
	s.debugger.break_next();
	try {
		throw std::runtime_error("handled");
	} catch (const std::runtime_error&) {
		s.runtime->call("tick");
	}
	ENGINE_CHECK(s.stops.empty());
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:3"));
}

ENGINE_TEST(a_pause_that_throws_and_a_debugger_that_goes_do_no_harm)
{
	Session s;
	s.script("S", "local S = {}\nfunction S:tick()\n\tself.n = 1\n\tself.n = 2\nend\nreturn S\n");
	s.begin();
	s.add(1, "S");
	int stops = 0;
	{
		ScriptDebugger throws([&](const DebugStop&) {
			++stops;
			throw std::runtime_error("no");
		});
		s.debugger.attach(nullptr);
		throws.attach(s.runtime.get());
		throws.set_breakpoints("/Game/Scripts/S", {3, 4});
		ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
		ENGINE_CHECK_EQ(stops, 2);
	}
	// Gone, it is asked no more, and the hook comes for the budget alone.
	const auto events = s.runtime->debug_events();
	ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
	ENGINE_CHECK_EQ(stops, 2);
	ENGINE_CHECK_EQ(s.runtime->debug_events(), events);
	// Detached while stopped: the script goes on.
	s.debugger.attach(s.runtime.get());
	s.breakpoint("S", {3, 4});
	s.at_stop = [&](const DebugStop&) { s.debugger.attach(nullptr); };
	ENGINE_CHECK_EQ(s.runtime->call("tick"), std::size_t{1});
	ENGINE_CHECK_EQ(s.stops.size(), std::size_t{1});
	// A runtime that ends first, and the next one with the same breakpoints.
	s.again();
	s.debugger.attach(s.runtime.get());
	ENGINE_CHECK(s.debugger.attached());
	s.runtime.reset();
	ENGINE_CHECK(!s.debugger.attached());
	s.breakpoint("S", {4});
	s.begin();
	s.add(1, "S");
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(joined(s.places()), std::string("S:4"));
	ENGINE_CHECK(s.runtime->take_errors().empty());
}

// One debugger at a time: the first is told, so it neither takes the second out nor touches a runtime that is gone.
ENGINE_TEST(a_second_debugger_takes_the_place_of_the_first)
{
	Session s;
	s.script("S", "local S = {}\nfunction S:tick()\n\tself.n = 1\n\tself.n = 2\nend\nreturn S\n");
	s.begin();
	s.add(1, "S");
	s.breakpoint("S", {3});
	int stops = 0;
	ScriptDebugger second([&](const DebugStop&) { ++stops; });
	second.set_breakpoints("/Game/Scripts/S", {4});
	second.attach(s.runtime.get());
	ENGINE_CHECK(!s.debugger.attached());
	ENGINE_CHECK(second.attached());
	s.debugger.clear_breakpoints(); // The first's lists arm nothing and disarm nothing now...
	s.debugger.attach(nullptr);     // ...and it cannot take the second out.
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(stops, 1);
	ENGINE_CHECK(s.stops.empty());
	// Again to the same runtime: nobody is told, and it stays.
	second.attach(s.runtime.get());
	ENGINE_CHECK(second.attached());
	s.runtime->call("tick");
	ENGINE_CHECK_EQ(stops, 2);
	s.debugger.attach(s.runtime.get());
	ENGINE_CHECK(!second.attached());
	s.runtime.reset(); // Only the first hears of it; the second's end below must not touch the runtime.
	ENGINE_CHECK(!s.debugger.attached());
}

#ifdef GAMEENGINE_TEST_PLAYERS
// Criterion 12 of Milestone 13's plan, as the_player_does_not_hold_the_checker has it: the debugger's class by the name the
// compiler gives it, and a text of it, are in this program and not in the player's and the games'.
ENGINE_TEST(the_player_does_not_hold_the_debugger)
{
	const Lines words{std::string("ScriptDebugger@") + "scripting@engine", to_string(StopReason::Error)};
	const auto held = [&](const char* program) {
		std::ifstream in(program, std::ios::binary);
		const std::string bytes{std::istreambuf_iterator<char>(in), {}};
		ENGINE_CHECK(bytes.size() > 100'000);
		return std::count_if(words.begin(), words.end(), [&](const std::string& word) { return contains(bytes, word); });
	};
	ENGINE_CHECK_EQ(held(GAMEENGINE_TEST_THIS_PROGRAM), std::ptrdiff_t(words.size()));
	for (const char* program : {GAMEENGINE_TEST_PLAYERS ""})
		if (*program) ENGINE_CHECK_EQ(held(program), std::ptrdiff_t{0});
}
#endif
