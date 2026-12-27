// What makes a project a game that can be packaged (Milestone 7), in the editor without a window. Slice 0: the project's
// settings, from Game.project or the defaults. Slice 4: Package Project, the folder it writes and nothing else, a second
// package over the first, a folder that is not its own, and Cancel. Real EditorSession, asset database, player and files.
#include "engine/test/test.h"

#include <engine/assets/content_pack.h>
#include <engine/editor/EditorSession.hpp>
#include <engine/renderer/DesktopRenderer.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace engine;
using namespace engine::editor;
namespace fs = std::filesystem;

namespace {
const fs::path sample = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter";

fs::path fresh_project(const std::string &name)
{
	const auto folder = fs::temp_directory_path() / ("engine-package-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets");
	return folder;
}
} // namespace

ENGINE_TEST(project_settings_come_from_game_project)
{
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(sample));
	ENGINE_CHECK(s.has_project_settings());
	ENGINE_CHECK(s.project_settings_problem().empty());
	const auto settings = s.project_settings();
	ENGINE_CHECK_EQ(settings.name, std::string("Physics Shooter"));
	ENGINE_CHECK_EQ(settings.start_scene, std::string("physics_shooter.scene"));
	ENGINE_CHECK(settings.window_width == 1600 && settings.window_height == 900 && settings.vsync && !settings.fullscreen);
	const auto scenes = s.project_scenes();
	ENGINE_CHECK(std::find(scenes.begin(), scenes.end(), "physics_shooter.scene") != scenes.end());
}

ENGINE_TEST(a_project_without_settings_gets_defaults_until_they_are_saved)
{
	const auto folder = fresh_project("defaults");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	ENGINE_CHECK(!s.has_project_settings());
	ENGINE_CHECK(s.project_settings_problem().empty());
	ENGINE_CHECK_EQ(s.project_settings().name, std::string("engine-package-defaults"));
	ENGINE_CHECK(s.project_settings().start_scene.empty());
	// The open scene is where a new game starts.
	ENGINE_REQUIRE(s.create());
	fs::create_directories(folder / "levels");
	ENGINE_REQUIRE(s.save(folder / "levels" / "first.scene"));
	ENGINE_CHECK_EQ(s.project_settings().start_scene, std::string("levels/first.scene"));
	ENGINE_CHECK(s.project_scenes() == (std::vector<std::string>{"levels/first.scene"}));
	auto settings = s.project_settings();
	settings.name = "First Light";
	settings.fullscreen = true;
	ENGINE_REQUIRE(s.save_project_settings(settings));
	ENGINE_CHECK(s.has_project_settings());
	settings.engine_release = runtime::current_engine_release; // Saving records the release that wrote it (Milestone 9).
	ENGINE_CHECK(s.project_settings() == settings);
	ENGINE_CHECK(fs::is_regular_file(folder / "Game.project"));
	// Refused values are not written.
	auto bad = settings;
	bad.start_scene = "../outside.scene";
	ENGINE_CHECK(!s.save_project_settings(bad));
	ENGINE_CHECK(s.project_settings() == settings);
	// A file that does not read gives the defaults, and says why.
	std::ofstream(folder / "Game.project", std::ios::trunc) << "ENGINE_PROJECT 1\nname \"Broken\n";
	ENGINE_CHECK(!s.has_project_settings());
	ENGINE_CHECK(!s.project_settings_problem().empty());
	ENGINE_CHECK_EQ(s.project_settings().name, std::string("engine-package-defaults"));
	fs::remove_all(folder);
}

ENGINE_TEST(project_settings_need_a_project)
{
	EditorSession s;
	ENGINE_CHECK(!s.has_project_settings());
	ENGINE_CHECK(s.project_scenes().empty());
	runtime::ProjectSettings settings;
	settings.name = "Game";
	settings.start_scene = "main.scene";
	ENGINE_CHECK(!s.save_project_settings(settings));
}

// ---- Slice 4: File > Package Project, as the editor runs it: on a worker, from the files as saved ----
#ifdef GAMEENGINE_HAVE_PLAYER_KIT
namespace {
std::vector<std::uint8_t> bytes_of(const fs::path &file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
std::string text_file(const fs::path &file)
{
	const auto bytes = bytes_of(file);
	return {bytes.begin(), bytes.end()};
}
bool contains(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }
std::string lower(std::string text)
{
	for (auto &c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
	return text;
}
// Every file under a folder by its '/'-separated path there, with its size and when it was written: what a test compares
// to see that nothing changed.
std::map<std::string, std::pair<std::uintmax_t, fs::file_time_type>> stamps(const fs::path &folder)
{
	std::map<std::string, std::pair<std::uintmax_t, fs::file_time_type>> out;
	for (const auto &entry : fs::recursive_directory_iterator(folder))
		if (entry.is_regular_file()) out[fs::relative(entry.path(), folder).generic_string()] = {entry.file_size(), entry.last_write_time()};
	return out;
}
std::map<std::string, std::string> hashes(const fs::path &folder)
{
	std::map<std::string, std::string> out;
	for (const auto &entry : fs::recursive_directory_iterator(folder))
		if (entry.is_regular_file()) out[fs::relative(entry.path(), folder).generic_string()] = assets::to_hex(assets::sha256(bytes_of(entry.path())));
	return out;
}
// The sample's project in a folder of the test's own, so that its settings can change.
fs::path copy_sample(const fs::path &folder)
{
	fs::remove_all(folder);
	fs::create_directories(folder);
	fs::copy(sample / "Assets", folder / "Assets", fs::copy_options::recursive);
	for (const char *file : {"physics_shooter.scene", "Game.project", "ASSET_LICENSES.md"}) fs::copy_file(sample / file, folder / file);
	return folder;
}
FinishedPackage package_into(EditorSession &s, const fs::path &folder)
{
	ENGINE_REQUIRE(static_cast<bool>(s.begin_package(folder)));
	auto finished = s.wait_for_package();
	ENGINE_REQUIRE(finished.has_value());
	return std::move(*finished);
}
} // namespace

ENGINE_TEST(package_project_writes_a_folder_the_game_runs_from)
{
	const auto root = fs::temp_directory_path() / "engine-package-out";
	fs::remove_all(root);
	const auto folder = root / "Physics Shooter";
	EditorSession s;
	ENGINE_CHECK(!s.begin_package(folder)); // No project yet.
	ENGINE_REQUIRE(s.open_project(sample));
	ENGINE_CHECK(!s.begin_package({}));
	ENGINE_REQUIRE(s.begin_package(folder));
	ENGINE_CHECK(s.packaging());
	ENGINE_CHECK(!s.begin_package(root / "another")); // One at a time.
	auto finished = s.wait_for_package();
	ENGINE_REQUIRE(finished.has_value());
	ENGINE_CHECK(!s.packaging() && !s.poll_package());
	ENGINE_REQUIRE(static_cast<bool>(finished->result));
	ENGINE_CHECK(!finished->cancelled && finished->problems.empty());
	ENGINE_CHECK_EQ(finished->game, std::string("Physics Shooter"));
	const auto &report = finished->result.value();
	ENGINE_CHECK(!report.over_earlier && report.removed.empty() && !report.unused.empty());
	// Exactly these files: the player as the game, its pack, the materials, the runtime DLLs it imports, the notices and
	// the manifest.
	const auto kit = s.player_kit();
	std::vector<std::string> expected{"PACKAGE_MANIFEST.txt", "Physics Shooter.exe", "Physics Shooter.pak", "THIRD_PARTY_NOTICES.txt"};
	for (const auto name : renderer::material_files) expected.push_back("materials/" + std::string(name));
	const auto imports = package::dll_imports(kit.player);
	ENGINE_REQUIRE(static_cast<bool>(imports));
	for (const auto &dll : imports.value())
		if (!package::windows_dll(dll)) expected.push_back(lower(dll));
	std::sort(expected.begin(), expected.end());
	const auto files = hashes(folder);
	std::vector<std::string> found;
	for (const auto &[path, hash] : files) found.push_back(path);
	ENGINE_CHECK(found == expected);
	ENGINE_CHECK_EQ(expected.size(), std::size_t(22)); // Fourteen materials since instance sets (Milestone 12).
	ENGINE_CHECK(!fs::exists(root / "another"));
	// The game's program is the player, byte for byte, and every file is as the manifest says.
	ENGINE_CHECK(bytes_of(folder / "Physics Shooter.exe") == bytes_of(kit.player));
	const auto manifest = package::parse_manifest(text_file(folder / "PACKAGE_MANIFEST.txt"));
	ENGINE_REQUIRE(static_cast<bool>(manifest));
	ENGINE_CHECK(manifest.value() == report.manifest);
	ENGINE_CHECK(manifest.value().complete && manifest.value().game == "Physics Shooter" && manifest.value().version == "1.0");
	ENGINE_CHECK_EQ(manifest.value().files.size(), expected.size() - 1);
	for (const auto &entry : manifest.value().files) {
		ENGINE_CHECK_EQ(fs::file_size(folder / entry.path), entry.size);
		ENGINE_CHECK(files.at(entry.path) == assets::to_hex(entry.hash));
	}
	// The pack holds the game: its settings, its scene and its assets.
	const auto pack = assets::ContentPack::open(folder / "Physics Shooter.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	std::vector<std::string> packed;
	for (const auto &entry : pack.value()->entries()) packed.push_back(entry.path);
	ENGINE_CHECK(std::find(packed.begin(), packed.end(), "Game.project") != packed.end());
	ENGINE_CHECK(std::find(packed.begin(), packed.end(), "physics_shooter.scene") != packed.end());
	ENGINE_CHECK(std::find(packed.begin(), packed.end(), "Assets/models/Mannequin.glb") != packed.end());
	const auto settings = pack.value()->read("Game.project", 1 << 20);
	ENGINE_REQUIRE(static_cast<bool>(settings));
	ENGINE_CHECK(runtime::parse_project_settings(std::string(settings.value().begin(), settings.value().end())).value() == s.project_settings());
	// The notices: the engine's libraries, then the sample's credits.
	const auto notices = text_file(folder / "THIRD_PARTY_NOTICES.txt");
	for (const char *library : {"\nFilament: ", "\nGLFW: ", "\nDear ImGui: ", "\nBox3D: ", "\nozz-animation: ", "\nLua: ", "\nsol2: ", "\nFlecs: ", "\nGLM: "})
		ENGINE_CHECK(contains(notices, library));
	ENGINE_CHECK(contains(notices, "\nPhysics Shooter 1.0: the game's credits, from ASSET_LICENSES.md\n"));
	ENGINE_CHECK(contains(notices, text_file(sample / "ASSET_LICENSES.md")));
	fs::remove_all(root);
}

// Milestone 13, slice 2c: the script checker's findings come with the package, which is made all the same.
ENGINE_TEST(package_project_lists_the_script_checkers_findings)
{
	const auto root = fs::temp_directory_path() / "engine-package-findings";
	fs::remove_all(root);
	const auto project = copy_sample(root / "project");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	auto finished = package_into(s, root / "Clean");
	ENGINE_REQUIRE(static_cast<bool>(finished.result));
	ENGINE_CHECK(finished.script_findings.empty());
	auto text = text_file(project / "Assets" / "Scripts" / "Gate.lua");
	const std::string right = "engine.game.active()", wrong = "engine.gmae.active()";
	const auto at = text.find(right);
	ENGINE_REQUIRE(at != std::string::npos);
	text.replace(at, right.size(), wrong);
	std::ofstream(project / "Assets" / "Scripts" / "Gate.lua", std::ios::binary | std::ios::trunc) << text;
	finished = package_into(s, root / "Slipped");
	ENGINE_REQUIRE(static_cast<bool>(finished.result));
	ENGINE_CHECK(finished.problems.empty());
	ENGINE_REQUIRE(finished.script_findings.size() == 1);
	const auto lines = package::finding_lines(finished.script_findings, 100);
	ENGINE_REQUIRE(lines.size() == 1);
	ENGINE_CHECK(lines[0].warning && lines[0].text.starts_with("Scripts/Gate.lua:") && contains(lines[0].text, "did you mean 'game'?"));
	ENGINE_CHECK(s.script_named(std::string(EditorSession::game_mount) + "/" + lines[0].script)); // What the panel links the line to.
	fs::remove_all(root);
}

ENGINE_TEST(package_project_writes_nothing_outside_its_folder)
{
	const auto root = fs::temp_directory_path() / "engine-package-outside";
	fs::remove_all(root);
	fs::create_directories(root);
	std::ofstream(root / "beside.txt") << "beside the package";
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(sample));
	const auto kit = s.player_kit();
	const auto kit_files = [&] {
		auto out = stamps(kit.materials);
		for (const auto &[path, stamp] : stamps(kit.runtime)) out["msvc-runtime/" + path] = stamp;
		out["player"] = {fs::file_size(kit.player), fs::last_write_time(kit.player)};
		out["notices"] = {fs::file_size(kit.notices), fs::last_write_time(kit.notices)};
		return out;
	};
	const auto project_before = stamps(sample);
	const auto kit_before = kit_files();
	const auto root_before = stamps(root);
	const auto finished = package_into(s, root / "Game");
	ENGINE_REQUIRE(static_cast<bool>(finished.result));
	ENGINE_CHECK(stamps(sample) == project_before);
	ENGINE_CHECK(kit_files() == kit_before);
	auto root_after = stamps(root);
	std::erase_if(root_after, [](const auto &entry) { return entry.first.starts_with("Game/"); });
	ENGINE_CHECK(root_after == root_before);
	// Nothing left over in the folder either: no staging folder and no temporary files.
	for (const auto &entry : fs::recursive_directory_iterator(root)) {
		ENGINE_CHECK(entry.path().filename() != ".package-staging");
		ENGINE_CHECK(entry.path().extension() != ".tmp");
	}
	fs::remove_all(root);
}

ENGINE_TEST(a_second_package_goes_over_the_first)
{
	const auto root = fs::temp_directory_path() / "engine-package-again";
	fs::remove_all(root);
	const auto project = copy_sample(root / "project");
	const auto folder = root / "out";
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	const auto first = package_into(s, folder);
	ENGINE_REQUIRE(static_cast<bool>(first.result));
	const auto first_files = hashes(folder);
	// Someone's file in the folder is left alone, and the same project gives the same files, byte for byte.
	std::ofstream(folder / "my notes.txt") << "mine";
	const auto second = package_into(s, folder);
	ENGINE_REQUIRE(static_cast<bool>(second.result));
	ENGINE_CHECK(second.result.value().over_earlier && second.result.value().removed.empty());
	auto second_files = hashes(folder);
	ENGINE_CHECK(second_files.erase("my notes.txt") == 1);
	ENGINE_CHECK(second_files == first_files);
	// Renamed, the game's new program and pack take the place of the old, which go; the notes stay.
	auto settings = s.project_settings();
	settings.name = "Physics Shooter Deluxe";
	ENGINE_REQUIRE(s.save_project_settings(settings));
	const auto third = package_into(s, folder);
	ENGINE_REQUIRE(static_cast<bool>(third.result));
	auto removed = third.result.value().removed;
	std::sort(removed.begin(), removed.end());
	ENGINE_CHECK(removed == (std::vector<std::string>{"Physics Shooter.exe", "Physics Shooter.pak"}));
	ENGINE_CHECK(!fs::exists(folder / "Physics Shooter.exe") && !fs::exists(folder / "Physics Shooter.pak"));
	ENGINE_CHECK(fs::is_regular_file(folder / "Physics Shooter Deluxe.exe") && fs::is_regular_file(folder / "Physics Shooter Deluxe.pak"));
	ENGINE_CHECK_EQ(text_file(folder / "my notes.txt"), std::string("mine"));
	const auto manifest = package::parse_manifest(text_file(folder / "PACKAGE_MANIFEST.txt"));
	ENGINE_REQUIRE(static_cast<bool>(manifest));
	ENGINE_CHECK_EQ(manifest.value().game, std::string("Physics Shooter Deluxe"));
	ENGINE_CHECK(std::none_of(manifest.value().files.begin(), manifest.value().files.end(),
		[](const package::ManifestEntry &e) { return e.path.starts_with("Physics Shooter."); }));
	ENGINE_CHECK_EQ(hashes(folder).size(), first_files.size() + 1);
	fs::remove_all(root);
}

ENGINE_TEST(package_project_refuses_someone_elses_folder_and_cancel_leaves_it_as_it_was)
{
	const auto root = fs::temp_directory_path() / "engine-package-refused";
	fs::remove_all(root);
	fs::create_directories(root / "theirs");
	std::ofstream(root / "theirs" / "keep.txt") << "theirs";
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(sample));
	ENGINE_CHECK(s.inspect_package_folder(root / "theirs").kind == package::PackageFolder::Kind::Refused);
	ENGINE_CHECK(s.inspect_package_folder(sample / "Assets" / "Game").kind == package::PackageFolder::Kind::Refused);
	ENGINE_CHECK(s.inspect_package_folder(root / "new").kind == package::PackageFolder::Kind::Missing);
	const auto refused = package_into(s, root / "theirs");
	ENGINE_CHECK(!refused.result && !refused.cancelled);
	ENGINE_CHECK(refused.result.error().code == ErrorCode::Conflict);
	ENGINE_CHECK(contains(refused.result.error().message, "did not write"));
	ENGINE_CHECK_EQ(hashes(root / "theirs").size(), std::size_t(1));
	ENGINE_CHECK_EQ(text_file(root / "theirs" / "keep.txt"), std::string("theirs"));
	// Cancelled at once: it stops before anything is written, and says so.
	ENGINE_REQUIRE(s.begin_package(root / "new"));
	s.cancel_package();
	const auto cancelled = s.wait_for_package();
	ENGINE_REQUIRE(cancelled.has_value());
	ENGINE_CHECK(cancelled->cancelled && !cancelled->result);
	ENGINE_CHECK(!fs::exists(root / "new"));
	fs::remove_all(root);
}
#endif
