#pragma once
// The arena as the scene lays it out, so it is made and changed in the editor like any scene (Milestone 8, slice 4).
// By name, at the scene's root:
//   "Wall ..." and "Cover ..."   boxes nothing walks or shoots through: the unit cube scaled, not rotated
//   "Survivor Start ..."         where survivors appear
//   "Zombie Spawn ..."           where zombies come from
//   "Floor"                      its size bounds the arena
//   "Survivor Look 1" to "4", "Zombie Look", "Zombie Runner Look", "Hurt Look"
//                                the models the characters are drawn with (arena_view.h)
#include "dead_signal_sim.h"

#include <engine/scene/Scene.hpp>

#include <string>
#include <vector>

namespace dead_signal {

// Problems (a rotated wall, no start point) go to `problems`; the arena is still made from what there is.
Arena arena_from_scene(const engine::SceneSnapshot &, std::vector<std::string> *problems = nullptr);

} // namespace dead_signal
