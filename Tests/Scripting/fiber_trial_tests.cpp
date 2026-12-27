// Milestone 13, trial 0b (docs/MILESTONE_13_PLAN.md, 2.3): may a script be stopped by leaving its stack for another one?
// A tick runs on a Windows fiber; a stop switches back to the thread's own stack, where the editor would go on, and a
// continue switches into the tick again. Lua and sol2 directly, as the engine builds them: nothing of the engine is
// used or changed. What was observed is in docs/evidence/m13-debug/README.md. Windows only.
#include "engine/test/test.h"

#include <engine_lua_budget.h>
#include <sol/sol.hpp>

#include <windows.h>

#include <xmmintrin.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Always true, unknown to the compiler: functions that only throw make it warn of unreachable code in sol2's headers.
bool always()
{
	static volatile bool yes = true;
	return yes;
}

std::string error_of(const sol::protected_function_result& result)
{
	const sol::error error = result;
	return error.what();
}

// What the linker reserved for the main thread's stack.
std::size_t main_stack_reserve()
{
	const auto* base = reinterpret_cast<const char*>(GetModuleHandleW(nullptr));
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	return static_cast<std::size_t>(reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew)->OptionalHeader.SizeOfStackReserve);
}

// Runs `work` on a stack of its own, on this thread. An exception that leaves `work` is thrown again by run(), on the
// stack that called it. A stopped fiber is never deleted: C++ objects may be alive on its stack.
class TickFiber {
public:
	explicit TickFiber(std::function<void()> work) : work_(std::move(work))
	{
		// The thread becomes a fiber once and stays one: turning it back while another TickFiber lives would leave that
		// one without a caller.
		caller_ = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
		fiber_ = CreateFiberEx(0, main_stack_reserve(), FIBER_FLAG_FLOAT_SWITCH, &TickFiber::entry, this);
		if (!caller_ || !fiber_) throw std::runtime_error("no fiber");
	}
	TickFiber(const TickFiber&) = delete;
	TickFiber& operator=(const TickFiber&) = delete;
	~TickFiber()
	{
		if (stopped_) engine::test::report_failure(__FILE__, __LINE__, "a stopped fiber was given up");
		else DeleteFiber(fiber_);
	}

	// Starts the work or continues it. True once it is finished, false when it stopped.
	bool run()
	{
		SwitchToFiber(fiber_);
		if (failure_) std::rethrow_exception(std::exchange(failure_, nullptr));
		return !stopped_;
	}
	// From the work: back to where run() was called, until it is called again.
	void stop()
	{
		stopped_ = true;
		SwitchToFiber(caller_);
		stopped_ = false;
	}
	// The most of its stack that was ever in use, in whole pages; known once it is finished.
	[[nodiscard]] std::size_t stack_used() const { return stack_used_; }

private:
	static void WINAPI entry(void* data)
	{
		auto& self = *static_cast<TickFiber*>(data);
		try {
			self.work_();
		} catch (...) {
			self.failure_ = std::current_exception();
		}
		const auto* block = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
		self.stack_used_ = static_cast<std::size_t>(static_cast<const char*>(block->StackBase) - static_cast<const char*>(block->StackLimit));
		SwitchToFiber(self.caller_); // Returning from here would end the thread.
	}

	std::function<void()> work_;
	void* caller_ = nullptr;
	void* fiber_ = nullptr;
	bool stopped_ = false;
	std::size_t stack_used_ = 0;
	std::exception_ptr failure_;
};

// A Lua state with the one hook the debugger would have: line events for its breakpoints and count events, as the
// budget's. Scripts are called as the engine calls them: lua_pcall with a message handler written in C++.
struct Trial {
	sol::state lua;
	std::set<int> breakpoints;           // Lines of the script.
	bool stop_on_error = false;          // Stops in the message handler, before the stack unwinds.
	bool aborting = false;               // Set while stopped: the hook raises instead of going on.
	bool raise_again = true;             // At every later look too, not only the first time.
	int raising = 0, raised = 0, stops = 0, stops_with_exception = 0;
	lua_State* at = nullptr;             // Where the script is stopped.
	std::unique_ptr<TickFiber> fiber;
	int status = LUA_OK;                 // How the script ended, with its result or error.
	std::string result;

	Trial()
	{
		*static_cast<Trial**>(lua_getextraspace(lua.lua_state())) = this;
		lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
		lua.set_function("__aborting", [this] { return aborting; });
		lua_sethook(lua.lua_state(), &hook, LUA_MASKLINE | LUA_MASKCOUNT, 1000);
	}

	// The sandbox's pcall and xpcall (Engine/Scripting/src/script_runtime.cpp): they pass the engine's own errors on.
	void use_sandbox()
	{
		lua.safe_script(R"(
			local raw_pcall, raw_xpcall, aborting, error = pcall, xpcall, __aborting, error
			local function pass_on(ok, ...)
				if not ok and aborting() then error((...), 0) end
				return ok, ...
			end
			pcall = function(...) return pass_on(raw_pcall(...)) end
			xpcall = function(...) return pass_on(raw_xpcall(...)) end
		)");
	}

	static Trial& of(lua_State* L) { return **static_cast<Trial**>(lua_getextraspace(L)); }

	void stop(lua_State* L)
	{
		at = L;
		++stops;
		if (std::current_exception()) ++stops_with_exception;
		fiber->stop();
		at = nullptr;
	}

	static void hook(lua_State* L, lua_Debug* event)
	{
		Trial& self = of(L);
		if (!self.fiber) return; // Only what start() runs is debugged.
		if (!self.aborting && event->event == LUA_HOOKLINE && self.breakpoints.contains(event->currentline)) self.stop(L);
		if (self.aborting && (self.raise_again || self.raised == 0)) {
			++self.raised;
			engine_lua_raise(L, "stopped by the debugger", &self.raising, &message_handler);
		}
	}

	static int message_handler(lua_State* L)
	{
		Trial& self = of(L);
		if (self.stop_on_error && !self.aborting) self.stop(L);
		lua_settop(L, 1);
		return 1;
	}

	// The script as one call, on this stack.
	void call(const std::string& text)
	{
		lua_State* L = lua.lua_state();
		const int top = lua_gettop(L);
		lua_pushcfunction(L, &message_handler);
		status = luaL_loadbufferx(L, text.data(), text.size(), "=trial", "t");
		if (status == LUA_OK) status = lua_pcall(L, 0, 1, top + 1);
		result = lua_isstring(L, -1) ? lua_tostring(L, -1) : luaL_typename(L, -1);
		lua_settop(L, top);
	}
	void start(std::string text)
	{
		stops = stops_with_exception = raised = 0;
		aborting = false;
		fiber = std::make_unique<TickFiber>([this, text = std::move(text)] { call(text); });
	}
	bool run() { return fiber->run(); }
};

// ---- What the editor would read of a stopped script, from the other stack. ----

// "trial:3" from the innermost function outwards; "C" for one written in C or C++.
std::vector<std::string> frames(lua_State* L)
{
	std::vector<std::string> found;
	lua_Debug frame{};
	for (int level = 0; lua_getstack(L, level, &frame); ++level) {
		lua_getinfo(L, "Sl", &frame);
		found.push_back(frame.currentline > 0 ? std::string(frame.short_src) + ":" + std::to_string(frame.currentline) : std::string("C"));
	}
	return found;
}

// A local variable of the innermost Lua function that has one of the name; "?" if none has.
std::string local(lua_State* L, const std::string& name)
{
	lua_Debug frame{};
	for (int level = 0; lua_getstack(L, level, &frame); ++level) {
		std::optional<std::string> value;
		for (int i = 1; const char* found = lua_getlocal(L, &frame, i); ++i) {
			if (found == name) {
				if (lua_type(L, -1) == LUA_TNUMBER) value = std::to_string(static_cast<int>(lua_tonumber(L, -1)));
				else value = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : luaL_typename(L, -1);
			}
			lua_pop(L, 1);
		}
		if (value) return *value;
	}
	return "?";
}

// What an editor does between two frames while a script is stopped: C++ exceptions, and another Lua state with errors
// of its own (checking a script). None of it may touch the stopped one.
void the_editor_goes_on()
{
	bool caught = false;
	try {
		throw std::out_of_range("the editor's own");
	} catch (const std::exception& e) {
		caught = std::string(e.what()) == "the editor's own";
	}
	ENGINE_CHECK(caught);
	ENGINE_CHECK(std::current_exception() == nullptr);
	sol::state other;
	other.open_libraries(sol::lib::base, sol::lib::table);
	other.set_function("fails", [] { return always() ? throw std::runtime_error("from C++") : 0; });
	const auto ran = other.safe_script("local ok, why = pcall(fails) local t = {3, 1, 2} table.sort(t, function(a, b) return a < b end) return tostring(ok) .. t[1] .. why",
		sol::script_pass_on_error);
	ENGINE_REQUIRE(ran.valid());
	const std::string text = ran;
	ENGINE_CHECK_EQ(text, std::string("false1from C++"));
	ENGINE_CHECK(!other.safe_script("error('unfinished')", sol::script_pass_on_error).valid());
}

struct Guard {
	int* destroyed;
	~Guard() { ++*destroyed; }
};

} // namespace

// Lua's errors are C++ exceptions here. They must unwind on the fiber's stack as on any other, before and after a stop.
ENGINE_TEST(lua_errors_unwind_on_a_fiber_after_a_stop)
{
	const std::string text = R"(local function fails(x)
	local kept = x
	return kept.height
end
local ok, why = pcall(fails, nil)
local again, reason = pcall(fails, false)
seen = tostring(ok) .. "|" .. why .. "|" .. tostring(again) .. "|" .. reason
return fails(nil))";
	Trial plain;
	plain.start(text);
	ENGINE_CHECK(plain.run());
	ENGINE_CHECK_EQ(plain.status, LUA_ERRRUN);
	ENGINE_CHECK(contains(plain.result, "trial:3: attempt to index a nil value (local 'kept')"));

	Trial stopped;
	stopped.breakpoints = {3}; // Each call stops on the line that fails, so the error is thrown right after a continue.
	stopped.start(text);
	while (!stopped.run()) {
		ENGINE_CHECK_EQ(local(stopped.at, "kept"), std::string(stopped.stops == 2 ? "boolean" : "nil"));
		the_editor_goes_on();
	}
	ENGINE_CHECK_EQ(stopped.stops, 3);
	ENGINE_CHECK_EQ(stopped.stops_with_exception, 0);
	ENGINE_CHECK_EQ(stopped.status, plain.status);
	ENGINE_CHECK_EQ(stopped.result, plain.result);
	const std::string seen = stopped.lua["seen"], expected = plain.lua["seen"];
	ENGINE_CHECK_EQ(seen, expected);
	ENGINE_CHECK(contains(seen, "false|trial:3: "));
}

// An exception of engine code becomes a Lua error in sol2, also when the script was stopped inside that code, and the
// C++ objects on the fiber are destroyed.
ENGINE_TEST(cpp_exceptions_pass_through_sol2_on_a_fiber)
{
	Trial trial;
	int destroyed = 0;
	trial.lua.set_function("spawn", [&](int id) -> int {
		const Guard guard{&destroyed};
		trial.stop(trial.lua.lua_state()); // As a script the engine function called would.
		if (always()) throw std::runtime_error("no entity " + std::to_string(id));
		return id;
	});
	trial.breakpoints = {2};
	trial.start(R"(local ok, why = pcall(spawn, 7)
seen = tostring(ok) .. "|" .. why
return spawn(8))");
	while (!trial.run()) the_editor_goes_on();
	ENGINE_CHECK_EQ(trial.stops, 3); // In each spawn, and on line 2.
	ENGINE_CHECK_EQ(trial.stops_with_exception, 0);
	ENGINE_CHECK_EQ(destroyed, 2);
	ENGINE_CHECK_EQ(trial.status, LUA_ERRRUN);
	ENGINE_CHECK_EQ(trial.result, std::string("no entity 8"));
	const std::string seen = trial.lua["seen"];
	ENGINE_CHECK_EQ(seen, std::string("false|no entity 7"));
}

// Stop, Restart or closing the editor while a script is stopped: the hook raises, and the script must end whatever it
// catches.
ENGINE_TEST(an_abort_ends_a_script_that_catches_errors)
{
	struct Case {
		const char* name;
		int line;
		const char* text;
	};
	const Case cases[] = {
		{"in pcall", 2, "pcall(function()\n local x = 1\n end)\nafter = true"},
		{"in pcall in pcall", 3, "pcall(function()\n pcall(function()\n local x = 1\n end)\n after = true\n end)\nafter = true"},
		{"in a pcall repeated for ever", 3, "while true do\n pcall(function()\n local x = 1\n end)\n end"},
		{"in xpcall, whose handler never ends", 2, "xpcall(function()\n local x = 1\n end, function() while true do end end)\nafter = true"},
		{"in xpcall in xpcall", 3,
			"local function spin() while true do end end\nxpcall(function() xpcall(function()\n local x = 1\n end, spin) after = true end, spin)\nafter = true"},
		{"in a sort in pcall", 2, "pcall(table.sort, {3, 1, 2}, function(a, b)\n return a < b\n end)\nafter = true"},
		{"in a call from C++ in pcall", 2, "pcall(through_cpp, function()\n local x = 1\n end)\nafter = true"},
	};
	for (const bool sandbox : {true, false}) {
		for (const Case& each : cases) {
			Trial trial;
			int destroyed = 0;
			trial.lua.set_function("through_cpp", [&](const sol::protected_function& f) {
				const Guard guard{&destroyed};
				if (const auto called = f(); !called.valid()) throw std::runtime_error("the C++ caller saw it fail");
			});
			if (sandbox) trial.use_sandbox();
			trial.breakpoints = {each.line};
			trial.start(each.text);
			ENGINE_REQUIRE(!trial.run());
			the_editor_goes_on();
			trial.aborting = true;
			const bool ended = trial.run();
			ENGINE_CHECK(ended);
			ENGINE_CHECK_EQ(trial.stops, 1);
			// With the plain pcall the script does go on after it, but only to the hook's next look, one line later.
			const bool after = trial.lua["after"].get_or(false);
			const bool as_it_should = trial.status == LUA_ERRRUN && !after &&
				(contains(trial.result, "stopped by the debugger") || contains(trial.result, "the C++ caller saw it fail"));
			if (!as_it_should)
				engine::test::report_failure(__FILE__, __LINE__, std::string(each.name) + (sandbox ? ", sandbox: " : ", plain: ") + trial.result);
			if (contains(each.text, "through_cpp")) ENGINE_CHECK_EQ(destroyed, 1);
		}
	}

	// Raising once is not enough: the script's own pcall swallows it, and the script runs on.
	Trial once;
	once.raise_again = false;
	once.breakpoints = {2};
	once.start(cases[0].text);
	ENGINE_REQUIRE(!once.run());
	once.aborting = true;
	ENGINE_CHECK(once.run());
	const bool after = once.lua["after"].get_or(false);
	ENGINE_CHECK(after);
	ENGINE_CHECK_EQ(once.status, LUA_OK);
}

// Lua cannot yield across table.sort, but a fiber leaves the C function's frame where it is.
ENGINE_TEST(a_script_stops_inside_table_sort)
{
	const std::string text = R"(local t = {}
for i = 1, 40 do t[i] = (i * 17) % 41 end
table.sort(t, function(a, b)
	return a < b
end)
return table.concat(t, " "))";
	Trial plain;
	plain.start(text);
	ENGINE_CHECK(plain.run());
	ENGINE_CHECK_EQ(plain.status, LUA_OK);

	Trial stopped;
	stopped.breakpoints = {4};
	stopped.start(text);
	while (!stopped.run()) {
		ENGINE_CHECK((frames(stopped.at) == std::vector<std::string>{"trial:4", "C", "trial:3"}));
		const int a = std::stoi(local(stopped.at, "a")), b = std::stoi(local(stopped.at, "b"));
		ENGINE_CHECK(a >= 1 && a <= 40 && b >= 1 && b <= 40);
		if (stopped.stops % 25 == 1) the_editor_goes_on();
	}
	ENGINE_CHECK(stopped.stops > 100);
	ENGINE_CHECK_EQ(stopped.status, LUA_OK);
	ENGINE_CHECK_EQ(stopped.result, plain.result);
	std::printf("stops inside one table.sort: %d\n", stopped.stops);
}

// A script calls C++, which calls a script: three kinds of frames lie on the stopped stack.
ENGINE_TEST(a_script_stops_inside_a_call_from_cpp)
{
	Trial plain, trial;
	int destroyed = 0;
	for (Trial* each : {&plain, &trial}) {
		each->lua.set_function("protected_call", [&destroyed](const sol::protected_function& f, int x) -> int {
			const Guard guard{&destroyed};
			const auto called = f(x);
			if (!called.valid()) throw std::runtime_error("inner: " + error_of(called));
			return called.get<int>() + 1;
		});
		// As the engine's `require` calls a module: errors pass through the C++ function.
		each->lua.set_function("open_call", [&destroyed](const sol::unsafe_function& f, int x) -> int {
			const Guard guard{&destroyed};
			return f.call<int>(x) + 1;
		});
	}
	const std::string text = R"(local function inner(x)
	local doubled = x * 2
	if x > 9 then error("too big") end
	return doubled
end
local a, b = protected_call(inner, 3), open_call(inner, 4)
local ok, why = pcall(protected_call, inner, 10)
local again, reason = pcall(open_call, inner, 11)
return a .. " " .. b .. " " .. tostring(ok) .. " " .. why .. " " .. tostring(again) .. " " .. reason)";
	plain.start(text);
	ENGINE_CHECK(plain.run());
	ENGINE_CHECK_EQ(destroyed, 4);
	trial.breakpoints = {3};
	trial.start(text);
	std::vector<std::string> read;
	while (!trial.run()) {
		read.push_back(local(trial.at, "doubled"));
		const std::vector<std::string> stack = frames(trial.at);
		ENGINE_REQUIRE(stack.size() >= 3);
		ENGINE_CHECK_EQ(stack[0], std::string("trial:3"));
		ENGINE_CHECK_EQ(stack[1], std::string("C"));
		ENGINE_CHECK(contains(stack.back(), "trial:"));
		the_editor_goes_on();
	}
	ENGINE_CHECK((read == std::vector<std::string>{"6", "8", "20", "22"}));
	ENGINE_CHECK_EQ(destroyed, 8);
	ENGINE_CHECK_EQ(trial.status, LUA_OK);
	ENGINE_CHECK_EQ(trial.result, plain.result);
	ENGINE_CHECK(trial.result.starts_with("7 9 false inner: trial:3: too big")); // Then the trace sol2 adds.
	ENGINE_CHECK(trial.result.ends_with(" false trial:3: too big"));
}

// Break on error: the message handler runs before anything unwinds, so the failing function can still be read. No C++
// exception may be in flight there, for errors of Lua's own and for those sol2 makes of C++ exceptions.
ENGINE_TEST(a_script_stops_in_the_message_handler_of_an_error)
{
	struct Case {
		const char* text;
		const char* error;
		std::vector<std::string> stack; // The handler's own frame first.
	};
	const Case cases[] = {
		{"local hp, target = 7, nil\nreturn target.name", "trial:2: attempt to index a nil value (local 'target')", {"C", "trial:2"}},
		{"local hp = 7\nerror('out of ammo')", "trial:2: out of ammo", {"C", "C", "trial:2"}},
		{"local hp = 7\nlocal e = spawn()\nreturn e", "no such asset", {"C", "C", "trial:2"}},
		{"local hp = 7\nspawn_text()", "a text thrown", {"C", "C", "trial:2"}},
		{"local hp = 7\ntable.sort({2, 1}, function(a, b)\n return a.x < b end)", "trial:3: attempt to index a number value (local 'a')", {"C", "trial:3", "C", "trial:2"}},
	};
	for (const Case& each : cases) {
		Trial trial;
		trial.lua.set_function("spawn", [] { return always() ? throw std::runtime_error("no such asset") : 0; });
		trial.lua.set_function("spawn_text", [] { if (always()) throw std::string("a text thrown"); });
		trial.stop_on_error = true;
		trial.start(each.text);
		ENGINE_REQUIRE(!trial.run());
		ENGINE_CHECK_EQ(local(trial.at, "hp"), std::string("7"));
		const std::vector<std::string> stack = frames(trial.at);
		if (stack != each.stack) {
			std::string text;
			for (const auto& frame : stack) text += frame + " ";
			engine::test::report_failure(__FILE__, __LINE__, std::string(each.error) + ": stack " + text);
		}
		the_editor_goes_on();
		ENGINE_CHECK(trial.run());
		ENGINE_CHECK_EQ(trial.stops, 1);
		ENGINE_CHECK_EQ(trial.stops_with_exception, 0);
		ENGINE_CHECK_EQ(trial.status, LUA_ERRRUN);
		ENGINE_CHECK_EQ(trial.result, std::string(each.error));
	}

	// Stop pressed there, in a call C++ makes with the handler while scripts wait below it, one of them in a pcall. `guarded`
	// lets the error end there, so without an abort both go on (the last round, as the control); with one neither does.
	const std::string nested = R"(local function fails()
	local target = nil
	return target.name
end
pcall(function()
	guarded(fails)
	inner = true
end)
after = true)";
	struct Round {
		bool abort, sandbox;
	};
	for (const Round& round : {Round{true, true}, Round{true, false}, Round{false, true}}) {
		Trial trial;
		lua_register(trial.lua.lua_state(), "guarded", [](lua_State* L) -> int {
			lua_pushcfunction(L, &Trial::message_handler);
			lua_insert(L, 1);
			lua_pushboolean(L, lua_pcall(L, 0, 0, 1) == LUA_OK);
			return 1;
		});
		if (round.sandbox) trial.use_sandbox();
		trial.stop_on_error = true;
		trial.start(nested);
		ENGINE_REQUIRE(!trial.run());
		ENGINE_CHECK_EQ(local(trial.at, "target"), std::string("nil"));
		the_editor_goes_on();
		trial.aborting = round.abort;
		ENGINE_CHECK(trial.run());
		ENGINE_CHECK_EQ(trial.stops, 1);
		const bool inner = trial.lua["inner"].get_or(false), after = trial.lua["after"].get_or(false);
		ENGINE_CHECK_EQ(inner, !round.abort);
		ENGINE_CHECK_EQ(after, !round.abort);
		ENGINE_CHECK_EQ(trial.status, round.abort ? LUA_ERRRUN : LUA_OK);
		if (round.abort) ENGINE_CHECK_EQ(trial.result, std::string("stopped by the debugger"));
	}

	// An error the script catches never comes to this handler.
	Trial caught;
	caught.stop_on_error = true;
	caught.start("return tostring(pcall(error, 'quiet'))");
	ENGINE_CHECK(caught.run());
	ENGINE_CHECK_EQ(caught.stops, 0);
}

// Beyond the listed cases: what the design of 2.3 also rests on. An exception must not leave a fiber's first function,
// so its catch-all hands it over.
ENGINE_TEST(an_exception_that_leaves_the_tick_is_thrown_again_by_the_caller)
{
	struct Broken : std::runtime_error {
		using std::runtime_error::runtime_error;
		int code = 42;
	};
	int destroyed = 0, code = 0;
	TickFiber* self = nullptr;
	TickFiber tick([&] {
		const Guard guard{&destroyed};
		self->stop();
		throw Broken("the tick failed");
	});
	self = &tick;
	ENGINE_CHECK(!tick.run());
	the_editor_goes_on();
	try {
		tick.run();
	} catch (const Broken& e) {
		code = e.code;
		ENGINE_CHECK_EQ(std::string(e.what()), std::string("the tick failed"));
	}
	ENGINE_CHECK_EQ(code, 42);
	ENGINE_CHECK_EQ(destroyed, 1);
}

// The design never stops inside a catch block; this is how such a stop is told, and what happened when it was done
// anyway: the C++ runtime keeps the exception of each fiber apart, and nothing broke.
ENGINE_TEST(a_stop_inside_a_catch_block_is_seen_and_harmless)
{
	Trial trial;
	trial.lua.set_function("host", [&] {
		try {
			if (always()) throw std::runtime_error("the fiber's own");
		} catch (const std::exception&) {
			trial.stop(trial.lua.lua_state());
			throw;
		}
	});
	trial.start("local ok, why = pcall(host)\nreturn why");
	ENGINE_REQUIRE(!trial.run());
	ENGINE_CHECK_EQ(trial.stops_with_exception, 1);
	ENGINE_CHECK(std::current_exception() == nullptr); // Of this stack, not the fiber's.
	the_editor_goes_on();
	ENGINE_CHECK(trial.run());
	ENGINE_CHECK_EQ(trial.result, std::string("the fiber's own"));
}

namespace {
thread_local int on_this_thread = 0;

// 1/3 in the mode of the moment: a call of its own, and numbers the compiler does not know, so it is worked out there.
volatile float one = 1.0f, three = 3.0f;
__declspec(noinline) float third() { return one / three; }
}

// The scene, the ECS and physics check their thread: a fiber is the same one, with the same thread_local variables.
ENGINE_TEST(a_fiber_is_the_same_thread)
{
	std::thread::id id;
	int seen = 0;
	on_this_thread = 5;
	TickFiber* self = nullptr;
	TickFiber tick([&] {
		id = std::this_thread::get_id();
		seen = on_this_thread;
		on_this_thread = 6;
		self->stop();
		seen = on_this_thread;
	});
	self = &tick;
	ENGINE_CHECK(!tick.run());
	ENGINE_CHECK(id == std::this_thread::get_id());
	ENGINE_CHECK_EQ(seen, 5);
	ENGINE_CHECK_EQ(on_this_thread, 6); // So the runtime's `running` has to be cleared while stopped (the plan's 1.3).
	on_this_thread = 7;
	ENGINE_CHECK(tick.run());
	ENGINE_CHECK_EQ(seen, 7);
}

// But not with the same floating-point mode (rounding, tiny numbers flushed to zero): a new fiber starts with the default
// one, whatever its caller has set. Results stay the same only if the tick first copies the caller's, as slice 3c must.
ENGINE_TEST(a_fiber_starts_with_the_default_floating_point_mode)
{
	constexpr unsigned default_mode = 0x1F80, flush_tiny = 0x8040; // Flush to zero, and denormals are zero.
	const auto mode = [] { return _mm_getcsr() & ~static_cast<unsigned>(_MM_EXCEPT_MASK); }; // Without the sticky flags.
	struct Restore {
		unsigned saved = _mm_getcsr();
		~Restore() { _mm_setcsr(saved); }
	} const restore;

	const unsigned callers = default_mode | _MM_ROUND_TOWARD_ZERO | flush_tiny;
	_mm_setcsr(callers);
	const float expected = third();
	unsigned at_start = 0, copied = 0, continued = 0;
	float as_it_starts = 0, with_the_callers = 0, after_a_stop = 0;
	TickFiber* self = nullptr;
	TickFiber tick([&] {
		at_start = mode();
		as_it_starts = third();
		_mm_setcsr(callers);
		copied = mode();
		with_the_callers = third();
		self->stop();
		continued = mode();
		after_a_stop = third();
	});
	self = &tick;
	ENGINE_CHECK(!tick.run());
	ENGINE_CHECK_EQ(at_start, default_mode);
	ENGINE_CHECK(as_it_starts != expected); // A tick would compute something else.
	ENGINE_CHECK_EQ(copied, callers);
	ENGINE_CHECK_EQ(with_the_callers, expected);

	// Each side keeps its own over a stop and a continue.
	ENGINE_CHECK_EQ(mode(), callers);
	_mm_setcsr(default_mode);
	ENGINE_CHECK(tick.run());
	ENGINE_CHECK_EQ(continued, callers);
	ENGINE_CHECK_EQ(after_a_stop, expected);
	ENGINE_CHECK_EQ(mode(), default_mode);
}

// Lua ends calls nested too deep in C with an error, at a fixed depth. The fiber's stack, as large as the main thread's,
// must hold that many, and the unwinding.
ENGINE_TEST(calls_nested_to_luas_limit_fit_on_a_fiber)
{
	const char* const texts[] = {
		// Script, sol2, C++, script...
		"depth = 0\nlocal function down()\n depth = depth + 1\n return through_cpp(down)\nend\nreturn down()",
		// Script, table.sort, script...
		"depth = 0\nlocal function down()\n depth = depth + 1\n table.sort({2, 1}, down)\nend\ndown()",
		// Script, pcall, script...: each level catches the error of the one inside it and raises it again.
		"depth = 0\nlocal function down()\n depth = depth + 1\n local ok, why = pcall(down)\n if not ok then error(why, 0) end\nend\ndown()",
		// Script, string.gsub, script...: gsub keeps a buffer on the C stack at every level.
		"depth = 0\nlocal function down()\n depth = depth + 1\n string.gsub('ab', '.', down)\nend\ndown()",
	};
	for (const char* text : texts) {
		const auto prepare = [](Trial& trial) {
			trial.lua.set_function("through_cpp", [](const sol::protected_function& f) {
				if (const auto called = f(); !called.valid()) throw std::runtime_error(error_of(called));
			});
		};
		Trial plain; // On the main stack.
		prepare(plain);
		plain.call(text);
		Trial trial;
		prepare(trial);
		trial.start(text);
		ENGINE_CHECK(trial.run());
		const int depth = trial.lua["depth"], expected = plain.lua["depth"];
		ENGINE_CHECK_EQ(depth, expected);
		ENGINE_CHECK_EQ(trial.status, plain.status);
		ENGINE_CHECK_EQ(trial.result, plain.result);
		ENGINE_CHECK(contains(trial.result, "stack overflow"));
		ENGINE_CHECK(trial.fiber->stack_used() < main_stack_reserve());
		std::printf("%d levels used %zu KB of the fiber's %zu KB: %s\n", depth, trial.fiber->stack_used() / 1024, main_stack_reserve() / 1024,
			trial.result.substr(0, trial.result.find('\n')).c_str());
	}
}

// Many ticks, each on a fiber of its own, stopped and continued, end as a run that was never stopped. The times are
// printed for the evidence and not checked.
ENGINE_TEST(a_run_of_stopped_ticks_ends_as_one_that_was_not)
{
	using Clock = std::chrono::steady_clock;
	const std::string tick = R"(total = (total or 0) + 1
local t = {total % 7, total % 5, total % 3}
table.sort(t, function(a, b)
	return a < b
end)
total = total + t[2]
return total)";
	Trial plain, stopped;
	stopped.breakpoints = {1, 4, 6};
	int stops = 0;
	for (int i = 0; i < 500; ++i) {
		plain.call(tick);
		stopped.start(tick);
		while (!stopped.run()) {}
		stops += stopped.stops;
		ENGINE_CHECK_EQ(stopped.status, LUA_OK);
		ENGINE_CHECK_EQ(stopped.result, plain.result);
	}
	ENGINE_CHECK(stops >= 2000);

	constexpr int rounds = 2000;
	auto start = Clock::now();
	for (int i = 0; i < rounds; ++i) ENGINE_CHECK(TickFiber([] {}).run());
	const double made = std::chrono::duration<double, std::micro>(Clock::now() - start).count() / rounds;
	bool ending = false;
	TickFiber* self = nullptr;
	TickFiber switching([&] {
		while (!ending) self->stop();
	});
	self = &switching;
	start = Clock::now();
	for (int i = 0; i < rounds; ++i) ENGINE_CHECK(!switching.run());
	const double switched = std::chrono::duration<double, std::micro>(Clock::now() - start).count() / rounds;
	ending = true;
	ENGINE_CHECK(switching.run());
	std::printf("500 ticks with %d stops; a fiber made, run and deleted %.2f us; a stop and a continue %.3f us\n", stops, made, switched);
}
