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
// only where there are two lines to choose from. What the hands hold has its lines after the target's, or alone where there is no
// target, and `PutDown` puts the thing taken last down whatever is marked. While something only goes on by itself ("Getting up") presses are the scripts'.
//
// A screen (slice 2e) has a button for each line, which does that line whatever is marked (TouchedLine), and a tap on the thing
// itself (ScreenPoint): it is followed from the camera of the tick in which the finger came down to the first thing there, or to the one whose focus is a finger's
// width off. What has one line is done at once, also from across the room, walking there; what has several, or cannot be done
// just now, becomes the target until the person walks away from it, looks elsewhere or taps on nothing. For a moment after a press
// began or ended something taps do nothing: the second of two in haste was for the button that has gone.
//
// While somebody reads (slice 3b) there is no target and all presses are the page's: `Interact` turns it, and stops after the last;
// `InteractNext` turns back and `PutDown` stops at once. The two lines keep their places on the first and the last page, grey.
// For a moment after a press that stopped it no key and no button does anything: the second of two in haste was for the page.

#include <engine/gameplay/interactions.h>

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::gameplay {

// The input actions' names, as Game.project's input_action lines have them.
inline constexpr std::string_view interact_action = "Interact";          // Does the marked line.
inline constexpr std::string_view interact_next_action = "InteractNext"; // Marks the next one.
inline constexpr std::string_view put_down_action = "PutDown";           // Puts down what was taken last.
// The lines of a page, as an object's action is named for the others.
inline constexpr std::string_view next_page_line = "next_page", page_back_line = "page_back";

// How far off a target's focus may be, in metres across the ground.
inline constexpr double choice_reach = 1.9;
// The present target's score counts so much of what it is.
inline constexpr double choice_keep = 0.85;
inline constexpr std::size_t choice_rays = 4, choice_lines = 4;
// A second press so many ticks after one that began something is the same person in a hurry, not a wish to stop.
inline constexpr std::uint64_t choice_haste = 15;
// A tap this near a thing's focus means it, in halves of the picture's height: 25 dp on a screen 360 dp high.
inline constexpr double tap_width = 0.14;
// What was tapped stays the target for so many ticks, unless the person walks away from it first: once it has been the target for
// tap_settles ticks, by this many metres from the nearest they have been. Who walks past it on the way has that long to press.
inline constexpr std::uint64_t tap_keeps = 600, tap_settles = 120;
inline constexpr double tap_walk = 0.3;
// Of a thing out of reach what can be done is asked again only so often: it means finding the way there for each line.
inline constexpr std::uint64_t tap_asks = 15;
// Whether what is held can be put down, or that there is no room for it, stays for so many ticks before it is asked again: it takes looking
// everywhere (0.35 ms on average and up to 1.4 on a PC among 300 things: docs/evidence/m14-phone). A press asks at once.
inline constexpr std::uint64_t room_asks = 10;
// So many ticks back the camera is known for a tap: longer than a tap is.
inline constexpr std::size_t tap_cameras = 18;

struct InteractionLine {
	std::string action; // Its id in the object's file.
	std::string text;   // "Open the drawer".
	std::string why;    // Not empty: it cannot be done just now, for this reason ("Something is in the way").
	bool marked = false; // A press does it now; never one with a `why`.
	EntityId object = 0;    // The target, or a thing in the hand.
	bool puts_down = false; // What `PutDown` does, whatever is marked.
};

// What the played character can do now, for a host to show.
struct InteractionOffer {
	EntityId target = 0; // 0: none; the lines are of what is in the hands then.
	std::string key;     // The target's.
	physics::Vec3 focus; // Where it is looked for, in the world: the list belongs beside it.
	std::vector<InteractionLine> lines; // At most choice_lines.
	// The way out of what is being done: "Stand up", "Stop". A line of its own below the others, never one of the four. Empty: none.
	std::string way_out;
	bool way_out_marked = false;
	std::string doing; // What goes on by itself, only said: "Getting up". Empty: nothing.
	std::optional<InteractionPage> page; // To be shown large. There is no target then, and the lines are its two.
	[[nodiscard]] bool empty() const noexcept { return lines.empty() && way_out.empty() && doing.empty(); }
};

class InteractionChooser {
public:
	// All must outlive this. `bounds` gives a model's size, for objects without a point named `focus`.
	InteractionChooser(Interactions& things, const Scene& scene, const physics::ScenePhysics& physics, Game& game, physics::BoundsSource bounds = {});

	// The presses that were its own.
	struct Taken {
		bool interact = false, next = false, put_down = false;
	};
	// One tick, after the game's rules and before the scripts: chooses, and does what Interact, InteractNext and PutDown ask.
	Taken tick(const InputFrame& input);

	[[nodiscard]] const InteractionOffer& offer() const noexcept { return offer_; }
	// Whether the entity is the target or a part of it: what a host draws the highlight around.
	[[nodiscard]] bool highlighted(EntityId entity) const { return shown_.contains(entity); }

	// Off, with its list and its presses, until every reason is taken back: a conversation, a menu. A suspended chooser takes no press.
	void suspend(std::string_view reason) { reasons_.emplace(reason); }
	void resume(std::string_view reason);
	[[nodiscard]] bool suspended() const noexcept { return !reasons_.empty(); }

private:
	using Eyes = InteractionLook;
	[[nodiscard]] std::optional<physics::Vec3> focus_of(EntityId object, const assets::ObjectData& data);
	[[nodiscard]] bool seen(const Eyes& eyes, EntityId person, EntityId object, const assets::ObjectData& data, physics::Vec3 focus) const;
	[[nodiscard]] bool reaches(const Eyes& eyes, EntityId person, EntityId object, physics::Vec3 point) const;
	void choose(EntityId person);
	struct Lines {
		std::vector<InteractionLine> lines;
		std::string too_far; // Why, when one is only too far away.
	};
	[[nodiscard]] Lines lines_of(EntityId person, EntityId object, const assets::ObjectData& data);
	void set_target(EntityId object, physics::Vec3 focus, std::vector<InteractionLine> lines);
	bool keep_picked(EntityId person, const CharacterStatus& status);
	[[nodiscard]] bool usable(EntityId person, EntityId object, const assets::ObjectData& data) const;
	// The camera a tap goes out from.
	struct Lens {
		physics::Vec3 at;
		std::array<double, 3> right, up, back;
		double half = 1; // The tangent of half its vertical angle.
	};
	[[nodiscard]] std::optional<Lens> lens(EntityId person) const;
	std::vector<Lens> lately_; // The last ticks', the newest first; all the same person's.
	EntityId whose_ = 0;
	[[nodiscard]] EntityId tapped(EntityId person, const ScreenPoint& tap); // 0: nothing that can be used.
	void do_tap(EntityId person, const ScreenPoint& tap);
	void add_neighbours(EntityId person);
	void add_held(EntityId person); // The lines of what the hands hold.
	[[nodiscard]] std::vector<EntityId> in_hand(EntityId person) const; // The one taken last first.
	bool put_down(EntityId person); // False with empty hands.
	void do_line(EntityId person, const TouchedLine& line);
	void begin(EntityId person, EntityId object, const std::string& action);
	void end(EntityId person);
	void ways_out(EntityId person);
	bool read_on(EntityId person); // Offers the page's lines; false when nothing is read.
	void turn(EntityId person, int by);
	void shut(EntityId person);
	bool just_shut() const;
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
		EntityId target = 0, object = 0; // Of the offer, and of the line.
		std::string action; // Empty: the way out.
	};
	std::optional<Mark> marked_;
	struct Picked { // By a tap.
		EntityId object = 0;
		double nearest = 0; // How near the person has been since, across the ground.
		std::uint64_t tick = 0;
		std::vector<InteractionLine> lines; // As they were at the tick `asked`.
		std::uint64_t asked = 0, moved = 0;
	};
	std::optional<Picked> picked_;
	struct Room { // For putting down what is held.
		EntityId object = 0;
		std::string action, why; // Why not; empty: there is room.
		std::uint64_t tick = 0; // When it was asked.
	};
	std::vector<Room> room_;
	struct Middle {
		physics::Vec3 at; // In the object's own space.
		std::uint64_t moved = 0;
	};
	std::map<EntityId, Middle> middles_;
	std::set<EntityId> shown_;
	std::set<std::string, std::less<>> reasons_;
	std::uint64_t ticks_ = 0, began_ = 0, pressed_ = 0; // The presses that began something, and those and the ones that ended something.
	std::uint64_t shut_ = 0; // When reading, or another stay of the hands, was ended by a press.
};

} // namespace engine::gameplay
