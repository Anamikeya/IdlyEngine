// The same run in the editor's Play and in the player (Milestone 7, slice 5): one input, given to both hosts as a
// person's would be each frame, plays the same game tick for tick. The sample's, and a game whose scripts load scenes
// (D7), the player's from its cooked pack, the editor's from the project. Real EditorSession and PlayerGame, cook and
// pack, Box3D, ozz and Lua; no window.
#include "engine/test/test.h"
#if defined(GAMEENGINE_PROOF_PROJECT)
#include "../Player/flow_project.h"
#endif

#include <engine/editor/EditorSession.hpp>
#include <engine/package/cook.h>
#include <engine/player/player_game.h>
#include <engine/runtime/project_settings.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace engine;
namespace fs = std::filesystem;

namespace {

const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";
constexpr double aspect = 16.0 / 9.0;

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// What a person does on a tick: walks and strafes, sprints, turns and looks, fires in bursts, jumps, reloads and uses.
struct Act {
	gameplay::InputFrame input;
	double look_x = 0, look_y = 0;
};
Act act(int t)
{
	using gameplay::Action;
	Act a;
	const auto hold = [&](Action action, bool on) { a.input.held[std::size_t(action)] = on; };
	const auto press = [&](Action action, bool on) {
		a.input.held[std::size_t(action)] = on;
		a.input.pressed[std::size_t(action)] = on;
	};
	hold(Action::MoveForward, t % 240 < 150);
	hold(Action::MoveBack, t % 240 >= 200);
	hold(Action::MoveLeft, t % 300 >= 120 && t % 300 < 170);
	hold(Action::MoveRight, t % 300 >= 230 && t % 300 < 260);
	hold(Action::Sprint, t % 400 < 120);
	hold(Action::Fire, t % 90 < 35);
	press(Action::Jump, t % 180 == 70);
	press(Action::Reload, t % 500 == 400);
	press(Action::Interact, t % 150 == 20);
	a.look_x = t % 120 < 60 ? 2.5 : -2.0;
	a.look_y = t % 200 < 100 ? 0.35 : -0.4;
	return a;
}

// The editor's Play, as the editor's window drives it each frame: draw, the mouse's look, the keys, then the update.
struct EditorHost {
	editor::EditorSession session;

	EditorHost(const fs::path& project, const fs::path& scene)
	{
		const auto opened = session.open_project(project);
		if (!opened) std::fprintf(stderr, "%s\n", opened.error().message.c_str());
		ENGINE_REQUIRE(static_cast<bool>(opened));
		ENGINE_REQUIRE(static_cast<bool>(session.load(scene)));
		ENGINE_REQUIRE(static_cast<bool>(session.play()));
		ENGINE_REQUIRE(session.game() != nullptr);
		session.game()->start(); // A click on the view.
	}
	void step(const Act& a)
	{
		ENGINE_REQUIRE(static_cast<bool>(session.frame(aspect)));
		if (auto* game = session.game()) game->look(a.look_x, a.look_y);
		session.set_game_input(a.input);
		session.update(runtime::PlaySession::fixed_step);
	}
	SceneSnapshot snapshot() const { return session.scene().snapshot(); }
	gameplay::Game* game() const { return session.game(); }
	std::string scene() const { return session.play_scene(); }
	std::size_t particles() const { return session.effect_stats().particles; }
};

// The player, as its window drives it: the same, after Play on the start screen.
struct PlayerHost {
	std::unique_ptr<player::PlayerGame> game_;

	explicit PlayerHost(const fs::path& pack)
	{
		auto files = player::open_game_pack(pack);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto opened = player::PlayerGame::open(std::move(files.value()));
		ENGINE_REQUIRE(static_cast<bool>(opened));
		game_ = std::move(opened.value());
		ENGINE_REQUIRE(static_cast<bool>(game_->choose(player::Choice::Play)));
	}
	void step(const Act& a)
	{
		ENGINE_REQUIRE(static_cast<bool>(game_->frame(aspect)));
		if (auto* game = game_->game()) game->look(a.look_x, a.look_y);
		game_->set_input(a.input);
		game_->update(runtime::PlaySession::fixed_step);
	}
	SceneSnapshot snapshot() const { return game_->run().scene().snapshot(); }
	gameplay::Game* game() const { return game_->game(); }
	std::string scene() const { return game_->scene_name(); }
	std::size_t particles() const { return game_->run().particles().stats().particles; }
};

// Both hosts after the same tick: every entity as it is, the game's state, the particles alive and the scene being
// played. The first difference stops the test, saying where it is.
void same(const EditorHost& e, const PlayerHost& p, int tick)
{
	if (e.scene() != p.scene()) std::fprintf(stderr, "tick %d: the editor plays '%s', the player '%s'\n", tick, e.scene().c_str(), p.scene().c_str());
	ENGINE_REQUIRE(e.scene() == p.scene());
	const auto a = e.snapshot(), b = p.snapshot();
	ENGINE_REQUIRE(a.entities.size() == b.entities.size());
	for (std::size_t i = 0; i < a.entities.size(); ++i) {
		if (a.entities[i] == b.entities[i]) continue;
		std::fprintf(stderr, "tick %d: entity %llu '%s' differs\n", tick, static_cast<unsigned long long>(a.entities[i].id), a.entities[i].name.c_str());
		ENGINE_REQUIRE(false);
	}
	ENGINE_REQUIRE((e.game() == nullptr) == (p.game() == nullptr));
	if (e.game()) {
		const auto x = e.game()->hud(), y = p.game()->hud();
		ENGINE_REQUIRE(x.phase == y.phase && x.score == y.score && x.targets_remaining == y.targets_remaining && x.time_remaining == y.time_remaining &&
			x.ammo == y.ammo && x.reserve == y.reserve && x.reloading == y.reloading && x.last_event == y.last_event);
	}
	ENGINE_REQUIRE(e.particles() == p.particles());
}

SceneSnapshot read_file(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	auto read = read_scene(in);
	ENGINE_REQUIRE(static_cast<bool>(read));
	return read.value();
}
void write_file(const fs::path& file, const SceneSnapshot& snapshot)
{
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	ENGINE_REQUIRE(static_cast<bool>(write_scene(out, snapshot)));
}

// A scene with changes made through commands, as an author's are.
SceneSnapshot changed(const SceneSnapshot& from, const std::function<void(const std::function<commands::Receipt(commands::Command)>&, const Scene&)>& change)
{
	Scene scene;
	commands::CommandBus bus{scene, 0};
	const commands::Context context{"test", 3};
	const auto run = [&](commands::Command command) {
		auto done = bus.execute(context, bus.revision(), std::move(command));
		ENGINE_REQUIRE(static_cast<bool>(done));
		return done.value();
	};
	run(commands::ReplaceScene{from});
	change(run, scene);
	return scene.snapshot();
}
EntityId named(const Scene& scene, const std::string& name)
{
	for (const auto& e : scene.snapshot().entities)
		if (e.name == name) return e.id;
	ENGINE_REQUIRE(false);
	return 0;
}

// The sample's project in a folder of the test's own.
fs::path copy_sample(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-parity-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	fs::copy(sample / "Assets", folder / "Assets", fs::copy_options::recursive);
	for (const char* file : {"physics_shooter.scene", "Game.project", "ASSET_LICENSES.md"}) fs::copy_file(sample / file, folder / file);
	return folder;
}
fs::path cook(const fs::path& project)
{
	const auto settings = runtime::read_project_settings(project);
	ENGINE_REQUIRE(static_cast<bool>(settings));
	const auto plan = package::plan_cook(project, settings.value());
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	const auto pack = project.parent_path() / (project.filename().string() + ".pak");
	ENGINE_REQUIRE(static_cast<bool>(package::write_cooked_pack(plan, pack)));
	return pack;
}

// Script errors and what could not be drawn or found, in either host.
void nothing_went_wrong(EditorHost& e, PlayerHost& p)
{
	ENGINE_CHECK_EQ(e.session.script_errors_since_play(), std::size_t{0});
	ENGINE_CHECK(e.session.asset_problems().empty());
	ENGINE_CHECK(e.session.game_issues().empty());
	ENGINE_CHECK_EQ(p.game_->script_errors(), std::uint64_t{0});
	for (const auto& message : p.game_->take_messages()) {
		const bool expected = message.starts_with("Scene: ") || message.starts_with("Script: ");
		if (!expected) std::fprintf(stderr, "player: %s\n", message.c_str());
		ENGINE_CHECK(expected);
	}
}

} // namespace

// The plan's test of D1: the sample's game, the same input, in both.
ENGINE_TEST(the_editors_play_and_the_player_give_the_same_run_of_the_sample)
{
	const auto project = copy_sample("sample");
	const auto pack = cook(project);
	EditorHost e(project, project / "physics_shooter.scene");
	PlayerHost p(pack);
	same(e, p, 0);
	for (int t = 1; t <= 900; ++t) {
		const auto a = act(t);
		e.step(a);
		p.step(a);
		same(e, p, t);
	}
	ENGINE_CHECK_EQ(e.session.runtime_ticks(), std::uint64_t{900});
	ENGINE_CHECK_EQ(p.game_->run().ticks(), std::uint64_t{900});
	ENGINE_CHECK(e.game()->counters().muzzle_flashes > 0); // It shot, and jumped and walked: the same, in both.
	ENGINE_CHECK_EQ(e.scene(), std::string("physics_shooter.scene"));
	nothing_went_wrong(e, p);
	fs::remove_all(project);
	fs::remove(pack);
}

// Render interpolation (Milestone 10) in both hosts: at 144 frames a second the editor's Play and the player draw the
// camera and every model at the same place between the last two ticks, the player's camera between its two tick states,
// and the runs stay the same tick for tick.
ENGINE_TEST(the_editors_play_and_the_player_draw_the_same_frames_between_ticks)
{
	const auto project = copy_sample("interpolation");
	const auto pack = cook(project);
	EditorHost e(project, project / "physics_shooter.scene");
	PlayerHost p(pack);
	constexpr std::chrono::nanoseconds frame_144{6'944'444};
	const auto camera_at = [](const renderer::Frame& f) { return std::array<double, 3>{f->camera.world.matrix[12], f->camera.world.matrix[13], f->camera.world.matrix[14]}; };
	// Where the player's camera is before the first tick.
	const auto start = p.game_->run().scene().world_transform(p.game_->game()->camera());
	ENGINE_REQUIRE(start.has_value());
	std::array<double, 3> before{}, after{start->matrix[12], start->matrix[13], start->matrix[14]};
	std::uint64_t seen = p.game_->run().ticks();
	int between = 0, poses_between = 0;
	for (int t = 1; t <= 600; ++t) {
		const auto a = act(t / 3);
		if (auto* game = e.session.game()) game->look(a.look_x / 3, a.look_y / 3);
		if (auto* game = p.game_->game()) game->look(a.look_x / 3, a.look_y / 3);
		e.session.set_game_input(a.input);
		p.game_->set_input(a.input);
		e.session.update(frame_144);
		p.game_->update(frame_144);
		if (auto* game = e.session.game()) game->update_view();
		if (auto* game = p.game_->game()) game->update_view();
		const auto ef = e.session.frame(aspect);
		const auto pf = p.game_->frame(aspect);
		ENGINE_REQUIRE(static_cast<bool>(ef) && static_cast<bool>(pf));
		same(e, p, t);
		ENGINE_REQUIRE(ef.value()->camera.world.matrix == pf.value()->camera.world.matrix);
		ENGINE_REQUIRE(ef.value()->objects.size() == pf.value()->objects.size());
		for (std::size_t i = 0; i < ef.value()->objects.size(); ++i) {
			ENGINE_REQUIRE(ef.value()->objects[i].entity == pf.value()->objects[i].entity);
			ENGINE_REQUIRE(ef.value()->objects[i].world.matrix == pf.value()->objects[i].world.matrix);
			// The same poses, drawn between the ticks too (Milestone 11).
			const auto &ep = ef.value()->objects[i].pose, &pp = pf.value()->objects[i].pose;
			ENGINE_REQUIRE((ep == nullptr) == (pp == nullptr));
			if (ep) ENGINE_REQUIRE(*ep == *pp);
			const auto alpha_now = p.game_->run().interpolation_alpha();
			if (pp && alpha_now > 0.05 && alpha_now < 0.95)
				if (const auto tick = p.game_->run().view().shown_pose(pf.value()->objects[i].entity); tick && *tick != *pp) ++poses_between;
		}
		// The player's view between where the last two ticks left it: at alpha 1 it would be exactly the newer.
		const auto ticks = p.game_->run().ticks();
		const auto& run = p.game_->run();
		const auto alpha = run.interpolation_alpha();
		const auto through = camera_at(pf.value());
		if (ticks != seen) {
			const auto w = run.scene().world_transform(run.game()->camera());
			ENGINE_REQUIRE(w.has_value());
			before = ticks == seen + 1 ? after : std::array<double, 3>{w->matrix[12], w->matrix[13], w->matrix[14]};
			after = {w->matrix[12], w->matrix[13], w->matrix[14]};
			seen = ticks;
		}
		if (alpha > 0.05 && alpha < 0.95 && before != after) {
			for (int k = 0; k < 3; ++k) {
				const bool inside = through[k] >= std::min(before[k], after[k]) - 1e-9 && through[k] <= std::max(before[k], after[k]) + 1e-9;
				if (!inside) std::fprintf(stderr, "frame %d axis %d: drawn %.9f, the ticks %.9f and %.9f, alpha %.3f\n", t, k, through[k], before[k], after[k], alpha);
				ENGINE_CHECK(inside);
			}
			++between;
		}
	}
	ENGINE_CHECK(between > 50);
	ENGINE_CHECK(poses_between > 50); // The enemies' walks, drawn between their tick poses (Milestone 11).
	nothing_went_wrong(e, p);
	fs::remove_all(project);
	fs::remove(pack);
}

// An instance set (Milestone 12, slice 2b) in both hosts: every frame hands the renderer the scene's own placements, one
// object however many there are, the same in the editor's Play and in the player from its cooked pack.
ENGINE_TEST(the_editors_play_and_the_player_draw_the_same_instance_sets)
{
	const auto project = copy_sample("instances");
	std::vector<Transform> placements(500);
	for (std::size_t i = 0; i < placements.size(); ++i) placements[i].position = {double(i % 25), 0.5, double(i / 25)};
	const auto original = read_file(project / "physics_shooter.scene");
	EntityId id = 0;
	write_file(project / "physics_shooter.scene", changed(original, [&](const auto& run, const Scene&) {
		Components c;
		c.mesh = MeshComponent{};
		c.instances = InstancesComponent{};
		c.instances->cast_shadows = false;
		c.instances->placements = InstanceList(placements);
		id = run(commands::CreateEntity{"Stones", {{3, 0, 2}, {}, {1, 1, 1}}, 0, 0, c}).created.front();
	}));
	const auto pack = cook(project);
	EditorHost e(project, project / "physics_shooter.scene");
	PlayerHost p(pack);
	InstanceList before;
	for (int t = 1; t <= 60; ++t) {
		const auto a = act(t);
		e.step(a);
		p.step(a);
		same(e, p, t);
		const auto ef = e.session.frame(aspect);
		const auto pf = p.game_->frame(aspect);
		ENGINE_REQUIRE(static_cast<bool>(ef) && static_cast<bool>(pf));
		const auto find = [&](const renderer::Frame& frame) {
			const auto at = std::ranges::find(frame->objects, id, &renderer::RenderObject::entity);
			ENGINE_REQUIRE(at != frame->objects.end());
			ENGINE_REQUIRE(at->instances != nullptr);
			return *at;
		};
		const auto x = find(ef.value()), y = find(pf.value());
		ENGINE_REQUIRE(x.instances->placements.size() == 500);
		ENGINE_REQUIRE(x.instances->placements == y.instances->placements);
		ENGINE_REQUIRE(!x.instances->cast_shadows && !y.instances->cast_shadows);
		ENGINE_REQUIRE(x.world.matrix == y.world.matrix);
		// Shared with the scene and with the frame before, never copied: how the renderer sees at once that nothing changed.
		const auto record = p.game_->run().scene().inspect(id);
		ENGINE_REQUIRE(record && record->components.instances.has_value());
		ENGINE_REQUIRE(y.instances->placements.shared_with(record->components.instances->placements) == 500);
		if (t > 1) ENGINE_REQUIRE(y.instances->placements.shared_with(before) == 500);
		before = y.instances->placements;
	}
	nothing_went_wrong(e, p);
	fs::remove_all(project);
	fs::remove(pack);
}

// Horde agents between ticks (Milestone 11, slice 7) in both hosts: in the horde arena at 144 frames a second, the
// editor's Play and the player draw every skinned agent's place and pose and every crowd instance alike, the agents
// between their last two tick states (not where the tick left them), and the runs stay the same tick for tick.
ENGINE_TEST(the_editors_play_and_the_player_draw_the_same_poses_and_crowds_between_ticks)
{
	const auto project = copy_sample("horde-interpolation");
	fs::copy_file(sample / "horde_arena.scene", project / "horde_arena.scene");
	{
		std::ifstream in(project / "Game.project", std::ios::binary);
		std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		in.close();
		const std::string from = "start_scene \"physics_shooter.scene\"";
		const auto at = text.find(from);
		ENGINE_REQUIRE(at != std::string::npos);
		text.replace(at, from.size(), "start_scene \"horde_arena.scene\"");
		std::ofstream(project / "Game.project", std::ios::binary | std::ios::trunc) << text;
	}
	const auto pack = cook(project);
	EditorHost e(project, project / "horde_arena.scene");
	PlayerHost p(pack);
	ENGINE_REQUIRE(e.scene() == p.scene());
	// Few skinned agents, so the rest are drawn in crowds.
	e.session.horde_draw_options.skinned_budget = 4;
	p.game_->run().horde_drawing().options.skinned_budget = 4;
	constexpr std::chrono::nanoseconds frame_144{6'944'444};
	int blended = 0, instances = 0;
	for (int t = 1; t <= 1500; ++t) {
		const auto a = act(t / 3);
		if (auto* game = e.session.game()) game->look(a.look_x / 3, a.look_y / 3);
		if (auto* game = p.game_->game()) game->look(a.look_x / 3, a.look_y / 3);
		e.session.set_game_input(a.input);
		p.game_->set_input(a.input);
		e.session.update(frame_144);
		p.game_->update(frame_144);
		if (auto* game = e.session.game()) game->update_view();
		if (auto* game = p.game_->game()) game->update_view();
		const auto ef = e.session.frame(aspect);
		const auto pf = p.game_->frame(aspect);
		ENGINE_REQUIRE(static_cast<bool>(ef) && static_cast<bool>(pf));
		same(e, p, t);
		const auto& eo = ef.value()->objects;
		const auto& po = pf.value()->objects;
		ENGINE_REQUIRE(eo.size() == po.size());
		const auto& run = p.game_->run();
		const double alpha = run.interpolation_alpha();
		for (std::size_t i = 0; i < eo.size(); ++i) {
			ENGINE_REQUIRE(eo[i].entity == po[i].entity);
			ENGINE_REQUIRE(eo[i].world.matrix == po[i].world.matrix);
			ENGINE_REQUIRE((eo[i].pose == nullptr) == (po[i].pose == nullptr));
			if (eo[i].pose) ENGINE_REQUIRE(*eo[i].pose == *po[i].pose);
			ENGINE_REQUIRE((eo[i].crowd == nullptr) == (po[i].crowd == nullptr));
			if (eo[i].crowd) {
				const auto &x = eo[i].crowd->instances, &y = po[i].crowd->instances;
				ENGINE_REQUIRE(x.size() == y.size());
				for (std::size_t k = 0; k < x.size(); ++k)
					ENGINE_REQUIRE(x[k].world == y[k].world && x[k].frame_a == y[k].frame_a && x[k].frame_b == y[k].frame_b && x[k].blend == y[k].blend &&
						x[k].tint == y[k].tint);
				instances += int(x.size());
			}
			// A skinned agent drawn between its ticks, not where the tick left it.
			const std::uint64_t skinned_agents = renderer::runtime_object_base + 0x100000000ull;
			if (po[i].entity >= skinned_agents && po[i].entity < skinned_agents + 0x100000000ull && alpha > 0.05 && alpha < 0.95) {
				const auto* h = run.game()->horde();
				const auto& ids = h->ids();
				const auto at = std::find(ids.begin(), ids.end(), std::uint32_t(po[i].entity - skinned_agents));
				ENGINE_REQUIRE(at != ids.end());
				const auto tick = h->positions()[std::size_t(at - ids.begin())];
				if (double(tick.x) != po[i].world.matrix[12] || double(tick.z) != po[i].world.matrix[14]) ++blended;
			}
		}
	}
	ENGINE_CHECK(blended > 50);
	ENGINE_CHECK(instances > 0);
	ENGINE_CHECK(e.game()->horde() != nullptr && e.game()->horde()->size() > 4);
	nothing_went_wrong(e, p);
	fs::remove_all(project);
	fs::remove(pack);
}

// D7 in both hosts: the first level's script loads the second at its tick 150, the second's loads the first back at its
// tick 120, by names the cook follows into the pack. The editor reads the second level from the project and the first,
// its open scene, from memory; the player reads both from its pack. The runs agree tick for tick, across every load.
ENGINE_TEST(scene_loads_go_the_same_in_the_editors_play_and_the_player)
{
	const auto project = copy_sample("levels");
	std::ofstream(project / "Assets" / "Scripts" / "Onward.lua", std::ios::binary) << R"lua(-- Goes on to the second level.
local S = {}
function S:tick()
	if engine.ticks() == 150 then engine.game.load_scene("levels/two.scene") end
end
return S
)lua";
	std::ofstream(project / "Assets" / "Scripts" / "Back.lua", std::ios::binary) << R"lua(-- Back to the first level.
local S = {}
function S:start()
	print("level two, " .. engine.game.phase())
end
function S:tick()
	if engine.ticks() == 120 then engine.game.load_scene("physics_shooter.scene") end
end
return S
)lua";
	// IDs the asset folder does not have: the scripts are found by their paths, as references are.
	const auto scripted = [](const char* script) {
		Components c;
		c.script = ScriptComponent{AssetRef{std::hash<std::string>{}(script) | 1, script}, {}};
		return c;
	};
	const auto original = read_file(project / "physics_shooter.scene");
	write_file(project / "physics_shooter.scene", changed(original, [&](const auto& run, const Scene&) {
		run(commands::CreateEntity{"Onward", {}, 0, 0, scripted("Scripts/Onward.lua")});
	}));
	// The second level: the first without its glass and a target, the player further along, and the way back.
	fs::create_directories(project / "levels");
	write_file(project / "levels" / "two.scene", changed(original, [&](const auto& run, const Scene& scene) {
		run(commands::DeleteEntity{named(scene, "Glass Barrier")});
		run(commands::DeleteEntity{named(scene, "Static Target 1")});
		const auto player = named(scene, "Player");
		auto moved = scene.inspect(player)->transform;
		moved.position.x += 3;
		moved.position.z -= 4;
		run(commands::SetTransform{player, moved});
		run(commands::CreateEntity{"Back", {}, 0, 0, scripted("Scripts/Back.lua")});
	}));
	const auto pack = cook(project);
	EditorHost e(project, project / "physics_shooter.scene");
	PlayerHost p(pack);
	ENGINE_CHECK_EQ(e.scene(), std::string("physics_shooter.scene"));
	same(e, p, 0);
	std::vector<std::pair<int, std::string>> loads;
	for (int t = 1; t <= 500; ++t) {
		const auto before = e.scene();
		const auto a = act(t);
		e.step(a);
		p.step(a);
		same(e, p, t);
		if (e.scene() != before) loads.emplace_back(t, e.scene());
	}
	// The second level at the first's tick 150, the first again at the second's tick 120, and so on: each load ends the
	// tick that asked, and the next update plays the new scene's first tick.
	const std::vector<std::pair<int, std::string>> expected{{150, "levels/two.scene"}, {270, "physics_shooter.scene"}, {420, "levels/two.scene"}};
	if (loads != expected)
		for (const auto& [tick, scene] : loads) std::fprintf(stderr, "load at %d: %s\n", tick, scene.c_str());
	ENGINE_CHECK(loads == expected);
	// The game went on through the loads, in the second level's own scene: one target fewer than the first's.
	ENGINE_REQUIRE(e.game() != nullptr);
	ENGINE_CHECK(e.game()->phase() == gameplay::GamePhase::Playing);
	ENGINE_CHECK_EQ(e.game()->hud().targets_total, 11);
	nothing_went_wrong(e, p);
	// Restart starts the scene being played again, in both: the second level, not the first.
	ENGINE_REQUIRE(static_cast<bool>(e.session.restart()));
	ENGINE_CHECK_EQ(e.scene(), std::string("levels/two.scene"));
	ENGINE_CHECK_EQ(e.session.runtime_ticks(), std::uint64_t{0});
	p.game_->escape();
	ENGINE_REQUIRE(static_cast<bool>(p.game_->choose(player::Choice::Restart)));
	ENGINE_CHECK_EQ(p.scene(), std::string("levels/two.scene"));
	ENGINE_CHECK_EQ(p.game_->run().ticks(), std::uint64_t{0});
	// And the start screen goes back to the start scene.
	p.game_->escape();
	ENGINE_REQUIRE(static_cast<bool>(p.game_->choose(player::Choice::StartScreen)));
	ENGINE_CHECK_EQ(p.scene(), std::string("physics_shooter.scene"));
	fs::remove_all(project);
	fs::remove(pack);
}

// A scene that cannot be had: both hosts say so, and the game goes on in the scene it is in.
ENGINE_TEST(a_scene_that_cannot_be_loaded_is_reported_and_the_game_goes_on)
{
	const auto project = copy_sample("missing");
	std::ofstream(project / "Assets" / "Scripts" / "Lost.lua", std::ios::binary) << R"lua(local S = { properties = { scene = "levels/nowhere.scene" } }
function S:tick()
	if engine.ticks() == 10 then engine.game.load_scene(self.scene) end
end
return S
)lua";
	Components c;
	c.script = ScriptComponent{AssetRef{std::hash<std::string>{}("Scripts/Lost.lua") | 1, "Scripts/Lost.lua"}, {}};
	const auto original = read_file(project / "physics_shooter.scene");
	write_file(project / "physics_shooter.scene", changed(original, [&](const auto& run, const Scene&) { run(commands::CreateEntity{"Lost", {}, 0, 0, c}); }));
	const auto pack = cook(project); // A name in a variable: not followed, and not a problem of the cook's.
	EditorHost e(project, project / "physics_shooter.scene");
	PlayerHost p(pack);
	for (int t = 1; t <= 30; ++t) {
		const auto a = act(t);
		e.step(a);
		p.step(a);
		same(e, p, t);
	}
	ENGINE_CHECK_EQ(e.session.runtime_ticks(), std::uint64_t{30});
	ENGINE_CHECK_EQ(e.scene(), std::string("physics_shooter.scene"));
	ENGINE_CHECK_EQ(p.game_->run().ticks(), std::uint64_t{30});
	// The editor shows it as the script's error; the player logs it with what to do.
	const auto errors = e.session.take_script_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK(contains(errors[0].message, "load_scene(\"levels/nowhere.scene\")") && contains(errors[0].message, "the game goes on in this one"));
	std::string logged;
	for (const auto& message : p.game_->take_messages()) logged += message + "\n";
	ENGINE_CHECK(contains(logged, "Game: load_scene(\"levels/nowhere.scene\")"));
	ENGINE_CHECK(contains(logged, "package_scene"));
	fs::remove_all(project);
	fs::remove(pack);
}

// A player with render interpolation off (the headless runner with --capture, Milestone 11): every frame shows the tick
// it follows, even half way to the next. Each model where the scene has it with the pose the tick left it in (an
// animator's or a ragdoll's), and each skinned horde agent where the tick left it, in the sample and the horde arena.
ENGINE_TEST(a_player_drawing_no_interpolation_draws_poses_and_the_horde_as_the_tick_left_them)
{
	for (const std::string scene : {"physics_shooter.scene", "horde_arena.scene"}) {
		const bool horde = scene == "horde_arena.scene";
		const auto project = copy_sample(horde ? "no-interpolation-horde" : "no-interpolation-shooter");
		if (horde) {
			fs::copy_file(sample / scene, project / scene);
			std::ifstream in(project / "Game.project", std::ios::binary);
			std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			in.close();
			const std::string from = "start_scene \"physics_shooter.scene\"";
			const auto at = text.find(from);
			ENGINE_REQUIRE(at != std::string::npos);
			text.replace(at, from.size(), "start_scene \"horde_arena.scene\"");
			std::ofstream(project / "Game.project", std::ios::binary | std::ios::trunc) << text;
		}
		const auto pack = cook(project);
		PlayerHost p(pack);
		p.game_->set_interpolation(false);
		p.game_->run().horde_drawing().options.skinned_budget = 4;
		constexpr std::chrono::nanoseconds frame_144{6'944'444};
		int poses = 0, agents = 0;
		for (int t = 1; t <= 900; ++t) {
			const auto a = act(t / 3);
			if (auto* game = p.game_->game()) game->look(a.look_x / 3, a.look_y / 3);
			p.game_->set_input(a.input);
			p.game_->update(frame_144);
			if (auto* game = p.game_->game()) game->update_view();
			const auto pf = p.game_->frame(aspect);
			ENGINE_REQUIRE(static_cast<bool>(pf));
			const auto& run = p.game_->run();
			const double alpha = run.interpolation_alpha();
			if (!(alpha > 0.05 && alpha < 0.95)) continue;
			const auto view = run.view();
			const std::uint64_t skinned_agents = renderer::runtime_object_base + 0x100000000ull;
			for (const auto& object : pf.value()->objects) {
				if (object.entity < renderer::runtime_object_base) {
					const auto world = run.scene().world_transform(object.entity);
					ENGINE_REQUIRE(world.has_value());
					ENGINE_REQUIRE(object.world.matrix == world->matrix);
					const auto tick = view.shown_pose(object.entity);
					ENGINE_REQUIRE((tick == nullptr) == (object.pose == nullptr));
					if (tick) {
						ENGINE_REQUIRE(*tick == *object.pose);
						++poses;
					}
				} else if (object.entity >= skinned_agents && object.entity < skinned_agents + 0x100000000ull) {
					const auto* h = run.game()->horde();
					ENGINE_REQUIRE(h != nullptr);
					const auto& ids = h->ids();
					const auto at = std::find(ids.begin(), ids.end(), std::uint32_t(object.entity - skinned_agents));
					ENGINE_REQUIRE(at != ids.end());
					const auto tick = h->positions()[std::size_t(at - ids.begin())];
					ENGINE_REQUIRE(object.world.matrix[12] == double(tick.x) && object.world.matrix[14] == double(tick.z));
					++agents;
				}
			}
		}
		if (horde) ENGINE_CHECK(agents > 100);
		else ENGINE_CHECK(poses > 100);
		p.game_.reset();
		fs::remove_all(project);
		fs::remove(pack);
	}
}

#if defined(GAMEENGINE_PROOF_PROJECT)
// Milestone 14, slice 2b: the same things done with the same objects, in the editor's Play and in the player from its pack.
ENGINE_TEST(the_editors_play_and_the_player_use_things_the_same_way)
{
	const engine::test::FlowProject project("engine-parity-flow", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE);
	const auto pack = cook(project.folder);
	EditorHost e(project.folder, project.folder / "Scenes/flow.scene");
	PlayerHost p(pack);
	auto* const editors = e.session.play_session()->interactions();
	auto* const players = p.game_->run().interactions();
	ENGINE_REQUIRE(editors != nullptr && players != nullptr);
	const EntityId hero = p.game()->controlled(), ann = named(p.game_->run().scene(), "Ann");
	int sat = 0, opened = 0, refused = 0;
	for (int t = 1; t <= 900; ++t) {
		Act a;
		const auto use = [&](EntityId who, const char* key, const char* action) {
			const auto x = editors->use(who, editors->find(key), action), y = players->use(who, players->find(key), action);
			ENGINE_CHECK(x.refusal == y.refusal && x.text == y.text);
			refused += !x;
		};
		if (t == 5) use(hero, "chair", "sit");
		if (t == 20) use(ann, "chair", "sit");
		if (t == 320) a.input.held[std::size_t(gameplay::Action::MoveForward)] = a.input.pressed[std::size_t(gameplay::Action::MoveForward)] = true;
		if (t == 520) use(hero, "drawer", "open");
		if (t == 520) use(ann, "chair", "sit");
		if (t == 840) ENGINE_CHECK(editors->cancel(ann) == players->cancel(ann));
		e.step(a);
		p.step(a);
		same(e, p, t);
		const auto x = editors->actor(hero), y = players->actor(hero);
		ENGINE_REQUIRE(x.posture == y.posture && x.body.action == y.body.action && x.body.step == y.body.step && x.body.ticks == y.body.ticks);
		ENGINE_REQUIRE(editors->reservations().size() == players->reservations().size());
		sat += x.posture == "sitting";
		opened += editors->state(editors->find("drawer"), "drawer") == "open";
		ENGINE_REQUIRE(editors->state(editors->find("drawer"), "drawer") == players->state(players->find("drawer"), "drawer"));
	}
	ENGINE_CHECK(sat > 100 && opened > 100);
	ENGINE_CHECK_EQ(refused, 1);
	nothing_went_wrong(e, p);
	fs::remove(pack);
}

// Milestone 14, slice 2c: a door with whoever opens it, a drawer, and a switch whose lamps, lights and particles show or do not.
ENGINE_TEST(doors_and_lamps_are_the_same_in_the_editors_play_and_in_the_player)
{
	const fs::path project = fs::temp_directory_path() / "engine-parity-parts";
	fs::remove_all(project);
	fs::copy(GAMEENGINE_PROOF_PROJECT, project, fs::copy_options::recursive);
	fs::create_directories(project / "Assets/effects");
	for (const char* name : {"footstep_dust.effect", "footstep_dust.effect.meta"}) fs::copy(sample / "Assets/Effects" / name, project / "Assets/effects" / name);
	const fs::path file = project / "Scenes/third_person.scene";
	SceneSnapshot scene = read_file(file);
	const auto lit = std::ranges::find(scene.entities, "Lit", &EntityRecord::name);
	ENGINE_REQUIRE(lit != scene.entities.end());
	EntityRecord sparks;
	sparks.id = scene.next_id++;
	sparks.name = "Sparks";
	sparks.parent = lit->id;
	ParticleEmitterComponent emitter;
	emitter.effect = {0xfc2e128c3180bf4cu, "effects/footstep_dust.effect"};
	sparks.components.emitter = emitter;
	scene.entities.push_back(sparks);
	write_file(file, scene);
	const auto pack = cook(project);
	EditorHost e(project, file);
	PlayerHost p(pack);
	auto* const editors = e.session.play_session()->interactions();
	auto* const players = p.game_->run().interactions();
	ENGINE_REQUIRE(editors != nullptr && players != nullptr);
	const EntityId hero = p.game()->controlled();
	std::array<std::size_t, 2> lights{}, objects{}; // Out, on.
	std::size_t dark_particles = 0, lit_particles = 0;
	int lit_ticks = 0, open_ticks = 0;
	for (int t = 1; t <= 1300; ++t) {
		const auto use = [&](const char* key, const char* action) {
			const auto x = editors->use(hero, editors->find(key), action), y = players->use(hero, players->find(key), action);
			if (!x) std::fprintf(stderr, "tick %d: %s %s: %s\n", t, key, action, x.text.c_str());
			ENGINE_CHECK(x && y);
		};
		if (t == 5) use("switch", "on");
		if (t == 330) use("door", "open");
		if (t == 700) use("door", "close");
		if (t == 1000) use("switch", "off");
		e.step({});
		p.step({});
		same(e, p, t);
		const bool on = editors->state(editors->find("hall_lamp"), "light") == "on";
		lit_ticks += on;
		open_ticks += editors->state(editors->find("door"), "door") == "open";
		const auto x = e.session.frame(aspect), y = p.game_->frame(aspect);
		ENGINE_REQUIRE(x && y);
		const auto& a = *x.value();
		const auto& b = *y.value();
		ENGINE_REQUIRE(a.lights.size() == b.lights.size() && a.objects.size() == b.objects.size());
		for (std::size_t i = 0; i < a.objects.size(); ++i) ENGINE_REQUIRE(a.objects[i].entity == b.objects[i].entity);
		for (const auto& [known, now] : {std::pair{&lights[on], a.lights.size()}, std::pair{&objects[on], a.objects.size()}}) {
			if (!*known) *known = now;
			ENGINE_REQUIRE(*known == now);
		}
		(on ? lit_particles : dark_particles) = std::max(on ? lit_particles : dark_particles, on || t < 400 ? e.particles() : 0);
	}
	std::printf("parts: the door open for %d ticks, the lamps lit for %d; %zu lights lit and %zu out\n", open_ticks, lit_ticks, lights[1], lights[0]);
	ENGINE_CHECK(lit_ticks > 600 && lit_ticks < 1250 && open_ticks > 200 && open_ticks < 600);
	ENGINE_CHECK_EQ(lights[1], lights[0] + 2);
	ENGINE_CHECK_EQ(objects[1], objects[0]); // A lit shade in place of each dark one.
	ENGINE_CHECK_EQ(dark_particles, std::size_t{0});
	ENGINE_CHECK(lit_particles > 0);
	nothing_went_wrong(e, p);
	fs::remove_all(project);
	fs::remove(pack);
}
#endif
