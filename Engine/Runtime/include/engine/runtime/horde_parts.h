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
// Between ticks (Milestone 11): each agent is drawn between where the last tick found it and where it left it, matched
// by id (a removal reorders them): its position, its yaw the short way and its clip time.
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
#include <vector>

namespace engine::runtime {

struct HordeDrawStats {
	std::size_t drawn = 0;   // Agents drawn this frame.
	std::size_t posed = 0;   // Of them, with a pose from their clips (the others at rest: no clips found).
	std::size_t skinned = 0; // Of them, as skinned copies, nearest the camera.
	std::size_t crowd = 0;   // Of them, in crowds from vertex animations.
	std::size_t baked = 0;   // Spawners whose clips are baked.
};

// An agent as a tick found or left it: what is drawn between ticks.
struct HordeAgentState {
	std::uint32_t id = 0;
	horde::Vec2 position{};
	float yaw = 0;
	horde::Clip clip = horde::Clip::Idle;
	float clip_time = 0;
};

struct HordeDrawOptions {
	std::size_t skinned_budget = 48; // Nearest agents drawn with their own skeleton; the rest in crowds.
	bool crowds = true;              // Off: every agent skinned.
};

class HordeDrawing {
public:
	// Adds the game's horde to `parts`: hides each spawner's own model and adds a copy for each agent. Does nothing for a
	// game without a horde. Problems (a spawner with no model) go to `problem` once each.
	// `alpha` is how far the frame is into the next tick (PlaySession::interpolation_alpha()): agents are drawn between
	// their states before and after the last tick. 1 draws them as the tick left them.
	void add(SceneParts &parts, const SceneView &view, const gameplay::Game &game, const std::function<void(const std::string &)> &problem,
			 double alpha = 1);

	// ---- Between ticks (Milestone 11) ----
	// A move longer than this in one tick, in metres, is a teleport: drawn at once.
	static constexpr double teleport_distance = 2.0;
	// The agents as the tick about to run finds them, about 24 bytes an agent; PlaySession calls it at the start of every
	// tick. Null (no horde) forgets them.
	void begin_tick(const horde::HordeWorld *world);
	// Draws every agent where it is until the next tick has run.
	void forget_tick() { before_.clear(); }
	// An agent as drawn `alpha` of the way from `before` to `after`: its position and clip time lerped, its yaw turned the
	// short way. Exactly `after` when `before` is null (new in the tick), when its clip changed or started over, when it
	// moved more than teleport_distance, and at alpha 1 or more; exactly `*before` at alpha 0 or less.
	static HordeAgentState between(const HordeAgentState *before, const HordeAgentState &after, double alpha);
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
	std::vector<HordeAgentState> before_; // By ascending id.
};

} // namespace engine::runtime
