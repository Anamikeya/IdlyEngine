#pragma once

// Which thing the played character's `Interact` press is for (Milestone 14, slice 2d; plan 2.3): one chooser a tick, one target,
// and the short list of what can be done with it. The flow of what is then done is interactions.h's.
//
// Of the objects within reach the nearest and best looked at wins, by a score of its distance and the angle to it: from the
// camera's direction in first person, from halfway between the camera's and the character's in third (the camera's alone once they are a right angle apart). Of the four best the first
// that a ray from the eyes gets to is the target. Of equal scores the lower entity ID wins, and the present target keeps an
// advantage, so that it does not flicker. The camera is the tick's, never the drawn one: the same input gives the same choice at
// any frame rate, and without frames.
//
// A press there is a line or a way out for is the chooser's: the host takes it out of what scripts see (Taken). `InteractNext` is
// only where there are two lines to choose from. While something only goes on by itself ("Getting up") presses are the scripts'.

#include <engine/gameplay/interactions.h>

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::gameplay {

// The input actions' names, as Game.project's input_action lines have them.
inline constexpr std::string_view interact_action = "Interact";          // Does the marked line.
inline constexpr std::string_view interact_next_action = "InteractNext"; // Marks the next one.
inline constexpr std::string_view put_down_action = "PutDown";           // Slice 3a.

// How far off a target's focus may be, in metres across the ground.
inline constexpr double choice_reach = 1.9;
// The present target's score counts so much of what it is.
inline constexpr double choice_keep = 0.85;
inline constexpr std::size_t choice_rays = 4, choice_lines = 4;
// A second press so many ticks after one that began something is the same person in a hurry, not a wish to stop.
inline constexpr std::uint64_t choice_haste = 15;

struct InteractionLine {
	std::string action; // Its id in the object's file.
	std::string text;   // "Open the drawer".
	std::string why;    // Not empty: it cannot be done just now, for this reason ("Something is in the way").
	bool marked = false; // A press does it now; never one with a `why`.
};

// What the played character can do now, for a host to show.
struct InteractionOffer {
	EntityId target = 0; // 0: none; there are no lines then.
	std::string key;     // The target's.
	physics::Vec3 focus; // Where it is looked for, in the world: the list belongs beside it.
	std::vector<InteractionLine> lines; // At most choice_lines.
	// The way out of what is being done: "Stand up", "Stop". A line of its own below the others, never one of the four. Empty: none.
	std::string way_out;
	bool way_out_marked = false;
	std::string doing; // What goes on by itself, only said: "Getting up". Empty: nothing.
	[[nodiscard]] bool empty() const noexcept { return lines.empty() && way_out.empty() && doing.empty(); }
};

class InteractionChooser {
public:
	// All must outlive this. `bounds` gives a model's size, for objects without a point named `focus`.
	InteractionChooser(Interactions& things, const Scene& scene, const physics::ScenePhysics& physics, Game& game, physics::BoundsSource bounds = {});

	// The presses that were its own.
	struct Taken {
		bool interact = false, next = false;
	};
	// One tick, after the game's rules and before the scripts: chooses, and does what Interact and InteractNext ask.
	Taken tick(const InputFrame& input);

	[[nodiscard]] const InteractionOffer& offer() const noexcept { return offer_; }
	// Whether the entity is the target or a part of it: what a host draws the highlight around.
	[[nodiscard]] bool highlighted(EntityId entity) const { return shown_.contains(entity); }

	// Off, with its list and its presses, until every reason is taken back: a conversation, a menu. A suspended chooser takes no press.
	void suspend(std::string_view reason) { reasons_.emplace(reason); }
	void resume(std::string_view reason);
	[[nodiscard]] bool suspended() const noexcept { return !reasons_.empty(); }

private:
	struct Eyes {
		physics::Vec3 at;
		double yaw = 0, pitch = 0; // As Game::PlayerView has them.
		bool first_person = false;
	};
	[[nodiscard]] std::optional<Eyes> eyes(EntityId person, const CharacterStatus& status) const;
	[[nodiscard]] std::optional<physics::Vec3> focus_of(EntityId object, const assets::ObjectData& data);
	[[nodiscard]] bool seen(const Eyes& eyes, EntityId person, EntityId object, const assets::ObjectData& data, physics::Vec3 focus) const;
	[[nodiscard]] bool reaches(const Eyes& eyes, EntityId person, EntityId object, physics::Vec3 point) const;
	void choose(EntityId person);
	void ways_out(EntityId person);
	void mark();
	bool next(); // False where there is nothing to choose between.
	void act(EntityId person);

	Interactions& things_;
	const Scene& scene_;
	const physics::ScenePhysics& physics_;
	Game& game_;
	physics::BoundsSource bounds_;
	InteractionOffer offer_;
	EntityId before_ = 0; // The last target.
	// Where the person moved the mark to; on another target it is forgotten.
	struct Mark {
		EntityId object = 0;
		std::string action; // Empty: the way out.
	};
	std::optional<Mark> marked_;
	struct Middle {
		physics::Vec3 at; // In the object's own space.
		std::uint64_t moved = 0;
	};
	std::map<EntityId, Middle> middles_;
	std::set<EntityId> shown_;
	std::set<std::string, std::less<>> reasons_;
	std::uint64_t ticks_ = 0, began_ = 0, pressed_ = 0; // The presses that began something, and those and the ones that ended something.
};

} // namespace engine::gameplay
