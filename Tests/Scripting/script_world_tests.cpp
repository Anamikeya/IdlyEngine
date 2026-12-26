// Scripts in a running world (Milestone 6, slice 3): the real scene, command bus, Box3D world and game, ticked in the
// order a play session ticks them, with scripts held in memory. The engine API, events, game rules and determinism.
#include "engine/test/test.h"

#include <engine/scripting/script_loader.h>
#include <engine/scripting/script_world.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::scripting;

namespace {

constexpr std::chrono::nanoseconds fixed_step{16'666'667};
using Sources = std::map<std::string, std::string, std::less<>>;

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

Transform at(double x, double y, double z)
{
	Transform t;
	t.position = {x, y, z};
	return t;
}

ColliderComponent box(Vec3 half, bool sensor = false)
{
	ColliderComponent c;
	c.half_extents = half;
	c.events = true;
	c.sensor = sensor;
	return c;
}

RigidBodyComponent body(BodyKind kind)
{
	RigidBodyComponent b;
	b.kind = kind;
	b.enable_sleep = false;
	return b;
}

// A play session's scene with scripts, ticked as EditorSession::tick does.
struct World {
	Sources sources;
	Scene scene;
	commands::CommandBus bus{scene, 0};
	commands::Context context{"test", 3};
	std::unique_ptr<physics::ScenePhysics> physics;
	std::unique_ptr<gameplay::Game> game;
	std::unique_ptr<ScriptWorld> scripts;

	World()
	{
		auto created = physics::ScenePhysics::create();
		ENGINE_REQUIRE(static_cast<bool>(created));
		physics = std::make_unique<physics::ScenePhysics>(std::move(created.value()));
		physics->set_simulation_enabled(true);
	}

	void script(const std::string& name, std::string text) { sources["/Game/Scripts/" + name] = std::move(text); }

	// Components running a script, with values of its own.
	static Components scripted(const std::string& name, std::vector<ScriptProperty> values = {}, Components c = {})
	{
		c.script = ScriptComponent{{std::hash<std::string>{}(name) | 1, "Scripts/" + name + ".lua"}, std::move(values)};
		return c;
	}

	EntityId add(const char* name, Transform t, Components c = {}, EntityId parent = 0)
	{
		auto r = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, parent, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(r));
		return r.value().created.front();
	}

	EntityId floor()
	{
		Components c;
		c.colliders = {box({30, 0.5, 30})};
		return add("Floor", at(0, -0.5, 0), c);
	}

	void rules()
	{
		Components c;
		c.behaviors = {{"game_mode", {{"time_limit", 90}}}};
		add("Rules", {}, c);
	}

	std::shared_ptr<const gameplay::InputBindings> input_names; // The game's input names (Milestone 10); null: the defaults.
	std::function<std::optional<GraphView>(EntityId)> graphs;   // The host's graph animators (Milestone 11); null: none.
	RuntimeLimits limits;                                       // The scripts' budgets; the defaults unless a test sets them.
	bool record = false;                                        // Records what the scripts cost (Milestone 13).
	RecordClock record_clock = nullptr;

	void begin()
	{
		ENGINE_REQUIRE(static_cast<bool>(physics->sync(scene)));
		game = gameplay::Game::create(scene, bus, *physics, fixed_step);
		if (game) game->start();
		ScriptWorld::Setup setup;
		setup.loader = memory_loader(sources);
		setup.names = [](const engine::AssetRef& ref) {
			std::string path = ref.path;
			if (path.ends_with(".lua")) path.resize(path.size() - 4);
			return "/Game/" + path;
		};
		setup.input = input_names;
		setup.graphs = graphs;
		setup.limits = limits;
		setup.record = record;
		setup.record_clock = record_clock;
		scripts = ScriptWorld::create(scene, bus, *physics, game.get(), fixed_step, std::move(setup));
		ENGINE_REQUIRE(scripts != nullptr);
	}

	void tick(const gameplay::InputFrame& input = {})
	{
		if (game) game->set_input(input);
		scripts->set_input(input);
		tick_without_input();
	}

	// A tick with no new frame of input, as when a frame runs two ticks.
	void tick_without_input()
	{
		if (game) game->pre_physics();
		scripts->pre_physics();
		// Characters move after the scripts, as PlaySession::tick runs them (Milestone 10).
		if (game) game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(physics->fixed_update(fixed_step, scene, bus, context)));
		if (game) game->post_physics();
		scripts->post_physics({});
	}

	void ticks(int count)
	{
		for (int i = 0; i < count; ++i) tick();
	}

	std::vector<std::string> lines()
	{
		std::vector<std::string> out;
		for (const auto& line : scripts->runtime().take_output()) out.push_back(line.text);
		return out;
	}

	std::vector<ScriptError> errors() { return scripts->runtime().take_errors(); }

	double number(EntityId id, const char* field)
	{
		const auto value = scripts->runtime().field(id, field);
		return value && std::holds_alternative<double>(*value) ? std::get<double>(*value) : -1e300;
	}

	bool flag(EntityId id, const char* field)
	{
		const auto value = scripts->runtime().field(id, field);
		return value && std::holds_alternative<bool>(*value) && std::get<bool>(*value);
	}

	std::string text(EntityId id, const char* field)
	{
		const auto value = scripts->runtime().field(id, field);
		return value && std::holds_alternative<std::string>(*value) ? std::get<std::string>(*value) : std::string("<none>");
	}

	Vec3 position(EntityId id) { return scene.inspect(id)->transform.position; }
};

} // namespace

ENGINE_TEST(start_runs_once_before_the_first_tick_and_late_tick_after_physics)
{
	World w;
	w.script("Order", R"lua(local S = {}
function S:start() print("start") end
function S:tick(dt) print("tick", dt > 0.016 and dt < 0.017) end
function S:late_tick() print("late") end
return S
)lua");
	w.add("Probe", {}, World::scripted("Order"));
	w.begin();
	w.ticks(2);
	ENGINE_CHECK(w.lines() == (std::vector<std::string>{"start", "tick\ttrue", "late", "tick\ttrue", "late"}));
	ENGINE_CHECK(w.errors().empty());
	// A scene without scripts makes no script world.
	World empty;
	empty.add("Nothing", {});
	ENGINE_CHECK(ScriptWorld::create(empty.scene, empty.bus, *empty.physics, nullptr, fixed_step, {}) == nullptr);
}

// Milestone 12, slice 1a: find() and children() read an index and the scene's own lists instead of a copy of the scene.
// What they answer is as before: the first by ID, without what a script has destroyed in the same tick.
ENGINE_TEST(find_and_children_answer_by_id_without_the_destroyed)
{
	World w;
	w.script("Look", R"lua(local S = {}
local function names(list)
	local text = ""
	for _, e in ipairs(list) do text = text .. e.name .. " " end
	return text
end
function S:tick()
	local a, b = engine.find("Twin"), engine.find("Twin")
	print(engine.ticks(), a and a.position.x, b and b.position.x, engine.find("Nobody"), names(self.entity:children()))
	if a then a:destroy() end
	local after = engine.find("Twin")
	print("after", after and after.position.x, names(self.entity:children()))
end
return S
)lua");
	const auto root = w.add("Root", {}, World::scripted("Look"));
	w.add("Twin", at(1, 0, 0), {}, root);
	w.add("Other", at(5, 0, 0), {}, root);
	w.add("Twin", at(2, 0, 0), {}, root);
	w.begin();
	w.ticks(3);
	const auto lines = w.lines();
	ENGINE_CHECK((lines == std::vector<std::string>{"1\t1.0\t1.0\tnil\tTwin Other Twin ", "after\t2.0\tOther Twin ", "2\t2.0\t2.0\tnil\tOther Twin ", "after\tnil\tOther ",
		"3\tnil\tnil\tnil\tOther ", "after\tnil\tOther "}));
	for (const auto& line : lines) std::printf("%s\n", line.c_str());
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(scripts_move_entities_and_see_their_own_changes_at_once)
{
	World w;
	w.script("Slide", R"lua(local S = { properties = { step = Vec3(1, 0, 0) } }
function S:tick()
	self.entity.position = self.entity.position + self.step
	self.seen = self.entity.position.x
	self.under = self.entity:children()[1].world_position.x
end
return S
)lua");
	w.script("Place", R"lua(local S = {}
function S:start()
	self.entity.world_position = Vec3(5, 4, 3)
	self.local_after = self.entity.position
end
return S
)lua");
	Transform scaled = at(0, 0, 0);
	scaled.scale = {2, 2, 2};
	const auto slider = w.add("Slider", scaled, World::scripted("Slide"));
	const auto child = w.add("Child", at(0, 1, 0), World::scripted("Place"), slider);
	w.begin();
	w.ticks(3);
	ENGINE_CHECK_NEAR(w.position(slider).x, 3.0, 1e-12);
	ENGINE_CHECK_NEAR(w.number(slider, "seen"), 3.0, 1e-12);
	// The child was placed in the world by its start(), before any tick moved the slider; the slider then took it along.
	const auto placed = w.scripts->runtime().field(child, "local_after");
	ENGINE_REQUIRE(placed.has_value());
	const auto local = std::get<Vector3>(*placed);
	ENGINE_CHECK_NEAR(local.x, 2.5, 1e-12); // Under a parent at the origin, scaled by 2.
	ENGINE_CHECK_NEAR(local.y, 2.0, 1e-12);
	ENGINE_CHECK_NEAR(w.number(slider, "under"), 3 + local.x * 2, 1e-9);
	const auto world = w.scene.world_transform(child);
	ENGINE_REQUIRE(world.has_value());
	ENGINE_CHECK_NEAR(world->matrix[12], 3 + local.x * 2, 1e-9);
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(spawned_copies_run_their_scripts_and_destroyed_ones_stop)
{
	World w;
	w.script("Spark", R"lua(local S = {}
function S:start() self.started = true end
function S:tick() self.ticks = (self.ticks or 0) + 1 end
return S
)lua");
	w.script("Spawner", R"lua(local S = {}
function S:tick()
	if engine.ticks() == 1 then self.copy = engine.spawn(engine.find("Spark"), Vec3(1, 2, 3)) end
	if engine.ticks() == 4 then self.copy:destroy() self.gone = not self.copy.valid end
end
return S
)lua");
	const auto original = w.add("Spark", at(0, -40, 0), World::scripted("Spark"));
	const auto spawner = w.add("Spawner", {}, World::scripted("Spawner"));
	w.begin();
	w.tick();
	const auto copy_value = w.scripts->runtime().field(spawner, "copy");
	ENGINE_REQUIRE(copy_value.has_value());
	const EntityId copy = std::get<EntityRef>(*copy_value).id;
	ENGINE_REQUIRE(copy != 0 && copy != original);
	const auto spawned = w.scene.inspect(copy); // By value: the check macros keep references.
	ENGINE_REQUIRE(spawned.has_value());
	ENGINE_CHECK_EQ(spawned->name, std::string("Spark"));
	ENGINE_CHECK(spawned->parent == 0);
	ENGINE_CHECK_NEAR(w.position(copy).y, 2.0, 1e-12);
	ENGINE_CHECK(w.scripts->runtime().has_instance(copy));
	ENGINE_CHECK(!w.flag(copy, "started")); // It starts on the next tick.
	w.tick();
	ENGINE_CHECK(w.flag(copy, "started"));
	ENGINE_CHECK_NEAR(w.number(copy, "ticks"), 1.0, 0);
	w.ticks(2);
	ENGINE_CHECK(!w.scene.inspect(copy));
	ENGINE_CHECK(!w.scripts->runtime().has_instance(copy));
	ENGINE_CHECK(w.flag(spawner, "gone"));
	ENGINE_CHECK(w.scene.inspect(original).has_value());
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(rays_impulses_and_velocities_reach_the_physics)
{
	World w;
	w.script("Probe", R"lua(local S = {}
function S:start()
	local hit = engine.raycast(Vec3(3, 5, 0), Vec3(0, -2, 0), 20)
	self.floor = hit ~= nil and hit.entity.name == "Floor"
	self.distance = hit and hit.distance or -1
	self.nothing = engine.raycast(Vec3(3, 5, 0), Vec3(0, 1, 0), 20) == nil
end
return S
)lua");
	w.script("Kick", R"lua(local S = {}
function S:tick()
	if engine.ticks() == 1 then
		self.dynamic = self.entity.dynamic
		self.entity:apply_impulse(Vec3(0, 4000, 0)) -- A tonne of crate: 4 m/s up.
	end
	if engine.ticks() == 2 then self.rising = self.entity.velocity.y > 0 end
	if engine.ticks() == 3 then self.entity.velocity = Vec3(4, 0, 0) end
end
return S
)lua");
	w.floor();
	w.add("Probe", {}, World::scripted("Probe"));
	Components crate = World::scripted("Kick");
	crate.body = body(BodyKind::Dynamic);
	crate.colliders = {box({0.5, 0.5, 0.5})};
	const auto kicked = w.add("Crate", at(0, 0.5, 0), crate);
	const auto probe = w.scene.snapshot().entities[1].id;
	w.begin();
	w.ticks(10);
	ENGINE_CHECK(w.flag(probe, "floor"));
	ENGINE_CHECK_NEAR(w.number(probe, "distance"), 5.0, 1e-4);
	ENGINE_CHECK(w.flag(probe, "nothing"));
	ENGINE_CHECK(w.flag(kicked, "dynamic"));
	ENGINE_CHECK(w.flag(kicked, "rising"));
	ENGINE_CHECK(w.position(kicked).x > 0.2);
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(triggers_and_hits_reach_both_entities)
{
	World w;
	w.script("Zone", R"lua(local S = {}
function S:on_trigger_enter(other) self.entered = other.name end
return S
)lua");
	w.script("Ball", R"lua(local S = {}
function S:on_trigger_enter(other) self.passed = other.name end
function S:on_hit(other, speed, point, normal) if other.name == "Floor" then self.landed = speed end end
return S
)lua");
	w.floor();
	Components zone = World::scripted("Zone");
	zone.colliders = {box({1, 0.5, 1}, true)};
	const auto sensor = w.add("Zone", at(0, 1.5, 0), zone);
	Components ball = World::scripted("Ball");
	ball.body = body(BodyKind::Dynamic);
	ball.colliders = {box({0.25, 0.25, 0.25})};
	const auto falling = w.add("Ball", at(0, 4, 0), ball);
	w.begin();
	w.ticks(120);
	const auto entered = w.scripts->runtime().field(sensor, "entered");
	ENGINE_REQUIRE(entered.has_value());
	ENGINE_CHECK_EQ(std::get<std::string>(*entered), std::string("Ball"));
	const auto passed = w.scripts->runtime().field(falling, "passed");
	ENGINE_REQUIRE(passed.has_value());
	ENGINE_CHECK_EQ(std::get<std::string>(*passed), std::string("Zone"));
	ENGINE_CHECK(w.number(falling, "landed") > 1.0);
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(game_rules_damage_and_death_reach_scripts)
{
	World w;
	w.script("Watch", R"lua(local S = {}
function S:on_damage(amount, cause) print("hurt", amount, cause) end
function S:on_death() print("dead") end
return S
)lua");
	w.script("Rules", R"lua(local S = {}
function S:tick()
	local t = engine.ticks()
	if t == 1 then
		self.left = engine.game.targets_left()
		engine.find("Target"):damage(30)
		self.time = engine.game.time_left()
		engine.game.add_time(10)
	elseif t == 2 then
		self.health = engine.find("Target").health
		engine.find("Target"):damage(30)
	elseif t == 4 then
		engine.game.add_score(5, "Bonus")
		self.score = engine.game.score()
		self.phase = engine.game.phase()
		engine.game.win()
	elseif t == 5 then
		self.won = engine.game.phase() == "won"
	end
end
return S
)lua");
	w.rules();
	Components target = World::scripted("Watch");
	target.colliders = {box({0.5, 0.5, 0.1})};
	target.behaviors = {{"health", {{"max", 50}}}, {"target", {{"points", 100}}}};
	w.add("Target", at(0, 1.5, -5), target);
	const auto rules = w.add("Referee", {}, World::scripted("Rules"));
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr);
	w.ticks(5);
	ENGINE_CHECK(w.lines() == (std::vector<std::string>{"hurt\t30\tscript", "hurt\t30\tscript", "dead"}));
	ENGINE_CHECK_NEAR(w.number(rules, "left"), 1.0, 0);
	ENGINE_CHECK_NEAR(w.number(rules, "health"), 20.0, 1e-12);
	ENGINE_CHECK_NEAR(w.number(rules, "score"), 105.0, 0);
	ENGINE_CHECK(w.flag(rules, "won"));
	ENGINE_CHECK(w.game->hud().last_event == "Bonus");
	ENGINE_CHECK(w.game->hud().time_limit > 99.9);
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(input_is_read_as_actions)
{
	World w;
	w.script("Button", R"lua(local S = {}
function S:tick()
	if engine.input.pressed("Interact") then self.pressed = (self.pressed or 0) + 1 end
	if engine.input.held("Interact") then self.held = (self.held or 0) + 1 end
	if engine.ticks() == 3 then engine.input.held("Dance") end
end
return S
)lua");
	const auto button = w.add("Button", {}, World::scripted("Button"));
	w.begin();
	gameplay::InputFrame press;
	press.held[static_cast<std::size_t>(gameplay::Action::Interact)] = true;
	press.pressed = press.held;
	w.tick(press);
	gameplay::InputFrame hold;
	hold.held = press.held;
	w.tick(hold);
	w.tick();
	ENGINE_CHECK_NEAR(w.number(button, "pressed"), 1.0, 0);
	ENGINE_CHECK_NEAR(w.number(button, "held"), 2.0, 0);
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "there is no action 'Dance'"));
	ENGINE_CHECK_EQ(errors[0].line, 5);
}

// Milestone 10, slice 6: the game's own action and axis names, down() as held(), and axis().
ENGINE_TEST(input_is_read_by_the_games_names_and_axes)
{
	World w;
	auto names = std::make_shared<gameplay::InputBindings>(gameplay::InputBindings::shooter_defaults());
	names->actions.push_back({"Roll", {{gameplay::InputSource::Key, 'C', 1}}});
	names->axes.push_back({"throttle", {{gameplay::InputSource::Key, 'T', 1}}});
	w.input_names = names;
	w.script("Pilot", R"lua(local S = {}
function S:tick()
	if engine.input.pressed("Roll") then self.rolls = (self.rolls or 0) + 1 end
	if engine.input.down("Roll") then self.down = (self.down or 0) + 1 end
	if engine.input.held("Jump") then self.jumped = true end
	self.throttle = engine.input.axis("throttle")
	self.forward = engine.input.axis("move_y")
end
return S
)lua");
	w.script("Yaw", R"lua(local S = {}
function S:tick()
	if engine.ticks() == 4 then engine.input.axis("yaw") end
end
return S
)lua");
	w.script("Dance", R"lua(local S = {}
function S:tick()
	if engine.ticks() == 4 then engine.input.down("Dance") end
end
return S
)lua");
	const auto pilot = w.add("Pilot", {}, World::scripted("Pilot"));
	w.add("Yaw", {}, World::scripted("Yaw"));
	w.add("Dance", {}, World::scripted("Dance"));
	w.begin();
	gameplay::InputFrame frame;
	frame.names = names;
	frame.named_held.assign(names->actions.size(), false);
	frame.named_pressed.assign(names->actions.size(), false);
	frame.axes.assign(names->axes.size(), 0.0f);
	const auto roll = *names->action_index("Roll");
	frame.named_held[roll] = frame.named_pressed[roll] = true;
	frame.axes[*names->axis_index("throttle")] = 0.75f;
	frame.axes[*names->axis_index("move_y")] = -0.5f;
	frame.move_y = -0.5f; // As InputMap fills it: move_x and move_y are what the move axes said.
	w.tick(frame);
	ENGINE_CHECK_NEAR(w.number(pilot, "throttle"), 0.75, 1e-6);
	ENGINE_CHECK_NEAR(w.number(pilot, "forward"), -0.5, 1e-6);
	frame.named_pressed[roll] = false;
	w.tick(frame);
	// A frame without names (as from a host that has none): known names read as up and 0.
	w.tick();
	ENGINE_CHECK_NEAR(w.number(pilot, "rolls"), 1.0, 0);
	ENGINE_CHECK_NEAR(w.number(pilot, "down"), 2.0, 0);
	ENGINE_CHECK_NEAR(w.number(pilot, "throttle"), 0.0, 0);
	ENGINE_CHECK(!w.flag(pilot, "jumped"));
	w.tick();
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 2);
	const bool yaw_first = contains(errors[0].message, "yaw");
	const auto& yaw = errors[yaw_first ? 0 : 1];
	const auto& dance = errors[yaw_first ? 1 : 0];
	ENGINE_CHECK(contains(yaw.message, "there is no axis 'yaw'") && contains(yaw.message, "'throttle'"));
	ENGINE_CHECK_EQ(yaw.line, 3);
	ENGINE_CHECK(contains(dance.message, "there is no action 'Dance'") && contains(dance.message, "'Roll'"));
}

// Review fix: a mouse axis is movement, read by one tick only. Frames that ran no tick add theirs up; a tick that had
// no new frame sees none. So the same mouse movement turns a script's camera by the same amount at any frame rate.
ENGINE_TEST(mouse_movement_on_an_axis_is_read_once_whatever_the_frame_rate)
{
	World w;
	auto names = std::make_shared<gameplay::InputBindings>(gameplay::InputBindings::shooter_defaults());
	w.input_names = names;
	w.script("Camera", R"lua(local S = {}
function S:tick() self.turned = (self.turned or 0) + engine.input.axis("look_x") end
return S
)lua");
	const auto camera = w.add("Camera", {}, World::scripted("Camera"));
	w.begin();
	gameplay::InputMap map(*names);
	// A fast machine: three frames of 10 units before one tick.
	for (int i = 0; i < 3; ++i) {
		map.move_mouse(10, 0);
		w.scripts->set_input(map.take(1.0 / 180));
	}
	w.tick_without_input();
	ENGINE_CHECK_NEAR(w.number(camera, "turned"), 30.0, 1e-6);
	// A slow one: a frame of 30 units, then two ticks. The second sees no movement.
	map.move_mouse(30, 0);
	w.scripts->set_input(map.take(1.0 / 30));
	w.tick_without_input();
	w.tick_without_input();
	ENGINE_CHECK_NEAR(w.number(camera, "turned"), 60.0, 1e-6);
}

ENGINE_TEST(a_gone_entity_and_a_missing_game_are_errors_at_their_line)
{
	World w;
	w.script("Hunter", R"lua(local S = { properties = { prey = Entity() } }
function S:tick()
	if engine.ticks() == 1 then self.prey:destroy() end
	if engine.ticks() == 2 then local p = self.prey.position end
end
return S
)lua");
	w.script("Scorer", R"lua(local S = {}
function S:start()
	self.active = engine.game.active()
	engine.game.add_score(1)
end
return S
)lua");
	const auto prey = w.add("Prey", {});
	w.add("Hunter", {}, World::scripted("Hunter", {{"prey", EntityLink{prey}}}));
	w.add("Scorer", {}, World::scripted("Scorer"));
	w.begin();
	ENGINE_CHECK(w.game == nullptr);
	w.ticks(3);
	auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 2);
	ENGINE_CHECK(contains(errors[0].message, "runs no game"));
	ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Scorer"));
	ENGINE_CHECK_EQ(errors[0].line, 4);
	ENGINE_CHECK(contains(errors[1].message, "entity " + std::to_string(prey) + " no longer exists"));
	ENGINE_CHECK_EQ(errors[1].line, 4);
}

// Milestone 7, slice 5 (D7): engine.game.load_scene asks the host to go on in another scene; the last ask of a tick
// wins, a scene without a game may ask, and a name that is not a scene's is an error at its line.
ENGINE_TEST(load_scene_asks_for_a_scene_and_refuses_what_is_not_one)
{
	World w;
	w.script("Door", R"lua(local S = {}
function S:tick()
	if engine.ticks() == 2 then engine.game.load_scene("levels/two.scene") end
	if engine.ticks() == 3 then
		engine.game.load_scene("levels/two.scene")
		engine.game.load_scene("levels/three.scene")
	end
end
return S
)lua");
	w.script("Wrong", R"lua(local S = { properties = { scene = "" } }
function S:tick()
	if engine.ticks() == 1 then engine.game.load_scene(self.scene) end
end
return S
)lua");
	w.add("Door", {}, World::scripted("Door"));
	// An error stops the instance that made it, so each wrong name has an entity of its own.
	for (const char* wrong : {"../outside.scene", "levels\\two.scene", "levels/two.txt", "C:/levels/two.scene"})
		w.add("Wrong", {}, World::scripted("Wrong", {{"scene", std::string(wrong)}}));
	w.begin(); // No game: a scene without one may load another too.
	ENGINE_CHECK(w.game == nullptr);
	w.tick();
	ENGINE_CHECK(!w.scripts->take_scene_request().has_value());
	w.tick();
	ENGINE_CHECK(w.scripts->take_scene_request() == std::optional<std::string>("levels/two.scene"));
	ENGINE_CHECK(!w.scripts->take_scene_request().has_value()); // Taken once.
	w.tick();
	ENGINE_CHECK(w.scripts->take_scene_request() == std::optional<std::string>("levels/three.scene"));
	w.ticks(2);
	ENGINE_CHECK(!w.scripts->take_scene_request().has_value());
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 4);
	for (const auto& error : errors) {
		ENGINE_CHECK_EQ(error.script, std::string("/Game/Scripts/Wrong"));
		ENGINE_CHECK_EQ(error.line, 3);
		ENGINE_CHECK(contains(error.message, "load_scene takes a scene of the project"));
	}
}

ENGINE_TEST(a_run_with_scripts_repeats_tick_for_tick)
{
	const auto run = [] {
		World w;
		w.script("Jitter", R"lua(local S = {}
function S:tick()
	if engine.ticks() % 10 == 1 then
		local push = Vec3(math.random() - 0.5, math.random() * 2, math.random() - 0.5) * 20
		self.entity:apply_impulse(push)
	end
	local t = {}
	for i = 1, 20 do t["k" .. i] = i end
	local order = {}
	for k in pairs(t) do order[#order + 1] = k end
	self.order = table.concat(order, ",")
end
return S
)lua");
		w.floor();
		for (int i = 0; i < 6; ++i) {
			Components c = World::scripted("Jitter");
			c.body = body(BodyKind::Dynamic);
			c.colliders = {box({0.3, 0.3, 0.3})};
			w.add("Crate", at(i * 0.8 - 2, 0.3 + i * 0.7, 0), c);
		}
		w.begin();
		w.ticks(150);
		ENGINE_CHECK(w.errors().empty());
		return w.scene.snapshot();
	};
	const auto first = run();
	const auto second = run();
	ENGINE_CHECK(first == second);
}

ENGINE_TEST(scripts_spawn_and_strike_the_horde)
{
	World w;
	w.script("Director", R"lua(local S = {}
function S:tick()
	local t = engine.ticks()
	if t == 1 then
		self.active = engine.horde.active()
		self.spawned = engine.horde.spawn(engine.find("Spawner"), 4)
		self.count = engine.horde.count()
	elseif t == 2 then
		self.killed = engine.horde.damage(Vec3(0, 0, -10), 3, 1000)
		self.kills = engine.horde.kills()
		self.after = engine.horde.count()
		engine.horde.set_spawning(engine.find("Spawner"), false)
	elseif t == 3 then
		engine.horde.spawn(engine.find("Referee"), 1)
	end
end
return S
)lua");
	w.rules();
	Components spawner;
	spawner.behaviors = {{"horde_spawner", {{"rate", 0}, {"scatter", 0.5}, {"points", 5}}}};
	w.add("Spawner", at(0, 0, -10), spawner);
	const auto director = w.add("Referee", {}, World::scripted("Director"));
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr && w.game->horde() != nullptr);
	w.ticks(3);
	ENGINE_CHECK(w.flag(director, "active"));
	ENGINE_CHECK_NEAR(w.number(director, "spawned"), 4.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "count"), 4.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "killed"), 4.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "kills"), 4.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "after"), 0.0, 0);
	ENGINE_CHECK_EQ(w.game->hud().score, 20);
	// The referee is no spawner: an error at its line.
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "not a horde spawner"));
	ENGINE_CHECK_EQ(errors[0].line, 14);
}

ENGINE_TEST(scripts_walk_and_jump_a_character)
{
	World w;
	w.script("Pilot", R"lua(local S = {}
function S:tick()
	local hero = engine.find("Hero")
	local t = engine.ticks()
	if t <= 60 then
		engine.character.move(hero, 2, 0)
	elseif t == 61 then
		self.grounded = engine.character.grounded(hero)
		self.speed = engine.character.velocity(hero).x
		engine.character.jump(hero); self.endless = engine.game.time_left() == math.huge
	elseif t == 63 then
		self.rising = engine.character.velocity(hero).y > 0
		self.airborne = not engine.character.grounded(hero)
	elseif t == 64 then
		engine.character.move(engine.find("Pilot"), 1, 0)
	end
end
return S
)lua");
	w.floor();
	Components hero;
	hero.body = body(BodyKind::Kinematic);
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.3;
	capsule.half_height = 0.6;
	capsule.center = {0, 0.9, 0};
	hero.colliders = {capsule};
	hero.behaviors = {{"character_mover", {{"input", 0}}}};
	const auto id = w.add("Hero", at(0, 0, 0), hero);
	const auto pilot = w.add("Pilot", {}, World::scripted("Pilot"));
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr && w.game->is_character(id));
	w.ticks(64);
	ENGINE_CHECK(w.flag(pilot, "grounded"));
	ENGINE_CHECK_NEAR(w.number(pilot, "speed"), 2.0, 1e-3);
	ENGINE_CHECK(w.flag(pilot, "rising"));
	ENGINE_CHECK(w.flag(pilot, "airborne"));
	// A game of characters alone has no time limit.
	ENGINE_CHECK(w.flag(pilot, "endless"));
	// A move in a tick acts in that tick: 60 ticks at up to 2 m/s, less the start.
	const double x = w.position(id).x;
	ENGINE_CHECK(x > 1.8 && x < 2.05);
	// The pilot is no character: an error at its line.
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "is no character"));
	ENGINE_CHECK_EQ(errors[0].line, 15);
}

ENGINE_TEST(play_loops_by_default_and_plays_once_when_asked)
{
	World w;
	w.script("Dancer", R"lua(local S = {}
function S:tick()
	self.entity:play("Idle")
	self.entity:play("Walk", 0.5)
	self.entity:play("Jump", nil, false)
	self.entity:play("Roll", 0.1, false)
	self.entity:play("Run", nil, true)
end
return S
)lua");
	const auto dancer = w.add("Dancer", {}, World::scripted("Dancer"));
	w.begin();
	w.ticks(1);
	ENGINE_CHECK(w.errors().empty());
	const std::vector<ClipRequest> clips = w.scripts->clip_requests();
	ENGINE_REQUIRE(clips.size() == 5);
	const std::vector<std::string> names{clips[0].clip, clips[1].clip, clips[2].clip, clips[3].clip, clips[4].clip};
	ENGINE_CHECK((names == std::vector<std::string>{"Idle", "Walk", "Jump", "Roll", "Run"}));
	for (const auto& clip : clips) ENGINE_CHECK_EQ(clip.entity, dancer);
	// No loop argument: the clip loops, with the 0.2 s blend.
	ENGINE_CHECK(clips[0].loop);
	ENGINE_CHECK_NEAR(clips[0].blend_seconds, 0.2, 0);
	ENGINE_CHECK(clips[1].loop);
	ENGINE_CHECK_NEAR(clips[1].blend_seconds, 0.5, 0);
	// loop false with a nil blend: played once, still with the default blend.
	ENGINE_CHECK(!clips[2].loop);
	ENGINE_CHECK_NEAR(clips[2].blend_seconds, 0.2, 0);
	ENGINE_CHECK(!clips[3].loop);
	ENGINE_CHECK_NEAR(clips[3].blend_seconds, 0.1, 0);
	ENGINE_CHECK(clips[4].loop);
}

// Milestone 11, slice 3b: Entity:set_param, trigger, param and anim_state. Writes are queued for the host in the order
// made and read back at once; before the animator runs its graph they wait unchecked and reads are nil; once it runs,
// a name the graph lacks or a value of the wrong type is an error at its line, as is an entity with no graph.
ENGINE_TEST(graph_parameters_and_triggers_are_queued_for_the_host_and_read_back_at_once)
{
	World w;
	w.script("Rider", R"lua(local S = { properties = { early = "?", speed = -1, roll = false, grounded = true, state = "?", errors = "" } }
local function try(f)
	local ok, message = pcall(f)
	return ok and "ok" or message
end
function S:tick()
	local e = self.entity
	if engine.ticks() == 1 then
		e:set_param("speed", 1)
		self.early = tostring(e:param("speed")) .. " " .. tostring(e:anim_state())
		return
	end
	e:set_param("speed", 3)
	e:trigger("roll")
	e:set_param("grounded", false)
	self.speed = e:param("speed")
	self.roll = e:param("roll")
	self.grounded = e:param("grounded")
	self.state = e:anim_state()
	local found = {}
	found[#found + 1] = try(function() e:set_param("nope", 1) end)
	found[#found + 1] = try(function() e:set_param("speed", true) end)
	found[#found + 1] = try(function() e:trigger("speed") end)
	found[#found + 1] = try(function() e:set_param("speed", "fast") end)
	found[#found + 1] = try(function() e:set_param("speed", 0 / 0) end)
	found[#found + 1] = try(function() return e:param("nope") end)
	found[#found + 1] = try(function() engine.find("Plain"):trigger("roll") end)
	found[#found + 1] = try(function() return engine.find("Bare"):anim_state() end)
	self.errors = table.concat(found, "\n")
	e:set_param("missing", 1)
end
return S
)lua");
	Components rider = World::scripted("Rider");
	AnimatorComponent animator;
	animator.graph = engine::AssetRef{0x1234, "anim/rider.animgraph"};
	rider.animator = animator;
	const auto id = w.add("Rider", {}, rider);
	Components plain;
	plain.animator = AnimatorComponent{};
	w.add("Plain", {}, plain);
	w.add("Bare", {});
	bool running = false;
	w.graphs = [&](EntityId entity) -> std::optional<GraphView> {
		if (!running || entity != id) return std::nullopt;
		return GraphView{"idle", {{"speed", GraphParamKind::Number, 0.5}, {"grounded", GraphParamKind::Bool, 1}, {"roll", GraphParamKind::Trigger, 0}}};
	};
	w.begin();
	w.ticks(1);
	ENGINE_CHECK(w.errors().empty());
	// Not running yet: nil reads, and the write waits for the host unchecked.
	ENGINE_CHECK_EQ(w.text(id, "early"), std::string("nil nil"));
	auto requests = w.scripts->take_graph_requests();
	ENGINE_REQUIRE(requests.size() == 1);
	ENGINE_CHECK(requests[0].entity == id && requests[0].name == "speed" && requests[0].kind == GraphParamKind::Number && requests[0].value == 1.0);
	ENGINE_CHECK(w.scripts->take_graph_requests().empty());
	running = true;
	w.ticks(1);
	// Not caught: an error at its line.
	const auto uncaught = w.errors();
	ENGINE_REQUIRE(uncaught.size() == 1);
	ENGINE_CHECK(contains(uncaught[0].message, "has no parameter 'missing'"));
	ENGINE_CHECK_EQ(uncaught[0].line, 30);
	ENGINE_CHECK_NEAR(w.number(id, "speed"), 3.0, 0);
	ENGINE_CHECK(w.flag(id, "roll"));
	ENGINE_CHECK(!w.flag(id, "grounded"));
	ENGINE_CHECK_EQ(w.text(id, "state"), std::string("idle"));
	requests = w.scripts->take_graph_requests();
	ENGINE_REQUIRE(requests.size() == 3);
	ENGINE_CHECK(requests[0].name == "speed" && requests[0].value == 3.0);
	ENGINE_CHECK(requests[1].name == "roll" && requests[1].kind == GraphParamKind::Trigger);
	ENGINE_CHECK(requests[2].name == "grounded" && requests[2].kind == GraphParamKind::Bool && requests[2].value == 0.0);
	const auto errors = w.scripts->runtime().field(id, "errors");
	ENGINE_REQUIRE(errors.has_value() && std::holds_alternative<std::string>(*errors));
	const auto& text = std::get<std::string>(*errors);
	std::vector<std::string> found;
	for (std::size_t at = 0; at <= text.size();) {
		const auto end = std::min(text.find('\n', at), text.size());
		found.push_back(text.substr(at, end - at));
		at = end + 1;
	}
	ENGINE_REQUIRE(found.size() == 8);
	ENGINE_CHECK(contains(found[0], "has no parameter 'nope': speed, grounded, roll"));
	ENGINE_CHECK(contains(found[1], "parameter 'speed' is a number, not a bool"));
	ENGINE_CHECK(contains(found[2], "parameter 'speed' is a number, not a trigger"));
	ENGINE_CHECK(contains(found[3], "set_param takes a number or a boolean"));
	ENGINE_CHECK(contains(found[4], "needs a finite number"));
	ENGINE_CHECK(contains(found[5], "has no parameter 'nope'"));
	ENGINE_CHECK(contains(found[6], "Plain's Animator has no animation graph"));
	ENGINE_CHECK(contains(found[7], "Bare has no Animator"));
}

// Milestone 11, slice 8: engine.camera turns, zooms, swaps and retargets the third-person camera, in degrees.
namespace {

// A floor, a character walked by the move keys, its third-person camera (primary, at 0 3 5) and a crate at x = 5.
struct CameraWorld : World {
	EntityId hero = 0, camera = 0, crate = 0;

	// The orbit camera is the primary one unless `primary` is false; then a fixed camera, added first, is.
	void level(bool primary = true)
	{
		floor();
		if (!primary) {
			Components fixed;
			fixed.camera = CameraComponent{};
			fixed.camera->primary = true;
			add("Fixed", at(0, 10, 10), fixed);
		}
		Components c;
		c.body = body(BodyKind::Kinematic);
		ColliderComponent capsule;
		capsule.shape = ColliderShape::Capsule;
		capsule.radius = 0.3;
		capsule.half_height = 0.6;
		capsule.center = {0, 0.9, 0};
		c.colliders = {capsule};
		c.behaviors = {{"character_mover", {}}};
		hero = add("Hero", at(0, 0, 0), c);
		Components view;
		view.camera = CameraComponent{};
		view.camera->primary = primary;
		view.behaviors = {{"third_person_camera", {}}};
		camera = add("Camera", at(0, 3, 5), view);
		Components solid;
		solid.colliders = {box({0.5, 0.5, 0.5})};
		crate = add("Crate", at(5, 0.5, 0), solid);
	}
};

gameplay::InputFrame walking()
{
	gameplay::InputFrame input;
	input.held[static_cast<std::size_t>(gameplay::Action::MoveForward)] = true;
	return input;
}

} // namespace

ENGINE_TEST(scripts_turn_zoom_swap_and_retarget_the_third_person_camera)
{
	CameraWorld w;
	w.script("Director", R"lua(local S = {}
function S:tick()
	local cam, t = engine.camera, engine.ticks()
	if t == 1 then
		self.active = cam.active()
		self.is_camera = cam.entity() == engine.find("Camera")
		self.follows_hero = cam.target() == engine.find("Hero")
		self.before = cam.position() == Vec3(0, 3, 5)
		cam.set_angles(90, 10)
		self.yaw, self.pitch = cam.yaw(), cam.pitch()
		local f = cam.forward()
		self.fx, self.fy, self.fz = f.x, f.y, f.z
		cam.turn(-30, 100)
		self.turned, self.top = cam.yaw(), cam.pitch()
		cam.set_angles(400, -100)
		self.wrapped, self.bottom = cam.yaw(), cam.pitch()
		self.side = cam.side()
		cam.switch_shoulder()
		self.swapped = cam.side()
		self.distance = cam.distance()
		cam.set_distance(2.5)
		self.zoomed = cam.distance()
		cam.set_angles(90, 0)
	elseif t == 2 then
		self.placed = cam.position() == cam.entity().world_position
	elseif t == 40 then
		cam.set_target(engine.find("Crate"))
		self.crate = cam.target() == engine.find("Crate")
	elseif t == 41 then
		local _, message = pcall(cam.set_target, cam.entity())
		self.itself = message
		_, message = pcall(cam.set_distance, -1)
		self.negative = message
		_, message = pcall(cam.turn, 0 / 0, 0)
		self.nan = message
		cam.set_target(cam.entity())
	end
end
return S
)lua");
	w.level();
	const auto director = w.add("Director", {}, World::scripted("Director"));
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr && w.game->third_person_camera() != nullptr);
	w.tick(walking());
	ENGINE_CHECK(w.flag(director, "active"));
	ENGINE_CHECK(w.flag(director, "is_camera"));
	ENGINE_CHECK(w.flag(director, "follows_hero"));
	ENGINE_CHECK(w.flag(director, "before"));
	// Degrees in and out; the forward of a yaw of 90 is -X.
	ENGINE_CHECK_NEAR(w.number(director, "yaw"), 90.0, 1e-9);
	ENGINE_CHECK_NEAR(w.number(director, "pitch"), 10.0, 1e-9);
	ENGINE_CHECK_NEAR(w.number(director, "fx"), -1.0, 1e-12);
	ENGINE_CHECK_NEAR(w.number(director, "fy"), 0.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "fz"), 0.0, 1e-12);
	// Turned by degrees, the pitch held at its limits (70 up, -60 down by default), the yaw wrapped.
	ENGINE_CHECK_NEAR(w.number(director, "turned"), 60.0, 1e-9);
	ENGINE_CHECK_NEAR(w.number(director, "top"), 70.0, 1e-9);
	ENGINE_CHECK_NEAR(w.number(director, "wrapped"), 40.0, 1e-9);
	ENGINE_CHECK_NEAR(w.number(director, "bottom"), -60.0, 1e-9);
	// Shoulders and distance.
	ENGINE_CHECK_NEAR(w.number(director, "side"), 1.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "swapped"), -1.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "distance"), 4.0, 0);
	ENGINE_CHECK_NEAR(w.number(director, "zoomed"), 2.5, 0);
	const auto& view = w.game->third_person_camera()->state();
	ENGINE_CHECK_NEAR(view.yaw, std::numbers::pi / 2, 1e-12);
	ENGINE_CHECK_NEAR(view.side, -1.0, 0);
	// The shorter arm in the same tick's camera.
	ENGINE_CHECK_NEAR(view.arm, 2.5, 1e-9);
	// The character walked the way the script turned the camera, in that tick and after.
	for (int i = 1; i < 30; ++i) w.tick(walking());
	ENGINE_CHECK(w.flag(director, "placed"));
	const Vec3 hero = w.position(w.hero);
	ENGINE_CHECK(hero.x < -1.5);
	ENGINE_CHECK_NEAR(hero.z, 0.0, 1e-3);
	// Another target, followed from the next tick.
	w.ticks(10);
	ENGINE_CHECK(w.flag(director, "crate"));
	ENGINE_CHECK_EQ(w.game->third_person_target(), w.crate);
	w.ticks(160);
	const Vec3 pivot = w.game->third_person_camera()->state().pivot;
	ENGINE_CHECK_NEAR(pivot.x, 5.0, 1e-6);
	ENGINE_CHECK_NEAR(pivot.z, 0.0, 1e-6);
	// Bad calls are errors, at their line.
	ENGINE_CHECK(contains(w.text(director, "itself"), "cannot follow itself"));
	ENGINE_CHECK(contains(w.text(director, "negative"), "distance"));
	ENGINE_CHECK(contains(w.text(director, "nan"), "finite"));
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "cannot follow itself"));
	ENGINE_CHECK_EQ(errors[0].line, 36);
	ENGINE_CHECK_EQ(w.game->third_person_target(), w.crate);
}

ENGINE_TEST(camera_calls_without_a_third_person_camera_are_errors_at_their_line)
{
	const char* script = R"lua(local S = {}
function S:tick()
	self.active = engine.camera.active()
	self.yaw = engine.camera.yaw()
end
return S
)lua";
	// No game at all, and a game whose camera has nothing to follow.
	for (const bool with_game : {false, true}) {
		World w;
		w.script("Director", script);
		w.floor();
		if (with_game) {
			w.rules();
			Components view;
			view.camera = CameraComponent{};
			view.camera->primary = true;
			view.behaviors = {{"third_person_camera", {}}};
			w.add("Camera", at(0, 3, 5), view);
		}
		const auto director = w.add("Director", {}, World::scripted("Director"));
		w.begin();
		const bool has_game = w.game != nullptr;
		ENGINE_CHECK_EQ(has_game, with_game);
		w.tick();
		ENGINE_CHECK(w.scripts->runtime().field(director, "active").has_value());
		ENGINE_CHECK(!w.flag(director, "active"));
		const auto errors = w.errors();
		ENGINE_REQUIRE(errors.size() == 1);
		ENGINE_CHECK(contains(errors[0].message, "no third-person camera"));
		ENGINE_CHECK_EQ(errors[0].line, 4);
	}
}

ENGINE_TEST(a_scripted_camera_repeats_tick_for_tick)
{
	const auto run = [] {
		CameraWorld w;
		w.script("Director", R"lua(local S = {}
function S:tick()
	local t = engine.ticks()
	engine.camera.turn(3 * math.sin(t * 0.05), 2 * math.cos(t * 0.07))
	if t % 60 == 0 then engine.camera.switch_shoulder() end
	if t % 45 == 0 then engine.camera.set_distance(2 + (t % 4)) end
	if t == 120 then engine.camera.set_target(engine.find("Crate")) end
	if t == 200 then engine.camera.set_target(engine.find("Hero")) end
	self.yaw = engine.camera.yaw()
end
return S
)lua");
		w.level();
		w.add("Director", {}, World::scripted("Director"));
		w.begin();
		std::vector<Vec3> placed;
		for (int t = 0; t < 300; ++t) {
			w.tick(t % 100 < 70 ? walking() : gameplay::InputFrame{});
			placed.push_back(w.position(w.camera));
			placed.push_back(w.position(w.hero));
		}
		ENGINE_CHECK(w.errors().empty());
		return placed;
	};
	const auto first = run();
	const auto second = run();
	ENGINE_REQUIRE(first.size() == second.size());
	for (std::size_t i = 0; i < first.size(); ++i) ENGINE_REQUIRE(first[i] == second[i]);
	// It moved: the script turned it.
	ENGINE_CHECK(!(first[0] == first[first.size() - 2]));
}

ENGINE_TEST(camera_distances_targets_gone_and_entities_under_the_camera_are_checked)
{
	CameraWorld w;
	w.script("Director", R"lua(local S = {}
function S:tick()
	local cam, t = engine.camera, engine.ticks()
	if t == 1 then
		local _, message = pcall(cam.set_distance, 1e20)
		self.huge = message
		cam.set_distance(1000)
		self.longest = cam.distance()
		cam.set_distance(4)
		_, message = pcall(cam.set_target, engine.find("Lamp"))
		self.under = message
		local crate = engine.find("Crate")
		cam.set_target(crate)
		crate:destroy()
		self.gone_now = cam.target() == nil
		_, message = pcall(cam.set_target, crate)
		self.destroyed = message
	elseif t == 2 then
		self.gone = cam.target() == nil
		self.still = cam.active() and cam.entity() == engine.find("Camera")
	end
end
return S
)lua");
	w.level();
	w.add("Lamp", at(0, 0, -1), {}, w.camera);
	const auto director = w.add("Director", {}, World::scripted("Director"));
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr && w.game->third_person_camera() != nullptr);
	w.tick();
	// At most 1000 m: a longer cast would pass through walls.
	ENGINE_CHECK(contains(w.text(director, "huge"), "from 0 to 1000"));
	ENGINE_CHECK_NEAR(w.number(director, "longest"), 1000.0, 0);
	ENGINE_CHECK(contains(w.text(director, "under"), "cannot follow itself or anything under it"));
	// A target that is gone reads as nil, and cannot be followed again.
	ENGINE_CHECK(w.flag(director, "gone_now"));
	ENGINE_CHECK(contains(w.text(director, "destroyed"), "no longer exists"));
	const Vec3 before = w.position(w.camera);
	w.tick();
	ENGINE_CHECK(w.flag(director, "gone"));
	ENGINE_CHECK(w.flag(director, "still"));
	const Vec3 after = w.position(w.camera);
	ENGINE_CHECK(before == after);
	ENGINE_CHECK(w.errors().empty());
}

ENGINE_TEST(scripts_turn_a_third_person_camera_that_is_not_the_primary_one)
{
	CameraWorld w;
	w.script("Director", R"lua(local S = {}
function S:tick()
	if engine.ticks() == 1 then
		engine.camera.turn(90, 0)
		self.yaw = engine.camera.yaw()
	end
end
return S
)lua");
	w.level(false);
	const auto director = w.add("Director", {}, World::scripted("Director"));
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr && w.game->third_person_camera() != nullptr);
	w.tick();
	ENGINE_CHECK_NEAR(w.number(director, "yaw"), 90.0, 1e-9);
	ENGINE_CHECK_NEAR(w.game->third_person_camera()->state().yaw, std::numbers::pi / 2, 1e-12);
	// A yaw of 90 looks down -X, so the camera sits off +X of the hero: it follows, though the view is the fixed camera.
	const Vec3 placed = w.position(w.camera);
	ENGINE_CHECK(placed.x > 2);
	ENGINE_CHECK(std::abs(placed.z) < 1);
	ENGINE_CHECK(w.errors().empty());
}

// Fix F2: a tick's calls share one budget (RuntimeLimits::instructions_per_tick). The call that goes over is stopped
// and names its instance; a start the spent budget would skip waits for the next tick instead, and every tick has a
// budget of its own.
ENGINE_TEST(a_tick_over_its_budget_stops_one_call_and_start_waits_for_the_next_tick)
{
	World w;
	w.script("Heavy", R"lua(local S = {}
function S:start()
	local s = 0
	for i = 1, 450000 do s = s + i end
end
return S
)lua");
	w.script("Light", R"lua(local S = {}
function S:start() print("start") end
function S:tick() print("tick") end
return S
)lua");
	w.limits = RuntimeLimits{std::size_t{64} << 20, 1'000'000, 1'500'000};
	const EntityId first = w.add("Heavy 1", {}, World::scripted("Heavy"));
	const EntityId second = w.add("Heavy 2", {}, World::scripted("Heavy"));
	const EntityId light = w.add("Light", {}, World::scripted("Light"));
	w.begin();
	w.tick();
	ENGINE_CHECK(w.lines().empty());
	const auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK_EQ(errors[0].entity, second);
	ENGINE_CHECK_EQ(errors[0].callback, std::string("start"));
	ENGINE_CHECK(errors[0].message.find("instructions in this tick") != std::string::npos);
	ENGINE_CHECK(w.scripts->runtime().enabled(first));
	ENGINE_CHECK(w.scripts->runtime().enabled(second)); // It only crossed the line (review of fix F2).
	ENGINE_CHECK(w.scripts->runtime().enabled(light));
	w.ticks(2);
	ENGINE_CHECK(w.lines() == (std::vector<std::string>{"start", "tick", "tick"}));
	ENGINE_CHECK(w.errors().empty());
}

// Events a tick over its budget could not deliver (on_damage, on_death...) wait for the next tick, as start does,
// rather than being lost (review of fix F2): the score a kill awards in on_death still comes.
ENGINE_TEST(events_after_a_tick_over_its_budget_come_the_next_tick)
{
	World w;
	w.script("Watch", R"lua(local S = {}
function S:on_damage(amount, cause) print("hurt", amount, cause) end
function S:on_death() print("dead") end
return S
)lua");
	w.script("Referee", R"lua(local S = {}
function S:tick()
	local t = engine.ticks()
	if t == 1 or t == 2 then engine.find("Target"):damage(30) end
end
return S
)lua");
	w.script("Hog", R"lua(local S = {}
function S:tick()
	if engine.ticks() > 2 then return end
	local s = 0
	for i = 1, 450000 do s = s + i end
end
return S
)lua");
	w.limits = RuntimeLimits{std::size_t{64} << 20, 1'000'000, 1'500'000};
	w.rules();
	w.add("Referee", {}, World::scripted("Referee"));
	const EntityId first = w.add("Hog 1", {}, World::scripted("Hog"));
	const EntityId second = w.add("Hog 2", {}, World::scripted("Hog"));
	Components target = World::scripted("Watch");
	target.colliders = {box({0.5, 0.5, 0.1})};
	target.behaviors = {{"health", {{"max", 50}}}, {"target", {{"points", 100}}}};
	w.add("Target", at(0, 1.5, -5), target);
	w.begin();
	ENGINE_REQUIRE(w.game != nullptr);
	w.tick();
	ENGINE_CHECK(w.lines().empty()); // Hog 2 spent the tick before on_damage.
	auto errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK_EQ(errors[0].entity, second);
	w.tick();
	ENGINE_CHECK(w.lines() == (std::vector<std::string>{"hurt\t30\tscript"}));
	errors = w.errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK_EQ(errors[0].entity, first); // Hog 2, stopped last tick, went first this one.
	ENGINE_CHECK(w.scripts->runtime().enabled(first));
	ENGINE_CHECK(w.scripts->runtime().enabled(second));
	w.tick();
	ENGINE_CHECK(w.lines() == (std::vector<std::string>{"hurt\t30\tscript", "dead"}));
	ENGINE_CHECK(w.errors().empty());
	w.tick();
	ENGINE_CHECK(w.lines().empty());
	ENGINE_CHECK(w.scripts->take_issues().empty());
}

// ---- What scripts cost (Milestone 13, slice 1a) ----

namespace {

std::chrono::nanoseconds test_time{0};
std::chrono::nanoseconds test_clock() { return test_time += std::chrono::microseconds(1); }

// Spawns that load a script in the middle of a tick, moves, removals, events, errors, library work and ticks over their
// budget.
void add_lively_scripts(World& w)
{
	w.script("Spark", R"lua(for i = 1, 1000 do end
local S = {}
function S:start() self.age = 0 self.entity.position = self.entity.position + Vec3(0, 1, 0) end
function S:tick(dt) self.age = self.age + 1 if self.age > 5 and not self.entity.parent then self.entity:destroy() end end
function S:on_stop() self.entity.position = Vec3(0, 0, 0) print("stopped") end
return S
)lua");
	w.script("Spawner", R"lua(local S = {}
function S:tick(dt)
	self.entity.position = Vec3(engine.ticks() * 0.1, 0, 0)
	if engine.ticks() % 3 == 0 then engine.spawn(engine.find("Prefab"):children()[1], Vec3(engine.ticks(), 2, 3)) end
end
function S:late_tick() self.text = string.rep("ab", 100 + math.random(50)) end
return S
)lua");
	w.script("Hog", R"lua(local S = {}
function S:tick() if engine.ticks() % 7 == 0 then local s = 0 for i = 1, 300000 do s = s + i end end end
function S:late_tick() if engine.ticks() == 9 then error("late") end end
return S
)lua");
	w.limits = RuntimeLimits{std::size_t{64} << 20, 1'000'000, 700'000};
}

} // namespace

// A spawn's script only loads where it is spawned, so what the recorder sees there is a load inside a call.
ENGINE_TEST(every_piece_of_a_tick_is_counted_once)
{
	using namespace std::chrono_literals;
	World w;
	w.script("Spark", "for i = 1, 1000 do end\nlocal S = {}\nfunction S:tick() end\nfunction S:on_stop() self.entity.position = Vec3(0, 0, 0) end\nreturn S\n");
	w.script("Spawner", R"lua(local S = {}
function S:tick()
	self.entity.position = Vec3(engine.ticks(), 0, 0)
	if engine.ticks() == 2 then engine.spawn(self.entity:children()[1], Vec3(0, 0, 0)) end
end
return S
)lua");
	const EntityId spawner = w.add("Spawner", {}, World::scripted("Spawner"));
	const EntityId spark = w.add("Child", {}, {}, spawner);
	w.record = true;
	w.record_clock = &test_clock;
	w.begin();
	// The child's script comes with the scene but is not run yet: a copy of it is the first to load it.
	const auto scripted = World::scripted("Spark");
	ENGINE_REQUIRE(static_cast<bool>(w.bus.execute(w.context, w.bus.revision(), commands::Command(commands::SetScript{spark, scripted.script}))));
	w.ticks(3);
	const auto costs = w.scripts->runtime().costs(3);
	ENGINE_REQUIRE(w.errors().empty());
	ENGINE_CHECK_EQ(costs.ticks, std::uint64_t{3});
	ENGINE_REQUIRE(costs.scripts.size() == 2);
	const ScriptProfile spawning = costs.scripts[0], sparking = costs.scripts[1];
	ENGINE_CHECK_EQ(sparking.script, std::string("/Game/Scripts/Spark"));
	ENGINE_CHECK_EQ(spawning.loading_apart.calls, std::uint64_t{1});
	ENGINE_CHECK_EQ(spawning.loading.calls, std::uint64_t{0});
	ENGINE_CHECK_EQ(sparking.loading.calls, std::uint64_t{1});
	ENGINE_CHECK_EQ(sparking.loading_apart.calls, std::uint64_t{0});
	// The load's thousand turns are the load's own, and only in the spawner's total.
	const CallCost ticks = spawning.in_ticks();
	ENGINE_CHECK(sparking.loading.own.instructions > 1000);
	ENGINE_CHECK(ticks.own.instructions < 200);
	ENGINE_CHECK_EQ(ticks.total.instructions, ticks.own.instructions + sparking.loading.total.instructions);
	ENGINE_CHECK(ticks.own.time < ticks.total.time);
	// Everything adds up to the whole, in each kind of number.
	WorkSum sum = costs.applying;
	sum += costs.rest;
	for (const auto& script : costs.scripts) {
		sum += script.in_ticks().own;
		sum += script.loading.own;
	}
	ENGINE_CHECK(sum == costs.tick);
	ENGINE_CHECK_EQ(costs.rest.instructions, std::uint64_t{0});
	ENGINE_CHECK(costs.applying.time >= 6us);
	std::chrono::nanoseconds one_by_one{0};
	ENGINE_REQUIRE(costs.recent.size() == 3);
	for (std::size_t i = 0; i < 3; ++i) {
		const TickProfile tick = costs.recent[i];
		one_by_one += tick.time;
		auto parts = tick.applying + tick.loading + tick.rest;
		for (const auto& script : costs.scripts) parts += script.recent[i].own.time;
		ENGINE_CHECK(parts == tick.time);
		ENGINE_CHECK_EQ(tick.loading > 0ns, i == 1);
	}
	ENGINE_CHECK(one_by_one == costs.tick.time);
	ENGINE_CHECK_EQ(costs.longest_tick, std::uint64_t{2});
	// on_stop is shown apart: no tick's numbers change.
	w.scripts->stop();
	const auto stopped = w.scripts->runtime().costs(3);
	ENGINE_CHECK(stopped.tick == costs.tick);
	ENGINE_CHECK(stopped.applying == costs.applying);
	ENGINE_CHECK_EQ(stopped.ticks, std::uint64_t{3});
	ENGINE_CHECK_EQ(stopped.recent.back().tick, std::uint64_t{3});
	ENGINE_CHECK(stopped.scripts[1].in_ticks() == costs.scripts[1].in_ticks());
	ENGINE_CHECK(stopped.stopping.time > 0ns);
	ENGINE_REQUIRE(stopped.scripts[1].callbacks.size() == 2);
	ENGINE_CHECK_EQ(stopped.scripts[1].callbacks[1].callback, std::string("on_stop"));
	ENGINE_CHECK_EQ(stopped.scripts[1].callbacks[1].cost.calls, std::uint64_t{2}); // The child and its copy.
	ENGINE_CHECK_EQ(stopped.scripts[1].recent[2].calls, costs.scripts[1].recent[2].calls);
}

ENGINE_TEST(recording_gives_the_same_game_and_the_same_numbers_every_run)
{
	struct Run {
		SceneSnapshot scene;
		std::vector<std::string> seen;
		ScriptCosts costs;
	};
	const auto run = [](bool record, bool look) {
		World w;
		add_lively_scripts(w);
		w.floor();
		const EntityId prefab = w.add("Prefab", at(0, 5, 0));
		w.add("Spark", at(1, 2, 0), World::scripted("Spark"), prefab);
		w.add("Spawner", {}, World::scripted("Spawner"));
		const EntityId hog = w.add("Hog", {}, World::scripted("Hog"));
		for (int i = 0; i < 3; ++i) w.add("Hog", {}, World::scripted("Hog"));
		w.record = record;
		w.begin();
		Run out;
		const auto note = [&] {
			out.seen.push_back(std::to_string(w.scripts->runtime().tick_instructions()));
			for (const auto& error : w.errors()) out.seen.push_back(std::to_string(error.entity) + error.callback + error.located() + error.traceback);
			for (const auto& line : w.lines()) out.seen.push_back(line);
			for (const auto& issue : w.scripts->take_issues()) out.seen.push_back(issue);
		};
		for (int tick = 0; tick < 60; ++tick) {
			w.tick();
			note();
			// As the editor's Details does between ticks, which allocates in the scripts' state.
			if (look) for (int i = 0; i < 20; ++i) (void)w.scripts->runtime().field(hog, "a field with a name too long to be kept as one short string");
		}
		w.scripts->stop();
		note();
		out.scene = w.scene.snapshot();
		out.costs = w.scripts->runtime().costs(60);
		return out;
	};
	const Run off = run(false, false), on = run(true, false), again = run(true, true);
	ENGINE_CHECK(off.scene == on.scene);
	ENGINE_CHECK(off.seen == on.seen);
	ENGINE_CHECK(off.scene == again.scene);
	ENGINE_CHECK(off.seen == again.seen);
	const auto told = [&](const char* part) { return std::any_of(off.seen.begin(), off.seen.end(), [&](const std::string& s) { return contains(s, part); }); };
	ENGINE_CHECK(told("instructions in this tick")); // The run did have what it is meant to try.
	ENGINE_CHECK(told("late"));
	ENGINE_CHECK(!told("Spawner"));
	ENGINE_CHECK(told("stopped"));
	ENGINE_CHECK(off.costs.scripts.empty());
	ENGINE_CHECK_EQ(off.costs.ticks, std::uint64_t{0});

	// Calls, instructions and library work are the same twice; time and bytes need not be.
	const auto repeatable = [](const ScriptCosts& costs) {
		std::vector<std::string> out;
		const auto put = [&](const std::string& what, const CallCost& c) {
			ENGINE_CHECK(c.own.instructions <= c.total.instructions);
			out.push_back(what + " " + std::to_string(c.calls) + " " + std::to_string(c.failures) + " " + std::to_string(c.skipped) + " "
				+ std::to_string(c.own.instructions) + " " + std::to_string(c.total.instructions) + " " + std::to_string(c.own.library) + " " + std::to_string(c.total.library));
		};
		for (const auto& script : costs.scripts) {
			ENGINE_CHECK(!script.about);
			for (const auto& callback : script.callbacks) put(script.script + callback.callback, callback.cost);
			put("loading", script.loading);
			put("apart", script.loading_apart);
			put("removed " + std::to_string(script.removed_instances), script.removed);
			for (const auto& tick : script.recent) put("tick", tick);
		}
		for (const auto& instance : costs.instances) put(std::to_string(instance.entity), instance.cost);
		for (const auto& tick : costs.recent) out.push_back(std::to_string(tick.tick) + " " + std::to_string(tick.budget_used));
		return out;
	};
	const auto first = repeatable(on.costs), second = repeatable(again.costs);
	ENGINE_CHECK(first == second);
	ENGINE_CHECK(first.size() > 200);
	const auto spark = std::find_if(on.costs.scripts.begin(), on.costs.scripts.end(), [](const auto& s) { return s.script == "/Game/Scripts/Spark"; });
	ENGINE_REQUIRE(spark != on.costs.scripts.end());
	ENGINE_CHECK(spark->removed_instances > 10);
}
