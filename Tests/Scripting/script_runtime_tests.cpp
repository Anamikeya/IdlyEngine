// Engine/Scripting's runtime without a scene: script classes and properties, instances, the sandbox, budgets,
// require, errors and where they happened, and determinism (Milestone 6, slice 1).
#include "engine/test/test.h"

#include <engine/assets/virtual_paths.h>
#include <engine/scripting/script_loader.h>
#include <engine/scripting/script_runtime.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace engine;
using namespace engine::scripting;

namespace {

using Scripts = std::map<std::string, std::string, std::less<>>;

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

const char* gate_script = R"lua(local Gate = {
	properties = {
		open_height = 3.0,
		speed = 1.5,
		trigger = Entity(),
		message = "The gate opens",
		locked = false,
		offset = Vec3(0, 1, 0),
		tint = Color(1, 0.5, 0),
		sound = Asset("/Game/Sounds/creak"),
	},
}

function Gate:start()
	self.started = true
end

function Gate:tick(dt)
	self.height = (self.height or 0) + self.speed * dt
end

return Gate
)lua";

double number_field(const ScriptRuntime& runtime, EntityId entity, const char* name)
{
	const auto value = runtime.field(entity, name);
	if (!value || !std::holds_alternative<double>(*value)) return -1e300;
	return std::get<double>(*value);
}

bool bool_field(const ScriptRuntime& runtime, EntityId entity, const char* name)
{
	const auto value = runtime.field(entity, name);
	return value && std::holds_alternative<bool>(*value) && std::get<bool>(*value);
}

} // namespace

ENGINE_TEST(a_script_declares_its_properties_in_its_own_order)
{
	const Scripts scripts{{"/Game/Scripts/Gate", gate_script}};
	ScriptRuntime runtime(memory_loader(scripts));
	const auto info = runtime.load("/Game/Scripts/Gate");
	ENGINE_REQUIRE(info);
	const ScriptInfo& gate = info.value();
	ENGINE_CHECK_EQ(gate.name, std::string("/Game/Scripts/Gate"));
	std::vector<std::string> names;
	for (const auto& p : gate.properties) names.push_back(p.name);
	const std::vector<std::string> expected{"open_height", "speed", "trigger", "message", "locked", "offset", "tint", "sound"};
	ENGINE_CHECK(names == expected);
	ENGINE_REQUIRE(gate.properties.size() == expected.size());
	ENGINE_CHECK(type_of(gate.properties[0].default_value) == ValueType::Number);
	ENGINE_CHECK_NEAR(std::get<double>(gate.properties[0].default_value), 3.0, 0);
	ENGINE_CHECK(type_of(gate.properties[2].default_value) == ValueType::Entity);
	ENGINE_CHECK(std::get<EntityRef>(gate.properties[2].default_value).id == 0);
	ENGINE_CHECK(std::get<std::string>(gate.properties[3].default_value) == "The gate opens");
	ENGINE_CHECK(std::get<bool>(gate.properties[4].default_value) == false);
	ENGINE_CHECK(std::get<Vector3>(gate.properties[5].default_value) == (Vector3{0, 1, 0}));
	ENGINE_CHECK(std::get<Color>(gate.properties[6].default_value) == (Color{1, 0.5, 0, 1}));
	ENGINE_CHECK(std::get<AssetRef>(gate.properties[7].default_value).name == "/Game/Sounds/creak");
	ENGINE_CHECK(gate.callbacks == (std::vector<std::string>{"start", "tick"}));
	ENGINE_CHECK(gate.defines("tick"));
	ENGINE_CHECK(!gate.defines("on_hit"));
	ENGINE_CHECK(runtime.take_errors().empty());
}

// Milestone 14, slice T1: a script test reads a field as the script would, from the class and its base too, and running nothing.
ENGINE_TEST(field_now_finds_what_a_class_and_its_base_give)
{
	const Scripts scripts{{"/Game/Scripts/Lamp", "local Base = { colour = 'warm' }\nlocal Lamp = setmetatable({ power = 3 }, { __index = Base })\n"
		"function Lamp:start() self.own = 1; self.power = nil end\nreturn Lamp\n"},
		{"/Game/Scripts/Ring", "local A, B = {}, {}\nsetmetatable(A, { __index = B })\nsetmetatable(B, { __index = A })\nreturn A\n"},
		{"/Game/Scripts/Asks", "return setmetatable({}, { __index = function() error('asked') end })\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Lamp") && runtime.attach(2, "/Game/Scripts/Ring") && runtime.attach(3, "/Game/Scripts/Asks"));
	ENGINE_CHECK_EQ(runtime.call("start"), std::size_t{1});
	const auto own = runtime.field_now(1, "own"), power = runtime.field_now(1, "power"), colour = runtime.field_now(1, "colour");
	ENGINE_REQUIRE(own.value && power.value && colour.value);
	ENGINE_CHECK(std::get<double>(*own.value) == 1 && std::get<double>(*power.value) == 3 && std::get<std::string>(*colour.value) == "warm");
	ENGINE_CHECK(!runtime.field(1, "power")); // Of the instance alone.
	for (const auto id : {EntityId{1}, EntityId{2}, EntityId{3}}) ENGINE_CHECK_EQ(std::string(runtime.field_now(id, "missing").type), std::string("nil"));
	ENGINE_CHECK(runtime.take_errors().empty());
}

ENGINE_TEST(instances_get_defaults_overrides_and_their_entity)
{
	const Scripts scripts{{"/Game/Scripts/Gate", gate_script}};
	ScriptRuntime runtime(memory_loader(scripts));
	const std::vector<PropertyOverride> overrides{{"speed", 4.0}, {"message", std::string("Open!")}, {"locked", std::string("yes")}};
	ENGINE_REQUIRE(runtime.attach(7, "/Game/Scripts/Gate", overrides));
	ENGINE_REQUIRE(runtime.attach(3, "/Game/Scripts/Gate"));
	// The wrong type is reported, and the default kept.
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "'locked'"));
	ENGINE_CHECK_EQ(errors[0].entity, EntityId{7});
	ENGINE_CHECK(!bool_field(runtime, 7, "locked"));

	ENGINE_CHECK(runtime.instances() == (std::vector<EntityId>{3, 7}));
	ENGINE_CHECK_EQ(runtime.call("start"), std::size_t{2});
	const std::vector<Value> half{0.5};
	runtime.call("tick", half);
	runtime.call("tick", half);
	ENGINE_CHECK(bool_field(runtime, 7, "started"));
	ENGINE_CHECK_NEAR(number_field(runtime, 7, "height"), 4.0, 1e-12);
	ENGINE_CHECK_NEAR(number_field(runtime, 3, "height"), 1.5, 1e-12);
	const auto message = runtime.field(7, "message");
	ENGINE_REQUIRE(message.has_value());
	ENGINE_CHECK(std::get<std::string>(*message) == "Open!");
	const auto entity = runtime.field(7, "entity");
	ENGINE_REQUIRE(entity.has_value());
	ENGINE_CHECK(std::get<EntityRef>(*entity) == EntityRef{7});
	// field_now() says of a field what the script gets, its class's too, and of what kind it is.
	ENGINE_CHECK(std::string(runtime.field_now(7, "start").type) == "function" && !runtime.field_now(7, "start").value);
	ENGINE_CHECK(std::string(runtime.field_now(7, "properties").type) == "table" && !runtime.field(7, "properties"));
	ENGINE_CHECK(std::string(runtime.field_now(7, "nothing").type) == "nil" && std::string(runtime.field_now(9, "height").type) == "nil");
	const auto now = runtime.field_now(7, "message");
	ENGINE_REQUIRE(now.value.has_value());
	ENGINE_CHECK(std::get<std::string>(*now.value) == "Open!" && std::string(now.type) == "string");
	// A callback no script defines calls nothing.
	ENGINE_CHECK_EQ(runtime.call("on_hit"), std::size_t{0});
	runtime.detach(3);
	ENGINE_CHECK(!runtime.has_instance(3));
	ENGINE_CHECK(runtime.take_errors().empty());
}

// For the headless runner's state (Milestone 10): what each instance runs and declares, the declarations' defaults
// with field() giving what each holds now.
ENGINE_TEST(an_instance_says_its_script_and_declared_properties)
{
	const Scripts scripts{{"/Game/Scripts/Gate", gate_script}};
	ScriptRuntime runtime(memory_loader(scripts));
	const std::vector<PropertyOverride> overrides{{"speed", 4.0}};
	ENGINE_REQUIRE(runtime.attach(7, "/Game/Scripts/Gate", overrides));
	ENGINE_CHECK_EQ(runtime.script_of(7), std::string("/Game/Scripts/Gate"));
	ENGINE_CHECK(runtime.script_of(8).empty());
	ENGINE_CHECK(runtime.properties(8).empty());
	const auto declared = runtime.properties(7);
	std::vector<std::string> names;
	for (const auto& p : declared) names.push_back(p.name);
	ENGINE_CHECK((names == std::vector<std::string>{"open_height", "speed", "trigger", "message", "locked", "offset", "tint", "sound"}));
	ENGINE_REQUIRE(declared.size() == 8);
	ENGINE_CHECK_NEAR(std::get<double>(declared[1].default_value), 1.5, 0);
	ENGINE_CHECK_NEAR(number_field(runtime, 7, "speed"), 4.0, 0);
}

ENGINE_TEST(instances_run_in_entity_order_and_print_says_where)
{
	const Scripts scripts{{"/Game/Scripts/Counter", "local C = {}\nfunction C:tick()\n\tprint(\"entity\", self.entity.id)\nend\nreturn C\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	for (EntityId id : {EntityId(30), EntityId(10), EntityId(20)}) ENGINE_REQUIRE(runtime.attach(id, "/Game/Scripts/Counter"));
	runtime.call("tick");
	const auto lines = runtime.take_output();
	ENGINE_REQUIRE(lines.size() == 3);
	ENGINE_CHECK_EQ(lines[0].text, std::string("entity\t10"));
	ENGINE_CHECK_EQ(lines[1].text, std::string("entity\t20"));
	ENGINE_CHECK_EQ(lines[2].text, std::string("entity\t30"));
	ENGINE_CHECK_EQ(lines[0].script, std::string("/Game/Scripts/Counter"));
	ENGINE_CHECK_EQ(lines[0].line, 3);
}

ENGINE_TEST(a_failing_call_stops_only_its_instance_and_says_where)
{
	const Scripts scripts{{"/Game/Scripts/Flaky", R"lua(local Flaky = { properties = { bad = false } }
function Flaky:tick()
	if self.bad then
		local door = nil
		return door.height
	end
	self.count = (self.count or 0) + 1
end
return Flaky
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	const std::vector<PropertyOverride> bad{{"bad", true}};
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Flaky", bad));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Flaky"));
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{1});
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{1});
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1); // Reported once: the instance is stopped.
	const ScriptError& error = errors[0];
	ENGINE_CHECK_EQ(error.script, std::string("/Game/Scripts/Flaky"));
	ENGINE_CHECK_EQ(error.line, 5);
	ENGINE_CHECK_EQ(error.callback, std::string("tick"));
	ENGINE_CHECK_EQ(error.entity, EntityId{1});
	ENGINE_CHECK(contains(error.message, "attempt to index a nil value"));
	ENGINE_CHECK(!contains(error.message, "Flaky:5:")); // The place is in its own fields.
	ENGINE_CHECK(contains(error.located(), "/Game/Scripts/Flaky:5: attempt to index"));
	ENGINE_CHECK(contains(error.traceback, "Flaky"));
	ENGINE_CHECK(!runtime.enabled(1));
	ENGINE_CHECK(runtime.enabled(2));
	ENGINE_CHECK_NEAR(number_field(runtime, 2, "count"), 2.0, 0);
	// Attaching again gives a fresh, running instance.
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Flaky"));
	ENGINE_CHECK(runtime.enabled(1));
}

ENGINE_TEST(load_errors_name_the_script_and_line)
{
	const Scripts scripts{
		{"/Game/Scripts/Broken", "local T = {}\nfunction T:tick(\nreturn T\n"},
		{"/Game/Scripts/Number", "return 5\n"},
		{"/Game/Scripts/BadName", "return { properties = { [\"two words\"] = 1 } }\n"},
		{"/Game/Scripts/BadValue", "return { properties = { speed = {} } }\n"},
		{"/Game/Scripts/Entity", "return { properties = { entity = 1 } }\n"},
		{"/Game/Scripts/BadTick", "return { tick = 5 }\n"},
		{"/Game/Scripts/Throws", "local T = {}\nerror(\"not ready\")\nreturn T\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));

	const auto broken = runtime.load("/Game/Scripts/Broken");
	ENGINE_CHECK(!broken);
	ENGINE_CHECK(broken.error().code == ErrorCode::ParseError);
	auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Broken"));
	ENGINE_CHECK_EQ(errors[0].line, 3); // The unclosed parameter list meets 'return' on line 3.
	ENGINE_CHECK(contains(errors[0].message, "near 'return'"));

	const auto expect = [&](const char* name, const char* says) {
		const auto loaded = runtime.load(name);
		ENGINE_CHECK(!loaded);
		if (!loaded) ENGINE_CHECK(contains(loaded.error().message, says));
		const auto reported = runtime.take_errors();
		ENGINE_CHECK(reported.size() == 1);
	};
	expect("/Game/Scripts/Number", "must return a table");
	expect("/Game/Scripts/BadName", "cannot be a property name");
	expect("/Game/Scripts/BadValue", "must be a number, boolean, text");
	expect("/Game/Scripts/Entity", "'entity' cannot be a property name");
	expect("/Game/Scripts/BadTick", "'tick' must be a function");
	expect("/Game/Scripts/Throws", "not ready");
	const auto missing = runtime.load("/Game/Scripts/Nowhere");
	ENGINE_CHECK(!missing);
	ENGINE_CHECK(missing.error().code == ErrorCode::NotFound);
}

ENGINE_TEST(the_sandbox_gives_no_way_out)
{
	const Scripts scripts{{"/Game/Scripts/Escape", R"lua(local E = {}
function E:start()
	self.no_io = io == nil
	self.no_os = os == nil
	self.no_debug = debug == nil
	self.no_package = package == nil
	self.no_dofile = dofile == nil and loadfile == nil
	self.no_dump = string.dump == nil
	local chunk, why = load("\27Lua", "binary", "b")
	self.no_bytecode = chunk == nil and why:find("binary") ~= nil
	self.text_loads = load("return 2 + 3")() == 5
	self.no_stop = not pcall(collectgarbage, "stop")
	self.counts = type(collectgarbage("count")) == "number"
	self.no_clock_seed = not pcall(math.randomseed)
end
return E
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Escape"));
	ENGINE_REQUIRE(runtime.call(1, "start"));
	for (const char* check : {"no_io", "no_os", "no_debug", "no_package", "no_dofile", "no_dump", "no_bytecode",
			 "text_loads", "no_stop", "counts", "no_clock_seed"}) {
		const bool passed = bool_field(runtime, 1, check);
		if (!passed) std::printf("sandbox check failed: %s\n", check);
		ENGINE_CHECK(passed);
	}
	ENGINE_CHECK(runtime.take_errors().empty());
}

ENGINE_TEST(each_script_keeps_its_own_globals)
{
	const Scripts scripts{
		{"/Game/Scripts/A", "shared_value = 1\nlocal A = {}\nfunction A:start() self.mine = shared_value end\nreturn A\n"},
		{"/Game/Scripts/B", "local B = {}\nfunction B:start() self.seen = shared_value == nil end\nreturn B\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/A"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/B"));
	runtime.call("start");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "mine"), 1.0, 0);
	ENGINE_CHECK(bool_field(runtime, 2, "seen"));
}

ENGINE_TEST(require_runs_a_module_once_through_the_loader)
{
	const Scripts scripts{
		{"/Game/Scripts/Util", "print(\"util loaded\")\nlocal U = { calls = 0 }\nfunction U.add(a, b) U.calls = U.calls + 1 return a + b end\nreturn U\n"},
		{"/Game/Scripts/A", "local util = require \"/Game/Scripts/Util\"\nlocal A = {}\nfunction A:start() self.sum = util.add(2, 3) end\nreturn A\n"},
		{"/Game/Scripts/B", "local util = require \"/Game/Scripts/Util\"\nlocal B = {}\nfunction B:start() util.add(1, 1) self.calls = util.calls end\nreturn B\n"},
		{"/Game/Scripts/Missing", "local m = require \"/Game/Scripts/Nowhere\"\nreturn {}\n"},
		{"/Game/Scripts/Loop1", "require \"/Game/Scripts/Loop2\"\nreturn {}\n"},
		{"/Game/Scripts/Loop2", "require \"/Game/Scripts/Loop1\"\nreturn {}\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/A"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/B"));
	runtime.call("start");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "sum"), 5.0, 0);
	ENGINE_CHECK_NEAR(number_field(runtime, 2, "calls"), 2.0, 0); // One module, shared.
	const auto lines = runtime.take_output();
	ENGINE_REQUIRE(lines.size() == 1);
	ENGINE_CHECK_EQ(lines[0].script, std::string("/Game/Scripts/Util"));

	const auto missing = runtime.load("/Game/Scripts/Missing");
	ENGINE_CHECK(!missing);
	if (!missing) ENGINE_CHECK(contains(missing.error().message, "/Game/Scripts/Nowhere"));
	const auto loop = runtime.load("/Game/Scripts/Loop1");
	ENGINE_CHECK(!loop);
	if (!loop) ENGINE_CHECK(contains(loop.error().message, "require cycle"));
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 2);
	ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Missing"));
	ENGINE_CHECK_EQ(errors[0].line, 1);
}

ENGINE_TEST(a_runaway_script_is_stopped_even_if_it_catches_the_error)
{
	const Scripts scripts{
		{"/Game/Scripts/Spin", "local S = {}\nfunction S:tick()\n\twhile true do end\nend\nreturn S\n"},
		{"/Game/Scripts/Sly", "local S = {}\nfunction S:tick()\n\twhile true do pcall(function() while true do end end) end\nend\nreturn S\n"},
		{"/Game/Scripts/Handler", "local S = {}\nfunction S:tick()\n\twhile true do xpcall(function() while true do end end, function(e) return e end) end\nend\nreturn S\n"},
		{"/Game/Scripts/Coy", "local S = {}\nfunction S:tick()\n\twhile true do coroutine.resume(coroutine.create(function() while true do end end)) end\nend\nreturn S\n"},
		{"/Game/Scripts/Reader", "local S = {}\nfunction S:tick()\n\twhile true do load(function() while true do end end) end\nend\nreturn S\n"},
		{"/Game/Scripts/Calm", "local S = {}\nfunction S:tick() self.ticks = (self.ticks or 0) + 1 end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{std::size_t{64} << 20, 200'000});
	const char* runaways[] = {"/Game/Scripts/Spin", "/Game/Scripts/Sly", "/Game/Scripts/Handler", "/Game/Scripts/Coy", "/Game/Scripts/Reader"};
	EntityId next = 1;
	for (const char* name : runaways) ENGINE_REQUIRE(runtime.attach(next++, name));
	const EntityId calm = next;
	ENGINE_REQUIRE(runtime.attach(calm, "/Game/Scripts/Calm"));
	const auto start = std::chrono::steady_clock::now();
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{1});
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	ENGINE_CHECK(seconds < 2.0);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == std::size(runaways));
	for (const auto& error : errors) ENGINE_CHECK(contains(error.message, "took too long"));
	ENGINE_CHECK_EQ(errors[0].line, 3);
	for (EntityId id = 1; id < calm; ++id) ENGINE_CHECK(!runtime.enabled(id));
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, calm, "ticks"), 2.0, 0);
}

// The default budget, as a game gets it: an endless loop is stopped well within a second. Prints how long it took.
ENGINE_TEST(the_default_budget_stops_a_loop_quickly)
{
	const Scripts scripts{{"/Game/Scripts/Spin", "local S = {}\nfunction S:tick()\n\tlocal n = 0\n\twhile true do n = n + 1 end\nend\nreturn S\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Spin"));
	const auto start = std::chrono::steady_clock::now();
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{0});
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	std::printf("%llu instructions took %.1f ms\n", static_cast<unsigned long long>(runtime.limits().instructions_per_call), ms);
	ENGINE_CHECK(ms < 1000.0);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "took too long"));
}

ENGINE_TEST(scripts_cannot_use_more_memory_than_the_limit)
{
	const Scripts scripts{
		{"/Game/Scripts/Hog", "local H = {}\nfunction H:tick()\n\tlocal t = {}\n\tfor i = 1, 200 do t[i] = string.rep(\"x\", 1 << 20) .. i end\nend\nreturn H\n"},
		{"/Game/Scripts/Calm", "local S = {}\nfunction S:tick() self.ticks = (self.ticks or 0) + 1 end\nreturn S\n"},
	};
	const std::size_t limit = std::size_t{16} << 20;
	ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{limit, 10'000'000});
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Hog"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Calm"));
	runtime.call("tick");
	ENGINE_CHECK(runtime.memory_used() <= limit);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "ran out of memory"));
	ENGINE_CHECK_EQ(errors[0].entity, EntityId{1});
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, 2, "ticks"), 2.0, 0);
}

ENGINE_TEST(random_numbers_repeat_with_the_seed)
{
	const Scripts scripts{{"/Game/Scripts/Dice", "local D = {}\nfunction D:start() self.a = math.random(1, 1000000) self.b = math.random() end\nreturn D\n"}};
	auto roll = [&](std::uint64_t seed) {
		ScriptRuntime runtime(memory_loader(scripts), {}, seed);
		ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Dice"));
		runtime.call("start");
		return std::pair{number_field(runtime, 1, "a"), number_field(runtime, 1, "b")};
	};
	const auto first = roll(42), again = roll(42), other = roll(43);
	ENGINE_CHECK(first == again);
	ENGINE_CHECK(first != other);
}

ENGINE_TEST(vectors_and_colors_are_values)
{
	const Scripts scripts{{"/Game/Scripts/Math", R"lua(local M = { properties = { offset = Vec3(1, 2, 3) } }
function M:start()
	local v = self.offset * 2 + Vec3(1, 0, 0)
	self.moved = v
	self.length = Vec3(3, 4, 0):length()
	self.text = tostring(v)
	self.same = Vec3(1, 2, 3) == self.offset
	self.frozen = not pcall(function() self.offset.x = 5 end)
	self.tint = Color(0.5, 0.25, 1)
end
return M
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Math"));
	ENGINE_REQUIRE(runtime.call(1, "start"));
	const auto moved = runtime.field(1, "moved");
	ENGINE_REQUIRE(moved.has_value());
	ENGINE_CHECK(std::get<Vector3>(*moved) == (Vector3{3, 4, 6}));
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "length"), 5.0, 1e-12);
	const auto text = runtime.field(1, "text");
	ENGINE_REQUIRE(text.has_value());
	ENGINE_CHECK_EQ(std::get<std::string>(*text), std::string("Vec3(3, 4, 6)"));
	ENGINE_CHECK(bool_field(runtime, 1, "same"));
	ENGINE_CHECK(bool_field(runtime, 1, "frozen"));
	const auto offset = runtime.field(1, "offset");
	ENGINE_REQUIRE(offset.has_value());
	ENGINE_CHECK(std::get<Vector3>(*offset) == (Vector3{1, 2, 3}));
	const auto tint = runtime.field(1, "tint");
	ENGINE_REQUIRE(tint.has_value());
	ENGINE_CHECK(std::get<Color>(*tint) == (Color{0.5, 0.25, 1, 1}));
}

// Milestone 6, slice 6: Vec3, Color, Quat and Entity own nothing, so their values have no finalizer. Lua walks every
// object that has one each cycle and frees it a cycle after it dies, and scripts make these by the thousand each
// tick: 500 movers paused for 36 to 51 ms. Asset holds a name, so it keeps its finalizer.
ENGINE_TEST(values_made_by_the_thousand_have_no_finalizer_and_are_freed)
{
	const Scripts scripts{{"/Game/Scripts/Churn", R"lua(local C = {}
function C:start()
	local function finalized(value) return rawget(getmetatable(value), "__gc") ~= nil end
	self.plain = not (finalized(Vec3(1, 2, 3)) or finalized(Color(1, 1, 1)) or finalized(Quat.from_euler(0, 90, 0))
		or finalized(Entity()) or finalized(Vec3(1, 0, 0) + Vec3(0, 1, 0)))
	self.asset_finalized = finalized(Asset("/Game/Sounds/Creak"))
	collectgarbage("collect")
	self.before = collectgarbage("count")
	local sum = Vec3(0, 0, 0)
	for i = 1, 50000 do
		sum = sum + Vec3(i, 0, 0) * 0.5
		local c, q, e = Color(1, 1, 1), Quat.from_euler(0, i, 0), Entity()
	end
	self.sum = sum
	collectgarbage("collect")
	self.after = collectgarbage("count")
end
return C
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Churn"));
	ENGINE_REQUIRE(runtime.call(1, "start"));
	ENGINE_CHECK(runtime.take_errors().empty());
	ENGINE_CHECK(bool_field(runtime, 1, "plain"));
	ENGINE_CHECK(bool_field(runtime, 1, "asset_finalized"));
	const auto sum = runtime.field(1, "sum");
	ENGINE_REQUIRE(sum.has_value());
	ENGINE_CHECK(std::get<Vector3>(*sum) == (Vector3{625012500, 0, 0})); // Half of 1 + ... + 50,000.
	// About 20 MB of values made, and gone after one collection: less than 256 KB more than before.
	ENGINE_CHECK(number_field(runtime, 1, "after") - number_field(runtime, 1, "before") < 256);
}

// Slice 6: Vec3's operators are plain C functions for two values, or a value and a number, and sol2's own for anything
// else, so they give the same numbers and refuse the same operands as before.
ENGINE_TEST(vector_operators_compute_and_refuse_as_before)
{
	const Scripts scripts{{"/Game/Scripts/Ops", R"lua(local O = {}
function O:start()
	local a, b = Vec3(1, 2, 3), Vec3(0.5, -4, 8)
	self.sum, self.difference = a + b, a - b
	self.scaled, self.scaled_left, self.by_integer = a * 0.25, 3 * a, a * 2
	self.divided, self.negated = b / 4, -b
	self.equal, self.unequal = a == Vec3(1, 2, 3), a == b
	self.chained = (a - b):length() + (a + b * 2 - a / 2):dot(Vec3(1, 1, 1))
	local refused = 0
	for _, f in ipairs({ function() return a + 1 end, function() return 1 - a end, function() return a * b end,
		function() return a / b end, function() return 2 / a end, function() return a + Color(1, 1, 1) end }) do
		if not pcall(f) then refused = refused + 1 end
	end
	self.refused = refused
end
return O
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Ops"));
	ENGINE_REQUIRE(runtime.call(1, "start"));
	ENGINE_CHECK(runtime.take_errors().empty());
	const auto vector = [&](const char* name) {
		const auto value = runtime.field(1, name);
		ENGINE_REQUIRE(value.has_value() && std::holds_alternative<Vector3>(*value));
		return std::get<Vector3>(*value);
	};
	ENGINE_CHECK(vector("sum") == (Vector3{1.5, -2, 11}));
	ENGINE_CHECK(vector("difference") == (Vector3{0.5, 6, -5}));
	ENGINE_CHECK(vector("scaled") == (Vector3{0.25, 0.5, 0.75}));
	ENGINE_CHECK(vector("scaled_left") == (Vector3{3, 6, 9}));
	ENGINE_CHECK(vector("by_integer") == (Vector3{2, 4, 6}));
	ENGINE_CHECK(vector("divided") == (Vector3{0.125, -1, 2}));
	ENGINE_CHECK(vector("negated") == (Vector3{-0.5, 4, -8}));
	ENGINE_CHECK(bool_field(runtime, 1, "equal"));
	ENGINE_CHECK(!bool_field(runtime, 1, "unequal"));
	// |(0.5, 6, -5)| plus (1, 2, 3) + (1, -8, 16) - (0.5, 1, 1.5) summed.
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "chained"), std::hypot(0.5, 6.0, -5.0) + (1.5 - 7 + 17.5), 1e-12);
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "refused"), 6.0, 0);
}

ENGINE_TEST(inspecting_a_script_runs_only_its_top_level_within_a_budget)
{
	const Scripts scripts{
		{"/Game/Scripts/Gate", gate_script},
		{"/Game/Scripts/Forever", "while true do end\nreturn {}\n"},
	};
	const auto gate = inspect_script("/Game/Scripts/Gate", memory_loader(scripts));
	ENGINE_REQUIRE(gate);
	ENGINE_CHECK_EQ(gate.value().properties.size(), std::size_t{8});
	const auto forever = inspect_script("/Game/Scripts/Forever", memory_loader(scripts));
	ENGINE_CHECK(!forever);
	if (!forever) ENGINE_CHECK(contains(forever.error().message, "took too long"));
}

ENGINE_TEST(properties_follow_the_order_the_text_names_them)
{
	std::vector<PropertyDecl> properties{{"alpha", 1.0}, {"beta", 2.0}, {"gamma", 3.0}, {"unnamed", 4.0}};
	order_by_source(properties, "local T = { properties = { gamma = 1, beta == 2, self.alpha = 0, alpha = 2, beta = 3 } }");
	std::vector<std::string> names;
	for (const auto& p : properties) names.push_back(p.name);
	ENGINE_CHECK(names == (std::vector<std::string>{"gamma", "alpha", "beta", "unnamed"}));
}

ENGINE_TEST(scripts_are_found_by_package_name)
{
	namespace fs = std::filesystem;
	const fs::path root = fs::temp_directory_path() / "engine_script_loader_test";
	fs::remove_all(root);
	fs::create_directories(root / "Scripts");
	{
		std::ofstream(root / "Scripts" / "Gate.lua", std::ios::binary) << gate_script;
		std::ofstream(root / "Scripts" / "Brick.png", std::ios::binary) << "not really an image";
	}
	assets::VirtualFileSystem files;
	ENGINE_REQUIRE(files.mount("/Game", root));
	std::vector<assets::AssetMetadata> catalogue(2);
	catalogue[0].path = "Scripts/Gate.lua";
	catalogue[0].id = assets::asset_id_from_path(catalogue[0].path);
	catalogue[0].type = assets::AssetType::Script;
	catalogue[1].path = "Scripts/Brick.png";
	catalogue[1].id = assets::asset_id_from_path(catalogue[1].path);
	catalogue[1].type = assets::AssetType::Texture;
	ENGINE_REQUIRE(files.index("/Game", catalogue, {}));
	ENGINE_CHECK(assets::asset_type_for("Scripts/Gate.lua") == assets::AssetType::Script);

	const ScriptLoader loader = package_loader(files);
	for (const char* name : {"/Game/Scripts/Gate", "/game/scripts/gate", "/Game/Scripts/Gate.lua"}) {
		const auto found = loader(name);
		ENGINE_REQUIRE(found);
		ENGINE_CHECK_EQ(found.value().name, std::string("/Game/Scripts/Gate"));
		ENGINE_CHECK_EQ(found.value().text, std::string(gate_script));
	}
	const auto texture = loader("/Game/Scripts/Brick");
	ENGINE_CHECK(!texture);
	if (!texture) ENGINE_CHECK(texture.error().code == ErrorCode::InvalidArgument);
	const auto missing = loader("/Game/Scripts/Door");
	ENGINE_CHECK(!missing);
	if (!missing) ENGINE_CHECK(missing.error().code == ErrorCode::NotFound);

	// A runtime on it loads the script once, whichever name it is given.
	ScriptRuntime runtime(loader);
	ENGINE_REQUIRE(runtime.attach(1, "/game/scripts/gate"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Gate.lua"));
	ENGINE_CHECK_EQ(runtime.call("start"), std::size_t{2});
	fs::remove_all(root);
}

ENGINE_TEST(reloading_a_script_keeps_each_instance_and_its_state)
{
	Scripts scripts{{"/Game/Scripts/Counter", "local C = { properties = { step = 1 } }\nfunction C:tick() self.count = (self.count or 0) + self.step end\nreturn C\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	const std::vector<PropertyOverride> five{{"step", 5.0}};
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Counter"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Counter", five));
	runtime.call("tick");
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "count"), 2.0, 0);
	ENGINE_CHECK_NEAR(number_field(runtime, 2, "count"), 10.0, 0);
	ENGINE_CHECK(runtime.loaded() == (std::vector<std::string>{"/Game/Scripts/Counter"}));

	// New code, and a new property: the counts go on from where they were, and each gains the new default.
	scripts["/Game/Scripts/Counter"] = "local C = { properties = { step = 1, bonus = 100 } }\nfunction C:tick() self.count = self.count + self.step * 10 + self.bonus end\nreturn C\n";
	ENGINE_REQUIRE(runtime.reload("/Game/Scripts/Counter"));
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "count"), 112.0, 0);
	ENGINE_CHECK_NEAR(number_field(runtime, 2, "count"), 160.0, 0);
	ENGINE_CHECK_NEAR(number_field(runtime, 2, "bonus"), 100.0, 0);
	const auto info = runtime.load("/Game/Scripts/Counter");
	ENGINE_REQUIRE(info);
	ENGINE_CHECK(info.value().property("bonus") != nullptr);

	// A broken version keeps the last good one running, and says where it is broken.
	scripts["/Game/Scripts/Counter"] = "local C = {\n\tproperties = {\n";
	const auto broken = runtime.reload("/Game/Scripts/Counter");
	ENGINE_CHECK(!broken);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Counter"));
	ENGINE_CHECK(errors[0].line > 0);
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "count"), 222.0, 0);
	ENGINE_CHECK(runtime.enabled(1));
	// What is not loaded cannot be reloaded.
	scripts["/Game/Scripts/Other"] = "return {}\n";
	ENGINE_CHECK(!runtime.reload("/Game/Scripts/Other"));
}

ENGINE_TEST(reloading_a_module_runs_again_the_scripts_that_require_it)
{
	Scripts scripts{
		{"/Game/Scripts/Tuning", "return { factor = 2 }\n"},
		{"/Game/Scripts/User", "local tuning = require \"/Game/Scripts/Tuning\"\nlocal U = {}\nfunction U:tick() self.factor = tuning.factor end\nreturn U\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/User"));
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "factor"), 2.0, 0);
	ENGINE_CHECK(runtime.loaded() == (std::vector<std::string>{"/Game/Scripts/Tuning", "/Game/Scripts/User"}));
	scripts["/Game/Scripts/Tuning"] = "return { factor = 3 }\n";
	ENGINE_REQUIRE(runtime.reload("/Game/Scripts/Tuning"));
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "factor"), 3.0, 0);
	ENGINE_CHECK(runtime.take_errors().empty());
}

// Fix F2 (Milestone 12 limits, known issue 3): the C library's pattern matching counts against the call's budget, so a
// pattern that backtracks for ever is stopped as a loop is, even through pcall. Before the fix one of these took 48 s.
ENGINE_TEST(a_pathological_pattern_is_stopped_like_a_loop)
{
	const auto script = [](const char* body) {
		return std::string("local S = {}\nfunction S:tick()\n\tlocal s = string.rep(\"a\", 4000)\n\t") + body + "\nend\nreturn S\n";
	};
	const Scripts scripts{
		{"/Game/Scripts/Find", script("string.find(s, \".-.-b\")")},
		{"/Game/Scripts/Match", script("s:match(\".-.-b\")")},
		{"/Game/Scripts/Gmatch", script("for m in string.gmatch(s, \".-.-b\") do end")},
		{"/Game/Scripts/Gsub", script("string.gsub(s, \".-.-b\", \"\")")},
		{"/Game/Scripts/Caught", script("while true do pcall(string.find, s, \".-.-b\") end")},
		// '-' over a class of 100,000 bytes: each repetition reads the whole class (6.9 s in one call before it counted).
		{"/Game/Scripts/Lazy", script("string.find(string.rep(\"a\", 100000), \"[\" .. string.rep(\"b\", 100000) .. \"a]-$\")")},
		{"/Game/Scripts/Calm", "local S = {}\nfunction S:tick() self.ticks = (self.ticks or 0) + 1 end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	const char* patterns[] = {"/Game/Scripts/Find", "/Game/Scripts/Match", "/Game/Scripts/Gmatch", "/Game/Scripts/Gsub", "/Game/Scripts/Caught",
		"/Game/Scripts/Lazy"};
	EntityId next = 1;
	for (const char* name : patterns) ENGINE_REQUIRE(runtime.attach(next++, name));
	const EntityId calm = next;
	ENGINE_REQUIRE(runtime.attach(calm, "/Game/Scripts/Calm"));
	const auto start = std::chrono::steady_clock::now();
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{1});
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	std::printf("six pathological patterns stopped in %.0f ms\n", seconds * 1000.0);
	ENGINE_CHECK(seconds < 2.0);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == std::size(patterns));
	for (std::size_t i = 0; i < errors.size(); ++i) {
		ENGINE_CHECK(contains(errors[i].message, "took too long: more than 10000000 instructions in one call"));
		ENGINE_CHECK_EQ(errors[i].entity, EntityId{i + 1});
		ENGINE_CHECK_EQ(errors[i].line, 4); // Caught's too: the line that called pcall, not the sandbox's.
		ENGINE_CHECK_EQ(errors[i].script, std::string(patterns[i]));
	}
	for (EntityId id = 1; id < calm; ++id) ENGINE_CHECK(!runtime.enabled(id));
	runtime.call("tick");
	ENGINE_CHECK_NEAR(number_field(runtime, calm, "ticks"), 2.0, 0);
}

// The C library's other loops whose length a script decides: each is charged before it starts, so a count that would
// never finish (string.rep of an empty string, a __len that lies) stops at once, and long ones count what they do.
ENGINE_TEST(unbounded_library_loops_are_stopped)
{
	const auto script = [](const char* body) { return std::string("local S = {}\nfunction S:tick()\n\t") + body + "\nend\nreturn S\n"; };
	const char* liar = "local t = setmetatable({}, {__len = function() return math.maxinteger - 1 end}) ";
	const Scripts scripts{
		{"/Game/Scripts/Rep", script("string.rep(\"\", 1 << 62)")},
		{"/Game/Scripts/RepSep", script("string.rep(\"\", 1 << 62, \"\")")},
		{"/Game/Scripts/Insert", script((std::string(liar) + "table.insert(t, 1, 0)").c_str())},
		{"/Game/Scripts/Remove", script((std::string(liar) + "table.remove(t, 1)").c_str())},
		{"/Game/Scripts/Move", script("table.move({}, 1, 1 << 60, 1, {})")},
		{"/Game/Scripts/Concat", script("table.concat(setmetatable({}, {__index = type}), \"\", 1, 1 << 40)")},
		{"/Game/Scripts/Plain", script("string.find(string.rep(\"a\", 1 << 22), string.rep(\"a\", 1 << 12) .. \"b\", 1, true)")},
		{"/Game/Scripts/Sort", script("local t = {} for i = 1, 1000000 do t[i] = -i end table.sort(t)")},
		{"/Game/Scripts/Calm", "local S = {}\nfunction S:tick() self.ticks = (self.ticks or 0) + 1 end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	const char* loops[] = {"/Game/Scripts/Rep", "/Game/Scripts/RepSep", "/Game/Scripts/Insert", "/Game/Scripts/Remove",
		"/Game/Scripts/Move", "/Game/Scripts/Concat", "/Game/Scripts/Plain", "/Game/Scripts/Sort"};
	EntityId next = 1;
	for (const char* name : loops) ENGINE_REQUIRE(runtime.attach(next++, name));
	const EntityId calm = next;
	ENGINE_REQUIRE(runtime.attach(calm, "/Game/Scripts/Calm"));
	const auto start = std::chrono::steady_clock::now();
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{1});
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	std::printf("eight library loops stopped in %.0f ms\n", seconds * 1000.0);
	ENGINE_CHECK(seconds < 2.0);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == std::size(loops));
	for (std::size_t i = 0; i < errors.size(); ++i) {
		ENGINE_CHECK(contains(errors[i].message, "took too long"));
		ENGINE_CHECK_EQ(errors[i].entity, EntityId{i + 1});
	}
	ENGINE_CHECK_NEAR(number_field(runtime, calm, "ticks"), 1.0, 0);
}

// The same library calls at ordinary sizes cost about what they did: a game's string and table work is far inside the
// budget, and a tick of it counts in the tick's instructions.
ENGINE_TEST(ordinary_library_calls_stay_far_inside_the_budget)
{
	const Scripts scripts{{"/Game/Scripts/Text", R"lua(local S = {}
function S:tick()
	local words = {}
	for word in string.gmatch("the quick brown fox jumps over the lazy dog", "%a+") do words[#words + 1] = word:upper() end
	table.sort(words)
	self.text = table.concat(words, " "):gsub("%s+", "_")
	self.found = string.find(string.rep("ab", 500) .. "c", "c", 1, true)
end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Text"));
	runtime.begin_tick();
	ENGINE_CHECK(runtime.call(1, "tick"));
	ENGINE_CHECK(runtime.take_errors().empty());
	const auto text = runtime.field(1, "text");
	ENGINE_REQUIRE(text && std::holds_alternative<std::string>(*text));
	ENGINE_CHECK_EQ(std::get<std::string>(*text), std::string("BROWN_DOG_FOX_JUMPS_LAZY_OVER_QUICK_THE_THE"));
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "found"), 1001.0, 0);
	ENGINE_CHECK(runtime.tick_instructions() < 10'000);
}

// Work that one instruction or one library call does on a long string or many values counts as well, so a loop of
// them stops as a loop does (review of fix F2: each of these ran for seconds to hours in one call before). Prints how
// long each took to stop.
ENGINE_TEST(copies_comparisons_and_parsing_of_long_strings_are_stopped)
{
	const auto script = [](const char* body) {
		return std::string("local S = {}\nfunction S:tick()\n\tlocal s = string.rep(\"x\", 1 << 23)\n\t") + body + "\nend\nreturn S\n";
	};
	const Scripts scripts{
		{"/Game/Scripts/Upper", script("for i = 1, 1e9 do local u = s:upper() end")},
		{"/Game/Scripts/Sub", script("for i = 1, 1e9 do local u = s:sub(2) end")},
		{"/Game/Scripts/Join", script("for i = 1, 1e9 do local u = s .. i end")},
		{"/Game/Scripts/Less", script("local b = string.rep(\"x\", 1 << 23) for i = 1, 1e9 do local _ = s < b end")},
		{"/Game/Scripts/Equal", script("local b = string.rep(\"x\", 1 << 23) for i = 1, 1e9 do local _ = s == b end")},
		{"/Game/Scripts/Key", script("local t = {[s] = 1} local b = string.rep(\"x\", 1 << 23) for i = 1, 1e9 do local _ = t[b] end")},
		{"/Game/Scripts/Raw", script("local b = string.rep(\"x\", 1 << 23) for i = 1, 1e9 do local _ = rawequal(s, b) end")},
		{"/Game/Scripts/Load", script("local c = string.rep(\"a=1 \", 1 << 20) for i = 1, 1e9 do local f = load(c) end")},
		{"/Game/Scripts/Bytes", script("for i = 1, 1e9 do local _ = s:byte(1, 900000) end")},
		{"/Game/Scripts/Spread", script("local function f(...) for i = 1, 1e9 do local _ = select(\"#\", ...) end end f(s:byte(1, 400000))")},
		{"/Game/Scripts/Utf8", script("for i = 1, 1e9 do local _ = utf8.len(s) end")},
		{"/Game/Scripts/Offset", script("for i = 1, 1e9 do local _ = utf8.offset(s, 1 << 22) end")},
		{"/Game/Scripts/Pack", script("local f = string.rep(\" \", 1 << 22) for i = 1, 1e9 do local _ = string.packsize(f) end")},
		{"/Game/Scripts/Collect", script("local t = {} for i = 1, 200000 do t[i] = {} end for i = 1, 1e9 do collectgarbage() end")},
		{"/Game/Scripts/Coroutine", script("local b = string.rep(\"x\", 1 << 23) local t = {[s] = 1} coroutine.wrap(function() for i = 1, 1e9 do local _ = t[b] end end)()")},
		{"/Game/Scripts/Calm", "local S = {}\nfunction S:tick() self.ticks = (self.ticks or 0) + 1 end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	const char* loops[] = {"/Game/Scripts/Upper", "/Game/Scripts/Sub", "/Game/Scripts/Join", "/Game/Scripts/Less",
		"/Game/Scripts/Equal", "/Game/Scripts/Key", "/Game/Scripts/Raw", "/Game/Scripts/Load", "/Game/Scripts/Bytes",
		"/Game/Scripts/Spread", "/Game/Scripts/Utf8", "/Game/Scripts/Offset", "/Game/Scripts/Pack", "/Game/Scripts/Collect",
		"/Game/Scripts/Coroutine"};
	EntityId next = 1;
	for (const char* name : loops) ENGINE_REQUIRE(runtime.attach(next++, name));
	const EntityId calm = next;
	ENGINE_REQUIRE(runtime.attach(calm, "/Game/Scripts/Calm"));
	double total = 0;
	for (EntityId id = 1; id < calm; ++id) {
		const auto start = std::chrono::steady_clock::now();
		ENGINE_CHECK(!runtime.call(id, "tick"));
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		std::printf("%s stopped in %.0f ms\n", loops[id - 1], ms);
		ENGINE_CHECK(ms < 1500.0);
		total += ms;
		const auto errors = runtime.take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		if (!contains(errors[0].message, "took too long: more than 10000000 instructions in one call"))
			std::printf("  %s\n", errors[0].message.c_str());
		ENGINE_CHECK(contains(errors[0].message, "took too long: more than 10000000 instructions in one call"));
		ENGINE_CHECK_EQ(errors[0].entity, id);
		ENGINE_CHECK_EQ(errors[0].line, 4);
		ENGINE_CHECK(!runtime.enabled(id));
	}
	std::printf("all stopped in %.0f ms\n", total);
	ENGINE_CHECK(runtime.call(calm, "tick"));
	ENGINE_CHECK(runtime.take_errors().empty());
}

// Fix F2 (known issue 4): all the calls of one tick share a budget. The call that goes over is stopped, even through
// pcall, and reported with the instance that ran most that tick; its own instance only crossed the line, so it stays
// enabled. The calls left in that tick are skipped; those instances and the one stopped go first the next tick, so
// while the scripts keep running over each still gets its turn. Counted in instructions, so a run repeats exactly. Without begin_tick()
// there is no tick budget.
ENGINE_TEST(the_scripts_of_a_tick_share_one_budget)
{
	// Each is busy (about 900,000 instructions a tick) for its first two ticks, then nearly idle.
	const Scripts scripts{
		{"/Game/Scripts/Busy", "local S = { properties = { n = 450000, ticks = 0 } }\nfunction S:tick()\n\tif self.ticks < 2 then local s = 0 for i = 1, self.n do s = s + i end end\n\tself.ticks = self.ticks + 1\nend\nreturn S\n"},
		{"/Game/Scripts/Sly", "local S = { properties = { n = 450000, ticks = 0 } }\nfunction S:tick()\n\tif self.ticks < 2 then pcall(function() local s = 0 for i = 1, self.n do s = s + i end end) end\n\tself.ticks = self.ticks + 1\nend\nreturn S\n"},
	};
	const RuntimeLimits limits{std::size_t{64} << 20, 1'000'000, 2'500'000};
	const auto run = [&](std::vector<std::uint64_t>& used, std::vector<EntityId>& crossed) {
		ScriptRuntime runtime(memory_loader(scripts), limits);
		for (EntityId id = 1; id <= 5; ++id) ENGINE_REQUIRE(runtime.attach(id, id == 3 ? "/Game/Scripts/Sly" : "/Game/Scripts/Busy"));
		const auto ticks = [&] {
			std::vector<double> out;
			for (EntityId id = 1; id <= 5; ++id) out.push_back(number_field(runtime, id, "ticks"));
			return out;
		};
		runtime.begin_tick();
		ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{2});
		used.push_back(runtime.tick_instructions());
		ENGINE_CHECK(runtime.tick_spent());
		auto errors = runtime.take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		crossed.push_back(errors[0].entity);
		ENGINE_CHECK_EQ(errors[0].entity, EntityId{3});
		ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Sly"));
		ENGINE_CHECK_EQ(errors[0].callback, std::string("tick"));
		ENGINE_CHECK(contains(errors[0].message, "took too long: the scripts ran more than 2500000 instructions in this tick"));
		ENGINE_CHECK(contains(errors[0].message, "the calls left in this tick are skipped"));
		ENGINE_CHECK(contains(errors[0].message, "the most this tick: entity 1 (/Game/Scripts/Busy), "));
		ENGINE_CHECK(ticks() == (std::vector<double>{1, 1, 0, 0, 0}));
		for (EntityId id = 1; id <= 5; ++id) ENGINE_CHECK(runtime.enabled(id)); // Sly only crossed the line.
		// Skipped calls fail without running, until the next tick.
		ENGINE_CHECK(!runtime.call(5, "tick"));
		ENGINE_CHECK(runtime.take_errors().empty());

		// The one stopped and those skipped, 3, 4 and 5, go first the next tick; then 5 crosses the line.
		runtime.begin_tick();
		ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{2});
		used.push_back(runtime.tick_instructions());
		errors = runtime.take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		crossed.push_back(errors[0].entity);
		ENGINE_CHECK_EQ(errors[0].entity, EntityId{5});
		ENGINE_CHECK(ticks() == (std::vector<double>{1, 1, 1, 1, 0}));

		// Until every one has had its two busy ticks; then the scripts fit again and run in entity order.
		const auto all_had_two = [&] {
			const auto now = ticks();
			return std::all_of(now.begin(), now.end(), [](double n) { return n >= 2.0; });
		};
		for (int tick = 0; tick < 12 && !all_had_two(); ++tick) {
			runtime.begin_tick();
			runtime.call("tick");
			used.push_back(runtime.tick_instructions());
			for (const auto& error : runtime.take_errors()) {
				crossed.push_back(error.entity);
				ENGINE_CHECK(contains(error.message, "in this tick"));
			}
		}
		ENGINE_CHECK(all_had_two());
		for (EntityId id = 1; id <= 5; ++id) ENGINE_CHECK(runtime.enabled(id));
		runtime.begin_tick();
		ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{5});
		used.push_back(runtime.tick_instructions());
		ENGINE_CHECK(runtime.tick_instructions() < 100'000);
		ENGINE_CHECK(runtime.take_errors().empty());
	};
	std::vector<std::uint64_t> first, second;
	std::vector<EntityId> first_crossed, second_crossed;
	run(first, first_crossed);
	run(second, second_crossed);
	ENGINE_CHECK(first == second);
	ENGINE_CHECK(first_crossed == second_crossed);
	ENGINE_REQUIRE(first.size() >= 3);
	ENGINE_CHECK(first[0] > 2'500'000);

	ScriptRuntime untimed(memory_loader(scripts), limits);
	for (EntityId id = 1; id <= 5; ++id) ENGINE_REQUIRE(untimed.attach(id, "/Game/Scripts/Busy"));
	ENGINE_CHECK_EQ(untimed.call("tick"), std::size_t{5});
	ENGINE_CHECK(!untimed.tick_spent());
	ENGINE_CHECK(untimed.take_errors().empty());
}

// A script's top level is spared the tick's budget (review of fix F2): loading, attaching and reloading after a tick ran
// over still work, while an endless top level is still stopped by the call's budget.
ENGINE_TEST(scripts_load_and_reload_after_a_tick_ran_over)
{
	Scripts scripts{
		{"/Game/Scripts/Busy", "local S = {}\nfunction S:tick() local s = 0 for i = 1, 450000 do s = s + i end end\nreturn S\n"},
		{"/Game/Scripts/Heavy", "local s = 0\nfor i = 1, 300000 do s = s + i end\nlocal S = { properties = { sum = s } }\nfunction S:tick() end\nreturn S\n"},
		{"/Game/Scripts/Endless", "while true do end\nreturn {}\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{std::size_t{64} << 20, 1'000'000, 1'500'000});
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Busy"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Busy"));
	runtime.begin_tick();
	runtime.call("tick");
	ENGINE_REQUIRE(runtime.tick_spent());
	ENGINE_CHECK_EQ(runtime.take_errors().size(), std::size_t{1});
	// Still in the spent tick.
	ENGINE_CHECK(runtime.attach(3, "/Game/Scripts/Heavy"));
	ENGINE_CHECK_NEAR(number_field(runtime, 3, "sum"), 45000150000.0, 0);
	scripts["/Game/Scripts/Heavy"] = "local s = 0\nfor i = 1, 300000 do s = s + i end\nlocal S = { properties = { sum = s, more = 1 } }\nfunction S:tick() end\nreturn S\n";
	ENGINE_CHECK(runtime.reload("/Game/Scripts/Heavy"));
	ENGINE_CHECK_NEAR(number_field(runtime, 3, "more"), 1.0, 0);
	ENGINE_CHECK(runtime.take_errors().empty());
	const auto endless = runtime.load("/Game/Scripts/Endless");
	ENGINE_CHECK(!endless);
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "took too long: more than 1000000 instructions in one call"));
	ENGINE_CHECK(runtime.tick_spent()); // The loads did not end the tick's skipping.
}

// table.sort takes a fixed pivot when a partition comes out unbalanced (review of fix F2): Lua mixed clock() and time()
// into it, so the comparisons a sort makes, which count against the budget, could differ between two runs. A comparison
// function that answers so as to unbalance every partition (McIlroy's adversary) gives an array that defeats the middle
// pivot; sorting that array makes Lua look for a new pivot again and again. Two runs a while apart make the same
// comparisons.
ENGINE_TEST(an_adversarial_sort_makes_the_same_comparisons_every_run)
{
	const Scripts scripts{{"/Game/Scripts/Adversary", R"lua(local S = {}
function S:tick()
	local n = 1000
	local gas, solid, candidate = n, 0, nil
	local value, t = {}, {}
	for i = 1, n do value[i] = gas t[i] = i end
	local function freeze(x) value[x] = solid solid = solid + 1 end
	table.sort(t, function(x, y)
		if value[x] == gas and value[y] == gas then
			if x == candidate then freeze(x) else freeze(y) end
		end
		if value[x] == gas then candidate = x elseif value[y] == gas then candidate = y end
		return value[x] < value[y]
	end)
	local killer, comparisons = {}, 0
	for i = 1, n do killer[i] = value[i] end
	table.sort(killer, function(a, b) comparisons = comparisons + 1 return a < b end)
	self.comparisons = comparisons
end
return S
)lua"}};
	const auto run = [&](std::uint64_t& used) {
		ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{std::size_t{64} << 20, 100'000'000, 200'000'000});
		ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Adversary"));
		runtime.begin_tick();
		ENGINE_CHECK(runtime.call(1, "tick"));
		ENGINE_CHECK(runtime.take_errors().empty());
		used = runtime.tick_instructions();
		return number_field(runtime, 1, "comparisons");
	};
	std::uint64_t first_used = 0, second_used = 0;
	const double first = run(first_used);
	std::this_thread::sleep_for(std::chrono::milliseconds(1100)); // clock() and time() both move on.
	const double second = run(second_used);
	std::printf("the adversary made %.0f comparisons\n", first);
	ENGINE_CHECK(first > 100'000.0); // Far more than the 10,000 of an ordinary sort of 1,000.
	ENGINE_CHECK_EQ(first, second);
	ENGINE_CHECK_EQ(first_used, second_used);
}

// Lua runs a __gc function with hooks off, so a loop in one hung the editor for good (Milestone 13, slice gc). Every way
// a script has to set one is refused with the reason, and none it tried ever runs. The functions here only count, so a
// way that opens again fails this test and hangs nothing.
ENGINE_TEST(scripts_cannot_set_a_finalizer)
{
	const Scripts scripts{{"/Game/Scripts/Finalizers", R"lua(local S = {}
local ran = 0
local function finalizer() ran = ran + 1 end
local ways = {
	{"setmetatable", function() setmetatable({}, {__gc = finalizer}) end},
	{"a placeholder", function() local m = {__gc = true} setmetatable({}, m) m.__gc = finalizer end},
	{"false", function() local m = {__gc = false} setmetatable({}, m) m.__gc = finalizer end},
	{"rawset", function() local m = {} rawset(m, "__gc", finalizer) setmetatable({}, m) end},
	{"added, then set again", function() local m = {} local t = setmetatable({}, m) m.__gc = finalizer setmetatable(t, m) end},
	{"with __metatable", function() setmetatable({}, {__gc = finalizer, __metatable = "locked"}) end},
	{"a library function", function() setmetatable({}, {__gc = table.concat, __len = finalizer}) end},
	{"a coroutine", function() coroutine.wrap(function() setmetatable({}, {__gc = finalizer}) end)() end},
	{"loaded text", function() load("local f = ... setmetatable({}, {__gc = f})", "t", "t", {setmetatable = setmetatable})(finalizer) end},
	{"Asset's metatable", function() getmetatable(Asset("a")).__gc = finalizer end},
	{"Asset's, to nil", function() getmetatable(Asset("a")).__gc = nil end},
	{"Asset's, by a variable", function() local key = "__" .. "gc" getmetatable(Asset("a"))[key] = finalizer end},
	{"Asset's, by rawset", function() rawset(getmetatable(Asset("a")), "__gc", finalizer) end},
	{"Asset's, as globals", function() local _ENV = getmetatable(Asset("a")) __gc = finalizer end},
	{"Asset's, as an upvalue's", function() local _ENV = getmetatable(Asset("a")) local function set() __gc = finalizer end set() end},
	{"Asset's, by __newindex", function() setmetatable({}, {__newindex = getmetatable(Asset("a"))}).__gc = finalizer end},
	{"Vec3's metatable", function() getmetatable(Vec3()).__gc = finalizer end},
	{"Vec3's, by __newindex", function() setmetatable({}, {__newindex = getmetatable(Vec3())}).__gc = finalizer end},
	{"Color's metatable", function() getmetatable(Color()).__gc = finalizer end},
	{"Quat's metatable", function() getmetatable(Quat.from_euler(0, 0, 0)).__gc = finalizer end},
	{"Entity's metatable", function() getmetatable(Entity()).__gc = finalizer end},
	{"the string metatable", function() getmetatable("").__gc = finalizer end},
	{"the Asset type", function() Asset.__gc = finalizer end},
	{"the Vec3 type", function() Vec3.__gc = finalizer end},
	{"the Vec3 type, by rawset", function() rawset(Vec3, "__gc", finalizer) end},
	{"the Asset type's metatable", function() getmetatable(Asset).__gc = finalizer end},
	{"the Asset type's __newindex", function() getmetatable(Asset).__newindex(Asset, "__gc", finalizer) end},
	{"an instance's metatable", function() getmetatable(S.instance).__gc = finalizer end},
}
function S:start()
	S.instance = self
	local open, storages = {}, 0
	-- sol2's storage behind each type is a global too (another global of sol2's is a userdata with no metatable).
	for name, value in pairs(_G) do
		if type(value) == "userdata" and getmetatable(value) then
			storages = storages + 1
			ways[#ways + 1] = {"storage " .. storages, function() getmetatable(value).__gc = finalizer end}
		end
	end
	for _, way in ipairs(ways) do
		local ok, why = pcall(way[2])
		if ok or not string.find(tostring(why), "scripts cannot set __gc: Lua runs a finalizer outside the instruction budget", 1, true) then
			open[#open + 1] = way[1] .. " (" .. tostring(why) .. ")"
		end
	end
	self.open = table.concat(open, ", ")
	self.ways, self.storages = #ways, storages
end
function S:tick()
	for i = 1, 100 do local a, v, c, e = Asset("/Game/A" .. i), Vec3(i, 0, 0), Color(), Entity() end
	collectgarbage() collectgarbage()
	self.ran = ran
end
return S
)lua"},
		{"/Game/Scripts/Plain", "local S = {}\nfunction S:start()\n\tsetmetatable({}, {__gc = function() end})\nend\nreturn S\n"}};
	{
		ScriptRuntime runtime(memory_loader(scripts));
		ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Finalizers"));
		ENGINE_REQUIRE(runtime.call(1, "start"));
		ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Finalizers")); // Gets the metatable the first one tried to change.
		runtime.detach(2);
		ENGINE_REQUIRE(runtime.call(1, "tick"));
		ENGINE_CHECK(runtime.take_errors().empty());
		const auto open = runtime.field(1, "open");
		ENGINE_REQUIRE(open && std::holds_alternative<std::string>(*open));
		ENGINE_CHECK_EQ(std::get<std::string>(*open), std::string());
		ENGINE_CHECK_NEAR(number_field(runtime, 1, "ran"), 0.0, 0);
		ENGINE_CHECK(number_field(runtime, 1, "storages") >= 5); // Vec3, Color, Quat, Entity and Asset.
		ENGINE_CHECK(number_field(runtime, 1, "ways") >= 33);

		// Uncaught, it is an ordinary script error, at its line.
		ENGINE_REQUIRE(runtime.attach(3, "/Game/Scripts/Plain"));
		ENGINE_CHECK(!runtime.call(3, "start"));
		const auto errors = runtime.take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		ENGINE_CHECK(contains(errors[0].message, "scripts cannot set __gc"));
		ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Plain"));
		ENGINE_CHECK_EQ(errors[0].line, 3);
	}
	// Closing the runtime finalizes everything left, and that ended.
}

// What the refusal leaves alone: every other field of every metatable, setmetatable's own checks, and a __gc in a table
// that is no metatable, or is added to one in use, where Lua never calls it.
ENGINE_TEST(metatables_otherwise_work_as_before)
{
	const Scripts scripts{{"/Game/Scripts/Meta", R"lua(local S = {}
local wrong = {}
local function check(name, ok) if not ok then wrong[#wrong + 1] = name end end
local function fails(text, f, ...)
	local ok, why = pcall(f, ...)
	return not ok and string.find(why, text, 1, true) ~= nil
end
function S:start()
	local Base = {hello = function() return "base" end}
	Base.__index = Base
	local t = {}
	check("returns its table", setmetatable(t, Base) == t)
	check("inherits", t.hello() == "base" and getmetatable(t) == Base)
	check("takes it off", getmetatable(setmetatable(t, nil)) == nil and t.hello == nil)
	check("protected", getmetatable(setmetatable(t, {__metatable = "mine"})) == "mine"
		and fails("cannot change a protected metatable", setmetatable, t, {}))
	check("needs a table", fails("bad argument #1", setmetatable, 1, {}) and fails("table expected", setmetatable, 1, {}))
	check("needs nil or a table", fails("bad argument #2", setmetatable, {}, 1) and fails("nil or table expected", setmetatable, {}))
	check("no __gc by __index", setmetatable({}, setmetatable({}, {__index = {__gc = print}})) ~= nil)

	-- A plain table's field, and one added too late, which Lua never calls.
	local ran = false
	local plain, late = {__gc = 1}, {}
	setmetatable({}, late)
	late.__gc = function() ran = true end
	collectgarbage() collectgarbage()
	check("a plain field", plain.__gc == 1 and not ran)

	-- The library tables and the globals are no metatables: a __gc is a plain field there too.
	for name, library in pairs({_G = _G, string = string, math = math, table = table, coroutine = coroutine, utf8 = utf8, log = log}) do
		check(name .. "'s field", pcall(function() library.__gc = 5 end) and library.__gc == 5)
		library.__gc = nil
	end

	-- The engine's metatables: a field that is there, a new one, and removing it; by name, by variable and raw.
	local asset, vector = getmetatable(Asset("a")), getmetatable(Vec3())
	local was = asset.__tostring
	asset.__tostring = function(a) return "<" .. a.name .. ">" end
	check("replaces a field", tostring(Asset("door")) == "<door>")
	local key = "__tostring"
	asset[key] = was
	check("puts it back", tostring(Asset("door")) == "Asset(door)")
	check("adds a field", fails("attempt to call", function() return Vec3()() end))
	vector.__call = function(v, n) return v.x + n end
	check("adds a field", Vec3(1, 0, 0)(2) == 3)
	rawset(vector, "__call", nil)
	check("removes it", fails("attempt to call", function() return Vec3()() end))
	getmetatable("").__index.shout = function(s) return s:upper() .. "!" end
	check("a string method", ("hey"):shout() == "HEY!")
	string.shout = nil
	getmetatable("").__add = function(a, b) return a .. b end
	check("a string operator", ("a" + "b") == "ab")
	getmetatable("").__add = nil
	getmetatable(self).__call = function(s) return s.entity.id end
	check("an instance's metatable", self() == 1)
	Vec3.sum = function(v) return v.x + v.y + v.z end
	check("a type's method", Vec3(1, 2, 3):sum() == 6)
	-- A full field written through another table's __newindex.
	setmetatable({}, {__newindex = asset}).__tostring = function() return "through" end
	check("through __newindex", tostring(Asset("a")) == "through")
	asset.__tostring = was
	-- Integer and other keys of a locked table.
	vector[1], vector[2.5], vector[true] = "one", "two and a half", "yes"
	check("other keys", vector[1] == "one" and vector[2.5] == "two and a half" and vector[true] == "yes")
	vector[1], vector[2.5], vector[true] = nil, nil, nil
	check("operators", Vec3(1, 2, 3) + Vec3(1, 1, 1) == Vec3(2, 3, 4) and Asset("a") == Asset("a"))
	self.wrong = table.concat(wrong, ", ")
end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Meta"));
	ENGINE_CHECK(runtime.call(1, "start"));
	for (const auto& error : runtime.take_errors()) {
		std::printf("%s\n", error.located().c_str());
		ENGINE_CHECK(false);
	}
	const auto wrong = runtime.field(1, "wrong");
	ENGINE_REQUIRE(wrong && std::holds_alternative<std::string>(*wrong));
	ENGINE_CHECK_EQ(std::get<std::string>(*wrong), std::string());
}

// The engine's own finalizers trust what they are given, so a script that called one by hand crashed the game (Milestone
// 13, slice crash; docs/evidence/m13-gc). Every one a script reaches refuses, whatever it is given and however it is
// called, and the values it was called with go on as before. A way that opens again crashes this test's process.
ENGINE_TEST(scripts_cannot_call_a_finalizer)
{
	const Scripts scripts{{"/Game/Scripts/ByHand", R"lua(local S = {}
local found, seen = {}, {}
-- Every __gc of a table, a metatable or a value that a script gets to from here.
local function walk(value)
	local kind = type(value)
	if kind ~= "table" and kind ~= "userdata" or seen[value] then return end
	seen[value] = true
	if kind == "table" then
		local finalizer = rawget(value, "__gc")
		if finalizer then found[#found + 1] = finalizer end
		for _, inner in next, value do walk(inner) end
	end
	walk(getmetatable(value))
end
function S:start()
	local name = string.rep("/Game/A name too long to be kept inside the string ", 3)
	local asset, storage = Asset(name)
	for _, value in ipairs({_G, Vec3(), Color(), Quat(), Entity(), asset, self, ""}) do walk(value) end
	for _, value in pairs(_G) do if type(value) == "userdata" and getmetatable(value) then storage = value end end
	local open, refused = {}, 0
	local function try(what, f, ...)
		local ok, why = pcall(f, ...)
		if not ok and string.find(tostring(why), "scripts cannot call __gc", 1, true) then refused = refused + 1
		else open[#open + 1] = what .. " (" .. tostring(why) .. ")" end
	end
	found[#found + 1] = asset.__gc -- Through sol2, as a field of the value.
	for i, finalizer in ipairs(found) do
		try(i .. " of nothing", finalizer)
		for _, value in ipairs({asset, Vec3(1, 2, 3), Color(), Quat(), self.entity, storage, {}, "text", 5, print, coroutine.create(print)}) do
			try(i .. " of a " .. type(value), finalizer, value)
			try(i .. " of a " .. type(value) .. " again", finalizer, value)
		end
		try(i .. " in a coroutine", coroutine.wrap(finalizer), asset)
		try(i .. " by __index", function() return setmetatable({}, {__index = finalizer}).x end)
		try(i .. " by __close", function() local x <close> = setmetatable({}, {__close = finalizer}) end)
		try(i .. " by a sort", table.sort, {3, 2, 1}, finalizer)
	end
	collectgarbage() collectgarbage()
	self.open, self.found, self.refused = table.concat(open, ", "), #found, refused
	self.unharmed = asset.name == name and tostring(Vec3(1, 2, 3)) == "Vec3(1, 2, 3)" and tostring(Asset("b")) == "Asset(b)"
		and tostring(Color(1, 0, 0)) == "Color(1, 0, 0, 1)" and tostring(Quat()) == "Quat(0, 0, 0, 1)" and self.entity.id == 1
end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/ByHand"));
	runtime.call(1, "start");
	for (const auto& error : runtime.take_errors()) {
		std::printf("%s\n", error.located().c_str());
		ENGINE_CHECK(false);
	}
	const auto open = runtime.field(1, "open");
	ENGINE_REQUIRE(open && std::holds_alternative<std::string>(*open));
	ENGINE_CHECK_EQ(std::get<std::string>(*open), std::string());
	const double found = number_field(runtime, 1, "found"), refused = number_field(runtime, 1, "refused");
	ENGINE_CHECK_NEAR(found, 7.0, 0); // Asset's, twice, and those of the storage behind each of the five types.
	ENGINE_CHECK_NEAR(refused, found * 27, 0);
	ENGINE_CHECK(bool_field(runtime, 1, "unharmed"));
}

// sol2 keeps the storage behind each type, and the function it calls with a C++ exception, among the globals, which
// scripts have as _G. A storage taken from there was destroyed while its type still used it, and an address in the
// function's place was called. A script may do what it likes with them now.
ENGINE_TEST(scripts_cannot_take_sol2s_own_values_away)
{
	const char* takes[] = {
		"G[key] = nil", "G[key] = false", "rawset(G, key, nil)", "G[key] = {}", "G[key] = Vec3()", "G[key] = other",
		"G[key], other = other, value", "setmetatable(G, {__mode = 'v'})", "setmetatable(G, {__mode = 'kv'})"};
	Scripts scripts;
	for (std::size_t i = 0; i < std::size(takes); ++i)
		scripts["/Game/Scripts/Takes" + std::to_string(i)] = std::string(R"lua(local S = {}
function S:start()
	local G, Vec3, Color, Quat, Asset, pairs, pcall = _G, Vec3, Color, Quat, Asset, pairs, pcall -- A weak _G lets go of them.
	local require, string, getmetatable, setmetatable, collectgarbage = require, string, getmetatable, setmetatable, collectgarbage
	local other, taken, addresses, seen = nil, 0, 0, {[G] = true}
	-- Every userdata without a metatable is a bare address. The exception's function is one; a script finds no other.
	local function walk(value)
		if type(value) == "userdata" and not getmetatable(value) then addresses = addresses + 1 end
		if type(value) ~= "table" and type(value) ~= "userdata" or seen[value] then return end
		seen[value] = true
		if type(value) == "table" then for key, inner in next, value do walk(key) walk(inner) end end
		walk(getmetatable(value))
	end
	for _, value in pairs({Vec3, Color, Quat, Entity, Asset, Vec3(), Color(), Quat(), Entity(), Asset(), engine, log, self, S}) do walk(value) end
	for key, value in pairs(G) do
		if type(value) == "userdata" then
			taken = taken + 1
			)lua") + takes[i] + R"lua(
			other = other or value
		end
	end
	-- Enough cycles, and texts of every size a storage can have, to take the memory of one that went.
	local texts = {}
	for round = 1, 5 do
		collectgarbage()
		for size = 100, 1600 do texts[#texts + 1] = string.rep("x", size) .. round end
	end
	local ok, why = pcall(require, "/Game/Scripts/Nowhere")
	Vec3.sum = function(v) return v.x + v.y + v.z end
	self.taken, self.addresses = taken, addresses
	self.works = not ok and string.find(why, 'require "/Game/Scripts/Nowhere": ', 1, true) ~= nil
		and Vec3(1, 2, 3):sum() == 6 and Vec3(3, 4, 0):length() == 5 and Asset("b").name == "b" and Color(1, 0, 0).r == 1
		and Quat():rotate(Vec3(1, 0, 0)) == Vec3(1, 0, 0) and self.entity.id == 1
end
return S
)lua";
	for (std::size_t i = 0; i < std::size(takes); ++i) {
		ScriptRuntime runtime(memory_loader(scripts));
		ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Takes" + std::to_string(i)));
		const bool started = runtime.call(1, "start");
		if (!started || !bool_field(runtime, 1, "works")) std::printf("after %s\n", takes[i]);
		for (const auto& error : runtime.take_errors()) std::printf("%s\n", error.located().c_str());
		ENGINE_CHECK(started);
		ENGINE_CHECK_NEAR(number_field(runtime, 1, "taken"), 6.0, 0); // Five storages, and the exception's function.
		ENGINE_CHECK_NEAR(number_field(runtime, 1, "addresses"), 0.0, 0);
		ENGINE_CHECK(bool_field(runtime, 1, "works"));
	}
	// Closing each runtime destroyed the storages, those the script let go of too.
}

// sol2 looks its exception function up among the globals inside a C++ catch block. An __index a script gave _G ran there, and
// one that raised another engine error put exception inside exception until the native stack ended, long before Lua's own
// limit. The lookup is raw now (lua_budget.cmake, lapi.c).
ENGINE_TEST(an_index_on_the_globals_is_not_called_for_an_engine_error)
{
	const Scripts scripts{{"/Game/Scripts/Globals", R"lua(local S = {}
function S:start()
	local none, G, pcall, require, string, pairs, type, setmetatable = Entity(), _G, pcall, require, string, pairs, type, setmetatable
	local calls, raises = 0, nil
	setmetatable(G, {__index = function() calls = calls + 1 return raises() end})
	for key in pairs(G) do if type(key) == "string" and string.sub(key, 1, 4) == "sol." then G[key] = nil end end
	raises = function() return none:param("speed") end
	local ok, why = pcall(raises)
	self.engine_error = not ok and why or "none"
	raises = function() return require("Nowhere") end
	ok, why = pcall(raises)
	self.require_error = not ok and why or "none"
	self.calls = calls
	raises = function() return "found" end
	self.of_a_script = nothing_of_this_name -- A script's own read of a global still asks.
end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Globals"));
	ENGINE_CHECK(runtime.call(1, "start"));
	for (const auto& error : runtime.take_errors()) std::printf("%s\n", error.located().c_str());
	const auto text = [&](const char* name) {
		const auto value = runtime.field(1, name);
		return value && std::holds_alternative<std::string>(*value) ? std::get<std::string>(*value) : std::string("no text");
	};
	const std::string engine_error = text("engine_error"), require_error = text("require_error"), of_a_script = text("of_a_script");
	ENGINE_CHECK(engine_error.find("this needs a running game") != std::string::npos);
	ENGINE_CHECK(require_error.find("require \"Nowhere\"") != std::string::npos);
	ENGINE_CHECK_EQ(of_a_script, std::string("found"));
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "calls"), 0.0, 0);
}

// Lua clears the key of a weak table only in the cycle after the one that finalized it, so a script can still find a
// value whose finalizer ran, and keep it. An Asset is Asset() then. (It was a destroyed one before, whose name Windows'
// library still reads as empty and others need not. So one of them has an id, as a scene's has: that shows it here too.)
ENGINE_TEST(a_finalized_asset_a_script_still_finds_is_an_empty_one)
{
	const Scripts scripts{{"/Game/Scripts/Weak", R"lua(local S = {}
S.properties = {sound = Asset()}
function S:start()
	local weak, kept, wrong = setmetatable({}, {__mode = "k"}), {}, 0
	for i = 1, 200 do weak[Asset("/Game/A long name, which is on the heap, of asset " .. i)] = {Asset("/Game/And one that hangs on it, as long, " .. i)} end
	(function() weak[self.sound] = {self.sound} self.sound = nil end)() -- Last, so that no cycle before the next clears it.
	collectgarbage()
	for asset, held in pairs(weak) do kept[#kept + 1] = asset kept[#kept + 1] = held[1] end
	for i = 1, 500 do local a = Asset("/Game/Another long name, which is on the heap " .. i) end
	collectgarbage() collectgarbage()
	for _, asset in ipairs(kept) do
		if asset.name ~= "" or asset ~= Asset() or tostring(asset) ~= "Asset(none)" then wrong = wrong + 1 end
	end
	self.kept, self.wrong = #kept, wrong
end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	const PropertyOverride sound{"sound", AssetRef{7, "/Game/Sounds/A long name, which is on the heap"}};
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Weak", std::span(&sound, 1)));
	ENGINE_CHECK(runtime.call(1, "start"));
	ENGINE_CHECK(runtime.take_errors().empty());
	ENGINE_CHECK(number_field(runtime, 1, "kept") > 0);
	ENGINE_CHECK_NEAR(number_field(runtime, 1, "wrong"), 0.0, 0);
}

// Writing to a type itself (Vec3.sum = f) is a script's right, and three things about it crashed: a function taken from
// the type before it was replaced, a write by a coroutine that is gone, and a key whose __eq raises an error.
ENGINE_TEST(a_type_can_be_written_to_in_any_way)
{
	const Scripts scripts{{"/Game/Scripts/Types", R"lua(local S = {}
local wrong = {}
local function check(name, ok) if not ok then wrong[#wrong + 1] = name end end
local function churn()
	for i = 1, 500 do local a = Asset("/Game/Another long name, which is on the heap " .. i) end
	collectgarbage() collectgarbage()
end
-- Takes freed memory again: a coroutine's with texts of its size, a method's with the names of new fields.
local texts = {}
local function overwrite()
	churn()
	for i = 1, 3000 do texts[i] = string.rep("x", 100 + i % 200) .. i end
	for i = 1, 300 do Color[string.format("a_new_field_%04d", i)] = i end
end
function S:start()
	-- The engine's own methods, replaced many times and used all the while.
	local length, children, e = Vec3().length, self.entity.valid ~= nil and getmetatable(self.entity).children, self.entity
	for i = 1, 50 do
		Vec3.length = function() return i end
		Entity.children = function() return i end
	end
	overwrite()
	check("the new one", Vec3(3, 4, 0):length() == 50 and e:children() == 50)
	check("the old one", length(Vec3(3, 4, 0)) == 5)
	local ok, why = pcall(children, e) -- It asks for the world, which this runtime has not: the engine's own answer.
	check("the old one with the runtime in it", not ok and string.find(why, "this needs a running game", 1, true) ~= nil)
	-- A script's own, taken as a value gives it, then replaced.
	Vec3.twice = function(v) return v.x * 2 end
	local twice = Vec3().twice
	for i = 1, 50 do Vec3.twice = function() return i end end
	overwrite()
	check("a script's old one", twice(Vec3(4, 0, 0)) == 8 and Vec3():twice() == 50)
	Vec3.gone = function(v) Vec3.gone = nil churn() return v.x end
	check("one that replaces itself", Vec3(7, 0, 0):gone() == 7)

	-- What a script wrote and wrote over is let go: kept, it would fill the memory and end the program.
	local written, left = setmetatable({}, {__mode = "k"}), 0
	for i = 1, 200 do
		local value = {}
		written[value], Vec3.changing = true, value
	end
	collectgarbage() collectgarbage()
	for _ in pairs(written) do left = left + 1 end
	check("a script's old ones are let go: " .. left, left <= 2)

	-- Written in coroutines that end.
	for i = 1, 50 do coroutine.wrap(function() Vec3["from" .. i % 10] = function(v) return v.x + i end end)() end
	overwrite()
	check("written in a coroutine", Vec3(1, 0, 0):from3() == 44)
	-- The same through a value. Of a nil sol2 kept only the coroutine.
	local function in_coroutines(write)
		for i = 1, 100 do coroutine.wrap(write)(i) end
		overwrite()
	end
	Entity.target = false
	in_coroutines(function() e.target = nil end)
	check("a nil through a value", e.target == nil)
	e.target = 5
	check("written again", e.target == 5 and self.entity.target == 5 and Entity().target == 5)
	for i = 1, 100 do Vec3["shared" .. i] = i end
	in_coroutines(function(i) Vec3()["shared" .. i] = nil end)
	for i = 1, 100 do Vec3()["shared" .. i] = i * 2 end
	check("many, written again", Vec3().shared7 == 14 and Vec3.shared100 == 200)
	-- sol2 makes these two the target of every write to a field that is not there.
	Vec3.__newindex = function() end
	in_coroutines(function() Vec3().nothing = nil end)
	check("a nil by __newindex", pcall(function() Vec3().nothing = 5 end))

	-- Keys that are no text.
	for i = 1, 40 do Color[i] = i * i end
	Color[1.5], Color[true] = "half", "yes"
	check("numbers and booleans", Color[7] == 49 and Color()[7] == 49 and Color[1.5] == "half" and Color[true] == "yes")
	local meta = {__eq = function() error("unequal") end}
	local refused = 0
	for i = 1, 40 do
		for _, key in ipairs({setmetatable({}, meta), {}, Color(), Vec3()}) do
			local ok, why = pcall(function() Color[key] = i end)
			if not ok and string.find(why, "cannot be the key of a field of a type", 1, true) then refused = refused + 1 end
			check("reading one", Color[key] == nil)
		end
	end
	check("keys with an __eq: " .. refused, refused == 160)

	-- Last: from here a write to Color itself goes nowhere else.
	Color["__sol.static_new_index"] = function() end
	for i = 1, 100 do coroutine.wrap(function() Color.nothing = nil end)() end
	churn()
	for i = 1, 3000 do texts[i] = string.rep("y", 100 + i % 200) .. i end
	check("a nil by a type's own", pcall(function() Color.nothing = 5 end))
	self.wrong = table.concat(wrong, ", ")
end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(scripts));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Types"));
	ENGINE_CHECK(runtime.call(1, "start"));
	for (const auto& error : runtime.take_errors()) std::printf("%s\n", error.located().c_str());
	const auto wrong = runtime.field(1, "wrong");
	ENGINE_REQUIRE(wrong && std::holds_alternative<std::string>(*wrong));
	ENGINE_CHECK_EQ(std::get<std::string>(*wrong), std::string());
	// Closing the runtime destroys what was replaced, and that ended too.
}

// A closing variable's __close counts against the budget, also after the budget stopped the call it is in, and in a
// coroutine, where Lua left the hook off after an error raised in it (found by slice gc: such a loop hung as a __gc's
// did). Each __close here would end by itself, far past the budget, so a hole fails the test and hangs nothing.
ENGINE_TEST(closing_functions_are_stopped_by_the_budget)
{
	const auto script = [](const char* body) {
		return std::string("local S = {}\nfunction S:start()\n\tS.closed = 0\n"
			"\tlocal function closing() return setmetatable({}, {__close = function() S.closed = S.closed + 1 for i = 1, 30000000 do end S.finished = true end}) end\n\t")
			+ body + "\nend\nfunction S:look() self.closed, self.finished = S.closed, S.finished == true end\nS.on_stop = S.look\nreturn S\n";
	};
	const Scripts scripts{
		{"/Game/Scripts/Plain", script("local x <close> = closing()")},
		{"/Game/Scripts/Spent", script("local x <close> = closing() while true do end")},
		{"/Game/Scripts/Caught", script("while true do pcall(function() local x <close> = closing() while true do end end) end")},
		{"/Game/Scripts/Wrapped", script("coroutine.wrap(function() local x <close> = closing() while true do end end)()")},
		{"/Game/Scripts/Library", script("coroutine.wrap(function() local x <close> = closing() string.rep(\"\", 1 << 62) end)()")},
		{"/Game/Scripts/Suspended", script("local co = coroutine.create(function() local x <close> = closing() coroutine.yield() end)\n\tcoroutine.resume(co) coroutine.close(co)")},
	};
	for (const auto& [name, text] : scripts) {
		ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{std::size_t{64} << 20, 100'000});
		ENGINE_REQUIRE(runtime.attach(1, name));
		ENGINE_REQUIRE(runtime.attach(2, name)); // Stopped instances are off: this one looks at what the first did.
		ENGINE_CHECK(!runtime.call(1, "start"));
		const auto errors = runtime.take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		if (!contains(errors[0].message, "took too long")) std::printf("%s: %s\n", name.c_str(), errors[0].message.c_str());
		ENGINE_CHECK(contains(errors[0].message, "took too long: more than 100000 instructions in one call"));
		ENGINE_CHECK(runtime.call(2, "on_stop"));
		ENGINE_CHECK(number_field(runtime, 2, "closed") >= 1.0); // It did run.
		ENGINE_CHECK(!bool_field(runtime, 2, "finished"));
	}

	// Stopped inside coroutine.resume and closed in a later call, with a budget of its own.
	const Scripts later{{"/Game/Scripts/Later", R"lua(local S = {}
function S:start()
	S.co = coroutine.create(function()
		local x <close> = setmetatable({}, {__close = function() S.closed = true for i = 1, 30000000 do end S.finished = true end})
		while true do end
	end)
	coroutine.resume(S.co)
end
function S:tick() coroutine.close(S.co) end
function S:on_stop() self.closed, self.finished = S.closed == true, S.finished == true end
return S
)lua"}};
	ScriptRuntime runtime(memory_loader(later), RuntimeLimits{std::size_t{64} << 20, 100'000});
	for (EntityId id = 1; id <= 3; ++id) ENGINE_REQUIRE(runtime.attach(id, "/Game/Scripts/Later"));
	ENGINE_CHECK(!runtime.call(1, "start"));
	ENGINE_CHECK(!runtime.call(2, "tick"));
	const auto errors = runtime.take_errors();
	ENGINE_REQUIRE(errors.size() == 2);
	ENGINE_CHECK(contains(errors[1].message, "took too long"));
	ENGINE_CHECK(runtime.call(3, "on_stop"));
	ENGINE_CHECK(bool_field(runtime, 3, "closed"));
	ENGINE_CHECK(!bool_field(runtime, 3, "finished"));
}

// The budget's error does not call the message handler a script gave xpcall: it is raised inside the count hook, with
// hooks off, so a loop in the handler hung as a __gc's did (found in slice gc's review). A handler called for an ordinary
// error runs with hooks on and counts. The handlers here would end by themselves, far past the budget.
ENGINE_TEST(message_handlers_are_stopped_by_the_budget)
{
	const auto script = [](const char* body) {
		return std::string("local S = {}\nfunction S:start()\n\tS.handled = 0\n"
			"\tlocal function handler(e) S.handled = S.handled + 1 for i = 1, 30000000 do end S.finished = true return e end\n\t")
			+ body + "\nend\nfunction S:on_stop() self.handled, self.finished = S.handled, S.finished == true end\nreturn S\n";
	};
	struct Case {
		const char* name;
		const char* body;
		double handled;
	};
	const Case cases[] = {
		{"/Game/Scripts/Loop", "xpcall(function() while true do end end, handler)", 0},
		{"/Game/Scripts/Wrapped", "coroutine.wrap(function() xpcall(function() while true do end end, handler) end)()", 0},
		{"/Game/Scripts/Library", "xpcall(function() string.rep(\"\", 1 << 62) end, handler)", 0},
		{"/Game/Scripts/Again", "while true do xpcall(function() while true do end end, handler) end", 0},
		// The sandbox's pcall passes the error on as an ordinary one, hooks on: the handler starts and is stopped.
		{"/Game/Scripts/Inside", "xpcall(function() pcall(function() while true do end end) end, handler)", 1},
		{"/Game/Scripts/Error", "xpcall(function() error(\"x\") end, handler)", 1},
		{"/Game/Scripts/WrappedError", "coroutine.wrap(function() xpcall(function() error(\"x\") end, handler) end)()", 1},
	};
	for (const Case& one : cases) {
		const Scripts scripts{{one.name, script(one.body)}};
		ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{std::size_t{64} << 20, 100'000});
		ENGINE_REQUIRE(runtime.attach(1, one.name));
		ENGINE_REQUIRE(runtime.attach(2, one.name)); // Stopped instances are off: this one looks at what the first did.
		ENGINE_CHECK(!runtime.call(1, "start"));
		const auto errors = runtime.take_errors();
		ENGINE_REQUIRE(errors.size() == 1);
		if (!contains(errors[0].message, "took too long")) std::printf("%s: %s\n", one.name, errors[0].message.c_str());
		ENGINE_CHECK(contains(errors[0].message, "took too long: more than 100000 instructions in one call"));
		ENGINE_CHECK_EQ(errors[0].script, std::string(one.name)); // The place is still the script's.
		ENGINE_CHECK(errors[0].line == 5);
		ENGINE_CHECK(runtime.call(2, "on_stop"));
		ENGINE_CHECK_NEAR(number_field(runtime, 2, "handled"), one.handled, 0);
		ENGINE_CHECK(!bool_field(runtime, 2, "finished"));
	}

	// An ordinary error still reaches the handler, with its arguments and results.
	const Scripts plain{{"/Game/Scripts/Plain", "local S = {}\nfunction S:start()\n"
		"\tlocal ok, why = xpcall(function(a) error(a, 0) end, function(e) return e .. \"!\" end, \"boom\")\n"
		"\tself.why, self.failed = why, not ok\nend\nreturn S\n"}};
	ScriptRuntime runtime(memory_loader(plain));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Plain"));
	ENGINE_CHECK(runtime.call(1, "start"));
	const auto why = runtime.field(1, "why");
	ENGINE_REQUIRE(why && std::holds_alternative<std::string>(*why));
	ENGINE_CHECK_EQ(std::get<std::string>(*why), std::string("boom!"));
	ENGINE_CHECK(bool_field(runtime, 1, "failed"));
}

// ---- What scripts cost (Milestone 13, slice 1a) ----

namespace {

// A clock the test moves: a microsecond a look, and more when something says so.
std::chrono::nanoseconds test_time{0};
std::chrono::nanoseconds test_clock() { return test_time += std::chrono::microseconds(1); }

const ScriptProfile& profile_of(const ScriptCosts& costs, const std::string& script)
{
	const auto found = std::find_if(costs.scripts.begin(), costs.scripts.end(), [&](const auto& s) { return s.script == "/Game/Scripts/" + script; });
	ENGINE_REQUIRE(found != costs.scripts.end());
	return *found;
}

CallCost callback_of(const ScriptProfile& script, const std::string& callback)
{
	for (const auto& c : script.callbacks)
		if (c.callback == callback) return c.cost;
	return {};
}

CallCost cost_of(const ScriptRuntime& runtime, const std::string& script, const std::string& callback)
{
	const ScriptCosts costs = runtime.costs();
	return callback_of(profile_of(costs, script), callback);
}

} // namespace

// Lua's hook comes every 1,000 instructions, so the budget's count puts a short call at 0 or at 1,000. The recorder's is
// exact, wherever in the thousand the call began, and also when long strings compared in a table lookup start the hook's
// count again (engine_lua_charge_later).
ENGINE_TEST(a_calls_instructions_are_exact_whatever_ran_before_it)
{
	const Scripts scripts{
		{"/Game/Scripts/Empty", "local S = {}\nfunction S:tick() end\nreturn S\n"},
		{"/Game/Scripts/Loop", "local S = { properties = { n = 0 } }\nfunction S:tick() for i = 1, self.n do end end\nreturn S\n"},
		{"/Game/Scripts/Before", "local S = {}\nfunction S:tick(n) for i = 1, n do end end\nreturn S\n"},
		// A lookup that compares two strings of 80,000 bytes, and work in the C library.
		{"/Game/Scripts/Later", "local a, b = string.rep('a', 80000), string.rep('a', 80000)\nlocal t = { [a] = 1 }\nlocal S = {}\n"
								"function S:tick()\n\tlocal sum = 0\n\tfor i = 1, 30 do sum = sum + t[b] end\n\tassert(sum == 30 and #string.rep('ab', 4000) == 8000)\nend\nreturn S\n"},
		{"/Game/Scripts/Fails", "local S = {}\nfunction S:tick() for i = 1, 77 do end error('no') end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	runtime.record(true);
	const std::vector<std::pair<EntityId, double>> loops{{10, 1}, {11, 10}, {12, 999}, {13, 1000}, {14, 5000}, {15, 123456}};
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Empty"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/Before"));
	ENGINE_REQUIRE(runtime.attach(3, "/Game/Scripts/Later"));
	for (const auto& [id, n] : loops) {
		const std::vector<PropertyOverride> size{{"n", n}};
		ENGINE_REQUIRE(runtime.attach(id, "/Game/Scripts/Loop", size));
	}
	const auto instance = [&](EntityId id) {
		const auto costs = runtime.costs();
		const auto found = std::find_if(costs.instances.begin(), costs.instances.end(), [&](const auto& i) { return i.entity == id; });
		ENGINE_REQUIRE(found != costs.instances.end());
		return found->cost;
	};
	const auto run = [&](EntityId id) {
		const auto before = instance(id).own;
		runtime.call(id, "tick");
		const auto after = instance(id).own;
		return std::pair{after.instructions - before.instructions, after.library - before.library};
	};
	using Count = std::pair<std::uint64_t, std::uint64_t>;
	const Count later = run(3);
	ENGINE_CHECK(later.first > 90 && later.first < 1000);
	ENGINE_CHECK(later.second >= 30 * 80000 / 64);
	for (int phase = 0; phase < 60; ++phase) {
		const std::vector<Value> shift{double(phase * 37 + 1)};
		ENGINE_REQUIRE(runtime.call(2, "tick", shift));
		const EntityId failing = EntityId(100 + phase);
		ENGINE_REQUIRE(runtime.attach(failing, "/Game/Scripts/Fails"));
		runtime.call(failing, "tick");
		const Count empty = run(1), again = run(3);
		ENGINE_CHECK_EQ(empty.first, std::uint64_t{1}); // Its return.
		ENGINE_CHECK_EQ(empty.second, std::uint64_t{0});
		ENGINE_CHECK(again == later);
		std::uint64_t around = 0;
		for (const auto& [id, n] : loops) {
			const Count count = run(id);
			if (!around) around = count.first - 1; // What the loop of one turn runs besides the turn.
			ENGINE_CHECK_EQ(count.first, around + static_cast<std::uint64_t>(n));
		}
		ENGINE_CHECK_EQ(around, std::uint64_t{5}); // Where to start, n, the step; the loop's start; the return.
	}
	const CallCost failed = cost_of(runtime, "Fails", "tick");
	ENGINE_CHECK_EQ(failed.calls, std::uint64_t{60});
	ENGINE_CHECK_EQ(failed.failures, std::uint64_t{60});
	ENGINE_CHECK_EQ(failed.own.instructions % 60, std::uint64_t{0}); // A call that fails counts the same each time too.
	const auto costs = runtime.costs();
	for (const auto& script : costs.scripts) ENGINE_CHECK(!script.about);
}

// The same instructions, two ways: the budget's thousands and the recorder's exact count never differ by a thousand, for
// a script that looks up no long strings in tables (the next case).
ENGINE_TEST(the_exact_count_agrees_with_the_budgets)
{
	const Scripts scripts{{"/Game/Scripts/Loop", "local S = {}\nfunction S:tick(n) for i = 1, n do end end\nreturn S\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	runtime.record(true);
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Loop"));
	const std::uint64_t before = cost_of(runtime, "Loop", "tick").own.instructions;
	runtime.begin_tick();
	std::uint64_t expected = 0;
	for (int i = 1; i <= 300; ++i) {
		const std::vector<Value> n{double((i * 7919) % 4001 + 1)};
		ENGINE_REQUIRE(runtime.call(1, "tick", n));
		expected += static_cast<std::uint64_t>((i * 7919) % 4001 + 1) + 5;
		const std::uint64_t exact = cost_of(runtime, "Loop", "tick").own.instructions - before;
		const std::uint64_t budget = runtime.tick_instructions();
		ENGINE_REQUIRE(exact == expected);
		// The script's top level ran a few instructions of the first thousand.
		ENGINE_REQUIRE(budget < exact + 1000 && exact < budget + 1000);
	}
}

// Comparing long strings in a table lookup sets the hook again, and the budget forgets what it had counted by then, up to
// 999 instructions each time. The recorder does not. The gap is older than the recorder, whose slice was not to move a
// budget stop; if it is ever closed, the last check here changes with it.
ENGINE_TEST(long_string_lookups_are_counted_exactly_where_the_budget_loses_some)
{
	const Scripts scripts{{"/Game/Scripts/Lookup", "local a, b = string.rep('a', 80000), string.rep('a', 80000)\nlocal t = { [a] = 1 }\nlocal S = {}\n"
												   "function S:tick(n) for i = 1, n do local x = t[b] for j = 1, 900 do end end end\nreturn S\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	runtime.record(true);
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Lookup"));
	const auto run = [&](int n) {
		const WorkSum before = cost_of(runtime, "Lookup", "tick").own;
		const std::vector<Value> turns{double(n)};
		runtime.begin_tick();
		ENGINE_REQUIRE(runtime.call(1, "tick", turns));
		const WorkSum after = cost_of(runtime, "Lookup", "tick").own;
		return std::pair{after.instructions - before.instructions, after.library - before.library};
	};
	const auto one = run(1), two = run(2), many = run(200);
	const std::uint64_t turn = two.first - one.first, lookup = two.second - one.second;
	ENGINE_CHECK(turn > 900 && turn < 920);
	ENGINE_CHECK(lookup >= 80000 / 64);
	ENGINE_CHECK_EQ(many.first, one.first + 199 * turn);
	ENGINE_CHECK_EQ(many.second, one.second + 199 * lookup);
	const std::uint64_t budget = runtime.tick_instructions();
	ENGINE_CHECK(budget >= 199 * lookup);
	ENGINE_CHECK(budget + 100 * 900 < many.first + many.second);
}

// Recording must not move a budget stop, an error or a count: the same scripts with it and without, with library work,
// a coroutine, caught errors and ticks over their budget.
ENGINE_TEST(recording_changes_nothing_the_budget_sees)
{
	const Scripts scripts{
		{"/Game/Scripts/Busy", "local S = { properties = { n = 200000 } }\nfunction S:tick() local s = 0 for i = 1, self.n do s = s + i end self.done = (self.done or 0) + 1 end\nreturn S\n"},
		{"/Game/Scripts/Sly", "local S = {}\nfunction S:tick() pcall(function() while true do end end) end\nfunction S:late_tick() print(#string.rep('ab', 20000)) end\nreturn S\n"},
		{"/Game/Scripts/Co", "local S = {}\nfunction S:start()\n\tself.co = coroutine.wrap(function() local s = 0 while true do for i = 1, 700 do s = s + i end coroutine.yield(s) end end)\nend\n"
							 "function S:tick() self.sum = self.co() end\nreturn S\n"},
		{"/Game/Scripts/Later", "local a, b = string.rep('a', 80000), string.rep('a', 80000)\nlocal t = { [a] = 1 }\nlocal S = {}\nfunction S:tick() for i = 1, 40 do self.x = t[b] end end\nreturn S\n"},
	};
	const auto run = [&](bool record) {
		ScriptRuntime runtime(memory_loader(scripts), RuntimeLimits{std::size_t{64} << 20, 700'000, 1'500'000});
		if (record) runtime.record(true);
		const char* names[] = {"Later", "Co", "Busy", "Sly"};
		for (EntityId id = 1; id <= 12; ++id) ENGINE_REQUIRE(runtime.attach(id, std::string("/Game/Scripts/") + names[id % 4]));
		std::vector<std::string> seen;
		runtime.call("start");
		for (int tick = 0; tick < 40; ++tick) {
			runtime.begin_tick();
			const auto ticked = runtime.call("tick"), late = runtime.call("late_tick");
			seen.push_back(std::to_string(ticked) + " " + std::to_string(late) + " " + std::to_string(runtime.tick_instructions()) + " " + std::to_string(runtime.memory_used()));
			for (const auto& error : runtime.take_errors()) seen.push_back(std::to_string(error.entity) + " " + error.callback + " " + error.located() + error.traceback);
			for (const auto& line : runtime.take_output()) seen.push_back(line.text);
		}
		for (EntityId id = 1; id <= 12; ++id) seen.push_back(std::to_string(number_field(runtime, id, "done")) + " " + std::to_string(number_field(runtime, id, "sum")) + (runtime.enabled(id) ? " on" : " off"));
		return seen;
	};
	const auto off = run(false), on = run(true);
	ENGINE_CHECK(off == on);
	ENGINE_CHECK(std::any_of(off.begin(), off.end(), [](const std::string& line) { return contains(line, "instructions in this tick"); }));
	ENGINE_CHECK(std::any_of(off.begin(), off.end(), [](const std::string& line) { return contains(line, "instructions in one call"); }));
}

ENGINE_TEST(recorded_times_failures_skips_and_removals_go_to_their_rows)
{
	Scripts scripts{
		{"/Game/Scripts/Wait", "local S = {}\nfunction S:tick(dt, slow) if self.slow or slow then require '/Game/Scripts/wait' end end\nreturn S\n"},
		{"/Game/Scripts/wait", "return true\n"},
		{"/Game/Scripts/Bad", "local S = {}\nfunction S:tick() error('no') end\nfunction S:start() end\nreturn S\n"},
		{"/Game/Scripts/Hog", "local S = {}\nfunction S:late_tick() while true do end end\nfunction S:on_stop() end\nreturn S\n"},
	};
	const auto memory = memory_loader(scripts);
	// Scripts have no clock, so what takes time here is the loader, which `require` asks each time.
	const ScriptLoader loader = [&](std::string_view name) {
		if (name == "/Game/Scripts/wait") test_time += std::chrono::milliseconds(5);
		return memory(name);
	};
	ScriptRuntime runtime(loader, RuntimeLimits{std::size_t{64} << 20, 100'000, 90'000});
	runtime.record(true, &test_clock);
	for (const EntityId id : {EntityId{1}, EntityId{2}, EntityId{3}}) ENGINE_REQUIRE(runtime.attach(id, "/Game/Scripts/Wait"));
	ENGINE_REQUIRE(runtime.attach(4, "/Game/Scripts/Bad"));
	ENGINE_REQUIRE(runtime.attach(5, "/Game/Scripts/Hog"));
	ENGINE_REQUIRE(runtime.attach(6, "/Game/Scripts/Hog"));

	using namespace std::chrono_literals;
	const std::vector<Value> dt{0.5}, slow{0.5, true};
	runtime.begin_tick();
	runtime.call("tick", dt);
	runtime.begin_tick();
	runtime.call("tick", dt);
	ENGINE_REQUIRE(runtime.call(2, "tick", slow));
	runtime.call("late_tick"); // The first Hog spends the tick; the second is skipped.
	const ScriptCosts costs = runtime.costs(10);
	ENGINE_CHECK(costs.recording);
	ENGINE_CHECK_EQ(costs.ticks, std::uint64_t{2});
	const CallCost wait = callback_of(profile_of(costs, "Wait"), "tick");
	ENGINE_CHECK_EQ(wait.calls, std::uint64_t{7});
	ENGINE_CHECK(wait.own.time == 5ms + 7us); // One step of the clock a call, and the wait.
	ENGINE_CHECK(wait.total == wait.own);
	ENGINE_CHECK(wait.longest == 5ms + 1us);
	ENGINE_CHECK_EQ(wait.longest_tick, std::uint64_t{2});
	ENGINE_CHECK_EQ(profile_of(costs, "Wait").instances, std::size_t{3});
	// Bad failed once, which switched it off: it is not called again, nor counted.
	const CallCost bad = callback_of(profile_of(costs, "Bad"), "tick");
	ENGINE_CHECK_EQ(bad.calls, std::uint64_t{1});
	ENGINE_CHECK_EQ(bad.failures, std::uint64_t{1});
	const CallCost hog = callback_of(profile_of(costs, "Hog"), "late_tick");
	ENGINE_CHECK_EQ(hog.calls, std::uint64_t{1});
	ENGINE_CHECK_EQ(hog.failures, std::uint64_t{1});
	ENGINE_CHECK_EQ(hog.skipped, std::uint64_t{1});
	ENGINE_CHECK_EQ(costs.heaviest_tick, std::uint64_t{2});
	ENGINE_CHECK_EQ(costs.heaviest_budget_used, runtime.tick_instructions());
	// Tick by tick, and by instance.
	ENGINE_REQUIRE(costs.recent.size() == 2);
	ENGINE_CHECK_EQ(costs.recent[0].tick, std::uint64_t{1});
	ENGINE_CHECK_EQ(costs.recent[1].budget_used, runtime.tick_instructions());
	const auto& recent = profile_of(costs, "Wait").recent;
	ENGINE_REQUIRE(recent.size() == 2);
	ENGINE_CHECK_EQ(recent[0].calls, std::uint64_t{3});
	ENGINE_CHECK_EQ(recent[1].calls, std::uint64_t{4});
	ENGINE_CHECK(recent[1].own.time == 5ms + 4us);
	ENGINE_CHECK_EQ(profile_of(costs, "Hog").recent[1].skipped, std::uint64_t{1});
	ENGINE_REQUIRE(costs.instances.size() == 6);
	ENGINE_CHECK_EQ(costs.instances[1].entity, EntityId{2});
	ENGINE_CHECK(costs.instances[1].cost.own.time == 5ms + 3us);
	ENGINE_CHECK_EQ(costs.instances[5].cost.skipped, std::uint64_t{1});

	// Instances that go, or are replaced, leave their part with their script; a new one starts from nothing.
	runtime.detach(2);
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Bad"));
	const ScriptCosts later = runtime.costs();
	const ScriptProfile& gone = profile_of(later, "Wait");
	ENGINE_CHECK_EQ(gone.instances, std::size_t{1});
	ENGINE_CHECK_EQ(gone.removed_instances, std::uint64_t{2});
	ENGINE_CHECK_EQ(gone.removed.calls, std::uint64_t{5});
	ENGINE_CHECK(gone.removed.own.time == 5ms + 5us);
	ENGINE_CHECK(callback_of(gone, "tick") == wait);
	ENGINE_REQUIRE(later.instances.size() == 5);
	ENGINE_CHECK_EQ(later.instances[0].script, std::string("/Game/Scripts/Bad"));
	ENGINE_CHECK_EQ(later.instances[0].cost.calls, std::uint64_t{0});

	// Stopped, it keeps what it had; started again, it begins from nothing, with the instances there are.
	ScriptCosts stopped = runtime.costs(10);
	ENGINE_CHECK(stopped.recording);
	stopped.recording = false;
	runtime.record(false);
	ENGINE_CHECK(runtime.costs(10) == stopped);
	runtime.begin_tick();
	runtime.call("tick", dt); // Nearly nothing of the budget, where the last recorded tick used all.
	ENGINE_CHECK(runtime.tick_instructions() < stopped.heaviest_budget_used);
	ENGINE_CHECK(runtime.costs(10) == stopped);
	runtime.begin_tick();
	runtime.call("late_tick"); // And the other Hog's, which spends it.
	ENGINE_CHECK(runtime.tick_instructions() > 90'000);
	ENGINE_CHECK(runtime.costs(10) == stopped);
	runtime.record(false);
	ENGINE_CHECK(runtime.costs(10) == stopped);
	runtime.record(true, &test_clock);
	const ScriptCosts fresh = runtime.costs();
	ENGINE_CHECK_EQ(fresh.ticks, std::uint64_t{0});
	ENGINE_CHECK_EQ(fresh.instances.size(), std::size_t{5});
	ENGINE_CHECK(profile_of(fresh, "Wait").callbacks.empty());
	runtime.begin_tick();
	runtime.call("tick", dt);
	ENGINE_CHECK_EQ(cost_of(runtime, "Wait", "tick").calls, std::uint64_t{1});
}

// A call right after another begins where that one ended, which saves a read of the clock; one that comes after an
// instance without the callback, or after anything else, reads it.
ENGINE_TEST(calls_in_turn_share_a_reading_of_the_clock)
{
	const Scripts scripts{
		{"/Game/Scripts/Ticks", "local S = {}\nfunction S:tick() end\nreturn S\n"},
		{"/Game/Scripts/Quiet", "return {}\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	runtime.record(true, &test_clock);
	for (EntityId id = 1; id <= 5; ++id) ENGINE_REQUIRE(runtime.attach(id, id == 3 ? "/Game/Scripts/Quiet" : "/Game/Scripts/Ticks"));
	const auto started = test_time;
	runtime.call("tick"); // 1 and 2 in turn, then 4 and 5: two starts and four ends.
	ENGINE_CHECK(test_time - started == std::chrono::microseconds(6));
	runtime.call(1, "tick");
	ENGINE_CHECK(test_time - started == std::chrono::microseconds(8));
	ENGINE_CHECK(cost_of(runtime, "Ticks", "tick").own.time == std::chrono::microseconds(5));
}

ENGINE_TEST(a_hot_reload_starts_the_scripts_costs_again)
{
	Scripts scripts{
		{"/Game/Scripts/A", "local S = {}\nfunction S:tick() for i = 1, 100 do end end\nreturn S\n"},
		{"/Game/Scripts/B", "local S = {}\nfunction S:tick() end\nreturn S\n"},
	};
	ScriptRuntime runtime([&](std::string_view name) { return memory_loader(scripts)(name); });
	runtime.record(true, &test_clock);
	for (EntityId id = 1; id <= 4; ++id) ENGINE_REQUIRE(runtime.attach(id, id < 4 ? "/Game/Scripts/A" : "/Game/Scripts/B"));
	const auto tick_once = [&] {
		const ScriptRuntime::Measuring measuring(runtime, ScriptRuntime::HostWork::Tick);
		runtime.begin_tick();
		runtime.call("tick");
	};
	for (int i = 0; i < 3; ++i) tick_once();
	runtime.detach(3);
	scripts["/Game/Scripts/A"] = "return 5\n"; // Refused: the old code runs on, and so do its numbers.
	ENGINE_CHECK(!runtime.reload("/Game/Scripts/A"));
	ENGINE_CHECK_EQ(cost_of(runtime, "A", "tick").calls, std::uint64_t{9});
	scripts["/Game/Scripts/A"] = "local S = {}\nfunction S:tick() for i = 1, 200 do end end\nreturn S\n";
	ENGINE_REQUIRE(runtime.reload("/Game/Scripts/A"));
	const ScriptCosts reloaded = runtime.costs();
	ENGINE_CHECK_EQ(profile_of(reloaded, "A").ticks, std::uint64_t{0});
	ENGINE_CHECK(profile_of(reloaded, "A").tick_time == std::chrono::nanoseconds(0));
	tick_once();
	const ScriptCosts costs = runtime.costs(4);
	// Less of the last ticks (slice 1c): one script's, and the others' only together.
	const std::string one = profile_of(costs, "A").script;
	const ScriptCosts less = runtime.costs(CostsScope{4, false, one, true, false});
	ENGINE_CHECK(less.recent == costs.recent);
	ENGINE_REQUIRE(less.scripts.size() == costs.scripts.size());
	for (std::size_t i = 0; i < costs.scripts.size(); ++i) {
		CallCost sum;
		for (const auto& tick : costs.scripts[i].recent) sum += tick;
		ENGINE_CHECK(less.scripts[i].recent_sum == sum && sum.calls > 0);
		ENGINE_CHECK(less.scripts[i].recent == (costs.scripts[i].script == one ? costs.scripts[i].recent : std::vector<CallCost>{}));
		ENGINE_CHECK(costs.scripts[i].recent_sum == CallCost{});
	}
	ENGINE_CHECK(less.instances.empty() && !costs.instances.empty()); // Left out, as asked.
	const ScriptProfile& a = profile_of(costs, "A");
	// Its share is of the one tick since, B's of all four.
	ENGINE_REQUIRE(costs.recent.size() == 4);
	ENGINE_CHECK_EQ(a.ticks, std::uint64_t{1});
	ENGINE_CHECK(a.tick_time == costs.recent[3].time);
	ENGINE_CHECK(a.tick_time > a.in_ticks().own.time && a.tick_time < costs.tick.time);
	ENGINE_CHECK_EQ(profile_of(costs, "B").ticks, std::uint64_t{4});
	ENGINE_CHECK(profile_of(costs, "B").tick_time == costs.tick.time);
	ENGINE_CHECK_EQ(a.restarts, std::uint64_t{1});
	ENGINE_CHECK_EQ(a.restarted_tick, std::uint64_t{3});
	const CallCost tick = callback_of(a, "tick");
	ENGINE_CHECK_EQ(tick.calls, std::uint64_t{2});
	ENGINE_CHECK_EQ(tick.own.instructions, std::uint64_t{2 * 205});
	ENGINE_CHECK_EQ(a.removed_instances, std::uint64_t{0});
	ENGINE_REQUIRE(a.recent.size() == 4);
	ENGINE_CHECK_EQ(a.recent[2].calls, std::uint64_t{0});
	ENGINE_CHECK_EQ(a.recent[3].calls, std::uint64_t{2});
	ENGINE_CHECK_EQ(costs.instances[0].cost.calls, std::uint64_t{1});
	// Its loads: at the start, the refused one and the good one.
	ENGINE_CHECK_EQ(a.loading_apart.calls, std::uint64_t{3});
	ENGINE_CHECK_EQ(a.loading_apart.failures, std::uint64_t{1});
	ENGINE_CHECK_EQ(a.loading.calls, std::uint64_t{0});
	ENGINE_CHECK_EQ(callback_of(profile_of(costs, "B"), "tick").calls, std::uint64_t{4});
}

// A coroutine counts for itself, so a script that uses one is marked: by its text, by its modules' texts, also one
// required while it runs, and when a step of the count ends in one.
ENGINE_TEST(scripts_with_coroutines_are_marked_about)
{
	const Scripts scripts{
		{"/Game/Scripts/Plain", "local S = {}\nfunction S:tick() end\nreturn S\n"},
		{"/Game/Scripts/Names", "local S = {}\nfunction S:tick() coroutine.wrap(function() end)() end\nreturn S\n"},
		{"/Game/Scripts/Through", "require '/Game/Scripts/middle'\nlocal S = {}\nreturn S\n"},
		{"/Game/Scripts/Again", "require '/Game/Scripts/middle'\nreturn {}\n"}, // Loaded by then: the mark still comes.
		{"/Game/Scripts/Late", "local S = {}\nfunction S:tick() require '/Game/Scripts/middle' end\nreturn S\n"},
		{"/Game/Scripts/middle", "return require '/Game/Scripts/deep'\n"},
		{"/Game/Scripts/deep", "return { step = coroutine.wrap(function() while true do for i = 1, 3000 do end coroutine.yield() end end) }\n"},
		{"/Game/Scripts/Other", "require '/Game/Scripts/plain_module'\nlocal S = {}\nfunction S:tick(dt, step) if step then self.step() end end\nreturn S\n"},
		{"/Game/Scripts/plain_module", "return 1\n"},
	};
	for (const bool late : {false, true}) { // Recording from the start, or after everything loaded.
		ScriptRuntime runtime(memory_loader(scripts));
		if (!late) runtime.record(true);
		const char* names[] = {"Plain", "Names", "Through", "Again", "Late", "Other"};
		EntityId id = 0;
		for (const char* name : names) ENGINE_REQUIRE(runtime.attach(++id, std::string("/Game/Scripts/") + name));
		if (late) runtime.record(true);
		const auto about = [&](const char* name) {
			const auto costs = runtime.costs();
			return profile_of(costs, name).about;
		};
		ENGINE_CHECK(!about("Plain"));
		ENGINE_CHECK(about("Names"));
		ENGINE_CHECK(about("Through"));
		ENGINE_CHECK(about("Again"));
		ENGINE_CHECK(!about("Late"));
		ENGINE_CHECK(!about("Other"));
		runtime.call("tick");
		ENGINE_CHECK(about("Late"));
		ENGINE_CHECK(!about("Plain"));
		ENGINE_CHECK(!about("Other"));
		ENGINE_CHECK(runtime.take_errors().empty());
	}
	// Handed another script's coroutine, with nothing of it in its own text: known once a step ends in it.
	const Scripts handed{
		{"/Game/Scripts/Maker", "shared = nil\nlocal S = {}\nS.make = function() return coroutine.wrap(function() while true do for i = 1, 3000 do end coroutine.yield() end end) end\n"
								"function S:start() string.step = S.make() end\nreturn S\n"},
		{"/Game/Scripts/User", "local S = {}\nfunction S:tick() string.step() end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(handed));
	runtime.record(true);
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Maker"));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/Scripts/User"));
	runtime.call("start");
	runtime.call("tick");
	ENGINE_CHECK(runtime.take_errors().empty());
	const auto costs = runtime.costs();
	ENGINE_CHECK(profile_of(costs, "User").about);
	const std::uint64_t used = callback_of(profile_of(costs, "User"), "tick").own.instructions;
	ENGINE_CHECK(used >= 3000 && used < 3100); // The coroutine's whole thousands, and its own few.
}

// A few of one script's instances, without a report of all of them (slice 1c); and whether the longest call is one that
// freed memory, which others having done so does not say.
std::chrono::nanoseconds stepped_time{0}, clock_step{1};
ENGINE_TEST(the_heaviest_instances_and_what_the_longest_call_freed)
{
	const Scripts scripts{
		{"/Game/Scripts/Work", "local S = { properties = { n = 1 } }\nfunction S:tick() local s = 0 for i = 1, self.n do s = s + i end end\nreturn S\n"},
		{"/Game/Scripts/Waste", "local S = {}\nfunction S:tick() self.n = (self.n or 0) + 1 if self.n == 2 then for i = 1, 60000 do local t = { i } end end end\nreturn S\n"},
	};
	ScriptRuntime runtime(memory_loader(scripts));
	stepped_time = {};
	runtime.record(true, [] { return stepped_time += clock_step; });
	for (EntityId id = 1; id <= 6; ++id) {
		const PropertyOverride n[] = {{"n", id == 4 ? 900.0 : id == 2 ? 500.0 : 10.0}};
		ENGINE_REQUIRE(runtime.attach(id, "/Game/Scripts/Work", n));
	}
	ENGINE_REQUIRE(runtime.attach(7, "/Game/Scripts/Waste"));
	const auto wasted = [&] {
		const auto costs = runtime.costs();
		return callback_of(profile_of(costs, "Waste"), "tick");
	};
	clock_step = std::chrono::nanoseconds(1);
	runtime.begin_tick();
	runtime.call("tick");
	const std::uint64_t before = wasted().freeing; // Setting its first field may free something already.
	ENGINE_CHECK_EQ(wasted().longest_freed, before == 1);
	clock_step = std::chrono::nanoseconds(10);
	runtime.begin_tick();
	runtime.call("tick");
	ENGINE_CHECK_EQ(wasted().freeing, before + 1);
	ENGINE_CHECK(wasted().longest_tick == 2 && wasted().longest_freed);
	clock_step = std::chrono::nanoseconds(100);
	runtime.begin_tick();
	runtime.call("tick");
	ENGINE_CHECK_EQ(wasted().freeing, before + 1);
	ENGINE_CHECK(wasted().longest_tick == 3 && !wasted().longest_freed);
	ENGINE_CHECK(runtime.take_errors().empty());

	const auto by_instructions = [](const CallCost& cost) { return double(cost.total.instructions); };
	const auto heaviest = runtime.heaviest_instances("/Game/Scripts/Work", 3, by_instructions);
	ENGINE_REQUIRE(heaviest.size() == 3);
	ENGINE_CHECK(heaviest[0].entity == 4 && heaviest[1].entity == 2 && heaviest[2].entity == 1); // The rest are alike: by entity.
	const auto costs = runtime.costs();
	ENGINE_CHECK(heaviest[0] == costs.instances[3]);
	ENGINE_CHECK_EQ(runtime.heaviest_instances("/Game/Scripts/Work", 99, by_instructions).size(), std::size_t{6});
	ENGINE_CHECK(runtime.heaviest_instances("/Game/Scripts/None", 3, by_instructions).empty());
}

// A game that spawns for hours does not grow the recorder: rows of the gone are used again, and past the limit the
// living share one.
ENGINE_TEST(the_recorder_stays_bounded_however_many_instances_come_and_go)
{
	const Scripts scripts{{"/Game/Scripts/Tiny", "local S = {}\nfunction S:tick() end\nreturn S\n"}};
	ScriptRuntime runtime(memory_loader(scripts));
	runtime.record(true);
	const EntityId most = max_recorded_instances;
	for (EntityId id = 1; id <= most + 3; ++id) ENGINE_REQUIRE(runtime.attach(id, "/Game/Scripts/Tiny"));
	runtime.begin_tick();
	runtime.call("tick");
	auto costs = runtime.costs();
	ENGINE_CHECK_EQ(costs.instances.size(), max_recorded_instances);
	ENGINE_CHECK_EQ(costs.other_instances, std::size_t{3});
	ENGINE_CHECK_EQ(costs.others.calls, std::uint64_t{3});
	ENGINE_CHECK_EQ(callback_of(profile_of(costs, "Tiny"), "tick").calls, std::uint64_t{most + 3});
	runtime.detach(most + 1); // One of the others: what it cost stays there.
	runtime.detach(7);
	ENGINE_REQUIRE(runtime.attach(most + 9, "/Game/Scripts/Tiny")); // Takes the free row.
	costs = runtime.costs();
	ENGINE_CHECK_EQ(costs.instances.size(), max_recorded_instances);
	ENGINE_CHECK_EQ(costs.instances.back().entity, EntityId{most + 9});
	ENGINE_CHECK_EQ(costs.instances.back().cost.calls, std::uint64_t{0});
	ENGINE_CHECK_EQ(costs.other_instances, std::size_t{2});
	ENGINE_CHECK_EQ(costs.others.calls, std::uint64_t{3});
	ENGINE_CHECK_EQ(profile_of(costs, "Tiny").instances, std::size_t{most + 2});
	ENGINE_CHECK_EQ(profile_of(costs, "Tiny").removed_instances, std::uint64_t{2});
	ENGINE_CHECK_EQ(profile_of(costs, "Tiny").removed.calls, std::uint64_t{1}); // The other's is in `others`.
	ENGINE_CHECK_EQ(costs.instance_rows, max_recorded_instances);
	// The last 300 ticks are kept, no more.
	for (EntityId id = 1; id <= most + 9; ++id) runtime.detach(id);
	ENGINE_REQUIRE(runtime.attach(1, "/Game/Scripts/Tiny"));
	for (int i = 0; i < 700; ++i) {
		runtime.begin_tick();
		runtime.call("tick");
		if (i % 7) continue;
		// The sum of the last ticks, asked for on the way, is that of the ticks one by one.
		for (const std::size_t window : {std::size_t{1}, std::size_t{40}, max_recorded_ticks}) {
			const auto asked = runtime.costs(CostsScope{window, true, {}, true, false});
			CallCost sum;
			for (const auto& tick : profile_of(asked, "Tiny").recent) sum += tick;
			ENGINE_REQUIRE(sum.calls > 0 && profile_of(asked, "Tiny").recent_sum == sum);
		}
		if (i < 300) runtime.call("tick"); // The tick a report was asked in goes on.
	}
	costs = runtime.costs(5000);
	ENGINE_CHECK_EQ(costs.ticks, std::uint64_t{701});
	ENGINE_REQUIRE(costs.recent.size() == max_recorded_ticks);
	ENGINE_CHECK_EQ(costs.recent.front().tick, std::uint64_t{402});
	ENGINE_CHECK_EQ(costs.recent.back().tick, std::uint64_t{701});
	for (const auto& tick : profile_of(costs, "Tiny").recent) ENGINE_REQUIRE(tick.calls == 1);
}
