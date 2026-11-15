#include "arena_from_scene.h"

#include <algorithm>
#include <cmath>

namespace dead_signal {

namespace {

bool starts_with(const std::string &s, std::string_view prefix)
{
	return s.size() >= prefix.size() && std::string_view(s).substr(0, prefix.size()) == prefix;
}

} // namespace

Arena arena_from_scene(const engine::SceneSnapshot &scene, std::vector<std::string> *problems)
{
	const auto problem = [&](std::string text) {
		if (problems) {
			problems->push_back(std::move(text));
		}
	};
	Arena arena;
	bool sized = false;
	for (const auto &e : scene.entities) {
		const auto &t = e.transform;
		const Vec2 at{static_cast<float>(t.position.x), static_cast<float>(t.position.z)};
		if (e.parent != 0 && (starts_with(e.name, "Wall") || starts_with(e.name, "Cover") || starts_with(e.name, "Survivor Start") ||
								 starts_with(e.name, "Zombie Spawn"))) {
			problem("'" + e.name + "' is inside another entity; the arena reads only the scene's root");
			continue;
		}
		if (starts_with(e.name, "Wall") || starts_with(e.name, "Cover")) {
			const auto &q = t.rotation;
			if (std::abs(q.x) > 1e-3 || std::abs(q.y) > 1e-3 || std::abs(q.z) > 1e-3) {
				problem("'" + e.name + "' is rotated; walls and cover are read as boxes along the axes");
			}
			const float hx = static_cast<float>(std::abs(t.scale.x)) / 2, hz = static_cast<float>(std::abs(t.scale.z)) / 2;
			arena.walls.push_back({{at.x - hx, at.z - hz}, {at.x + hx, at.z + hz}});
		} else if (starts_with(e.name, "Survivor Start")) {
			arena.survivor_starts.push_back(at);
		} else if (starts_with(e.name, "Zombie Spawn")) {
			arena.zombie_spawns.push_back(at);
		} else if (e.name == "Floor") {
			arena.half_extent = static_cast<float>(std::max(std::abs(t.scale.x), std::abs(t.scale.z))) / 2;
			sized = true;
		}
	}
	if (!sized) {
		problem("The scene has no 'Floor'; the arena is 40 m across");
	}
	if (arena.survivor_starts.empty()) {
		problem("The scene has no 'Survivor Start'; survivors start in the middle");
	}
	if (arena.zombie_spawns.empty()) {
		problem("The scene has no 'Zombie Spawn'; zombies come from the north edge");
	}
	return arena;
}

} // namespace dead_signal
