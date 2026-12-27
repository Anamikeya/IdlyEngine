// Animation graphs in a running game (Milestone 11, slice 3b): the character feed reaches a graph in the tick the
// character moves, a script's trigger set in tick() acts that tick and one set in late_tick() on the next tick once,
// the Lua reads, writes that wait for an animator spawned since the last frame, the writes refused, and a ragdoll holding its graph until it stands or its entity goes. The Third Person template's level
// and Mannequin in a temporary copy, a real Scene, CommandBus, asset database, Box3D, ozz, Lua and game; no window.
#include "engine/test/test.h"

#include "../Animation/mannequin.h"

#include <engine/assets/asset_database.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/scene_view.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::runtime;
namespace fs = std::filesystem;
using animation::AnimatorStatus;

namespace {

const fs::path third_person = fs::path(GAMEENGINE_SAMPLES_DIR).parent_path() / "Templates" / "ThirdPerson" / "Project";

// Fed by the character, set by scripts, and states that show which transition the graph took.
const char* graph_text = R"(ENGINE_ANIMGRAPH 1
param speed float 0 from character.speed
param vertical_speed float 0 from character.vertical_speed
param grounded bool 1 from character.grounded
param air_time float 0 from character.air_time
param wave trigger
param late trigger
param level float 0
param flag bool 0
start idle
state idle clip "Idle_Loop"
state move clip "Walk_Loop"
state air clip "Jump_Loop"
state wave clip "Roll" loop 0
state late clip "Jump_Land" loop 0
transition any air when grounded == 0
transition any wave when wave
transition any late when late
transition idle move when speed > 0.3
transition move idle when speed <= 0.3
transition air idle when grounded
transition wave idle exit 0.5
transition late idle exit 0.5
)";

// Triggers "wave" in tick() of tick 20 and "late" in late_tick() of tick 80, and keeps what it reads.
const char* probe_text = R"lua(---@class GraphProbe : EngineScript
local GraphProbe = { properties = { level_read = -1, flag_read = false, state = "?", speed = -1, early_state = "?" } }

function GraphProbe:tick(dt)
  local t = engine.ticks()
  if t == 1 then
    -- The run bound the animators when it started, so the graph runs on the first tick, before any frame.
    self.early_state = self.entity:anim_state() or "nil"
    self.entity:set_param("level", 1.5) -- Carried out in this tick.
  end
  if t == 20 then
    self.entity:trigger("wave")
    self.entity:set_param("level", 2.5)
    self.level_read = self.entity:param("level")
  end
end

function GraphProbe:late_tick(dt)
  local t = engine.ticks()
  if t == 80 then
    self.entity:trigger("late")
    self.entity:set_param("flag", true)
    self.flag_read = self.entity:param("flag")
  end
  self.state = self.entity:anim_state()
  self.speed = self.entity:param("speed")
end

return GraphProbe
)lua";

// On the player (a character): refused writes caught with pcall, writes to a copy spawned since the last frame, one
// to a copy that goes before a frame binds it, and a write every tick to an animator that never binds.
const char* writer_text = R"lua(---@class GraphWriter : EngineScript
local GraphWriter = { properties = { fed_error = "?", cracked_error = "?", copy = 0, doomed = 0 } }

local doomed

function GraphWriter:tick(dt)
  local t = engine.ticks()
  if t == 5 then
    local ok, err = pcall(function() self.entity:set_param("speed", 3) end)
    self.fed_error = ok and "none" or tostring(err)
    ok, err = pcall(function() engine.find("Cracked"):set_param("level", 1) end)
    self.cracked_error = ok and "none" or tostring(err)
    engine.find("Statue"):set_param("speed", 2) -- No character above it: a script may write it.
  end
  if t == 10 then
    local copy = engine.spawn(engine.find("Statue"))
    self.copy = copy.id
    copy:set_param("level", 3)
    copy:trigger("wave")
    copy:set_param("level", 4) -- The last write per parameter waits.
  end
  if t == 20 then
    doomed = engine.spawn(engine.find("Statue"))
    self.doomed = doomed.id
    doomed:set_param("level", 5)
  end
  if t == 21 then doomed:destroy() end
  if t >= 30 then engine.find("Broken"):set_param("level", t) end
end

return GraphWriter
)lua";

struct GraphProject {
	fs::path folder;
	SceneSnapshot scene;
	AssetRef graph, probe, writer;
	EntityId player = 8;

	explicit GraphProject(const std::string& test) : folder(fs::temp_directory_path() / ("engine-runtime-graph-" + test))
	{
		fs::remove_all(folder);
		fs::create_directories(folder);
		fs::copy(third_person, folder, fs::copy_options::recursive);
		fs::create_directories(folder / "Assets" / "Animation");
		std::ofstream(folder / "Assets" / "Animation" / "Probe.animgraph", std::ios::binary) << graph_text;
		std::ofstream(folder / "Assets" / "Scripts" / "GraphProbe.lua", std::ios::binary) << probe_text;
		std::ofstream(folder / "Assets" / "Scripts" / "GraphWriter.lua", std::ios::binary) << writer_text;
		{
			auto db = assets::AssetDatabase::open(folder / "Assets");
			ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
			const auto g = db.value().find(std::string_view("Animation/Probe.animgraph"));
			const auto p = db.value().find(std::string_view("Scripts/GraphProbe.lua"));
			const auto w = db.value().find(std::string_view("Scripts/GraphWriter.lua"));
			ENGINE_REQUIRE(g.has_value() && p.has_value() && w.has_value());
			graph = AssetRef{g->id.value, "Animation/Probe.animgraph"};
			probe = AssetRef{p->id.value, "Scripts/GraphProbe.lua"};
			writer = AssetRef{w->id.value, "Scripts/GraphWriter.lua"};
		}
		std::ifstream in(folder / "Scenes" / "level.scene", std::ios::binary);
		auto read = read_scene(in);
		ENGINE_REQUIRE(static_cast<bool>(read));
		scene = std::move(read.value());
		auto& p = record(player);
		ENGINE_REQUIRE(p.components.animator.has_value() && p.components.mesh.has_value());
		p.components.animator->graph = graph;
		p.components.script.reset(); // Without CharacterAnimation.lua (it only rolls): the graph alone.
	}
	~GraphProject() { fs::remove_all(folder); }

	EntityRecord& record(EntityId id)
	{
		const auto found = std::ranges::find(scene.entities, id, &EntityRecord::id);
		ENGINE_REQUIRE(found != scene.entities.end());
		return *found;
	}
	// Another Mannequin with the graph, at the root or under `parent`.
	EntityId add_mannequin(const char* name, EntityId parent, bool ragdoll)
	{
		EntityRecord e;
		e.id = scene.next_id++;
		e.parent = parent;
		e.name = name;
		e.transform.position = parent ? Vec3{0, 0, 0} : Vec3{3, 0, 3};
		e.components.mesh = record(player).components.mesh;
		e.components.animator = record(player).components.animator;
		if (ragdoll) e.components.ragdoll = RagdollComponent{RagdollTrigger::OnDemand};
		scene.entities.push_back(std::move(e));
		return scene.entities.back().id;
	}
};

// What a host does each frame before it draws: the scene's animators to the animation system, with no problem
// unless the scene has animators meant not to bind.
void bind(PlaySession& run, bool problems_expected = false)
{
	std::vector<std::string> problems;
	const auto entities = run.scene().snapshot().entities;
	run.animation().set_animators(run.view().animator_inputs(entities, [](const EntityRecord&) { return true; },
		[&](const std::string& text) { problems.push_back(text); }));
	if (problems_expected) return;
	for (const auto& p : problems) std::fprintf(stderr, "%s\n", p.c_str());
	ENGINE_CHECK(problems.empty());
}

double param(const AnimatorStatus& s, const std::string& name)
{
	const auto found = std::ranges::find(s.params, name, &animation::GraphParam::name);
	ENGINE_REQUIRE(found != s.params.end());
	return found->value;
}

std::string text(const scripting::ScriptRuntime& runtime, EntityId id, const char* field)
{
	const auto value = runtime.field(id, field);
	return value && std::holds_alternative<std::string>(*value) ? std::get<std::string>(*value) : std::string("<none>");
}
double number(const scripting::ScriptRuntime& runtime, EntityId id, const char* field)
{
	const auto value = runtime.field(id, field);
	return value && std::holds_alternative<double>(*value) ? std::get<double>(*value) : -1e300;
}

} // namespace

// Milestone 12, slice 4: placed pieces of a real model collide by its box in a play session, before the first tick; a
// skinned one too, which has no triangles to give a hull.
ENGINE_TEST(placed_pieces_of_a_skinned_model_collide_by_its_box)
{
	GraphProject p("pieces");
	EntityRecord e;
	e.id = p.scene.next_id++;
	e.name = "Crowd";
	e.components.mesh = p.record(p.player).components.mesh;
	Transform high;
	high.position = {0, 500, 0};
	e.components.instances = InstancesComponent{InstanceCollision::Box, true, InstanceList(std::span(&high, 1))};
	p.scene.entities.push_back(e);
	GameContent content;
	ENGINE_REQUIRE(content.open(p.folder / "Assets"));
	const auto top = [&](const PlaySession& run) { return run.physics().raycast({0, 600, 0}, {0, -1, 0}, 200); };
	{
		auto started = PlaySession::start(p.scene, content);
		ENGINE_REQUIRE(static_cast<bool>(started));
		const auto hit = top(*started.value());
		ENGINE_REQUIRE(hit.has_value());
		ENGINE_CHECK_EQ(hit->entity, e.id);
		const double height = double(content.model(e.components.mesh->mesh_asset)->bounds.max[1]);
		ENGINE_CHECK_NEAR(double(hit->point.y), 500 + height, 1e-3);
		ENGINE_CHECK(started.value()->physics().issues().empty());
	}
	p.record(e.id).components.instances->collide = InstanceCollision::Hull;
	auto started = PlaySession::start(p.scene, content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	ENGINE_CHECK(!top(*started.value()).has_value());
	const auto issues = started.value()->physics().issues();
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK(issues.front().message.find("skinned") != std::string::npos);
}

// Milestone 14, slice 1b: a hand is put on its grip from where its character is in the tick, not where a frame last had it;
// so it is the same with a frame every tick, every third, and none. The first ticks have the character walk.
ENGINE_TEST(a_reaching_hand_is_posed_from_where_its_character_is_in_the_tick)
{
	GraphProject p("reach");
	GameContent content;
	ENGINE_REQUIRE(content.open(p.folder / "Assets"));
	const auto play = [&](int ticks_a_frame, bool reach) {
		auto started = PlaySession::start(p.scene, content);
		ENGINE_REQUIRE(static_cast<bool>(started));
		auto& run = *started.value();
		run.game()->start();
		const auto clips = run.view().clip_set(p.player);
		ENGINE_REQUIRE(clips != nullptr);
		const auto character = animation::CharacterRig::build(clips->rig(), test::mannequin_spec());
		ENGINE_REQUIRE(static_cast<bool>(character));
		gameplay::InputFrame walk;
		walk.held[std::size_t(gameplay::Action::MoveForward)] = true;
		const auto place = [&] { return run.scene().world_transform(p.player)->matrix; };
		animation::HandTarget grip;
		std::vector<animation::JointMatrix> trace;
		double walked = 0;
		for (int i = 1; i <= 60; ++i) {
			const auto before = place();
			if (i == 30 && reach) {
				ENGINE_REQUIRE(static_cast<bool>(run.animation().set_character(p.player, character.value())));
				// Ahead of its shoulder and a little lower; it walks and coasts 0.6 m on towards it.
				const auto shoulder = run.view().joint_world(p.player, "DEF-upper_arm.L")->matrix;
				grip.point = {shoulder[12] + 0.95 * before[8], shoulder[13] - 0.15, shoulder[14] + 0.95 * before[10]};
				ENGINE_REQUIRE(static_cast<bool>(run.animation().reach(p.player, animation::Hand::Left, grip, 0.05)));
			}
			run.set_input(i < 34 ? walk : gameplay::InputFrame{});
			run.update(PlaySession::fixed_step);
			if (ticks_a_frame > 0 && i % ticks_a_frame == 0) bind(run);
			const auto now = place();
			if (i >= 30) walked += std::hypot(now[12] - before[12], now[14] - before[14]);
			if (reach && i >= 36) {
				// The palm, from the pose and from where the scene has the character after this very tick.
				const auto hand = run.view().joint_world(p.player, "DEF-hand.L")->matrix;
				const auto& palm = character.value()->arm(animation::Hand::Left).palm;
				double miss = 0;
				for (std::size_t k = 0; k < 3; ++k) {
					const double at = hand[k] * palm[0] + hand[4 + k] * palm[1] + hand[8 + k] * palm[2] + hand[12 + k];
					miss = std::hypot(miss, at - grip.point[k]);
				}
				ENGINE_CHECK(miss < 0.005);
				ENGINE_CHECK_NEAR(miss, run.animation().status(p.player)->hands.at(0).miss, 1e-4);
			}
			const auto pose = run.animation().pose(p.player);
			trace.insert(trace.end(), pose->begin(), pose->end());
		}
		ENGINE_CHECK(walked > 0.1);
		return trace;
	};
	const auto none = play(0, true);
	ENGINE_CHECK(none == play(1, true));
	ENGINE_CHECK(none == play(3, true));
	ENGINE_CHECK(none != play(0, false));
}

// The graph is fed the character's speed, vertical speed, grounded and air time after this tick's move, before this
// tick's animation update: each value read back equals the character's, and the state follows them in the same tick.
ENGINE_TEST(the_character_feed_reaches_the_graph_in_the_tick_the_character_moves)
{
	GraphProject p("feed");
	const EntityId child = p.add_mannequin("Shadow", p.player, false); // Fed by its parent's character.
	const EntityId alone = p.add_mannequin("Statue", 0, false);        // No character above it: never fed.
	GameContent content;
	ENGINE_REQUIRE(content.open(p.folder / "Assets"));
	auto started = PlaySession::start(p.scene, content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& run = *started.value();
	ENGINE_REQUIRE(run.game() != nullptr && run.game()->is_character(p.player));
	run.game()->start();
	std::string previous = "idle";
	int moved_ticks = 0, air_ticks = 0, landings = 0;
	for (int tick = 1; tick <= 180; ++tick) {
		bind(run);
		gameplay::InputFrame input;
		if (tick >= 30 && tick < 90) input.held[std::size_t(gameplay::Action::MoveForward)] = true;
		if (tick == 70) input.held[std::size_t(gameplay::Action::Jump)] = input.pressed[std::size_t(gameplay::Action::Jump)] = true;
		run.set_input(input);
		run.update(PlaySession::fixed_step);
		const auto* c = run.game()->character(p.player);
		ENGINE_REQUIRE(c != nullptr);
		const double speed = std::hypot(double(c->velocity.x), double(c->velocity.z));
		for (const EntityId id : {p.player, child}) {
			const auto s = run.animation().status(id);
			ENGINE_REQUIRE(s.has_value() && s->graph);
			ENGINE_CHECK_EQ(param(*s, "speed"), speed);
			ENGINE_CHECK_EQ(param(*s, "vertical_speed"), double(c->velocity.y));
			ENGINE_CHECK_EQ(param(*s, "grounded"), c->grounded ? 1.0 : 0.0);
			ENGINE_CHECK_EQ(param(*s, "air_time"), c->air_time);
		}
		// The air time is kept with the character: 0 on the ground, a tick more each tick in the air.
		if (c->grounded) ENGINE_CHECK_EQ(c->air_time, 0.0);
		else ENGINE_CHECK(c->air_time > 0);
		// The state the graph's rules give for this tick's values, from the last tick's state: no tick of lag.
		std::string expected = previous;
		if (!c->grounded && previous != "air") expected = "air";
		else if (previous == "idle" && speed > 0.3) expected = "move";
		else if (previous == "move" && speed <= 0.3) expected = "idle";
		else if (previous == "air" && c->grounded) expected = "idle";
		const auto s = run.animation().status(p.player);
		const std::string state = s->state;
		ENGINE_CHECK_EQ(state, expected);
		if (state == "move" && previous != "move") ++moved_ticks;
		if (state == "air") ++air_ticks;
		if (previous == "air" && state == "idle") ++landings;
		previous = state;
		const auto still = run.animation().status(alone);
		ENGINE_REQUIRE(still.has_value());
		ENGINE_CHECK_EQ(param(*still, "speed"), 0.0);
		ENGINE_CHECK_EQ(param(*still, "grounded"), 1.0);
	}
	// It walked, jumped and landed.
	ENGINE_CHECK(moved_ticks >= 1);
	ENGINE_CHECK(air_ticks > 10);
	ENGINE_CHECK(landings >= 1);
	ENGINE_CHECK(run.issues().empty());
}

// A trigger set in tick() acts in that tick; one set in late_tick(), after this tick's animation, acts on the next
// tick exactly once. A parameter written reads back at once in Lua, and reaches the graph.
ENGINE_TEST(a_trigger_set_in_tick_acts_this_tick_and_one_set_in_late_tick_acts_next_tick_once)
{
	GraphProject p("trigger");
	p.record(p.player).components.script = ScriptComponent{p.probe, {}};
	GameContent content;
	ENGINE_REQUIRE(content.open(p.folder / "Assets"));
	auto started = PlaySession::start(p.scene, content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& run = *started.value();
	ENGINE_REQUIRE(run.scripts() != nullptr);
	run.game()->start();
	const auto& runtime = run.scripts()->runtime();
	int entered_late = 0, entered_wave = 0;
	std::string previous = "idle";
	for (int tick = 1; tick <= 160; ++tick) {
		// The player's first frame comes after its first tick: the run bound the animators itself when it started.
		if (tick > 1) bind(run);
		run.update(PlaySession::fixed_step);
		const auto s = run.animation().status(p.player);
		ENGINE_REQUIRE(s.has_value() && s->graph);
		const std::string state = s->state;
		if (tick == 1) {
			ENGINE_CHECK_EQ(text(runtime, p.player, "early_state"), std::string("idle")); // Read in tick 1's tick().
			ENGINE_CHECK_EQ(param(*s, "level"), 1.5);   // Written in tick 1's tick(), carried out in it.
			ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(0));
		}
		if (state == "wave" && previous != "wave") ++entered_wave;
		if (state == "late" && previous != "late") ++entered_late;
		if (tick == 20) {
			ENGINE_CHECK_EQ(state, std::string("wave"));     // In the tick it was set.
			ENGINE_CHECK_EQ(param(*s, "wave"), 0.0);         // Used up.
			ENGINE_CHECK_EQ(param(*s, "level"), 2.5);
			ENGINE_CHECK_EQ(number(runtime, p.player, "level_read"), 2.5); // Read back before it was carried out.
		}
		if (tick == 80) {
			ENGINE_CHECK_EQ(state, std::string("idle"));     // Set after this tick's animation.
			ENGINE_CHECK_EQ(param(*s, "late"), 1.0);         // Waiting for the next evaluation.
			ENGINE_CHECK_EQ(param(*s, "flag"), 1.0);
			const auto flag = runtime.field(p.player, "flag_read");
			ENGINE_CHECK(flag && std::holds_alternative<bool>(*flag) && std::get<bool>(*flag));
		}
		if (tick == 81) {
			ENGINE_CHECK_EQ(state, std::string("late"));
			ENGINE_CHECK_EQ(param(*s, "late"), 0.0);
		}
		if (tick > 81 && tick <= 110) ENGINE_CHECK_EQ(state, std::string("late"));  // 0.5 s: 30 ticks in it.
		if (tick > 111) ENGINE_CHECK_EQ(state, std::string("idle"));                // Never again: used once.
		// late_tick() reads the state and a fed parameter as this tick's update left them.
		ENGINE_CHECK_EQ(text(runtime, p.player, "state"), state);
		ENGINE_CHECK_EQ(number(runtime, p.player, "speed"), param(*s, "speed"));
		previous = state;
	}
	ENGINE_CHECK_EQ(entered_wave, 1);
	ENGINE_CHECK_EQ(entered_late, 1);
	ENGINE_CHECK(run.issues().empty());
	const auto errors = run.scripts()->runtime().take_errors();
	for (const auto& e : errors) std::fprintf(stderr, "%s\n", e.message.c_str());
	ENGINE_CHECK(errors.empty());
}

// A write to an animator not bound yet (a copy spawned since the last frame) waits, the last per parameter, and is carried
// out once a frame binds it; one to a copy destroyed first is dropped. Writes to an animator that never binds (its model
// is missing) keep one waiting write, and after graph_write_wait_ticks are dropped with one issue. A write to a parameter
// a character feeds, or to an animator whose graph could not be used, is an error at its line.
ENGINE_TEST(graph_writes_wait_for_a_spawned_animator_and_are_refused_where_they_cannot_act)
{
	GraphProject p("writes");
	const EntityId statue = p.add_mannequin("Statue", 0, false);
	const EntityId broken = p.add_mannequin("Broken", 0, false);
	p.record(broken).components.mesh->mesh_asset = AssetRef{0x0123456789abcdefULL, "Models/Missing.glb"};
	const EntityId cracked = p.add_mannequin("Cracked", 0, false);
	p.record(cracked).components.animator->graph = p.probe; // A script, not a graph: it cannot be used.
	p.record(p.player).components.script = ScriptComponent{p.writer, {}};
	GameContent content;
	ENGINE_REQUIRE(content.open(p.folder / "Assets"));
	auto started = PlaySession::start(p.scene, content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& run = *started.value();
	ENGINE_REQUIRE(run.scripts() != nullptr);
	run.game()->start();
	const auto& runtime = run.scripts()->runtime();
	EntityId copy = 0, doomed = 0;
	for (int tick = 1; tick <= 160; ++tick) {
		if (tick > 1 && tick != 21) bind(run, true); // No frame between ticks 20 and 21.
		run.update(PlaySession::fixed_step);
		ENGINE_CHECK(!run.animation().contains(broken));
		ENGINE_CHECK(run.animation().contains(cracked) && run.animation().graph(cracked) == nullptr);
		if (tick == 5) {
			const std::string fed = text(runtime, p.player, "fed_error"), cracked_error = text(runtime, p.player, "cracked_error");
			ENGINE_CHECK(fed.find("parameter 'speed' is set by Player's character every tick") != std::string::npos);
			ENGINE_CHECK(cracked_error.find("Cracked's animation graph could not be used") != std::string::npos);
			const auto s = run.animation().status(statue);
			ENGINE_REQUIRE(s.has_value());
			ENGINE_CHECK_EQ(param(*s, "speed"), 2.0);
		}
		if (tick == 10) {
			copy = EntityId(number(runtime, p.player, "copy"));
			ENGINE_REQUIRE(copy != 0 && !run.animation().contains(copy));
			ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(2)); // level (the last, 4) and the trigger.
		}
		if (tick == 11) {
			const auto s = run.animation().status(copy);
			ENGINE_REQUIRE(s.has_value() && s->graph);
			ENGINE_CHECK_EQ(param(*s, "level"), 4.0);
			ENGINE_CHECK_EQ(s->state, std::string("wave"));
			ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(0));
		}
		if (tick == 20) {
			doomed = EntityId(number(runtime, p.player, "doomed"));
			ENGINE_CHECK(doomed != 0);
			ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(1));
		}
		if (tick == 21) {
			ENGINE_CHECK(!run.scene().inspect(doomed).has_value());
			ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(0)); // Gone with its entity.
		}
		// The animator that never binds: one waiting write however many are made, then none, said once.
		if (tick >= 30 && tick < 30 + int(PlaySession::graph_write_wait_ticks)) ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(1));
		if (tick >= 30 + int(PlaySession::graph_write_wait_ticks)) ENGINE_CHECK_EQ(run.graph_writes_waiting(), std::size_t(0));
	}
	const auto issues = run.issues();
	for (const auto& issue : issues) std::fprintf(stderr, "%s\n", issue.c_str());
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK(issues[0] == "Entity " + std::to_string(broken) + ": its Animator never ran its graph, so graph writes to it are dropped");
	const auto errors = run.scripts()->runtime().take_errors();
	for (const auto& e : errors) std::fprintf(stderr, "%s\n", e.message.c_str());
	ENGINE_CHECK(errors.empty());
}

// A ragdoll holds its animator's graph: no transition, a trigger set meanwhile dropped. Standing up lets it go, and so
// does a ragdoll whose entity is destroyed while it lies (pose_ragdolls), should the animator still be there.
ENGINE_TEST(a_ragdoll_holds_its_graph_until_it_stands_or_its_entity_goes)
{
	GraphProject p("ragdoll");
	const EntityId dummy = p.add_mannequin("Dummy", 0, true);
	GameContent content;
	ENGINE_REQUIRE(content.open(p.folder / "Assets"));
	auto started = PlaySession::start(p.scene, content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& run = *started.value();
	run.game()->start();
	for (int tick = 0; tick < 5; ++tick) {
		bind(run);
		run.update(PlaySession::fixed_step);
	}
	ENGINE_REQUIRE(static_cast<bool>(run.start_ragdoll(dummy)));
	auto s = run.animation().status(dummy);
	ENGINE_REQUIRE(s.has_value());
	ENGINE_CHECK(s->graph_held);
	ENGINE_REQUIRE(static_cast<bool>(run.animation().trigger(dummy, "wave")));
	bind(run);
	run.update(PlaySession::fixed_step);
	s = run.animation().status(dummy);
	ENGINE_CHECK_EQ(s->state, std::string("idle")); // Held: the trigger took no transition...
	ENGINE_CHECK_EQ(param(*s, "wave"), 0.0);        // ...and is gone, so standing up does not act on it.
	ENGINE_REQUIRE(static_cast<bool>(run.stop_ragdoll(dummy)));
	ENGINE_CHECK(!run.animation().status(dummy)->graph_held);
	// Down again, then its entity destroyed: the next tick's pose_ragdolls forgets the ragdoll and lets the graph go.
	ENGINE_REQUIRE(static_cast<bool>(run.start_ragdoll(dummy)));
	ENGINE_CHECK(run.animation().status(dummy)->graph_held);
	const commands::Context context{"test", 3};
	ENGINE_REQUIRE(static_cast<bool>(run.bus().execute(context, run.bus().revision(), commands::Command(commands::DeleteEntity{dummy}))));
	run.update(PlaySession::fixed_step); // No frame between: the animator is still in the animation system.
	ENGINE_CHECK(!run.ragdolled(dummy));
	const auto after = run.animation().status(dummy);
	ENGINE_REQUIRE(after.has_value());
	ENGINE_CHECK(!after->graph_held);
	ENGINE_CHECK(run.issues().empty());
}
