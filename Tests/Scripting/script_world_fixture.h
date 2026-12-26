#pragma once

// A running world for tests of scripts: the real scene, command bus, Box3D world and game, ticked in the order a play
// session ticks them, with scripts held in memory. Used by script_world_tests and script_debug_tests.
#include "engine/test/test.h"

#include <engine/scripting/script_loader.h>
#include <engine/scripting/script_world.h>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace script_test {

using namespace engine;
using namespace engine::scripting;

constexpr std::chrono::nanoseconds fixed_step{16'666'667};
using Sources = std::map<std::string, std::string, std::less<>>;

inline bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

inline Transform at(double x, double y, double z)
{
	Transform t;
	t.position = {x, y, z};
	return t;
}

inline ColliderComponent box(Vec3 half, bool sensor = false)
{
	ColliderComponent c;
	c.half_extents = half;
	c.events = true;
	c.sensor = sensor;
	return c;
}

inline RigidBodyComponent body(BodyKind kind)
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

// Spawns that load a script in the middle of a tick, moves, removals, events, errors, library work and ticks over their
// budget.
inline void add_lively_scripts(World& w)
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

} // namespace script_test
