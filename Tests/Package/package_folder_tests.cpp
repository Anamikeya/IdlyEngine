// Package Project's folder (Milestone 7, slice 4), without the editor: the manifest, which DLLs a program imports and which
// of them Windows has, what a package of the sample holds, the folders it refuses, and Cancel and a file in use leaving a
// folder as it was. The real player kit from beside the test, where the build puts it, and real files.
#include "engine/test/test.h"

#include <engine/assets/content_pack.h>
#include <engine/package/package.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/runtime/project_settings.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <share.h>
#endif

using namespace engine;
using namespace engine::package;
namespace fs = std::filesystem;

namespace {

const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
std::string lower(std::string text)
{
	for (auto& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
	return text;
}
[[maybe_unused]] bool has_named(const std::vector<std::string>& names, const std::string& name)
{
	return std::any_of(names.begin(), names.end(), [&](const std::string& n) { return lower(n) == lower(name); });
}

fs::path scratch(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-package-folder-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}
[[maybe_unused]] runtime::ProjectSettings sample_settings()
{
	const auto read = runtime::read_project_settings(sample);
	ENGINE_REQUIRE(static_cast<bool>(read));
	return read.value();
}
std::vector<std::uint8_t> bytes_of(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
[[maybe_unused]] std::string text_of(const std::vector<std::uint8_t>& bytes) { return {bytes.begin(), bytes.end()}; }
// Every file under a folder, by its '/'-separated path there, with the SHA-256 of its bytes.
[[maybe_unused]] std::map<std::string, std::string> files_in(const fs::path& folder)
{
	std::map<std::string, std::string> out;
	for (const auto& entry : fs::recursive_directory_iterator(folder))
		if (entry.is_regular_file()) out[fs::relative(entry.path(), folder).generic_string()] = assets::to_hex(assets::sha256(bytes_of(entry.path())));
	return out;
}
void write_file(const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary | std::ios::trunc) << text; }

} // namespace

ENGINE_TEST(a_package_manifest_reads_back_and_refuses_what_is_not_one)
{
	const auto hash = assets::sha256(std::vector<std::uint8_t>{1, 2, 3});
	PackageManifest m{"Physics Shooter", "1.0", true, {{"Physics Shooter.exe", 12, hash}, {"materials/ui.filamat", 3, hash}}};
	const auto text = write_manifest(m);
	ENGINE_CHECK(text.starts_with("ENGINE_PACKAGE 1\ngame \"Physics Shooter\"\nversion \"1.0\"\ncomplete 1\nfile \"Physics Shooter.exe\" 12 " + assets::to_hex(hash) + "\n"));
	const auto read = parse_manifest(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == m);
	m.complete = false;
	ENGINE_CHECK(parse_manifest(write_manifest(m)).value() == m);
	// Not manifests: and paths that leave the folder, or name what is not a package's file, are never taken as one's own.
	const std::string head = "ENGINE_PACKAGE 1\ngame \"G\"\ncomplete 1\n", digits(64, 'a');
	for (const std::string& bad : {std::string(), std::string("ENGINE_PACKAGE 2\ngame \"G\"\ncomplete 1\n"), std::string("ENGINE_PACKAGE 1\ncomplete 1\n"),
		     std::string("ENGINE_PACKAGE 1\ngame \"G\"\n"), head + "complete 0\n", head + "colour 1\n",
		     head + "file \"../outside.txt\" 1 " + digits + "\n", head + "file \"C:/Windows/notepad.exe\" 1 " + digits + "\n",
		     head + "file \"/etc/hosts\" 1 " + digits + "\n", head + "file \"a\\b.txt\" 1 " + digits + "\n",
		     head + "file \"PACKAGE_MANIFEST.txt\" 1 " + digits + "\n", head + "file \".package-staging/a.txt\" 1 " + digits + "\n",
		     head + "file \"a.txt\" 1 " + digits + "\nfile \"A.TXT\" 1 " + digits + "\n", head + "file \"a.txt\" one " + digits + "\n",
		     head + "file \"a.txt\" 1 " + std::string(63, 'a') + "\n", head + "file \"a.txt\" 1 " + std::string(64, 'g') + "\n",
		     head + "file a.txt 1 " + digits + "\n"})
		ENGINE_CHECK(!parse_manifest(bad));
}

ENGINE_TEST(windows_has_its_own_dlls_and_not_visual_studios)
{
	for (const char* dll : {"KERNEL32.dll", "user32.dll", "OPENGL32.dll", "WS2_32.dll", "dbghelp.dll", "IMM32.dll", "SHELL32.dll", "GDI32.dll",
		     "api-ms-win-crt-runtime-l1-1-0.dll", "API-MS-WIN-CRT-HEAP-L1-1-0.DLL", "ucrtbase.dll"})
		ENGINE_CHECK(windows_dll(dll));
	for (const char* dll : {"VCRUNTIME140.dll", "vcruntime140_1.dll", "MSVCP140.dll", "msvcp140_2.dll", "concrt140.dll", "msvcr120.dll", "d3dx9_43.dll", "glfw3.dll"})
		ENGINE_CHECK(!windows_dll(dll));
	for (const char* dll : {"MSVCP140D.dll", "VCRUNTIME140D.dll", "vcruntime140_1d.dll", "ucrtbased.dll", "concrt140d.dll"}) ENGINE_CHECK(debug_runtime_dll(dll));
	for (const char* dll : {"MSVCP140.dll", "msvcp140_codecvt_ids.dll", "msvcp140_atomic_wait.dll", "vcruntime140_1.dll", "KERNEL32.dll", "kernel32d.dll"})
		ENGINE_CHECK(!debug_runtime_dll(dll));
}

#ifdef GAMEENGINE_HAVE_PLAYER_KIT
ENGINE_TEST(the_player_imports_only_windows_and_the_runtime_beside_it)
{
	const auto kit = player_kit(program_folder());
	const auto imports = dll_imports(kit.player);
	ENGINE_REQUIRE(static_cast<bool>(imports));
	ENGINE_CHECK(has_named(imports.value(), "KERNEL32.dll"));
	ENGINE_CHECK(has_named(imports.value(), "OPENGL32.dll"));
	ENGINE_CHECK(has_named(imports.value(), "VCRUNTIME140.dll"));
	for (const auto& dll : imports.value()) {
		ENGINE_CHECK(!debug_runtime_dll(dll));
		ENGINE_CHECK(windows_dll(dll) || fs::is_regular_file(kit.runtime / dll));
	}
	// Not programs: text, a program cut short, and none at all. None of them is read past its end.
	const auto folder = scratch("imports");
	write_file(folder / "text.exe", "MZ, and not much more");
	ENGINE_CHECK(dll_imports(folder / "text.exe").error().code == ErrorCode::ParseError);
	auto head = bytes_of(kit.player);
	for (const std::size_t cut : {std::size_t(64), std::size_t(1024), std::size_t(4096)}) {
		std::ofstream(folder / "cut.exe", std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(head.data()), std::streamsize(cut));
		ENGINE_CHECK(!dll_imports(folder / "cut.exe"));
	}
	ENGINE_CHECK(dll_imports(folder / "none.exe").error().code == ErrorCode::NotFound);
	fs::remove_all(folder);
}

ENGINE_TEST(a_package_of_the_sample_holds_the_player_its_materials_runtime_and_notices)
{
	const auto kit = player_kit(program_folder());
	const auto plan = plan_package(sample, sample_settings(), kit);
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(plan.cook.ok() && !plan.cook.assets.empty());
	// The four of Visual Studio's DLLs the player imports, and no other.
	std::vector<std::string> runtime;
	for (const auto& dll : plan.runtime_dlls) runtime.push_back(lower(dll));
	std::sort(runtime.begin(), runtime.end());
	ENGINE_CHECK(runtime == (std::vector<std::string>{"msvcp140.dll", "msvcp140_2.dll", "vcruntime140.dll", "vcruntime140_1.dll"}));
	std::vector<std::string> expected{"Physics Shooter.exe", "Physics Shooter.pak", std::string(notices_file_name)};
	for (const auto name : renderer::material_files) expected.push_back("materials/" + std::string(name));
	expected.insert(expected.end(), plan.runtime_dlls.begin(), plan.runtime_dlls.end());
	std::sort(expected.begin(), expected.end());
	ENGINE_CHECK(plan.paths() == expected);
	std::uint64_t bytes = plan.cook.bytes;
	for (const auto& file : plan.files) {
		if (file.path == "Physics Shooter.exe") ENGINE_CHECK(std::get<fs::path>(file.content) == kit.player);
		if (const auto* data = std::get_if<std::vector<std::uint8_t>>(&file.content)) bytes += data->size();
		else bytes += fs::file_size(std::get<fs::path>(file.content));
	}
	ENGINE_CHECK_EQ(plan.bytes, bytes);
	// The notices: each library in the player, then the sample's own credits.
	const auto notices = std::find_if(plan.files.begin(), plan.files.end(), [](const PackageFile& f) { return f.path == notices_file_name; });
	ENGINE_REQUIRE(notices != plan.files.end());
	const auto text = text_of(std::get<std::vector<std::uint8_t>>(notices->content));
	ENGINE_CHECK(text.starts_with("THIRD-PARTY NOTICES\n"));
	for (const char* library : {"Filament: ", "Zstandard (in Filament): ", "robin-map (in Filament): ", "cgltf (from Filament's third_party): ",
		     "stb_image (from Filament's third_party): ", "meshoptimizer (from Filament's third_party): ", "GLFW: ", "Dear ImGui: ", "Box3D: ", "ozz-animation: ", "Lua: ", "sol2: ", "Flecs: ", "GLM: "})
		ENGINE_CHECK(contains(text, std::string("\n") + library));
	ENGINE_CHECK(contains(text, "Copyright (C) 1994-2026 Lua.org, PUC-Rio."));
	ENGINE_CHECK(contains(text, "\nPhysics Shooter 1.0: the game's credits, from ASSET_LICENSES.md\n"));
	ENGINE_CHECK(contains(text, text_of(bytes_of(sample / "ASSET_LICENSES.md"))));
	ENGINE_CHECK(!contains(text, "ImGuizmo") && !contains(text, "spdlog"));
}

ENGINE_TEST(a_package_plan_names_what_is_missing_and_is_not_written)
{
	const auto kit = player_kit(program_folder());
	const auto empty = scratch("plans");
	const auto problems = [](const PackagePlan& plan) {
		std::string all;
		for (const auto& p : plan.problems) all += p + "\n";
		return all;
	};
	// A kit with nothing in it.
	auto plan = plan_package(sample, sample_settings(), player_kit(empty));
	ENGINE_CHECK(!plan.ok());
	ENGINE_CHECK(contains(problems(plan), "The player is not beside the editor"));
	ENGINE_CHECK(contains(problems(plan), "ui.filamat"));
	ENGINE_CHECK(contains(problems(plan), "notices"));
	// The player with no runtime beside it.
	auto no_runtime = kit;
	no_runtime.runtime = empty / "msvc-runtime";
	plan = plan_package(sample, sample_settings(), no_runtime);
	ENGINE_CHECK(contains(lower(problems(plan)), "needs vcruntime140.dll, which is not part of windows"));
	// A credits file that is not there, and settings a package cannot use.
	auto settings = sample_settings();
	settings.credits = "NO_SUCH_CREDITS.md";
	plan = plan_package(sample, settings, kit);
	ENGINE_CHECK(contains(problems(plan), "NO_SUCH_CREDITS.md"));
	settings = sample_settings();
	settings.name = "Physics/Shooter";
	plan = plan_package(sample, settings, kit);
	ENGINE_CHECK(contains(problems(plan), "The project settings"));
	// A plan with problems is not written: not even the folder.
	const auto folder = empty / "out";
	const auto written = write_package(plan, folder);
	ENGINE_CHECK(!written);
	ENGINE_CHECK(contains(written.error().message, "cannot be packaged"));
	ENGINE_CHECK(!fs::exists(folder));
	fs::remove_all(empty);
}
#endif

ENGINE_TEST(folders_a_package_may_go_into_and_those_it_refuses)
{
	using Kind = PackageFolder::Kind;
	const auto root = scratch("folders");
	ENGINE_CHECK(inspect_package_folder(root / "new").kind == Kind::Missing);
	fs::create_directories(root / "empty");
	ENGINE_CHECK(inspect_package_folder(root / "empty").kind == Kind::Empty);
	ENGINE_CHECK(inspect_package_folder({}).kind == Kind::Refused);
	// Someone's files, and a file where the folder would be.
	fs::create_directories(root / "theirs");
	write_file(root / "theirs" / "notes.txt", "mine");
	const auto theirs = inspect_package_folder(root / "theirs");
	ENGINE_CHECK(theirs.kind == Kind::Refused);
	ENGINE_CHECK(contains(theirs.problem, "Package Project did not write"));
	write_file(root / "file.txt", "x");
	ENGINE_CHECK(inspect_package_folder(root / "file.txt").kind == Kind::Refused);
	// Inside the project's asset folder, its files would be taken for assets; beside it, they are not.
	ENGINE_CHECK(inspect_package_folder(sample / "Assets" / "Packaged", sample).kind == Kind::Refused);
	ENGINE_CHECK(inspect_package_folder(sample / "Packaged", sample).kind == Kind::Missing);
	// An earlier package: what it wrote may be replaced, whatever the case of its name; anything else in the way stops it.
	const auto earlier = root / "earlier";
	fs::create_directories(earlier);
	PackageManifest m{"Game", "1.0", true, {{"Game.exe", 1, {}}}};
	write_file(earlier / "PACKAGE_MANIFEST.txt", write_manifest(m));
	write_file(earlier / "Game.exe", "x");
	write_file(earlier / "readme.txt", "kept");
	const auto found = inspect_package_folder(earlier, {}, {"Game.exe", "Game.pak"});
	ENGINE_CHECK(found.kind == Kind::Earlier);
	ENGINE_CHECK(found.manifest && found.manifest->game == "Game");
	ENGINE_CHECK(inspect_package_folder(earlier, {}, {"game.EXE"}).kind == Kind::Earlier);
	write_file(earlier / "Game.pak", "not the package's");
	const auto blocked = inspect_package_folder(earlier, {}, {"Game.exe", "Game.pak"});
	ENGINE_CHECK(blocked.kind == Kind::Refused);
	ENGINE_CHECK(contains(blocked.problem, "Game.pak"));
	// A manifest that does not read, or one naming a path out of the folder, makes the folder no package's.
	write_file(earlier / "PACKAGE_MANIFEST.txt", "ENGINE_PACKAGE 1\ngame \"Game\"\ncomplete 1\nfile \"../readme.txt\" 1 " + std::string(64, '0') + "\n");
	ENGINE_CHECK(inspect_package_folder(earlier).kind == Kind::Refused);
	write_file(earlier / "PACKAGE_MANIFEST.txt", "a shopping list");
	ENGINE_CHECK(inspect_package_folder(earlier).kind == Kind::Refused);
	// A package that did not finish leaves its staging folder, which stops the next until someone has looked.
	fs::create_directories(root / "unfinished" / ".package-staging");
	write_file(root / "unfinished" / "PACKAGE_MANIFEST.txt", write_manifest(m));
	const auto unfinished = inspect_package_folder(root / "unfinished");
	ENGINE_CHECK(unfinished.kind == Kind::Refused);
	ENGINE_CHECK(contains(unfinished.problem, "did not finish"));
	// The folders looked at are as they were.
	ENGINE_CHECK(fs::is_regular_file(earlier / "readme.txt") && fs::is_regular_file(root / "theirs" / "notes.txt"));
	ENGINE_CHECK(!fs::exists(root / "new") && !fs::exists(sample / "Packaged"));
	fs::remove_all(root);
}

#ifdef GAMEENGINE_HAVE_PLAYER_KIT
ENGINE_TEST(cancel_and_a_file_in_use_leave_the_folder_as_it_was)
{
	const auto plan = plan_package(sample, sample_settings(), player_kit(program_folder()));
	ENGINE_REQUIRE(plan.ok());
	const auto root = scratch("cancel");
	// Cancelled before it starts: nothing is left, not even the folders it would have made.
	PackageProgress stop;
	stop.cancel = true;
	const auto stopped = write_package(plan, root / "fresh" / "Game", &stop);
	ENGINE_CHECK(!stopped && stopped.error().message == package_cancelled);
	ENGINE_CHECK(!fs::exists(root / "fresh"));
	ENGINE_CHECK(fs::is_directory(root));
	// A package, then another cancelled four megabytes into its pack: the first is as it was.
	const auto folder = root / "Physics Shooter";
	PackageProgress first;
	const auto made = write_package(plan, folder, &first);
	ENGINE_REQUIRE(static_cast<bool>(made));
	ENGINE_CHECK_EQ(first.total.load(), plan.bytes);
	ENGINE_CHECK_EQ(first.done.load(), plan.bytes);
	const auto before = files_in(folder);
	ENGINE_CHECK(before.contains("PACKAGE_MANIFEST.txt") && !before.contains(".package-staging"));
	PackageProgress halfway;
	std::atomic<bool> finished{false};
	std::uint64_t cancelled_at = 0;
	std::thread watcher([&] {
		while (!finished && halfway.done < (4u << 20)) std::this_thread::yield();
		cancelled_at = halfway.done;
		halfway.cancel = true;
	});
	const auto second = write_package(plan, folder, &halfway);
	finished = true;
	watcher.join();
	ENGINE_CHECK(cancelled_at < plan.cook.bytes);
	ENGINE_CHECK(!second && second.error().message == package_cancelled);
	ENGINE_CHECK(files_in(folder) == before);
	ENGINE_CHECK(!fs::exists(folder / ".package-staging"));
#ifdef _WIN32
	// The game running from the folder: its program cannot be replaced, so nothing is, and it says why.
	FILE* running = _wfsopen((folder / "Physics Shooter.exe").c_str(), L"rb", _SH_DENYWR);
	ENGINE_REQUIRE(running != nullptr);
	const auto blocked = write_package(plan, folder);
	std::fclose(running);
	ENGINE_CHECK(!blocked);
	ENGINE_CHECK(contains(blocked.error().message, "Physics Shooter.exe") && contains(blocked.error().message, "in use"));
	ENGINE_CHECK(files_in(folder) == before);
	ENGINE_CHECK(!fs::exists(folder / ".package-staging"));
#endif
	// Closed, the package goes over the first, and gives the same bytes.
	const auto again = write_package(plan, folder);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value().over_earlier && again.value().removed.empty());
	ENGINE_CHECK(files_in(folder) == before);
	fs::remove_all(root);
}
#endif
