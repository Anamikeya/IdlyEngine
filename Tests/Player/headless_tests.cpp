// The headless runner in-process (Milestone 10, slice 1): the sample played twice with a recorded input file gives the
// same JSON byte for byte, state lines when asked, the input file's format and its errors with their lines, and a
// script's properties and errors in the state. The real sample, scene, physics, game and scripts; no window or GPU.
// engine_player --headless itself, with --capture, is run by headless_command_line_test.cmake.
#include "engine/test/test.h"

#if defined(GAMEENGINE_PROOF_PROJECT)
#include "flow_project.h"
#endif

#include <engine/assets/asset_database.h>
#include <engine/assets/content_pack.h>
#include <engine/assets/importers.h>
#include <engine/player/headless.h>
#include <engine/player/player_game.h>
#include <engine/scene/Scene.hpp>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::player;
namespace fs = std::filesystem;
using gameplay::Action;

namespace {

const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";
const fs::path recorded_input = fs::path(GAMEENGINE_TESTS_DIR) / "Player" / "headless_input.txt";

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string file_text(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

std::unique_ptr<PlayerGame> open_folder(const fs::path& project)
{
	auto files = open_game_folder(project);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto game = PlayerGame::open(std::move(files.value()));
	ENGINE_REQUIRE(static_cast<bool>(game));
	return std::move(game.value());
}

InputScript parse_ok(const std::string& text, std::uint64_t last = InputScript::no_limit)
{
	auto parsed = InputScript::parse(text, last);
	if (!parsed) std::fprintf(stderr, "%s\n", parsed.error().message.c_str());
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	return std::move(parsed.value());
}

std::string parse_error(const std::string& text, std::uint64_t last = InputScript::no_limit)
{
	const auto parsed = InputScript::parse(text, last);
	ENGINE_REQUIRE(!parsed);
	ENGINE_CHECK(parsed.error().code == ErrorCode::ParseError);
	return parsed.error().message;
}

// The sample played for 600 ticks with the recorded input, a state line every `every` ticks.
std::string run_sample(std::uint64_t every)
{
	const auto text = file_text(recorded_input);
	ENGINE_REQUIRE(!text.empty());
	auto game = open_folder(sample);
	HeadlessOptions options;
	options.ticks = 600;
	options.state_every = every;
	options.input = parse_ok(text, options.ticks);
	std::ostringstream lines;
	const auto ran = run_headless(*game, options, lines);
	ENGINE_REQUIRE(static_cast<bool>(ran));
	return lines.str();
}

std::vector<std::string> lines_of(const std::string& text)
{
	std::vector<std::string> lines;
	std::istringstream in(text);
	for (std::string line; std::getline(in, line);) lines.push_back(line);
	return lines;
}

} // namespace

ENGINE_TEST(the_sample_played_twice_with_the_same_input_gives_the_same_json)
{
	const auto first = run_sample(0), second = run_sample(0);
	ENGINE_CHECK(first == second);
	const auto lines = lines_of(first);
	ENGINE_REQUIRE(lines.size() == 1);
	const auto& state = lines[0];
	ENGINE_CHECK(state.starts_with("{\"tick\":600,\"run_ticks\":600,\"scene\":\"physics_shooter.scene\",\"screen\":\"playing\",\"paused\":false,\"game\":{\"phase\":\"playing\""));
	ENGINE_CHECK(state.ends_with("}"));
	for (const char* part : {"\"player\":{\"entity\":", "\"velocity\":[", "\"eye\":[", "\"counters\":{\"flinches\":", "\"entities\":[{\"id\":", "\"scripts\":[{\"entity\":",
		     "\"properties\":{", "\"script_error_count\":0", "\"script_errors\":[]", "\"issues\":[", "\"physics_error\":\"\""})
		ENGINE_CHECK(contains(state, part));
	// The input did something: shots were fired and the muzzle flashed.
	ENGINE_CHECK(!contains(state, "\"muzzle_flashes\":0,"));
	// Milestone 11: the enemies' animators run no graph and are listed too, with a null state and no parameters.
	const auto animators = state.find("\"animators\":[{\"entity\":");
	ENGINE_REQUIRE(animators != std::string::npos);
	const auto listed = state.substr(animators, state.find("\"script_error_count\":") - animators);
	ENGINE_CHECK(contains(listed, "\"state\":null,\"clip\":\""));
	ENGINE_CHECK(contains(listed, "\"parameters\":{}}"));
	ENGINE_CHECK(!contains(listed, "\"state\":\""));
	// No wall clock or path in it.
	ENGINE_CHECK(!contains(state, ":\\\\") && !contains(state, "Samples"));
}

// Milestone 14, slice 6c: a window's game loads its scene in steps, a headless one at once. The game that follows is the same,
// and the number of steps shows nowhere in it.
ENGINE_TEST(a_game_loaded_in_steps_gives_the_same_json_however_many_they_were)
{
	const auto at_once = run_sample(150);
	const auto text = file_text(recorded_input);
	for (const int steps : {1, 7, 40}) {
		auto files = open_game_folder(sample);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto opened = PlayerGame::open(std::move(files.value()), false, {}, Loading::InSteps);
		ENGINE_REQUIRE(static_cast<bool>(opened));
		auto& game = *opened.value();
		int prepared = 0;
		game.set_preparer([&](const renderer::Frame&, const renderer::ResourceRegistry&, std::chrono::nanoseconds) { return double(++prepared) / steps; });
		int updates = 0;
		for (; game.loading() && updates < 5000; ++updates) game.update(std::chrono::milliseconds(16));
		ENGINE_REQUIRE(!game.loading());
		ENGINE_CHECK_EQ(prepared, steps);
		game.update(std::chrono::milliseconds(16)); // The time of the last step, which is not played.
		ENGINE_CHECK(updates >= steps); // One that asks for more time is given it in the next update.
		HeadlessOptions options;
		options.ticks = 600;
		options.state_every = 150;
		options.input = parse_ok(text, options.ticks);
		std::ostringstream lines;
		ENGINE_REQUIRE(static_cast<bool>(run_headless(game, options, lines)));
		ENGINE_CHECK(lines.str() == at_once);
	}
}

ENGINE_TEST(state_lines_come_every_n_ticks_and_match_a_single_run)
{
	const auto every = run_sample(60);
	const auto lines = lines_of(every);
	ENGINE_REQUIRE(lines.size() == 10);
	for (std::size_t i = 0; i < lines.size(); ++i) ENGINE_CHECK(lines[i].starts_with("{\"tick\":" + std::to_string((i + 1) * 60) + ","));
	// Writing states along the way changes nothing in the game.
	ENGINE_CHECK(lines.back() + "\n" == run_sample(0));
}

ENGINE_TEST(without_input_the_game_starts_and_stands)
{
	auto game = open_folder(sample);
	HeadlessOptions options;
	options.ticks = 30;
	std::ostringstream lines;
	ENGINE_REQUIRE(static_cast<bool>(run_headless(*game, options, lines)));
	ENGINE_CHECK(game->screen() == Screen::Playing);
	ENGINE_CHECK_EQ(game->run().ticks(), std::uint64_t{30});
	ENGINE_CHECK(contains(lines.str(), "\"shots\":0,"));
	HeadlessOptions bad;
	bad.ticks = 0;
	ENGINE_CHECK(!run_headless(*game, bad, lines));
}

ENGINE_TEST(an_input_file_holds_presses_releases_and_looks)
{
	const auto script = parse_ok("# a comment\r\n\n  tick 2: hold MoveForward Sprint   # walk\ntick 3-4: hold Fire\ntick 4: press Jump\ntick 5: release MoveForward\n"
								 "tick 5-6: look 1.5 -0.25\ntick 6: look 1 0\ntick 7: hold move_y -0.9 move_x 0.2\ntick 8: release move_y\n");
	const auto at = [&](std::uint64_t t) { return script.at(t); };
	ENGINE_CHECK(!at(1).input.is_held(Action::MoveForward));
	ENGINE_CHECK(at(2).input.is_held(Action::MoveForward) && at(2).input.was_pressed(Action::MoveForward));
	ENGINE_CHECK(at(3).input.is_held(Action::MoveForward) && !at(3).input.was_pressed(Action::MoveForward));
	ENGINE_CHECK(at(4).input.is_held(Action::Sprint) && at(9).input.is_held(Action::Sprint));
	ENGINE_CHECK(at(3).input.is_held(Action::Fire) && at(3).input.was_pressed(Action::Fire) && at(4).input.is_held(Action::Fire) && !at(5).input.is_held(Action::Fire));
	ENGINE_CHECK(at(4).input.was_pressed(Action::Jump) && at(4).input.is_held(Action::Jump) && !at(5).input.is_held(Action::Jump));
	ENGINE_CHECK(at(4).input.is_held(Action::MoveForward) && !at(5).input.is_held(Action::MoveForward));
	ENGINE_CHECK(at(5).look_x == 1.5 && at(5).look_y == -0.25);
	ENGINE_CHECK(at(6).look_x == 2.5 && at(6).look_y == -0.25);
	ENGINE_CHECK(at(7).look_x == 0 && at(7).look_y == 0);
	// An axis: -0.9 is MoveBack; 0.2 is inside the dead zone, so nothing across.
	ENGINE_CHECK(at(7).input.is_held(Action::MoveBack) && at(7).input.was_pressed(Action::MoveBack));
	ENGINE_CHECK(!at(7).input.is_held(Action::MoveLeft) && !at(7).input.is_held(Action::MoveRight));
	ENGINE_CHECK(!at(8).input.is_held(Action::MoveBack));
	ENGINE_CHECK(parse_ok("# nothing\n\n").empty());
}

// Milestone 10, slice 6: a game's own action names and the axis verb, with the old syntax still meaning what it did.
ENGINE_TEST(an_input_file_names_the_games_actions_and_axes)
{
	auto names = std::make_shared<engine::gameplay::InputBindings>(engine::gameplay::InputBindings::shooter_defaults());
	names->actions.push_back({"Roll", {{engine::gameplay::InputSource::Key, 'C', 1}}});
	names->axes.push_back({"throttle", {{engine::gameplay::InputSource::Key, 'T', 1}}});
	auto parsed = InputScript::parse("tick 2-3: hold Roll MoveForward\ntick 2: axis throttle 0.25\ntick 4: press Roll\ntick 4: axis throttle -1\ntick 5: axis throttle 0\n"
									 "tick 6-7: axis move_y 0.4\ntick 8: hold move_y 0.4\ntick 9: axis look_x 0.5\n",
		InputScript::no_limit, names);
	if (!parsed) std::fprintf(stderr, "%s\n", parsed.error().message.c_str());
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	const auto& script = parsed.value();
	const auto roll = *names->action_index("Roll");
	ENGINE_CHECK(script.at(2).input.down("Roll") == true && script.at(2).input.went_down("Roll") == true);
	ENGINE_CHECK(script.at(3).input.down("Roll") == true && script.at(3).input.went_down("Roll") == false);
	ENGINE_CHECK(script.at(4).input.went_down("Roll") == true && !script.at(5).input.named_held[roll]);
	// The fixed action named by its own name drives the fixed one and its named copy alike.
	ENGINE_CHECK(script.at(2).input.is_held(Action::MoveForward) && script.at(2).input.down("MoveForward") == true);
	// Without a range an axis holds its value until its next statement.
	ENGINE_CHECK(script.at(2).input.axis("throttle") == 0.25f && script.at(3).input.axis("throttle") == 0.25f);
	ENGINE_CHECK(script.at(4).input.axis("throttle") == -1.0f && script.at(5).input.axis("throttle") == 0.0f);
	// axis move_y is analog: 0.4 walks at 0.4; hold move_y 0.4 stays the old digital form (under half: nothing).
	ENGINE_CHECK(script.at(6).input.forward() == double(0.4f) && !script.at(6).input.is_held(Action::MoveForward));
	ENGINE_CHECK(script.at(8).input.forward() == 0.0);
	// A look axis turns as a stick held there would for one tick.
	ENGINE_CHECK_NEAR(script.at(9).look_x, 0.5 * engine::gameplay::InputMap::stick_look_speed / 60, 1e-9);
	// Names the game does not have are refused, with what it has.
	const auto unknown = InputScript::parse("tick 1: hold Fly\n", InputScript::no_limit, names);
	ENGINE_REQUIRE(!unknown);
	ENGINE_CHECK(contains(unknown.error().message, "line 1: ") && contains(unknown.error().message, "Roll"));
	const auto no_axis = InputScript::parse("tick 1: axis yaw 1\n", InputScript::no_limit, names);
	ENGINE_REQUIRE(!no_axis);
	ENGINE_CHECK(contains(no_axis.error().message, "throttle"));
	const auto too_far = InputScript::parse("tick 1: axis throttle 2000\n", InputScript::no_limit, names);
	ENGINE_CHECK(!too_far);
}

// Milestone 11, slice 10: the phone's touch controls in an input file, through an InputMap as the phone's go.
ENGINE_TEST(an_input_file_touches_buttons_and_pushes_the_stick)
{
	using namespace engine::gameplay;
	InputBindings own;
	for (const char *name : {"MoveForward", "Jump", "Sprint", "Roll", "Shoulder"}) own.actions.push_back({name, {}});
	for (const char *name : {"move_x", "move_y", "look_x", "look_y"}) own.axes.push_back({name, {}});
	auto names = std::make_shared<const InputBindings>(own);
	auto parsed = InputScript::parse("tick 2: touch \"Roll\"\ntick 3-5: touch \"Shoulder\" Jump\ntick 4: stick move 0 0.5\ntick 6: stick move -0.25 0\n"
									 "tick 8-9: stick move 0 1\ntick 10: stick move 0 0\ntick 10: hold Sprint\n",
		InputScript::no_limit, names);
	if (!parsed) std::fprintf(stderr, "%s\n", parsed.error().message.c_str());
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	const auto &script = parsed.value();
	ENGINE_CHECK(!script.empty());
	const auto at = [&](std::uint64_t t) { return script.at(t).input; };
	// A tap: pressed on its tick, never held.
	ENGINE_CHECK(at(2).went_down("Roll") == true && at(2).down("Roll") == false && at(3).went_down("Roll") == false);
	// Fingers held over a range: down throughout, pressed on the first tick only; the fixed Jump too.
	ENGINE_CHECK(at(3).down("Shoulder") == true && at(3).went_down("Shoulder") == true && at(3).was_pressed(Action::Jump));
	ENGINE_CHECK(at(4).down("Shoulder") == true && at(4).went_down("Shoulder") == false && at(5).is_held(Action::Jump));
	ENGINE_CHECK(at(6).down("Shoulder") == false && !at(6).is_held(Action::Jump));
	// Half the stick forward: half the axis, until the next stick statement.
	ENGINE_CHECK_NEAR(at(4).forward(), 0.5, 1e-6);
	ENGINE_CHECK_NEAR(at(5).forward(), 0.5, 1e-6);
	ENGINE_CHECK_NEAR(at(6).right(), -0.25, 1e-6);
	ENGINE_CHECK(at(6).forward() == 0.0 && at(7).right() == -0.25);
	// At the rim, forward: sprinting, pressed on the first tick; after the range, lifted.
	ENGINE_CHECK(at(8).down("Sprint") == true && at(8).went_down("Sprint") == true && at(9).went_down("Sprint") == false);
	ENGINE_CHECK(at(8).forward() == 1.0 && at(10).forward() == 0.0);
	// The other statements still drive on the same tick.
	ENGINE_CHECK(at(10).down("Sprint") == true);
	// The same text gives the same ticks.
	auto again = InputScript::parse("tick 2: touch \"Roll\"\ntick 4: stick move 0 0.5\n", InputScript::no_limit, names);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value().at(4).input.axes == at(4).axes);
	// A layout of the game's own: no button there, no touch.
	auto layout = std::make_shared<const TouchLayout>(TouchLayout{std::nullopt, std::nullopt, {{"Jump", 50, 50, false, false, 30, "J"}}});
	const auto no_roll = InputScript::parse("tick 1: touch \"Roll\"\n", InputScript::no_limit, names, layout);
	ENGINE_REQUIRE(!no_roll);
	ENGINE_CHECK(contains(no_roll.error().message, "line 1: there is no touch button for 'Roll': the game's are Jump"));
	const auto no_stick = InputScript::parse("tick 1: stick move 0 1\n", InputScript::no_limit, names, layout);
	ENGINE_REQUIRE(!no_stick);
	ENGINE_CHECK(contains(no_stick.error().message, "no stick"));
	// The shooter's fixed actions get the shooter's layout: USE is Interact, and there is no Shoulder button.
	const auto use = parse_ok("tick 1: touch Interact\n");
	ENGINE_CHECK(use.at(1).input.was_pressed(Action::Interact));
	ENGINE_CHECK(contains(parse_error("tick 1: touch Shoulder\n"), "no touch button for 'Shoulder': the game's are Fire, Jump, Reload, Interact"));
	for (const char *bad : {"tick 1: touch\n", "tick 1: stick move 0\n", "tick 1: stick aim 0 1\n", "tick 1: stick move 0 1.5\n"})
		ENGINE_CHECK(!InputScript::parse(bad, InputScript::no_limit, names));
}

ENGINE_TEST(input_file_mistakes_are_named_with_their_line)
{
	const auto check = [](const std::string& text, const std::string& start, const std::string& part, std::uint64_t last = InputScript::no_limit) {
		const auto message = parse_error(text, last);
		if (!message.starts_with(start) || !contains(message, part)) std::fprintf(stderr, "unexpected: %s\n", message.c_str());
		ENGINE_CHECK(message.starts_with(start));
		ENGINE_CHECK(contains(message, part));
	};
	check("tick 1: hold Fire\nhold Jump\n", "line 2: ", "expected 'tick <n>:");
	check("tick 1 hold Fire\n", "line 1: ", "expected 'tick <n>:");
	check("\n# c\ntick x: hold Fire\n", "line 3: ", "is not a tick");
	check("tick 0: hold Fire\n", "line 1: ", "count from 1");
	check("tick 9-3: hold Fire\n", "line 1: ", "ends before it starts");
	check("tick 5: hold Fire\ntick 4: hold Jump\n", "line 2: ", "tick order");
	check("tick 5: hold Fire\ntick 700: hold Jump\n", "line 2: ", "after the last tick, 600", 600);
	check("tick 5-601: hold Fire\n", "line 1: ", "after the last tick", 600);
	check("tick 5: hold Fly\n", "line 1: ", "there is no action 'Fly'");
	check("tick 5: hold movefoward\n", "line 1: ", "MoveForward, MoveBack");
	check("tick 5: jump Fire\n", "line 1: ", "is not hold, press, release or look");
	check("tick 5:\n", "line 1: ", "nothing after");
	check("tick 5: hold\n", "line 1: ", "needs an action");
	check("tick 5-9: press Jump\n", "line 1: ", "press takes one tick");
	check("tick 5: release Fire\n", "line 1: ", "Fire is not held on tick 5");
	check("tick 5: hold move_y 1\ntick 6: release move_x\n", "line 2: ", "move_x is not held on tick 6");
	check("tick 5: look 1\n", "line 1: ", "look takes two numbers");
	check("tick 5: look 1 nan\n", "line 1: ", "look takes two numbers");
	check("tick 5: hold move_y\n", "line 1: ", "move_y needs a value from -1 to 1");
	check("tick 5: hold move_x 2\n", "line 1: ", "move_x needs a value");
}

namespace {

// A small project with no camera: a floor, and an entity whose script declares properties and fails on its fifth tick,
// or runs the script given.
struct ScriptedProject {
	fs::path folder;

	explicit ScriptedProject(const std::string& name = "engine-headless-scripted", const std::string& lua = default_script())
		: folder(fs::temp_directory_path() / name)
	{
		fs::remove_all(folder);
		fs::create_directories(folder / "Assets" / "Scripts");
		std::ofstream(folder / "Game.project", std::ios::binary) << "ENGINE_PROJECT 1\nname \"Scripted\"\nstart_scene \"main.scene\"\n";
		std::ofstream(folder / "Assets" / "Scripts" / "Spinner.lua", std::ios::binary) << lua;
		SceneSnapshot scene;
		scene.next_id = 3;
		EntityRecord floor;
		floor.id = 1;
		floor.name = "Floor";
		floor.components.colliders = {ColliderComponent{}};
		EntityRecord spinner;
		spinner.id = 2;
		spinner.name = "Spinner";
		spinner.transform.position = {0, 1.5, -2};
		spinner.components.script = ScriptComponent{AssetRef{0x5c41e9a2u, "Scripts/Spinner.lua"}, {}};
		scene.entities = {floor, spinner};
		std::ofstream out(folder / "main.scene", std::ios::binary);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene)));
	}
	~ScriptedProject() { fs::remove_all(folder); }

	static std::string default_script()
	{
		return R"lua(local Spinner = {
	properties = {
		speed = 2.5,
		label = "a \"quoted\"\nlabel",
		offset = Vec3(1, 2, 3),
		on = true,
	},
}
function Spinner:tick(dt)
	self.speed = self.speed + 1
	if engine.ticks() == 5 then error("boom on tick 5") end
end
return Spinner
)lua";
	}
};

} // namespace

// Milestone 12, fix F3: an entity physics gave no body (here a hull of a flat model, which Box3D cannot make) hung in
// the air with only a Box3D line on stdout. The player lists it with the content problems and says it in the game log.
ENGINE_TEST(an_entity_physics_cannot_build_is_a_content_problem)
{
	const auto folder = fs::temp_directory_path() / "engine-headless-flat-hull";
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets");
	std::ofstream(folder / "Game.project", std::ios::binary) << "ENGINE_PROJECT 1\nname \"Flat\"\nstart_scene \"main.scene\"\n";
	std::ofstream(folder / "Assets" / "flat.obj", std::ios::binary) << "v 0 0 0\nv 1 0 0\nv 1 0 1\nv 0 0 1\nf 1 2 3\nf 1 3 4\n";
	{
		SceneSnapshot scene;
		scene.next_id = 2;
		EntityRecord plate;
		plate.id = 1;
		plate.name = "Plate";
		plate.transform.position = {0, 2, 0};
		plate.components.body = RigidBodyComponent{};
		plate.components.body->kind = BodyKind::Dynamic;
		ColliderComponent hull;
		hull.shape = ColliderShape::Hull;
		hull.model = AssetRef{0x0123456789abcdefull, "flat.obj"};
		plate.components.colliders = {hull};
		scene.entities = {plate};
		std::ofstream out(folder / "main.scene", std::ios::binary);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene)));
	}
	{
		auto game = open_folder(folder);
		HeadlessOptions options;
		options.ticks = 3;
		std::vector<std::string> said;
		options.message = [&](const std::string& m) { said.push_back(m); };
		std::ostringstream lines;
		ENGINE_REQUIRE(static_cast<bool>(run_headless(*game, options, lines)));
		const auto state = lines.str();
		ENGINE_CHECK(contains(state, "\"Physics: Plate: collider 0 rejected: Box3D cannot make a convex hull of its model's points, even with 16 corners\""));
		// Said once, in the game log's words.
		ENGINE_CHECK_EQ(std::ranges::count_if(said, [](const std::string& m) { return m.starts_with("Content: Physics: Plate: collider 0 rejected"); }), std::ptrdiff_t(1));
	}
	fs::remove_all(folder);
}

// Review of fix F3: a scene with many bodies physics cannot build names the first 32 and counts the rest, so a district
// of failing bodies neither floods the log and the state nor costs a search for each of them every frame.
ENGINE_TEST(many_entities_without_a_body_are_named_up_to_32_and_counted)
{
	const auto folder = fs::temp_directory_path() / "engine-headless-flat-hulls";
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets");
	std::ofstream(folder / "Game.project", std::ios::binary) << "ENGINE_PROJECT 1\nname \"Flat\"\nstart_scene \"main.scene\"\n";
	std::ofstream(folder / "Assets" / "flat.obj", std::ios::binary) << "v 0 0 0\nv 1 0 0\nv 1 0 1\nv 0 0 1\nf 1 2 3\nf 1 3 4\n";
	{
		SceneSnapshot scene;
		scene.next_id = 41;
		for (EntityId id = 1; id <= 40; ++id) {
			EntityRecord plate;
			plate.id = id;
			plate.name = "Plate " + std::to_string(100 + id);
			plate.transform.position = {double(id) * 2, 2, 0};
			plate.components.body = RigidBodyComponent{};
			plate.components.body->kind = BodyKind::Dynamic;
			ColliderComponent hull;
			hull.shape = ColliderShape::Hull;
			hull.model = AssetRef{0x0123456789abcdefull, "flat.obj"};
			plate.components.colliders = {hull};
			scene.entities.push_back(plate);
		}
		std::ofstream out(folder / "main.scene", std::ios::binary);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene)));
	}
	{
		auto game = open_folder(folder);
		HeadlessOptions options;
		options.ticks = 3;
		std::vector<std::string> said;
		options.message = [&](const std::string& m) { said.push_back(m); };
		std::ostringstream lines;
		ENGINE_REQUIRE(static_cast<bool>(run_headless(*game, options, lines)));
		const auto state = lines.str();
		// Plates 101 to 132 by name (the entities with the lowest ids), then a count of the other 8.
		ENGINE_CHECK(contains(state, "\"Physics: Plate 101: collider 0 rejected: Box3D cannot make a convex hull"));
		ENGINE_CHECK(contains(state, "\"Physics: Plate 132: collider 0 rejected"));
		ENGINE_CHECK(!contains(state, "Physics: Plate 133"));
		ENGINE_CHECK(contains(state, "\"Physics: 8 more entities have no body\""));
		ENGINE_CHECK_EQ(std::ranges::count_if(said, [](const std::string& m) { return m.starts_with("Content: Physics: "); }), std::ptrdiff_t(33));
	}
	fs::remove_all(folder);
}

ENGINE_TEST(the_state_has_script_properties_and_errors_with_their_text)
{
	ScriptedProject project;
	auto game = open_folder(project.folder);
	HeadlessOptions options;
	options.ticks = 10;
	std::vector<std::string> said;
	options.message = [&](const std::string& m) { said.push_back(m); };
	std::ostringstream lines;
	const auto ran = run_headless(*game, options, lines);
	ENGINE_REQUIRE(static_cast<bool>(ran));
	const auto state = lines.str();
	ENGINE_CHECK(contains(state, "\"game\":null"));
	ENGINE_CHECK(contains(state, "{\"id\":2,\"name\":\"Spinner\",\"parent\":0,\"position\":[0,1.5,-2],\"rotation\":[0,0,0,1],\"scale\":[1,1,1],\"world\":[0,1.5,-2]}"));
	// The script failed on tick 5, after adding 1 to its speed five times; the instance is stopped there.
	ENGINE_CHECK(contains(state, "\"properties\":{\"speed\":7.5,\"label\":\"a \\\"quoted\\\"\\nlabel\",\"offset\":[1,2,3],\"on\":true}"));
	ENGINE_CHECK(contains(state, "\"enabled\":false"));
	ENGINE_CHECK(contains(state, "\"script_error_count\":1"));
	ENGINE_CHECK(contains(state, "\"line\":11,\"message\":\"boom on tick 5\",\"callback\":\"tick\",\"entity\":2"));
	ENGINE_CHECK(contains(state, "Spinner:11: boom on tick 5\""));
	ENGINE_CHECK(std::ranges::any_of(said, [](const std::string& m) { return contains(m, "boom on tick 5"); }));
	// The project has no camera: the frame's content problem is in the state, not only on stderr.
	ENGINE_CHECK(contains(state, "\"issue_count\":0,\"issues\":[],\"content_problems\":[\"The scene has no primary camera; looking from above the origin instead\"],\"physics_error\":\"\"}"));
}

namespace {

std::size_t occurrences(const std::string& text, const std::string& part)
{
	std::size_t count = 0;
	for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) ++count;
	return count;
}

} // namespace

ENGINE_TEST(issues_that_come_every_tick_list_only_the_newest_64)
{
	// A script that asks each tick for a scene the game does not have: one issue a tick, all the run long.
	ScriptedProject project("engine-headless-issues", "local Asker = {}\nfunction Asker:tick(dt)\n\tengine.game.load_scene(\"missing.scene\")\nend\nreturn Asker\n");
	auto game = open_folder(project.folder);
	HeadlessOptions options;
	options.ticks = 100;
	options.state_every = 1;
	std::ostringstream out;
	ENGINE_REQUIRE(static_cast<bool>(run_headless(*game, options, out)));
	const auto issues = game->run().issues().size();
	ENGINE_CHECK(issues >= 90);
	const auto lines = lines_of(out.str());
	ENGINE_REQUIRE(lines.size() == 100);
	const auto& last = lines.back();
	ENGINE_CHECK(contains(last, "\"issue_count\":" + std::to_string(issues) + ",\"issues\":[\"load_scene(\\\"missing.scene\\\")"));
	ENGINE_CHECK_EQ(occurrences(last, "load_scene(\\\"missing.scene\\\")"), std::size_t{64});
	// Lines stop growing once 64 are listed.
	ENGINE_CHECK_EQ(lines[90].size(), lines[95].size());
}

ENGINE_TEST(text_that_is_not_utf8_is_written_as_valid_utf8)
{
	// A script's property and its error message holding bytes that are not UTF-8.
	ScriptedProject project("engine-headless-utf8", "local Bytes = { properties = { label = \"ok\" } }\nfunction Bytes:tick(dt)\n\tself.label = \"caf\\195\\169 \" .. "
													"string.char(200)\n\tif engine.ticks() == 3 then error(\"bad \" .. string.char(255)) end\nend\nreturn Bytes\n");
	auto game = open_folder(project.folder);
	HeadlessOptions options;
	options.ticks = 5;
	std::ostringstream out;
	ENGINE_REQUIRE(static_cast<bool>(run_headless(*game, options, out)));
	const auto state = out.str();
	ENGINE_CHECK(contains(state, "\"label\":\"caf\xC3\xA9 \xEF\xBF\xBD\""));
	ENGINE_CHECK(contains(state, "\"message\":\"bad \xEF\xBF\xBD\""));
	ENGINE_CHECK(state.find('\xFF') == std::string::npos && state.find('\xC8') == std::string::npos);
}

ENGINE_TEST(an_input_file_may_start_with_a_byte_order_mark)
{
	const auto script = parse_ok("\xEF\xBB\xBFtick 1-10: hold MoveForward\r\ntick 4: press Jump\r\n");
	ENGINE_CHECK(script.at(1).input.is_held(Action::MoveForward) && script.at(10).input.is_held(Action::MoveForward));
	ENGINE_CHECK(script.at(4).input.was_pressed(Action::Jump));
	// Only at the start: elsewhere it is a mistake on its line.
	const auto message = parse_error("tick 1: hold Fire\n\xEF\xBB\xBFtick 2: hold Jump\n");
	ENGINE_CHECK(message.starts_with("line 2: "));
}

ENGINE_TEST(the_input_file_example_in_player_md_is_accepted)
{
	const auto doc = file_text(fs::path(GAMEENGINE_DOCS_DIR) / "PLAYER.md");
	const auto section = doc.find("### The input file");
	ENGINE_REQUIRE(section != std::string::npos);
	const auto open = doc.find("```\n", section);
	ENGINE_REQUIRE(open != std::string::npos);
	const auto close = doc.find("```", open + 4);
	ENGINE_REQUIRE(close != std::string::npos);
	const auto example = doc.substr(open + 4, close - open - 4);
	ENGINE_CHECK(contains(example, "tick 1-150: hold MoveForward"));
	const auto script = parse_ok(example, 200);
	ENGINE_CHECK(script.at(30).input.is_held(Action::Sprint) && !script.at(95).input.is_held(Action::Sprint));
	ENGINE_CHECK(script.at(60).look_x == 2.5 && script.at(61).look_x == 0);
	ENGINE_CHECK(script.at(120).input.is_held(Action::MoveBack));
	// Milestone 11: the touch statements, on the shooter's layout.
	ENGINE_CHECK(script.at(182).input.was_pressed(Action::Jump) && script.at(186).input.is_held(Action::Reload));
	ENGINE_CHECK_NEAR(script.at(192).input.axis("move_y").value_or(0), 0.5, 1e-6);
	// Milestone 14: a phone's tap and buttons.
	ENGINE_CHECK(script.at(197).input.tap.has_value() && script.at(198).input.line.has_value() && script.at(200).input.line.has_value());
}

// Milestone 11, slice 3b: the state lists every animator with its graph's state, clip, fading clip and parameters. The
// Third Person template's Mannequin on a graph fed by its character, walked and jumped from an input file: the same
// JSON twice, and the graph seen leaving idle, in the air and fed this tick's speed.
ENGINE_TEST(the_state_lists_animators_with_their_graph_and_repeats_byte_for_byte)
{
	const auto project = fs::temp_directory_path() / "engine-headless-animators";
	fs::remove_all(project);
	fs::copy(fs::path(GAMEENGINE_SAMPLES_DIR).parent_path() / "Templates" / "ThirdPerson" / "Project", project, fs::copy_options::recursive);
	fs::create_directories(project / "Assets" / "Animation");
	std::ofstream(project / "Assets" / "Animation" / "Walk.animgraph", std::ios::binary)
		<< "ENGINE_ANIMGRAPH 1\nparam speed float 0 from character.speed\nparam grounded bool 1 from character.grounded\n"
		   "param roll trigger\nstart idle\nstate idle clip \"Idle_Loop\"\nstate move blend1d speed sync 1\n"
		   "point move 0.3 \"Walk_Loop\"\npoint move 3.5 \"Jog_Fwd_Loop\"\nstate air clip \"Jump_Loop\"\n"
		   "transition any air when grounded == 0\ntransition idle move when speed > 0.3\ntransition move idle when speed <= 0.3\n"
		   "transition air idle when grounded\n";
	AssetRef graph;
	{
		auto db = assets::AssetDatabase::open(project / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto meta = db.value().find(std::string_view("Animation/Walk.animgraph"));
		ENGINE_REQUIRE(meta.has_value());
		graph = AssetRef{meta->id.value, "Animation/Walk.animgraph"};
	}
	const auto level = project / "Scenes" / "level.scene";
	SceneSnapshot scene;
	{
		std::ifstream in(level, std::ios::binary);
		auto read = read_scene(in);
		ENGINE_REQUIRE(static_cast<bool>(read));
		scene = std::move(read.value());
	}
	for (auto& e : scene.entities)
		if (e.name == "Player") {
			ENGINE_REQUIRE(e.components.animator.has_value());
			e.components.animator->graph = graph;
			e.components.script.reset(); // Without CharacterAnimation.lua: the graph alone, no roll trigger.
		}
	{
		std::ofstream out(level, std::ios::binary | std::ios::trunc);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene)));
	}
	const auto run = [&] {
		auto game = open_folder(project);
		HeadlessOptions options;
		options.ticks = 120;
		options.state_every = 10;
		options.input = parse_ok("tick 20-80: hold MoveForward\ntick 60: press Jump\n", options.ticks);
		std::ostringstream lines;
		ENGINE_REQUIRE(static_cast<bool>(run_headless(*game, options, lines)));
		return lines.str();
	};
	const auto first = run(), second = run();
	ENGINE_CHECK(first == second);
	const auto lines = lines_of(first);
	ENGINE_REQUIRE(lines.size() == 12);
	// The animators come after the scripts, before the script errors.
	for (const auto& line : lines) {
		const auto at = line.find("\"animators\":[{\"entity\":8,\"name\":\"Player\",\"state\":\"");
		ENGINE_REQUIRE(at != std::string::npos);
		ENGINE_CHECK(line.find("\"scripts\":[") < at && at < line.find("\"script_error_count\":"));
		ENGINE_CHECK(contains(line, "\"parameters\":{\"speed\":"));
		ENGINE_CHECK(contains(line, ",\"grounded\":true,\"roll\":false}") || contains(line, ",\"grounded\":false,\"roll\":false}"));
		ENGINE_CHECK(contains(line, "\"fading_from\":\"") && contains(line, "\"fade\":"));
	}
	// Fed this tick's speed: 0 standing, more than a walk while held forward, and the state follows it in the same tick
	// (the graph is in move only above 0.3 m/s: it leaves it in the tick the speed drops).
	const auto number_after = [](const std::string& line, const std::string& key) {
		const auto at = line.find(key);
		ENGINE_REQUIRE(at != std::string::npos);
		return std::stod(line.substr(at + key.size()));
	};
	for (std::size_t i = 0; i < lines.size(); ++i) {
		const int tick = int(i + 1) * 10;
		const double speed = number_after(lines[i], "\"parameters\":{\"speed\":");
		if (tick <= 10) ENGINE_CHECK_EQ(speed, 0.0);
		if (tick >= 40 && tick <= 80) ENGINE_CHECK(speed > 1.0);
		if (contains(lines[i], "\"state\":\"move\"")) ENGINE_CHECK(speed > 0.3);
	}
	ENGINE_CHECK(contains(lines[0], "\"state\":\"idle\",\"clip\":\"Idle_Loop\""));
	ENGINE_CHECK(contains(first, "\"state\":\"move\",\"clip\":\"Walk_Loop\"") || contains(first, "\"state\":\"move\",\"clip\":\"Jog_Fwd_Loop\""));
	ENGINE_CHECK(contains(first, "\"state\":\"air\",\"clip\":\"Jump_Loop\""));
	ENGINE_CHECK(!contains(first, "content_problems\":[\""));
	fs::remove_all(project);
}

#if defined(GAMEENGINE_REFERENCE_JSON_DIR)
namespace {
// Plays the recorded cases and compares each with its reference; `place` says where a case's project is played from.
void play_the_references(const std::function<fs::path(const fs::path&)>& place)
{
	// The Physics Shooter, the horde arena and Third Person, idle and with input, give the JSON they gave before
	// Milestone 12 changed anything (docs/evidence/m12-baseline/reference_json, recorded by record_references.py).
	const fs::path folder = GAMEENGINE_REFERENCE_JSON_DIR, root = fs::path(GAMEENGINE_TESTS_DIR).parent_path();
	std::istringstream cases(file_text(folder / "cases.txt"));
	int compared = 0;
	for (std::string line; std::getline(cases, line);) {
		if (line.empty() || line[0] == '#') continue;
		std::istringstream fields(line);
		std::string name, project, input;
		HeadlessOptions options;
		std::string scene;
		fields >> name >> project >> scene >> options.ticks >> options.state_every >> input;
		ENGINE_REQUIRE(static_cast<bool>(fields));
		auto files = open_game_folder(place(root / project));
		ENGINE_REQUIRE(static_cast<bool>(files));
		files.value().settings.start_scene = scene; // As --scene does.
		auto game = PlayerGame::open(std::move(files.value()));
		ENGINE_REQUIRE(static_cast<bool>(game));
		if (input != "-") {
			auto parsed = InputScript::parse(file_text(root / input), options.ticks, game.value()->input_bindings(), game.value()->touch_layout());
			ENGINE_REQUIRE(static_cast<bool>(parsed));
			options.input = std::move(parsed.value());
		}
		std::ostringstream state;
		ENGINE_REQUIRE(static_cast<bool>(run_headless(*game.value(), options, state)));
		const std::string made = state.str(), reference = file_text(folder / (name + ".json"));
		ENGINE_REQUIRE(!reference.empty());
		const auto hash = [](const std::string& text) {
			return assets::to_hex(assets::sha256({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}));
		};
		// The stored file is what was recorded (its hash is listed beside it), and the run gives the same bytes.
		ENGINE_CHECK(contains(file_text(folder / "SHA256SUMS"), hash(reference) + "  " + name + ".json"));
		if (hash(made) != hash(reference)) {
			const auto at = std::size_t(std::ranges::mismatch(made, reference).in1 - made.begin());
			const auto from = at < 60 ? 0 : at - 60;
			engine::test::report_failure(__FILE__, __LINE__, name + ": differs from its reference at byte " + std::to_string(at) + ": ..." +
				made.substr(from, 160) + "... instead of ..." + reference.substr(from, 160) + "...");
		}
		++compared;
	}
	ENGINE_CHECK_EQ(compared, 6);
}
} // namespace

ENGINE_TEST(reference_json_unchanged)
{
	play_the_references([](const fs::path& project) { return project; });
}

// Milestone 12, slice 3: levels of detail are for drawing. The same games, with levels asked for in every model's .meta,
// give the same bytes.
ENGINE_TEST(levels_of_detail_do_not_change_the_json)
{
	const fs::path copies = fs::temp_directory_path() / "engine_headless_levels_of_detail";
	fs::remove_all(copies);
	std::size_t models = 0;
	play_the_references([&](const fs::path& project) {
		const fs::path copy = copies / assets::to_hex(assets::sha256({reinterpret_cast<const std::uint8_t*>(project.string().data()), project.string().size()})).substr(0, 8);
		if (fs::exists(copy)) return copy;
		fs::create_directories(copies);
		fs::copy(project, copy, fs::copy_options::recursive);
		for (const auto& entry : fs::recursive_directory_iterator(copy)) {
			const auto extension = entry.path().extension();
			if (extension != ".glb" && extension != ".obj") continue;
			auto meta = assets::parse_meta(file_text(entry.path().string() + ".meta"));
			ENGINE_REQUIRE(static_cast<bool>(meta));
			ENGINE_CHECK_EQ(meta.value().settings.lod_count, 1u); // None of them asks by itself.
			meta.value().settings.lod_count = 4;
			meta.value().settings.lod_error = 0.05f;
			std::ofstream(entry.path().string() + ".meta", std::ios::binary) << assets::write_meta(meta.value());
		}
		auto database = assets::AssetDatabase::open(copy / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(database));
		ENGINE_REQUIRE(static_cast<bool>(database.value().scan()));
		for (const auto& asset : database.value().assets()) {
			if (asset.type != assets::AssetType::Mesh) continue;
			const auto mesh = database.value().load_mesh(asset.id);
			ENGINE_REQUIRE(static_cast<bool>(mesh));
			ENGINE_CHECK(!mesh.value().data->levels.empty()); // They are made, so the comparison means something.
			++models;
		}
		return copy;
	});
	ENGINE_CHECK_EQ(models, std::size_t(4)); // The mannequin, the bottle; the mannequin and the rock.
	fs::remove_all(copies);
}
#endif

#if defined(GAMEENGINE_PROOF_PROJECT)
namespace {
struct FlowRun {
	std::string error, state;
	std::vector<std::string> said;
};
// The flow's room played with this input: "" when all went well, else why the run ended.
FlowRun play_flow(const test::FlowProject& project, const std::string& input, std::uint64_t ticks)
{
	auto game = project.open();
	HeadlessOptions options;
	options.ticks = ticks;
	options.state_every = 60;
	options.input = parse_ok(input, ticks);
	FlowRun out;
	options.message = [&](const std::string& m) { out.said.push_back(m); };
	std::ostringstream lines;
	if (const auto ran = run_headless(*game, options, lines); !ran) out.error = ran.error().message;
	out.state = lines.str();
	return out;
}
} // namespace

// Milestone 14, slice 2b: an input file says who uses what, and what must then be true.
ENGINE_TEST(an_input_file_uses_things_and_says_what_it_expects)
{
	const test::FlowProject project("engine-headless-flow", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE);
	const std::string input = "tick 10: use \"chair\" sit\n"
							  "tick 10: use \"chair\" sit as \"Ann\" # she is told so\n"
							  "tick 10: expect actor \"Ann\" refused is in_use\n"
							  "tick 10: expect actor step is approach\n"
							  "tick 10: expect actor object is chair\n"
							  "tick 300: expect actor posture is sitting\n"
							  "tick 300: expect object \"chair\" spot is near\n"
							  "tick 310: press MoveForward\n"
							  "tick 311: expect actor step is leave\n"
							  "tick 311: expect actor action is none within 200 ticks\n"
							  "tick 480: expect object \"chair\" spot is out\n"
							  "tick 480: expect actor hands is clean\n"
							  "tick 490: use \"drawer\" open\n"
							  "tick 490: expect object \"drawer\" drawer is open within 200 ticks\n";
	const auto first = play_flow(project, input, 700), second = play_flow(project, input, 700);
	if (!first.error.empty()) std::fprintf(stderr, "%s\n", first.error.c_str());
	ENGINE_CHECK(first.error.empty());
	ENGINE_CHECK(first.state == second.state);
	ENGINE_CHECK(std::ranges::find(first.said, "line 2: Ann did not begin 'sit' on \"chair\": in_use, Somebody else is using it") != first.said.end());
	const auto lines = lines_of(first.state);
	ENGINE_REQUIRE(lines.size() == 12);
	ENGINE_CHECK(contains(lines[4], "\"interactions\":{\"actors\":[{\"entity\":79,\"name\":\"Player\",\"posture\":\"sitting\",\"body\":{\"object\":\"chair\",\"entity\":27,\"action\":\"sit\",\"step\":\"loop\""));
	ENGINE_CHECK(contains(lines[4], "\"name\":\"Ann\",\"posture\":\"standing\",\"body\":null,\"hands\":null,\"holding\":{\"left\":null,\"right\":null},\"states\":{\"hands\":\"clean\"},\"refused\":{\"why\":\"in_use\",\"text\":\"Somebody else is using it\"}}"));
	ENGINE_CHECK(contains(lines[4], "\"key\":\"chair\",\"states\":{\"spot\":\"near\"},\"reserved\":[{\"what\":\"state\",\"name\":\"spot\",\"actor\":79}"));
	ENGINE_CHECK(contains(lines.back(), "\"key\":\"drawer\",\"states\":{\"drawer\":\"open\",\"lock\":\"unlocked\"},\"reserved\":[]"));
}

// Milestone 14, slice 3a: what is in the hands is in the state, and who a script destroys lays it on the floor.
ENGINE_TEST(what_is_held_is_in_the_state_and_left_behind_by_who_is_destroyed)
{
	// By a script, or killed: then the game's rules remove her.
	for (const std::string end : {"destroy()", "damage(1000)"}) {
		const test::FlowProject project("engine-headless-held", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE, [&](SceneSnapshot& scene) {
			namespace fs = std::filesystem;
			const auto assets = fs::temp_directory_path() / "engine-headless-held" / "Assets";
			fs::copy_file(fs::path(GAMEENGINE_PROOF_PROJECT) / "Assets/objects/folder.object", assets / "Objects/folder.object");
			std::ofstream(assets / "Objects/folder.object.meta", std::ios::binary) << "version = 1\nid = 5c0a1e5000000002\n";
			std::ofstream(assets / "Destroys.lua", std::ios::binary) << "local Destroys = {}\nfunction Destroys:tick(dt)\n  self.n = (self.n or 0) + 1\n"
				"  if self.n == 700 then engine.find(\"Ann\"):" + end + " end\nend\nreturn Destroys\n";
			std::ofstream(assets / "Destroys.lua.meta", std::ios::binary) << "version = 1\nid = 5c0a1e5000000001\n";
			for (auto& e : scene.entities) {
				if (e.name == "Ann") e.components.behaviors.push_back({"health", {{"max", 50}}});
				if (e.name != "Folder") continue;
				InteractComponent i;
				i.object = {0x5c0a1e5000000002u, "Objects/folder.object"};
				i.key = "folder";
				e.components.interact = i;
			}
			EntityRecord destroyer;
			destroyer.id = scene.next_id++;
			destroyer.name = "Destroyer";
			ScriptComponent script;
			script.script = {0x5c0a1e5000000001u, "Destroys.lua"};
			destroyer.components.script = script;
			scene.entities.push_back(destroyer);
		});
		const std::string input = "tick 5: expect object \"folder\" held is no\n"
								  "tick 10: use \"folder\" take as \"Ann\"\n"
								  "tick 10: expect object \"folder\" held is yes within 600 ticks\n"
								  "tick 650: expect actor \"Ann\" left_hand is folder\n"
								  "tick 650: expect actor \"Ann\" right_hand is none\n"
								  "tick 699: expect object \"folder\" held is yes\n"
								  "tick 702: expect object \"folder\" held is no\n"
								  "tick 702: expect object \"folder\" place is none\n"
								  "tick 702: expect \"Folder\" y below 0.02\n"
								  "tick 702: expect \"Folder\" y above 0\n"
								  "tick 710: expect no error\n"
								  "tick 721: use \"folder\" take\n" // And from the floor somebody else has it.
								  "tick 721: expect object \"folder\" held is yes within 600 ticks\n"
								  "tick 1330: expect actor left_hand is folder\n";
		const auto first = play_flow(project, input, 1380), second = play_flow(project, input, 1380);
		if (!first.error.empty()) std::fprintf(stderr, "%s\n", first.error.c_str());
		ENGINE_CHECK(first.error.empty());
		ENGINE_CHECK(first.state == second.state);
		const auto lines = lines_of(first.state);
		ENGINE_REQUIRE(lines.size() == 23);
		ENGINE_CHECK(contains(lines[10], "\"holding\":{\"left\":\"folder\",\"right\":null}"));
		ENGINE_CHECK(contains(lines[10], "\"held_by\":") && !contains(lines[10], "\"held_by\":null"));
		ENGINE_CHECK(contains(lines[11], "\"held_by\":null,\"lies_in\":null"));
	}
}

// Milestone 14, slice 2d: the same with nothing but the keys: what they are for, what the list says and what the state says of it. A
// script sees no press that was for a thing, and every other.
ENGINE_TEST(the_keys_use_what_is_in_front_and_scripts_see_only_what_is_left)
{
	const test::FlowProject project("engine-headless-choose", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE, [](SceneSnapshot& scene) {
		const auto assets = std::filesystem::temp_directory_path() / "engine-headless-choose" / "Assets";
		std::ofstream(assets / "Presses.lua", std::ios::binary) << "local Presses = {}\nfunction Presses:tick(dt)\n  local p = self.entity.position\n"
			"  if engine.input.pressed(\"Interact\") then self.entity.position = p + Vec3(1, 0, 0) end\n"
			"  if engine.input.held(\"Interact\") then self.entity.position = self.entity.position + Vec3(0, 0, 1) end\nend\nreturn Presses\n";
		std::ofstream(assets / "Presses.lua.meta", std::ios::binary) << "version = 1\nid = 5c0a1e5000000001\n";
		EntityRecord counter;
		counter.id = scene.next_id++;
		counter.name = "Presses";
		counter.transform.position = {0, 50, 0};
		ScriptComponent script;
		script.script = {0x5c0a1e5000000001u, "Presses.lua"};
		counter.components.script = script;
		scene.entities.push_back(counter);
	});
	const std::string input = "tick 5: look 3000 0\n"
							  "tick 10: expect actor target is none\n"
							  "tick 10-14: hold Interact\n" // Nothing near: the script's.
							  "tick 16: expect \"Presses\" x is 1\n"
							  "tick 16: expect \"Presses\" z is 5\n"
							  "tick 20: look -3000 0\n"
							  "tick 25-60: axis move_x -1\n"
							  "tick 80: expect actor target is chair\n"
							  "tick 80: expect actor marked is sit\n"
							  "tick 81: interact\n"
							  "tick 81-90: hold Interact\n"
							  "tick 81: expect actor posture is sitting within 400 ticks\n"
							  "tick 82: expect actor object is chair\n"
							  "tick 95: expect \"Presses\" x is 1\n"
							  "tick 95: expect \"Presses\" z is 5\n"
							  "tick 500: expect actor way_out is \"Stand up\"\n"
							  "tick 501: interact\n"
							  "tick 502: expect actor step is leave\n"
							  "tick 502: expect actor posture is standing within 300 ticks\n"
							  "tick 840: expect \"Presses\" x is 1\n";
	const auto first = play_flow(project, input, 840), second = play_flow(project, input, 840);
	if (!first.error.empty()) std::fprintf(stderr, "%s\n", first.error.c_str());
	ENGINE_CHECK(first.error.empty());
	ENGINE_CHECK(first.state == second.state);
	const auto lines = lines_of(first.state);
	ENGINE_REQUIRE(lines.size() == 14);
	ENGINE_CHECK(contains(lines[7], "\"way_out\":{\"text\":\"Stand up\",\"marked\":"));
	ENGINE_CHECK(contains(lines[7], "\"suspended\":false"));
	ENGINE_CHECK(contains(lines[0], "\"target\":"));
	const auto twice = parse_error("tick 5: interact next now\n");
	ENGINE_CHECK(contains(twice, "interact stands alone, or with next"));
	const auto range = parse_error("tick 5-9: interact\n");
	ENGINE_CHECK(contains(range, "interact takes one tick"));
}

// Slice 2e: a finger on a line's own button, on the way out's, and a tap on the thing itself.
ENGINE_TEST(buttons_and_taps_of_a_screen_come_from_an_input_file)
{
	const test::FlowProject project("engine-headless-touch", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE);
	const std::string input = "tick 25-60: axis move_x -1\n"
							  "tick 80: expect actor target is chair\n"
							  "tick 81: interact \"sit\"\n"
							  "tick 81: expect actor posture is sitting within 400 ticks\n"
							  "tick 500: interact leave\n"
							  "tick 502: expect actor step is leave\n"
							  "tick 502: expect actor posture is standing within 300 ticks\n"
							  "tick 850: interact \"fly\"\n"
							  "tick 852: expect actor action is none\n";
	const auto first = play_flow(project, input, 860), second = play_flow(project, input, 860);
	if (!first.error.empty()) std::fprintf(stderr, "%s\n", first.error.c_str());
	ENGINE_CHECK(first.error.empty());
	ENGINE_CHECK(first.state == second.state);

	const auto parsed = InputScript::parse("tick 7: tap 0.1 -0.2\ntick 8: interact leave\ntick 9: interact \"sit\"\n", 20);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	const auto& script = parsed.value();
	ENGINE_CHECK(!script.empty());
	const auto tapped = script.at(7).input, left = script.at(8).input, sat = script.at(9).input, after = script.at(10).input;
	ENGINE_REQUIRE(tapped.tap.has_value() && left.line.has_value() && sat.line.has_value());
	ENGINE_CHECK((*tapped.tap == gameplay::ScreenPoint{0.1, -0.2}));
	ENGINE_CHECK((*left.line == gameplay::TouchedLine{}));
	ENGINE_CHECK((*sat.line == gameplay::TouchedLine{0, "sit"}));
	ENGINE_CHECK(!after.tap && !after.line);
	const auto one = parse_error("tick 5: tap 0.1\n"), above = parse_error("tick 5: tap 0 1.5\n"), range = parse_error("tick 5-9: tap 0 0\n");
	ENGINE_CHECK(contains(one, "tap takes a place in the picture"));
	ENGINE_CHECK(contains(above, "up is -1 to 1"));
	ENGINE_CHECK(contains(range, "tap takes one tick"));
	const auto two = parse_error("tick 5: interact \"sit\" now\n"), empty = parse_error("tick 5: interact \"\"\n");
	ENGINE_CHECK(contains(two, "interact stands alone"));
	ENGINE_CHECK(contains(empty, "interact stands alone"));
}

ENGINE_TEST(an_expectation_that_fails_ends_a_headless_run_and_says_what_was_there)
{
	const test::FlowProject project("engine-headless-flow-fails", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE);
	const auto fails = [&](const std::string& input, const std::string& start, const std::string& part) {
		const auto run = play_flow(project, input, 120);
		if (!run.error.starts_with(start) || !contains(run.error, part)) std::fprintf(stderr, "unexpected: %s\n", run.error.c_str());
		ENGINE_CHECK(run.error.starts_with(start) && contains(run.error, part));
		return run;
	};
	const auto run = fails("tick 5: use \"chair\" sit\ntick 30: expect object \"chair\" spot is near\n", "line 2: tick 30: expected object \"chair\" spot is near; it was \"out\"", "");
	ENGINE_CHECK(lines_of(run.state).back().starts_with("{\"tick\":30,")); // The state it ended with, and no tick more.
	fails("tick 5: use \"chair\" sit as \"Ann\"\ntick 6: use \"chair\" sit\ntick 6: expect actor posture is sitting within 20 ticks\n", "line 3: tick 26: expected actor posture is sitting at some tick from 6 to 26; it was \"standing\"",
		"the last thing it was to do did not happen: in_use, \"Somebody else is using it\"");
	// What the scene does not have is a mistake, and told with what it has.
	fails("tick 5: use \"chir\" sit\n", "line 1: there is no object with the key \"chir\"", "did you mean \"chair\"?");
	fails("tick 5: use \"bench\" sit\n", "line 1: there is no object with the key \"bench\": there are \"chair\", \"drawer\", \"bell\"", "");
	fails("tick 5: use \"chair\" sitt\n", "line 1: the object \"chair\" has no action 'sitt': it has sit", "did you mean \"sit\"?");
	fails("tick 5: use \"chair\" sit as \"Anne\"\n", "line 1: there is no character named \"Anne\"", "did you mean \"Ann\"?");
	fails("tick 5: expect object \"chir\" spot is near\n", "line 1: tick 5: there is no object with the key \"chir\"", "chair");
	fails("tick 5: expect object \"chair\" sopt is near\n", "line 1: tick 5: the object \"chair\" has no 'sopt': it has spot", "");
	fails("tick 5: expect object \"chair\" spot is under\n", "line 1: tick 5: 'spot' of the object \"chair\" is never \"under\": its values are out, near", "");
	fails("tick 5: expect actor mood is good\n", "line 1: tick 5: \"Player\" has no 'mood'", "posture");
	// Other checks of a script test do here too.
	fails("tick 5: expect \"Player\" y above 3\n", "line 1: tick 5: expected \"Player\" y above 3; it was ", "");
	// A scene without anything to use.
	auto game = open_folder(sample);
	HeadlessOptions options;
	options.ticks = 10;
	options.input = parse_ok("tick 5: use \"chair\" sit\n", 10);
	std::ostringstream lines;
	const auto ran = run_headless(*game, options, lines);
	ENGINE_REQUIRE(!ran);
	ENGINE_CHECK(contains(ran.error().message, "line 1: the scene has nothing that can be used"));
}
#endif

ENGINE_TEST(mistakes_in_use_and_expect_lines_are_named_with_their_line)
{
	const auto check = [](const std::string& text, const std::string& part, std::uint64_t last = InputScript::no_limit) {
		const auto message = parse_error(text, last);
		if (!message.starts_with("line 2: ") || !contains(message, part)) std::fprintf(stderr, "unexpected: %s\n", message.c_str());
		ENGINE_CHECK(message.starts_with("line 2: ") && contains(message, part));
	};
	const std::string before = "tick 1: hold Fire\n";
	check(before + "tick 5: use \"chair\"\n", "use takes an object's key and one of its actions");
	check(before + "tick 5: use \"chair\" sit Ann\n", "use takes an object's key");
	check(before + "tick 5: use \"chair\" sit for \"Ann\"\n", "use takes an object's key");
	check(before + "tick 5: use \"chair sit\n", "missing its closing");
	check(before + "tick 5-9: use \"chair\" sit\n", "use takes one tick");
	check(before + "tick 5: expect\n", "nothing after 'expect'");
	check(before + "tick 5: expect object drawer is open\n", "'object' needs the object's key in quotes");
	check(before + "tick 5: expect object \"drawer\"\n", "one of the object's states");
	check(before + "tick 5: expect actor\n", "'actor' needs posture");
	check(before + "tick 90: expect actor posture is sitting within 60 ticks\n", "decided on tick 150, after the last tick, 120 (--ticks)", 120);
	ENGINE_CHECK(!parse_ok(before + "tick 100000: expect game score is 3\n").checks().empty()); // No ten minutes here.
}
