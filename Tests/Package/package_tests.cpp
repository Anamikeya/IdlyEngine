// Cooking (Milestone 7, slice 2): what the sample's scenes use and only that, gathered into a pack that plays it; the same
// bytes from the same project; references to nothing named with where they are; references only a redirector finds
// pointed at the asset itself; and scripts bringing what they require. Real asset database, scene files and runtime.
#include "engine/test/test.h"

#include <engine/assets/asset_database.h>
#include <engine/assets/content_pack.h>
#include <engine/package/cook.h>
#include <engine/runtime/frame_parts.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/scene_view.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::package;
namespace fs = std::filesystem;

namespace {

const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";

bool has(const std::vector<std::string>& list, const std::string& item) { return std::find(list.begin(), list.end(), item) != list.end(); }
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

runtime::ProjectSettings settings_of(const fs::path& project)
{
	const auto read = runtime::read_project_settings(project);
	ENGINE_REQUIRE(static_cast<bool>(read));
	return read.value();
}

// The sample's project, in a folder of the test's own: its assets, its scene and its settings.
fs::path copy_sample(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-cook-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	fs::copy(sample / "Assets", folder / "Assets", fs::copy_options::recursive);
	fs::copy_file(sample / "physics_shooter.scene", folder / "physics_shooter.scene");
	fs::copy_file(sample / "Game.project", folder / "Game.project");
	return folder;
}

SceneSnapshot read_snapshot(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	auto read = read_scene(in);
	ENGINE_REQUIRE(static_cast<bool>(read));
	return read.value();
}

void write_snapshot(const fs::path& file, const SceneSnapshot& snapshot)
{
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	ENGINE_REQUIRE(static_cast<bool>(write_scene(out, snapshot)));
}

EntityRecord& entity_named(SceneSnapshot& snapshot, const std::string& name)
{
	const auto found = std::find_if(snapshot.entities.begin(), snapshot.entities.end(), [&](const EntityRecord& e) { return e.name == name; });
	ENGINE_REQUIRE(found != snapshot.entities.end());
	return *found;
}

const assets::PackFile* file_in(const CookPlan& plan, const std::string& path)
{
	const auto found = std::find_if(plan.files.begin(), plan.files.end(), [&](const assets::PackFile& f) { return f.path == path; });
	return found == plan.files.end() ? nullptr : &*found;
}

std::string text_of(const assets::PackFile& f)
{
	if (const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&f.content)) return {bytes->begin(), bytes->end()};
	std::ifstream in(std::get<fs::path>(f.content), std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<std::uint8_t> file_bytes(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

ENGINE_TEST(the_sample_cooks_to_what_its_scene_uses)
{
	const auto plan = plan_cook(sample, settings_of(sample));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(plan.scenes == (std::vector<std::string>{"physics_shooter.scene"}));
	ENGINE_CHECK(plan.fixed.empty());
	for (const char* used : {"models/Mannequin.glb", "models/WaterBottle.glb", "environments/sky_1k.hdr", "Scripts/Gate.lua", "Scripts/Button.lua",
		     "effects/sparks.effect", "effects/muzzle_flash.effect", "materials/vault_gate.material", "materials/concrete_floor.material", "textures/floor_base.jpg",
		     "textures/floor_normal.jpg", "textures/floor_arm.jpg"})
		ENGINE_CHECK(has(plan.assets, used));
	// The other scenes' assets, and the scripts the scene does not run, stay out.
	for (const char* left : {"Scripts/Mover.lua", "Scripts/Pickup.lua", "Scripts/BonusZone.lua", "materials/stress_mover.material", "effects/stress_fountain_glow.effect",
		     "materials/test_m0.material"})
		ENGINE_CHECK(has(plan.unused, left));
	// Every catalogued asset is one or the other, never both.
	auto db = assets::AssetDatabase::open(sample / "Assets");
	ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
	ENGINE_CHECK_EQ(plan.assets.size() + plan.unused.size(), db.value().assets().size());
	for (const auto& a : plan.assets) ENGINE_CHECK(!has(plan.unused, a));
	// The pack's files: settings, the scene, each asset and the .meta it has.
	ENGINE_CHECK(file_in(plan, "Game.project") && file_in(plan, "physics_shooter.scene") && !file_in(plan, "stress_test.scene"));
	for (const auto& meta : db.value().assets()) {
		if (!has(plan.assets, meta.path)) continue;
		ENGINE_CHECK(file_in(plan, "Assets/" + meta.path) != nullptr);
		ENGINE_CHECK((file_in(plan, "Assets/" + meta.path + ".meta") != nullptr) == meta.has_meta);
	}
	ENGINE_CHECK(std::is_sorted(plan.files.begin(), plan.files.end(), [](const auto& a, const auto& b) { return a.path < b.path; }));
	ENGINE_CHECK(plan.bytes > 15'000'000); // Two models, twelve textures and the sky.
	ENGINE_CHECK(runtime::parse_project_settings(text_of(*file_in(plan, "Game.project"))).value() == settings_of(sample));
}

ENGINE_TEST(the_cooked_pack_plays_the_sample_and_the_same_project_gives_the_same_bytes)
{
	const auto folder = fs::temp_directory_path() / "engine-cook-pack";
	fs::remove_all(folder);
	fs::create_directories(folder);
	const auto plan = plan_cook(sample, settings_of(sample));
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan, folder / "one.pak")));
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan_cook(sample, settings_of(sample)), folder / "two.pak")));
	ENGINE_CHECK(file_bytes(folder / "one.pak") == file_bytes(folder / "two.pak"));
	auto pack = assets::ContentPack::open(folder / "one.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	const std::shared_ptr<const assets::ContentSource> source = pack.value();
	const auto settings_bytes = source->read("Game.project", 1 << 16);
	ENGINE_REQUIRE(static_cast<bool>(settings_bytes));
	const auto settings = runtime::parse_project_settings(std::string(settings_bytes.value().begin(), settings_bytes.value().end()));
	ENGINE_REQUIRE(static_cast<bool>(settings));
	const auto scene_bytes = source->read(settings.value().start_scene, 64 << 20);
	ENGINE_REQUIRE(static_cast<bool>(scene_bytes));
	std::istringstream scene_text(std::string(scene_bytes.value().begin(), scene_bytes.value().end()));
	const auto snapshot = read_scene(scene_text);
	ENGINE_REQUIRE(static_cast<bool>(snapshot));
	runtime::GameContent content;
	ENGINE_REQUIRE(content.open(assets::sub_content(source, std::string(packed_assets_folder))));
	auto started = runtime::PlaySession::start(snapshot.value(), content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& run = *started.value();
	ENGINE_REQUIRE(run.game() != nullptr && run.scripts() != nullptr);
	run.game()->start();
	std::vector<std::string> problems;
	const auto problem = [&](const std::string& text) { problems.push_back(text); };
	for (int i = 0; i < 120; ++i) {
		const auto entities = run.scene().snapshot().entities;
		const auto view = run.view();
		run.animation().set_animators(view.animator_inputs(entities, [](const EntityRecord&) { return true; }, problem));
		(void)runtime::scene_parts(view, entities, {}, problem);
		run.particles().set_emitters(view.emitter_inputs(entities, [](EntityId) { return true; }, problem));
		(void)runtime::particle_parts(run.particles(), content, problem);
		run.update(runtime::PlaySession::fixed_step);
	}
	for (const auto& p : problems) std::fprintf(stderr, "%s\n", p.c_str());
	ENGINE_CHECK(problems.empty()); // Everything the scene draws was cooked.
	ENGINE_CHECK_EQ(run.scripts()->runtime().instances().size(), std::size_t{2});
	ENGINE_CHECK(run.scripts()->runtime().take_errors().empty());
	ENGINE_CHECK(run.game()->counters().footsteps > 0);
	ENGINE_CHECK(content.database()->assets().size() == plan.assets.size());
	fs::remove_all(folder);
}

// Milestone 12: a set's placements, its model and material come out of the pack as they went in.
ENGINE_TEST(an_instance_set_survives_the_pack)
{
	const auto project = copy_sample("instances");
	auto snapshot = read_snapshot(project / "physics_shooter.scene");
	EntityRecord set;
	set.id = snapshot.next_id++;
	set.name = "Bottles";
	set.components.mesh = MeshComponent{};
	const auto bottle = std::find_if(snapshot.entities.begin(), snapshot.entities.end(), [](const EntityRecord& e) { return e.components.mesh && e.components.mesh->mesh_asset.path == "models/WaterBottle.glb"; });
	ENGINE_REQUIRE(bottle != snapshot.entities.end());
	set.components.mesh = bottle->components.mesh;
	std::vector<Transform> placed;
	for (int i = 0; i < 300; ++i) {
		Transform t;
		t.position = {i * 0.1, 1.0 / (i + 1), -i / 3.0};
		t.scale = {i % 2 ? 1.0 : -1.0, 1, 1.5};
		placed.push_back(t);
	}
	set.components.instances = InstancesComponent{InstanceCollision::Hull, false, InstanceList(placed)};
	snapshot.entities.push_back(set);
	write_snapshot(project / "physics_shooter.scene", snapshot);
	const auto plan = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(plan.ok());
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan, project / "game.pak")));
	const auto pack = assets::ContentPack::open(project / "game.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	const std::shared_ptr<const assets::ContentSource> source = pack.value();
	const auto bytes = source->read("physics_shooter.scene", 64 << 20);
	ENGINE_REQUIRE(static_cast<bool>(bytes));
	std::istringstream text(std::string(bytes.value().begin(), bytes.value().end()));
	const auto read = read_scene(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == snapshot);
	// And a game draws it from there, as one object with every placement.
	runtime::GameContent content;
	ENGINE_REQUIRE(content.open(assets::sub_content(source, std::string(packed_assets_folder))));
	auto started = runtime::PlaySession::start(read.value(), content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	std::vector<std::string> problems;
	const auto parts = runtime::scene_parts(started.value()->view(), started.value()->scene().snapshot().entities, {}, [&](const std::string& p) { problems.push_back(p); });
	const auto drawn = std::find_if(parts.meshes.begin(), parts.meshes.end(), [&](const auto& m) { return m.entity == set.id; });
	ENGINE_REQUIRE(drawn != parts.meshes.end() && drawn->instances);
	ENGINE_CHECK(drawn->instances->placements == InstanceList(placed));
	ENGINE_CHECK(!drawn->instances->cast_shadows && !drawn->instances->marks);
	ENGINE_CHECK(problems.empty());
	started.value().reset();
	fs::remove_all(project);
}

ENGINE_TEST(a_reference_to_nothing_is_named_with_where_it_is)
{
	const auto project = copy_sample("missing");
	auto snapshot = read_snapshot(project / "physics_shooter.scene");
	auto& crate = entity_named(snapshot, "Stack Crate 1");
	crate.components.mesh->mesh_asset = AssetRef{0x0123456789abcdefull, "models/Missing.glb"};
	write_snapshot(project / "physics_shooter.scene", snapshot);
	const auto plan = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(plan.problems.size() == 1);
	const auto& problem = plan.problems.front();
	ENGINE_CHECK_EQ(problem.file, std::string("physics_shooter.scene"));
	ENGINE_CHECK_EQ(problem.entity, crate.id);
	ENGINE_CHECK_EQ(problem.entity_name, std::string("Stack Crate 1"));
	ENGINE_CHECK_EQ(problem.component, std::string("Mesh"));
	ENGINE_CHECK(contains(problem.text(), "models/Missing.glb") && contains(problem.text(), "Stack Crate 1"));
	const auto written = write_cooked_pack(plan, project / "refused.pak");
	ENGINE_CHECK(!written && contains(written.error().message, "cannot be packaged") && contains(written.error().message, "Missing.glb"));
	ENGINE_CHECK(!fs::exists(project / "refused.pak"));
	// A scene that is not there, and settings that do not hold.
	auto settings = settings_of(project);
	settings.package_scenes = {"levels/absent.scene"};
	const auto absent = plan_cook(project, settings);
	ENGINE_CHECK(absent.problems.size() == 2 && absent.problems.back().file == "levels/absent.scene");
	settings.name = "a|b";
	ENGINE_CHECK(plan_cook(project, settings).problems.front().file == "Game.project");
	fs::remove_all(project);
}

ENGINE_TEST(a_reference_only_a_redirector_finds_is_pointed_at_the_asset_itself)
{
	const auto project = copy_sample("redirected");
	{
		auto db = assets::AssetDatabase::open(project / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto rubber = db.value().find(std::string_view("materials/rubber.material"));
		const auto floor = db.value().find(std::string_view("textures/floor_base.jpg"));
		ENGINE_REQUIRE(rubber.has_value() && floor.has_value());
		ENGINE_REQUIRE(static_cast<bool>(db.value().move(rubber->id, "materials/moved/rubber.material", true)));
		ENGINE_REQUIRE(static_cast<bool>(db.value().move(floor->id, "textures/moved/floor_base.jpg", true)));
	}
	// References whose IDs find nothing, by the paths the assets left: only the redirectors know where they went.
	auto snapshot = read_snapshot(project / "physics_shooter.scene");
	std::size_t pointed = 0;
	for (auto& e : snapshot.entities)
		if (e.components.mesh && e.components.mesh->material.path == "materials/rubber.material") {
			e.components.mesh->material = AssetRef{0x1111, "materials/rubber.material"};
			++pointed;
		}
	ENGINE_REQUIRE(pointed > 0);
	write_snapshot(project / "physics_shooter.scene", snapshot);
	{
		std::ifstream in(project / "Assets" / "materials" / "concrete_floor.material", std::ios::binary);
		std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		in.close();
		const auto at = text.find("base_color_map ");
		ENGINE_REQUIRE(at != std::string::npos);
		text.replace(at, text.find('\n', at) - at, "base_color_map 0000000000002222 \"textures/floor_base.jpg\"");
		std::ofstream(project / "Assets" / "materials" / "concrete_floor.material", std::ios::binary | std::ios::trunc) << text;
	}
	const auto plan = plan_cook(project, settings_of(project));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(has(plan.fixed, "physics_shooter.scene: materials/rubber.material -> materials/moved/rubber.material"));
	ENGINE_CHECK(has(plan.fixed, "Assets/materials/concrete_floor.material: textures/floor_base.jpg -> textures/moved/floor_base.jpg"));
	ENGINE_CHECK(has(plan.assets, "materials/moved/rubber.material") && has(plan.assets, "textures/moved/floor_base.jpg"));
	// The packaged copies point at the assets; no redirector goes with them.
	const auto scene = text_of(*file_in(plan, "physics_shooter.scene"));
	ENGINE_CHECK(contains(scene, "materials/moved/rubber.material") && !contains(scene, "\"materials/rubber.material\""));
	ENGINE_CHECK(contains(text_of(*file_in(plan, "Assets/materials/concrete_floor.material")), "textures/moved/floor_base.jpg"));
	for (const auto& f : plan.files) ENGINE_CHECK(!f.path.ends_with(".redirect"));
	fs::remove_all(project);
}

ENGINE_TEST(scripts_bring_what_they_require)
{
	const auto project = copy_sample("required");
	const auto gate = project / "Assets" / "Scripts" / "Gate.lua";
	std::string text;
	{
		std::ifstream in(gate, std::ios::binary);
		text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	std::ofstream(project / "Assets" / "Scripts" / "util.lua", std::ios::binary) << "return { twice = function(x) return 2 * x end }\n";
	std::ofstream(gate, std::ios::binary | std::ios::trunc) << "local util = require \"/Game/Scripts/util\"\n-- local old = require \"/Game/Scripts/gone\"\n" << text;
	auto plan = plan_cook(project, settings_of(project));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(has(plan.assets, "Scripts/util.lua")); // Found through the package name; the commented one is not followed.
	std::ofstream(gate, std::ios::binary | std::ios::trunc) << "local more = require(\"/Game/Scripts/absent\")\n" << text;
	plan = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(plan.problems.size() == 1);
	ENGINE_CHECK_EQ(plan.problems.front().file, std::string("Assets/Scripts/Gate.lua"));
	ENGINE_CHECK(contains(plan.problems.front().message, "/Game/Scripts/absent"));
	fs::remove_all(project);
}

// Milestone 13, slice 2c: what the script checker says about the packaged scripts is in the plan, as advice: the package is
// made all the same, and holds the script as it is.
ENGINE_TEST(the_checkers_findings_are_listed_and_stop_no_package)
{
	const auto project = copy_sample("findings");
	const auto scripts = project / "Assets" / "Scripts";
	auto plan = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(plan.script_findings.empty());
	const auto bytes_before = plan.bytes;
	const std::string slipped = "local Gate = {}\nfunction Gate:tick(dt)\n\tengine.gmae.win()\n\tprint(engine.input.held('Jmup'))\nend\nreturn Gate\n";
	std::ofstream(scripts / "Gate.lua", std::ios::binary | std::ios::trunc) << slipped;
	std::ofstream(scripts / "Button.lua", std::ios::binary | std::ios::trunc) << "local Button = = {}\n";
	std::ofstream(scripts / "Mover.lua", std::ios::binary | std::ios::trunc) << "print(nothing_sets_this)\n"; // Not packaged: no scene here runs it.
	plan = plan_cook(project, settings_of(project));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	ENGINE_REQUIRE(plan.script_findings.size() == 2); // By path.
	ENGINE_CHECK_EQ(plan.script_findings[0].path, std::string("Scripts/Button.lua"));
	ENGINE_CHECK(plan.script_findings[0].checked.findings.empty() && plan.script_findings[0].checked.not_analysed.starts_with("not analysed: line 1"));
	ENGINE_CHECK_EQ(plan.script_findings[1].path, std::string("Scripts/Gate.lua"));
	const auto& findings = plan.script_findings[1].checked.findings;
	ENGINE_REQUIRE(findings.size() == 2);
	ENGINE_CHECK(findings[0].line == 3 && findings[0].column == 9 && findings[0].suggestion == "game");
	ENGINE_CHECK(findings[1].line == 4 && findings[1].code == "unknown-name" && findings[1].suggestion == "Jump"); // The project's actions are known.
	const auto pack = project / "game.pak";
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan, pack)));
	const auto* packed = file_in(plan, "Assets/Scripts/Gate.lua");
	ENGINE_REQUIRE(packed != nullptr);
	ENGINE_CHECK_EQ(text_of(*packed), slipped);
	ENGINE_CHECK(plan.bytes != bytes_before);

	// As a log's lines, cut to a number of them.
	auto lines = finding_lines(plan.script_findings, 10);
	ENGINE_REQUIRE(lines.size() == 3);
	ENGINE_CHECK(lines[0].text.starts_with("Scripts/Button.lua: not analysed: ") && !lines[0].warning && lines[0].line == 0);
	ENGINE_CHECK_EQ(lines[1].text, "Scripts/Gate.lua:3:9: " + findings[0].message + " (undefined-field)");
	ENGINE_CHECK(contains(lines[1].text, "did you mean 'game'?") && lines[1].warning && lines[1].line == 3 && lines[1].script == "Scripts/Gate.lua");
	lines = finding_lines(plan.script_findings, 2);
	ENGINE_REQUIRE(lines.size() == 3);
	ENGINE_CHECK_EQ(lines[2].text, std::string("and 1 more from the script checker"));
	ENGINE_CHECK(lines[2].script.empty());
	fs::remove_all(project);
}

// Slice 5 (D7): a scene a script loads by name, written as text, is packaged with all it uses; one named by a variable or
// in a comment is not followed; a name that is not a scene of the project is the script's problem.
ENGINE_TEST(scenes_scripts_load_by_name_are_packaged_with_what_they_use)
{
	const auto project = copy_sample("loads");
	fs::create_directories(project / "levels");
	fs::copy_file(sample / "lighting_test.scene", project / "levels" / "two.scene");
	const auto gate = project / "Assets" / "Scripts" / "Gate.lua";
	std::string text;
	{
		std::ifstream in(gate, std::ios::binary);
		text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto gate_with = [&](const std::string& lines) { std::ofstream(gate, std::ios::binary | std::ios::trunc) << lines << text; };
	gate_with("local function onward() engine.game.load_scene(\"levels/two.scene\") end\n"
	          "-- engine.game.load_scene(\"levels/commented.scene\")\n"
	          "local function elsewhere(name) engine.game.load_scene(name) end\n");
	auto plan = plan_cook(project, settings_of(project));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(plan.scenes == (std::vector<std::string>{"physics_shooter.scene", "levels/two.scene"}));
	ENGINE_CHECK(file_in(plan, "levels/two.scene") != nullptr);
	// All that a game starting in the second scene would hold is in the pack too, some of it the sample's own pack leaves out.
	auto second_settings = settings_of(project);
	second_settings.start_scene = "levels/two.scene";
	const auto second = plan_cook(project, second_settings);
	ENGINE_REQUIRE(second.ok());
	for (const auto& asset : second.assets) ENGINE_CHECK(has(plan.assets, asset));
	const auto first = plan_cook(sample, settings_of(sample));
	ENGINE_CHECK(std::any_of(second.assets.begin(), second.assets.end(), [&](const std::string& a) { return has(first.unused, a); }));
	// A literal naming a scene the project does not have, or no scene at all.
	gate_with("local function onward() engine.game.load_scene('levels/three.scene') end\n");
	plan = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(plan.problems.size() == 1);
	ENGINE_CHECK_EQ(plan.problems.front().file, std::string("Assets/Scripts/Gate.lua"));
	ENGINE_CHECK(contains(plan.problems.front().message, "it loads the scene 'levels/three.scene', which is not in the project"));
	gate_with("local function onward() engine.game.load_scene \"../outside.scene\" end\n");
	plan = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(plan.problems.size() == 1);
	ENGINE_CHECK(contains(plan.problems.front().message, "which is not a scene of the project"));
	fs::remove_all(project);
}

// Milestone 11 slice 3a: an animator's graph is followed from the scene, packaged as it is, and plays from the pack; a
// graph that does not read, or a reference to something that is not a graph, is a problem with where it is.
ENGINE_TEST(an_animators_graph_is_cooked_into_the_pack_and_plays_from_it)
{
	const auto project = copy_sample("graph");
	const std::string graph_text = "ENGINE_ANIMGRAPH 1\n# The enemy walks until it stops.\nparam speed float 1\nstart walk\n"
	                               "state walk clip \"Walk_Loop\"\nstate idle clip \"Idle_Loop\"\n"
	                               "transition walk idle when speed < 0.1\ntransition idle walk when speed >= 0.1\n";
	fs::create_directories(project / "Assets" / "anim");
	std::ofstream(project / "Assets" / "anim" / "enemy.animgraph", std::ios::binary) << graph_text;
	assets::AssetId graph_id;
	{
		auto db = assets::AssetDatabase::open(project / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto meta = db.value().find(std::string_view("anim/enemy.animgraph"));
		ENGINE_REQUIRE(meta.has_value());
		graph_id = meta->id;
	}
	// Before any scene names it, the graph stays out.
	ENGINE_CHECK(has(plan_cook(project, settings_of(project)).unused, "anim/enemy.animgraph"));
	auto snapshot = read_snapshot(project / "physics_shooter.scene");
	EntityRecord* enemy = nullptr;
	for (auto& e : snapshot.entities)
		if (e.components.animator && e.components.animator->clip == "Walk_Loop") { enemy = &e; break; }
	ENGINE_REQUIRE(enemy != nullptr);
	const auto enemy_id = enemy->id;
	enemy->components.animator->graph = AssetRef{graph_id.value, "anim/enemy.animgraph"};
	write_snapshot(project / "physics_shooter.scene", snapshot);
	const auto plan = plan_cook(project, settings_of(project));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(has(plan.assets, "anim/enemy.animgraph") && !has(plan.unused, "anim/enemy.animgraph"));
	const auto* packed = file_in(plan, "Assets/anim/enemy.animgraph");
	ENGINE_REQUIRE(packed != nullptr);
	ENGINE_CHECK_EQ(text_of(*packed), graph_text); // As it is, comments and all.
	ENGINE_CHECK(contains(text_of(*file_in(plan, "physics_shooter.scene")), "ANIMGRAPH " + std::to_string(enemy_id) + " "));
	// From the pack: the animator binds the graph, with nothing to say, and the game runs.
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan, project / "graph.pak")));
	{
		auto pack = assets::ContentPack::open(project / "graph.pak");
		ENGINE_REQUIRE(static_cast<bool>(pack));
		const std::shared_ptr<const assets::ContentSource> source = pack.value();
		const auto scene_bytes = source->read("physics_shooter.scene", 64 << 20);
		ENGINE_REQUIRE(static_cast<bool>(scene_bytes));
		std::istringstream scene_text(std::string(scene_bytes.value().begin(), scene_bytes.value().end()));
		const auto packed_scene = read_scene(scene_text);
		ENGINE_REQUIRE(static_cast<bool>(packed_scene));
		runtime::GameContent content;
		ENGINE_REQUIRE(content.open(assets::sub_content(source, std::string(packed_assets_folder))));
		auto started = runtime::PlaySession::start(packed_scene.value(), content);
		ENGINE_REQUIRE(static_cast<bool>(started));
		auto& run = *started.value();
		std::vector<std::string> problems;
		const auto problem = [&](const std::string& text) { problems.push_back(text); };
		runtime::GraphIssues issues;
		for (int i = 0; i < 30; ++i) {
			const auto entities = run.scene().snapshot().entities;
			const auto view = run.view();
			const auto animators = view.animator_inputs(entities, [](const EntityRecord&) { return true; }, problem);
			run.animation().set_animators(animators);
			issues.update(run.animation(), animators, entities, problem);
			if (i == 0) {
				const auto status = run.animation().status(enemy_id);
				ENGINE_REQUIRE(status.has_value());
				ENGINE_CHECK(status->graph);
				ENGINE_CHECK_EQ(status->state, std::string("walk"));
				ENGINE_CHECK_EQ(status->clip, std::string("Walk_Loop"));
			}
			run.update(runtime::PlaySession::fixed_step);
		}
		for (const auto& p : problems) std::fprintf(stderr, "%s\n", p.c_str());
		ENGINE_CHECK(problems.empty());
	}
	// A graph that does not read is not shipped.
	std::ofstream(project / "Assets" / "anim" / "enemy.animgraph", std::ios::binary | std::ios::trunc) << "ENGINE_ANIMGRAPH 1\nstate walk clip\n";
	auto broken = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(broken.problems.size() == 1);
	ENGINE_CHECK_EQ(broken.problems.front().file, std::string("Assets/anim/enemy.animgraph"));
	ENGINE_CHECK(contains(broken.problems.front().message, "it cannot be read") && contains(broken.problems.front().message, "line 2"));
	// A model where the graph should be.
	enemy = nullptr;
	for (auto& e : snapshot.entities)
		if (e.id == enemy_id) enemy = &e;
	ENGINE_REQUIRE(enemy != nullptr);
	enemy->components.animator->graph = enemy->components.mesh->mesh_asset;
	write_snapshot(project / "physics_shooter.scene", snapshot);
	broken = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(broken.problems.size() == 1);
	ENGINE_CHECK_EQ(broken.problems.front().entity, enemy_id);
	ENGINE_CHECK_EQ(broken.problems.front().component, std::string("Animator"));
	ENGINE_CHECK(contains(broken.problems.front().message, "is not an animation graph"));
	// What is named there is not packaged for it: a material nothing else uses stays out.
	{
		auto db = assets::AssetDatabase::open(project / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto stray = db.value().find(std::string_view("materials/test_m0.material"));
		ENGINE_REQUIRE(stray.has_value());
		enemy->components.animator->graph = AssetRef{stray->id.value, stray->path};
	}
	write_snapshot(project / "physics_shooter.scene", snapshot);
	broken = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(broken.problems.size() == 1);
	ENGINE_CHECK(contains(broken.problems.front().message, "is not an animation graph"));
	ENGINE_CHECK(!has(broken.assets, "materials/test_m0.material"));
	ENGINE_CHECK(has(broken.unused, "materials/test_m0.material"));
	fs::remove_all(project);
}

// Milestone 14 slice 2a: an interactive object's file goes into the pack as it is, with the files it is based on and its
// pages' pictures; what a scene says that does not fit its file or the entities there is a problem with where it is.
ENGINE_TEST(an_interactive_objects_file_is_packed_with_what_it_uses)
{
	const auto project = copy_sample("object");
	const auto assets_folder = project / "Assets";
	fs::create_directories(assets_folder / "Objects");
	const auto write = [&](const char* path, const std::string& text) { std::ofstream(assets_folder / path, std::ios::binary) << text; };
	const std::string chest = "ENGINE_OBJECT 1\n# A lid.\nname \"Chest\"\nstate lid shut open\nstate lock free set\n"
							  "part lid_part \"Lid\" model \"models/WaterBottle.glb\"\npage image \"textures/old.jpg\"\n";
	write("Objects/chest.object", chest);
	write("Objects/red.object", "ENGINE_OBJECT 1\nbased_on \"Objects/chest.object\"\nname \"Red chest\"\n");
	fs::copy_file(assets_folder / "textures" / "floor_base.jpg", assets_folder / "textures" / "old.jpg");
	const auto id_of = [&](const char* path) {
		auto db = assets::AssetDatabase::open(assets_folder);
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto meta = db.value().find(std::string_view(path));
		ENGINE_REQUIRE(meta.has_value());
		return AssetRef{meta->id.value, meta->path};
	};
	const auto red = id_of("Objects/red.object");
	{ // The picture has moved since: only a redirector finds it.
		auto db = assets::AssetDatabase::open(assets_folder);
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto picture = db.value().find(std::string_view("textures/old.jpg"));
		ENGINE_REQUIRE(picture.has_value() && static_cast<bool>(db.value().move(picture->id, "textures/page.jpg", true)));
	}
	const auto scene_file = project / "physics_shooter.scene";
	const auto original = read_snapshot(scene_file);
	auto snapshot = original;
	const auto add = [&](const char* name, EntityId parent, std::optional<InteractComponent> interact) {
		EntityRecord e;
		e.id = snapshot.next_id++;
		e.name = name;
		e.parent = parent;
		e.components.interact = std::move(interact);
		snapshot.entities.push_back(e);
		return e.id;
	};
	const auto one = add("Red chest", 0, InteractComponent{red, "chest", {{"lid", "open"}}, {}});
	add("Lid", one, {});
	const auto two = add("Second chest", 0, InteractComponent{red, "chest_2", {}, {{"lock", "chest", "lock"}}});
	const auto hinge = add("Hinge", two, {});
	add("Lid", hinge, {}); // Deeper is as good.
	write_snapshot(scene_file, snapshot);
	const auto plan = plan_cook(project, settings_of(project));
	for (const auto& p : plan.problems) std::fprintf(stderr, "%s\n", p.text().c_str());
	ENGINE_REQUIRE(plan.ok());
	// Two actions on one key are told, and stop nothing; without things to use nobody is told (Milestone 14, slice 2d).
	ENGINE_CHECK(plan.notes.empty());
	{
		auto settings = settings_of(project);
		settings.input = gameplay::InputBindings::shooter_defaults();
		for (auto& action : settings.input.actions) {
			if (action.name == "Reload") action.bindings = settings.input.actions[*settings.input.action_index("Interact")].bindings;
		}
		const auto told = plan_cook(project, settings);
		ENGINE_CHECK(told.ok() && !told.notes.empty() && contains(told.notes.front(), "so one press does both"));
		write_snapshot(scene_file, original);
		ENGINE_CHECK(plan_cook(project, settings).notes.empty());
		write_snapshot(scene_file, snapshot);
	}
	for (const char* used : {"Objects/red.object", "Objects/chest.object", "textures/page.jpg"}) ENGINE_CHECK(has(plan.assets, used));
	const auto* packed = file_in(plan, "Assets/Objects/chest.object");
	ENGINE_REQUIRE(packed != nullptr);
	auto expected = chest;
	expected.replace(expected.find("old.jpg"), 7, "page.jpg");
	ENGINE_CHECK_EQ(text_of(*packed), expected);
	ENGINE_CHECK(has(plan.fixed, "Assets/Objects/chest.object: textures/old.jpg -> textures/page.jpg"));
	// It plays from the pack: the files read there, and the scene keeps its record.
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan, project / "object.pak")));
	{
		auto pack = assets::ContentPack::open(project / "object.pak");
		ENGINE_REQUIRE(static_cast<bool>(pack));
		const std::shared_ptr<const assets::ContentSource> source = pack.value();
		auto db = assets::AssetDatabase::open(assets::sub_content(source, std::string(packed_assets_folder)));
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto loaded = db.value().load_object(assets::AssetId{red.id});
		ENGINE_REQUIRE(static_cast<bool>(loaded));
		ENGINE_CHECK_EQ(loaded.value().data->name, std::string("Red chest"));
		ENGINE_CHECK_EQ(loaded.value().data->parts.size(), std::size_t{1});
		const auto scene_bytes = source->read("physics_shooter.scene", 64 << 20);
		ENGINE_REQUIRE(static_cast<bool>(scene_bytes));
		std::istringstream text(std::string(scene_bytes.value().begin(), scene_bytes.value().end()));
		const auto scene = read_scene(text);
		ENGINE_REQUIRE(static_cast<bool>(scene));
		ENGINE_CHECK(scene.value() == snapshot);
	}

	// One thing wrong at a time, each told with the entity.
	const auto wrong = [&](const InteractComponent& interact, const std::string& words, bool lid = true) {
		snapshot = original;
		const auto id = add("Chest", 0, interact);
		if (lid) add("Lid", id, {});
		write_snapshot(scene_file, snapshot);
		const auto refused = plan_cook(project, settings_of(project));
		if (refused.problems.size() != 1 || !contains(refused.problems.front().message, words))
			for (const auto& p : refused.problems) std::fprintf(stderr, "wanted '%s': %s\n", words.c_str(), p.text().c_str());
		ENGINE_REQUIRE(refused.problems.size() == 1);
		ENGINE_CHECK(contains(refused.problems.front().message, words));
		ENGINE_CHECK_EQ(refused.problems.front().entity, id);
		ENGINE_CHECK_EQ(refused.problems.front().component, std::string("Interactive Object"));
	};
	wrong({}, "it names no object file");
	wrong({id_of("materials/test_m0.material"), "", {}, {}}, "object file 'materials/test_m0.material' is not an object file (.object)");
	wrong({red, "", {}, {}}, "its part 'lid_part' is the child \"Lid\", and there is none of that name under it", false);
	wrong({red, "", {{"door", "open"}}, {}}, "it starts with the state 'door', which its object file does not have");
	wrong({red, "", {{"lid", "ajar"}}, {}}, "its state 'lid' starts as 'ajar'; the values are shut, open");
	wrong({red, "", {}, {{"lock", "desk", "lock"}}}, "its state 'lock' follows 'lock' of 'desk', but no entity has that key");
	wrong({red, "me", {}, {{"door", "me", "lid"}}}, "but its object file has no such state");
	wrong({red, "me", {}, {{"lock", "me", "door"}}}, "which has no such state");
	wrong({red, "me", {}, {{"lock", "me", "lid"}}}, "but the values differ: free, set here and shut, open there");
	// A state that follows another and has a start value of its own.
	snapshot = original;
	add("Lid", add("Chest", 0, InteractComponent{red, "chest", {}, {}}), {});
	const auto both = add("Second chest", 0, InteractComponent{red, "", {{"lock", "set"}}, {{"lock", "chest", "lock"}}});
	add("Lid", both, {});
	write_snapshot(scene_file, snapshot);
	const auto twice = plan_cook(project, settings_of(project));
	ENGINE_REQUIRE(twice.problems.size() == 1);
	ENGINE_CHECK_EQ(twice.problems.front().entity, both);
	ENGINE_CHECK(contains(twice.problems.front().message, "its state 'lock' follows 'lock' of 'chest' and also starts with a value of its own"));
	// A page's picture that is not there, a base nobody can read, and a base that is not there.
	snapshot = original;
	add("Lid", add("Chest", 0, InteractComponent{red, "", {}, {}}), {});
	write_snapshot(scene_file, snapshot);
	const auto one_problem = [&](const std::string& file, const std::string& words) {
		const auto refused = plan_cook(project, settings_of(project));
		for (const auto& p : refused.problems) std::fprintf(stderr, "wanted '%s': %s\n", words.c_str(), p.text().c_str());
		ENGINE_REQUIRE(refused.problems.size() == 1);
		ENGINE_CHECK(contains(refused.problems.front().text(), file) && contains(refused.problems.front().message, words));
	};
	auto pictured = chest;
	write("Objects/chest.object", pictured.replace(pictured.find("old.jpg"), 7, "gone.jpg"));
	one_problem("Objects/chest.object", "its picture 'textures/gone.jpg' is not in the asset folder");
	write("Objects/chest.object", "ENGINE_OBJECT 1\nname \"Chest\"\nstate lid shut\n");
	one_problem("Objects/red.object", "line 3: state 'lid'");
	fs::remove(assets_folder / "Objects/chest.object");
	one_problem("Objects/red.object", "there is no file \"Objects/chest.object\" in the asset folder");
	fs::remove_all(project);
}
