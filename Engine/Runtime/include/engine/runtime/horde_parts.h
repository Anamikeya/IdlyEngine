#pragma once
// Drawing a horde (Milestone 9, slice 4). Each agent is drawn as its spawner's model: the spawner entity's own mesh is
// the template, hidden in Play, and every agent a copy of it (the spawner needs a model and an Animator, whose clips
// the agents play), placed where the agent is, scaled and turned as it is,
// and posed from its clip and clip time. The clips are the model's own, found by name:
//   idle "idle" | walk "walk" | run "run", "jog", "sprint" | attack "attack", "punch", "bite", "swing" |
//   hit "hit", "react", "stagger" | die "death", "die", "dead"
// A clip it lacks falls back to walk, then idle, then the first. Poses come from an animation system of the horde's
// own, apart from the scene's animators.
// Level of detail: the agents nearest the player's camera, up to a budget, are skinned as above; the rest are one
// instanced crowd per spawner, posed from its clips baked once into a vertex animation (vertex_animation.h).
#include <engine/animation/animation.h>
#include <engine/gameplay/game.h>
#include <engine/runtime/frame_parts.h>
#include <engine/runtime/scene_view.h>
#include <engine/runtime/vertex_animation.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace engine::runtime {

struct HordeDrawStats {
	std::size_t drawn = 0;   // Agents drawn this frame.
	std::size_t posed = 0;   // Of them, with a pose from their clips (the others at rest: no clips found).
	std::size_t skinned = 0; // Of them, as skinned copies, nearest the camera.
	std::size_t crowd = 0;   // Of them, in crowds from vertex animations.
	std::size_t baked = 0;   // Spawners whose clips are baked.
};

struct HordeDrawOptions {
	std::size_t skinned_budget = 48; // Nearest agents drawn with their own skeleton; the rest in crowds.
	bool crowds = true;              // Off: every agent skinned.
};

class HordeDrawing {
public:
	// Adds the game's horde to `parts`: hides each spawner's own model and adds a copy for each agent. Does nothing for a
	// game without a horde. Problems (a spawner with no model) go to `problem` once each.
	void add(SceneParts &parts, const SceneView &view, const gameplay::Game &game, const std::function<void(const std::string &)> &problem);
	HordeDrawOptions options;
	const HordeDrawStats &stats() const { return stats_; }
	// The clip a spawner's agents play for `kind`, once drawn; empty when none was found.
	std::string clip_for(EntityId spawner, horde::Clip kind) const
	{
		const auto found = looks_.find(spawner);
		return found == looks_.end() ? std::string() : found->second.names[std::size_t(kind)];
	}

	// The clip of each horde clip kind in `clips`, by the names above: indices into the clip set, or nothing.
	static std::array<std::optional<std::size_t>, std::size_t(horde::Clip::Count)> match_clips(const animation::ClipSet &clips);

private:
	struct Look {
		std::shared_ptr<const animation::ClipSet> clips;
		std::array<std::string, std::size_t(horde::Clip::Count)> names; // Empty: rest pose.
		bool resolved = false;
		std::optional<BakedAnimation> baked; // Its clips as a vertex animation, by horde clip kind.
		const void *baked_mesh = nullptr;    // The model it was baked on: spawners sharing a model and clips share it.
		bool bake_tried = false;
	};
	std::map<EntityId, Look> looks_;
	animation::AnimationSystem animation_;
	HordeDrawStats stats_;
};

} // namespace engine::runtime
