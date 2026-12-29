#pragma once
// A game to use things in (Milestone 14, slice 2b): the interaction proof's room and mannequin, with object files in place of the
// proof's driver. Written into a folder of its own, which goes with it. Parts do not move before slice 2c, so the chair stands
// where one sits down on it, and the drawer's front is where its handle is held.
#include "engine/test/test.h"

#include <engine/player/headless.h>
#include <engine/player/player_game.h>
#include <engine/scene/Scene.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace engine::test {

inline constexpr const char* flow_chair = R"(ENGINE_OBJECT 1
name "Chair"
state spot out near
point front at 0 0 0.62 yaw 0
point left at 0.60 0 0.05 yaw 0
point right at -0.60 0 0.05 yaw 0
point seat at 0 0 0.33 yaw 0
action sit "Sit"
  kind stay
  stand front left right
  hold seat
  posture sitting
  enter "Sitting_Enter"
  set spot near at 0.9
  loop "Sitting_Idle_Loop"
  after spot out
  leave "Sitting_Exit"
  exit front left right
)";
inline constexpr const char* flow_drawer = R"(ENGINE_OBJECT 1
name "Drawer"
state drawer closed open
state lock unlocked locked
point front at 0.705 0 -0.08 yaw -90
point grip at 0.045 0.01 0
action open "Open"
  when drawer closed and lock unlocked
  stand front
  enter reach
  hand any grip
  set drawer open at touch
action close "Close"
  when drawer open
  stand front
  enter reach
  hand any grip
  set drawer closed at touch
)";
inline constexpr const char* flow_bell = R"(ENGINE_OBJECT 1
name "Bell"
state rung no yes
point top at 0 0.02 0.10
action ring "Ring"
  from standing sitting
  uses hands
  reach 0.9
  enter reach
  hand any top
  set rung yes at touch
)";

inline std::string hex_id(std::uint64_t id)
{
	char text[17];
	std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(id));
	return text;
}

struct FlowProject {
	std::filesystem::path folder;

	// `change` may alter the scene before it is written.
	explicit FlowProject(const std::string& name, const std::filesystem::path& proof, const std::filesystem::path& mannequin, const std::function<void(SceneSnapshot&)>& change = {})
		: folder(std::filesystem::temp_directory_path() / name)
	{
		namespace fs = std::filesystem;
		fs::remove_all(folder);
		fs::create_directories(folder);
		fs::copy(proof, folder, fs::copy_options::recursive);
		std::ifstream file(mannequin, std::ios::binary);
		const std::string person((std::istreambuf_iterator<char>(file)), {});
		ENGINE_REQUIRE(!person.empty());
		std::map<std::string, AssetRef> files;
		std::uint64_t id = 0xf10a000000000001u;
		fs::create_directories(folder / "Assets/Objects");
		for (const auto& [path, text] : std::map<std::string, std::string>{{"chair", flow_chair}, {"drawer", flow_drawer}, {"bell", flow_bell}, {"mannequin", person}}) {
			files[path] = {id, "Objects/" + path + ".object"};
			std::ofstream(folder / "Assets/Objects" / (path + ".object"), std::ios::binary) << text;
			std::ofstream(folder / "Assets/Objects" / (path + ".object.meta"), std::ios::binary) << "version = 1\nid = " << hex_id(id++) << "\n";
		}
		std::ifstream in(folder / "Scenes/third_person.scene", std::ios::binary);
		auto read = read_scene(in);
		in.close();
		ENGINE_REQUIRE(static_cast<bool>(read));
		SceneSnapshot scene = std::move(read.value());
		const auto uses = [&](const std::string& file, const std::string& key) {
			InteractComponent i;
			i.object = files.at(file);
			i.key = key;
			return i;
		};
		EntityId chair = 0;
		EntityRecord other;
		for (auto& e : scene.entities) {
			if (e.name == "Chair") {
				chair = e.id;
				e.transform.position = {0, 0, 0.65};
				e.transform.rotation = {0, 1, 0, 0};
				for (auto& c : e.components.colliders) c.center.z = -c.center.z;
				e.components.interact = uses("chair", "chair");
			} else if (e.name == "Drawer") {
				e.components.interact = uses("drawer", "drawer");
			} else if (e.name == "Player") {
				e.components.interact = uses("mannequin", "");
				other = e;
			}
		}
		for (auto& e : scene.entities) {
			if (e.parent == chair) e.transform.position.z = -e.transform.position.z;
		}
		other.id = scene.next_id++;
		other.name = "Ann";
		other.transform.position = {-1.2, 0, 1.9};
		for (auto& b : other.components.behaviors) b.values.emplace_back("input", 0.0);
		scene.entities.push_back(other);
		EntityRecord bell; // On the sideboard, where the folder lies.
		bell.id = scene.next_id++;
		bell.name = "Bell";
		bell.transform.position = {1.6, 0.81, -2.325};
		bell.components.interact = uses("bell", "bell");
		scene.entities.push_back(bell);
		if (change) change(scene);
		std::ofstream out(folder / "Scenes/flow.scene", std::ios::binary);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene)));
		std::ofstream(folder / "Game.project", std::ios::binary) << "ENGINE_PROJECT 1\nname \"Flow\"\nstart_scene \"Scenes/flow.scene\"\n";
	}
	~FlowProject()
	{
		std::error_code ec;
		std::filesystem::remove_all(folder, ec);
	}
	FlowProject(const FlowProject&) = delete;
	FlowProject& operator=(const FlowProject&) = delete;

	[[nodiscard]] std::unique_ptr<player::PlayerGame> open() const
	{
		auto files = player::open_game_folder(folder);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto game = player::PlayerGame::open(std::move(files.value()));
		if (!game) std::fprintf(stderr, "%s\n", game.error().message.c_str());
		ENGINE_REQUIRE(static_cast<bool>(game));
		return std::move(game.value());
	}
};

} // namespace engine::test
