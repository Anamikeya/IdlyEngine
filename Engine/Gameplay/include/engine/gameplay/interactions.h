#pragma once

// What characters do with the things around them (Milestone 14, slice 2b; plan 2.2): "actor A does action X on object B", from
// the check of whether it can to the moment A is free again. Object files (engine/assets/object_file.h) say what can be done.
// This is the only owner of an interaction: nothing else holds the character, a reservation or a hand.
//
// An action goes through steps: it is checked and all it names is reserved; the character walks up (Approach), is held, turns
// and steps to its point (Align), does it (Enter) and is let go, or stays (Loop) until it leaves (Leave). The body and the
// hands have a row of steps each. Time is counted in ticks, from the clips' lengths in their assets. No clock, no frame, no
// drawn pose and no randomness is read, so the same requests and input give the same game with or without a picture.
//
// A state changes at one tick or not at all; its parts then go to their poses, moved through the command bus, and whoever stands
// on one or is kept at one goes along. A part waits for another character in its way, and after two seconds it goes back and the
// state with it; what an `after` changed never goes back, it waits. A state linked to another object's takes its value in the same tick.
//
// A hand holds a thing (slice 3a): it is a child of the character then, at a fixed place beside them, without its colliders;
// where a picture shows it, in the hand, is the picture's affair. It is put on a `place` of an object, at the free spot nearest
// to where the character looks, and is a child of the part that has the place. Who takes or puts walks to where the hand gets to
// it and need not have a point to stand on; from a posture the hands do it alone. A holder who falls, dies or is removed leaves it
// on the floor by them.
//
// Reading (slice 3b) is a `stay` of the hands, of a body that sits or stands: what has begun later ends first. Its page is a
// number here; the text on the screen, and where the hands have the thing meanwhile, are pictures.
//
// What lasts of a scene is a list of named texts (remember, recall): every state, and where the things are that can be carried.

#include <engine/assets/object_file.h>
#include <engine/commands/CommandBus.hpp>
#include <engine/gameplay/game.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::gameplay {

enum class InteractionStep : std::uint8_t { None, Approach, Align, Enter, Loop, Leave };
enum class InteractionChannel : std::uint8_t { Body, Hands };
// Why an action was not begun, or ended before it was done.
enum class InteractionRefusal : std::uint8_t {
	None,
	Unavailable, // Its conditions or the posture do not allow it, or there is no such thing.
	NotClear,    // Something stands where its `clear` asks for room.
	InUse,       // Somebody else has reserved what it needs.
	Busy,        // The character is doing something else.
	HandsFull,
	NoRoom,      // No point to stand on is free and can be walked to.
	TooFar,
	Blocked,     // Something came in the way of the walk there.
	Cancelled,   // By the person, a script, or the end of the thing or the character.
};
[[nodiscard]] const char* to_string(InteractionStep step) noexcept; // "none", "approach", ...
[[nodiscard]] const char* to_string(InteractionRefusal refusal) noexcept; // "none", "unavailable", "not_clear", "in_use", ...

struct InteractionAnswer {
	InteractionRefusal refusal = InteractionRefusal::None;
	std::string text; // For a person: "Somebody else is using it".
	explicit operator bool() const noexcept { return refusal == InteractionRefusal::None; }
};

// Something that happened, for scripts (slice 4), in the order it did. Every Begin is followed by one End or one Cancelled of the
// same action, however it ends; `first`'s action has its own, before those of the one it comes before.
struct InteractionEvent {
	enum class What : std::uint8_t {
		Begin,     // An action was begun: the character sets out.
		Loop,      // A `stay` has come to where it stays: they sit.
		End,       // It is over and was done, and the character is free of it: also one that was broken off once all it changes was
		           // changed, or the thing was in the hand or put down; a `stay` that was left after its Loop.
		Cancelled, // It is over and was not done: broken off before that, or its part went back.
		State,     // A state has another value.
	};
	What what = What::Begin;
	EntityId object = 0;
	EntityId actor = 0;        // Not of a State.
	std::string name;          // The action's, or the state's.
	std::string value, before; // Of a State.
};
[[nodiscard]] const char* to_string(InteractionEvent::What what) noexcept; // "begin", "loop", "end", "cancelled", "state".

// Something wrong with a scene's object, or that went wrong with it.
struct InteractionProblem {
	EntityId entity = 0; // 0: of none in particular.
	std::string name;    // The entity's.
	std::string what;    // "it has a state or a place and no key, so nothing about it is remembered"
	bool lasts = false;  // How the scene and its files are, which a changed file may mend; else something that happened.
	[[nodiscard]] std::string text() const { return entity ? "Interactions: '" + name + "': " + what : "Interactions: " + what; }
};

struct InteractionSetup {
	std::string scene; // The scene's name in what is remembered: "Scenes/room", without `.scene`.
	// The object or character file a reference names; null with the reason in `problem`.
	std::function<std::shared_ptr<const assets::ObjectData>(const AssetRef& file, std::string& problem)> object;
	// How long an actor's clip is, in seconds. Nothing when the actor has clips and this is not one; 0 for an actor without any
	// (a first-person player nobody sees), whose actions take as long as one whose clip is missing.
	std::function<std::optional<double>(EntityId actor, const std::string& clip)> clip_seconds;
	std::function<bool(EntityId actor)> fallen; // Lies as a ragdoll: it can do nothing.
	physics::BoundsSource bounds; // For ways round Mesh and Hull colliders; they are not walked round without it.
};

// Missing clips take this long, in seconds.
inline constexpr double missing_clip_seconds = 0.5;
// A held character steps at most so far from where it stood to where the action holds it, in metres.
inline constexpr double longest_align = 1.5;
// A walk to an object is at most so long, in metres.
inline constexpr double longest_way = 10;
// How far a hand gets, in metres across the ground from the feet, for an action that does not say.
inline constexpr double hand_reach = 1;

// What one channel of a character is doing.
struct InteractionActivity {
	EntityId object = 0; // 0: nothing.
	std::string key;     // The object's.
	std::string action;  // The one done now: `first`'s while that is done.
	std::string then;    // And then the one that was asked for, else empty.
	InteractionStep step = InteractionStep::None;
	std::uint64_t ticks = 0; // In this step.
	bool leaving = false;    // It was asked to end.
	bool changed = false;    // Something it sets has been set: from here on a `once` goes on to its end.
	std::uint64_t request = 0; // The later one was begun later.
};

struct InteractionActor {
	EntityId entity = 0;
	std::string posture = "standing";
	InteractionActivity body, hands;
	std::array<EntityId, 2> holding{}; // Left, right: the thing in that hand, or 0.
	InteractionAnswer last; // Why the last request was refused or its action broken off; None once one is begun, and for one that was done.
};

// Something only one may use at a time.
struct InteractionReservation {
	enum class What : std::uint8_t { Point, State, Part };
	EntityId object = 0;
	What what = What::Point;
	std::string name;
	EntityId actor = 0;
	InteractionChannel channel = InteractionChannel::Body;
	std::uint64_t request = 0; // Of the action that holds it.
};

// What a picture of an actor needs to be drawn; nothing in the game reads it.
struct InteractionPicture {
	struct Clip {
		std::string name; // Empty: the actor's own.
		std::uint64_t serial = 0; // Another one for each time a clip begins.
		double blend = 0.2;
		bool loop = false, mirrored = false;
		bool stopped = false; // It waits where it is, while a part is on its way.
		double start = 0;     // Seconds into it where it begins: getting up from half way down.
	};
	struct Grip {
		bool on = false;
		bool contact = false; // On a grip; else at the character's side, out of the other's way.
		std::uint64_t serial = 0;
		physics::Vec3 point;  // World.
		std::optional<std::array<double, 4>> rotation;
		int arrives = -1;     // The hand, with what is in it, is there in so many ticks; -1: it goes there as any hand does.
		// What the hand holds, and where that is in the grip's own frame (fingers along -Z, the back of the hand up).
		EntityId thing = 0;
		std::array<double, 3> at{};
		std::array<double, 4> turn{0, 0, 0, 1};
		std::uint64_t held_serial = 0; // Another one for each time something is taken.
		// Where a first person has it before the eyes, turned with the look: +X to the left, +Z ahead.
		std::array<double, 3> view_at{};
		std::array<double, 4> view_turn{0, 0, 0, 1};
	};
	bool held = false;
	Clip body, upper;
	std::array<Grip, 2> hands; // Left, right.
	std::string seat_clip;     // While in a posture or on the way in or out of it: the clip whose feet are the ones to have.
	// What is held before the chest, to be read.
	struct Place {
		std::array<double, 3> at{};
		std::array<double, 4> turn{0, 0, 0, 1};
	};
	struct Chest {
		EntityId thing = 0; // 0: nothing. One of the hands holds it.
		Place place;        // From the middle between the shoulders, in the body's own directions: +X to the left, +Z ahead.
		Place view;         // Before a first person's eyes, in the same directions.
		std::array<std::optional<Place>, 2> grips; // Left, right: of the thing, where that hand has it.
	} chest;
	bool standing = true;      // The hips are up: a step lifts the feet further.
	double raised = 0;         // How far the body is above the floor it stood on, 0 to 1 of the way to its point; m in `rise`.
	double rise = 0;
	CharacterPlace place;      // Without the knees' give (Interactions::dip).
	double dip = 0;            // m the body is lower than its place, so that legs on their steps are not at full stretch.
};

// How somebody looks, in a tick: from the camera's direction in first person, else from between the camera's and the body's.
struct InteractionLook {
	physics::Vec3 at;          // The eyes.
	double yaw = 0, pitch = 0; // As Game::PlayerView has them.
	bool first_person = false;
};
// Who has a thing in which hand. `quarter`: how many quarter turns from its front it is gripped at.
struct InteractionHeld {
	EntityId actor = 0;
	std::size_t hand = 0; // 0 left, 1 right.
	int quarter = 0;
	std::uint64_t serial = 0; // The later one was taken later.
};
// Which place of which object a thing lies in. An empty name: it only belongs to the object.
struct InteractionLies {
	EntityId object = 0;
	std::string place;
};

// What somebody reads.
struct InteractionPage {
	EntityId object = 0;
	std::string name;           // The object's, for a person: "Folder".
	std::size_t number = 0, count = 0; // From 1.
	std::string text, image;    // One of them: the page's words, or a picture's path in the project's assets.
};
// What a scene's keeper keeps of it, sorted by name: `object.<scene>.<key>.<state>` with one of the state's values,
// `object.<scene>.<key>.at` for a thing that can be carried and has been moved, and `actor.<state>` of the played character.
// `at` is `in <key>.<place> <x y z> <qx qy qz qw>` in the space of the part that has the place, `floor` with the same numbers in the
// world for what lies in no place, and `hand left` or `hand right`, with the quarter turns it is gripped at when they are not 0.
struct InteractionMemory {
	std::vector<std::pair<std::string, std::string>> values; // What differs from the scene as authored.
	std::vector<std::string> back; // The other names of this scene: at their authored value again, or still. A keeper erases them.
};

class Interactions {
public:
	// Whether a scene has anything for this: an entity with an InteractComponent.
	[[nodiscard]] static bool wanted(const Scene& scene);
	// `game` may be null: there are objects then, and nobody to use them. All must outlive this. The parts are put where the
	// states the objects start with have them.
	Interactions(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics, Game* game, InteractionSetup setup);
	~Interactions();
	Interactions(const Interactions&) = delete;
	Interactions& operator=(const Interactions&) = delete;

	// ---- Requests. They act in this tick when made before tick() ----

	// Begins an action, or says why not and changes nothing. All it needs is reserved from here on.
	InteractionAnswer use(EntityId actor, EntityId object, std::string_view action);
	// Whether use() would begin it now, or why not. Changes nothing.
	[[nodiscard]] InteractionAnswer can(EntityId actor, EntityId object, std::string_view action);
	// Why can() or use() has just refused, for whoever makes the game: its sentence, and which condition does not hold, or who is
	// in the way. Only for what they do refuse.
	[[nodiscard]] std::string explain(EntityId actor, EntityId object, std::string_view action, const InteractionAnswer& answer) const;
	// Whether the character's posture and the states allow it, without asking for room, a free hand or a way there: cheap, and
	// true of whatever can() may allow. What its `first` would change first is not asked.
	[[nodiscard]] bool may(EntityId actor, EntityId object, std::string_view action) const;
	// The person's way out, as a new push of the stick is: plan 2.2's first row. False when there was nothing to leave.
	bool leave(EntityId actor);
	// A script's or a tool's: the second row, for what the body and the hands do both. What is on its way out already goes on.
	// False when the character was doing nothing.
	bool cancel(EntityId actor);
	// The character became a ragdoll or died: all is given back, and nobody is put anywhere. A `stay` that was begun is left,
	// so its `after` is made.
	void lost(EntityId actor);

	// Puts somebody who does nothing into a `stay` as if they had been in it all along: no way there, no clip that begins it, its
	// `set` lines made at once. For a host that goes on with a game elsewhere (the player's change of view, a saved game). False
	// when somebody else has it, or it is no `stay` of the body with a `hold` point. Whether its conditions hold is not asked.
	bool resume(EntityId actor, EntityId object, std::string_view action);

	// Puts a thing into a hand at once, whoever is where: for a host that goes on with a game elsewhere. False when the hand or the
	// thing is not free, or the thing's file has no `carry hand`.
	bool hold(EntityId actor, EntityId thing, std::size_t hand, int quarter = 0);
	// ---- What lasts ----

	// Changes nothing. A `stay` that runs counts as left: its `after` values are given. `leaving`: the character goes to another scene,
	// where nothing goes with them, so what they hold is given as laid down at their feet; else it is in their hand. What somebody else
	// holds is always given as laid down. Who sits where, a part on its way and the page are not remembered, nor an object without a key.
	[[nodiscard]] InteractionMemory remember(bool leaving = false) const;
	// Puts it all in place at once, for before the first tick: parts in their poses, things where they lay, with no clip and no
	// callback. Names of other scenes are passed over; what this one has no longer is dropped, each with one of take_problems().
	// A state that follows another's has its own name, so it does not follow here; only an object without a key goes by what it follows.
	// One with a key that `values` does not name stays as authored, also when it was put into the scene since: give it no key for that.
	// Whoever is doing something is stopped first.
	void recall(const std::vector<std::pair<std::string, std::string>>& values);

	// ---- Reading ----
	[[nodiscard]] std::optional<InteractionPage> reading(EntityId actor) const; // From when it is before the eyes until it is left.
	bool turn_page(EntityId actor, int by); // False when there is no such page, or nothing is read.

	// Before an entity is removed with all under it: what somebody among them holds is laid down first, or it would go too.
	void removing(EntityId entity);

	// One tick, after the scripts and before Game::move_characters(). `input` is the person's, for the character they play.
	void tick(const InputFrame& input);
	// After the tick's rules and scripts: who died or was removed in it.
	void after_tick();

	// ---- What happened (slice 4) ----
	// Events are kept from here on, at most max_events until they are taken: then the later ones are lost, and a problem says so.
	void keep_events();
	[[nodiscard]] std::vector<InteractionEvent> take_events();
	static constexpr std::size_t max_events = 4096;

	// ---- What there is ----
	// Entities made or removed since the last tick are known from here on; use(), can() and tick() see to it themselves.
	void refresh();
	[[nodiscard]] EntityId find(std::string_view key) const; // 0 for none.
	[[nodiscard]] std::vector<EntityId> objects() const;     // Ascending; characters are not among them.
	// The file of an object or a character; null for an entity without one that can be read.
	[[nodiscard]] std::shared_ptr<const assets::ObjectData> data(EntityId entity) const;
	[[nodiscard]] std::optional<std::string> state(EntityId entity, std::string_view name) const;
	// Another number after each tick in which a pose moved a part of it: for whoever keeps something measured of it.
	[[nodiscard]] std::uint64_t parts_moved(EntityId entity) const;
	// At once, whatever is being done and whoever is in the way, and so what follows it. False for a state or a value it does
	// not have. A state that follows another's may be set by itself; it keeps that until the other changes again.
	// Without `at_once` the state changes now and its parts take their poses' time, as when a character does it: one that finds
	// somebody in its way for two seconds goes back, and the state with it.
	bool set_state(EntityId entity, std::string_view name, std::string_view value, bool at_once = true);
	// Those who are doing something or were last refused something, ascending.
	[[nodiscard]] std::vector<InteractionActor> actors() const;
	[[nodiscard]] InteractionActor actor(EntityId entity) const;
	[[nodiscard]] const std::vector<InteractionReservation>& reservations() const noexcept;
	[[nodiscard]] std::optional<InteractionHeld> held(EntityId thing) const;
	[[nodiscard]] std::optional<InteractionLies> lies_in(EntityId thing) const; // Nothing for one that is held or belongs to no object.
	// Things that came into a hand or out of one since the last call: the scene has them elsewhere from one tick to the next.
	[[nodiscard]] std::vector<EntityId> take_handed();
	[[nodiscard]] std::optional<InteractionLook> look(EntityId actor) const;
	// What is wrong with the scene's objects, each once, newest last: found at the start, and as things are used.
	[[nodiscard]] std::vector<std::string> take_problems();
	[[nodiscard]] std::vector<InteractionProblem> take_findings(); // The same, with whose they are.
	// Those that last and are so now: files that change are looked at again, and what they have mended is no longer among these.
	[[nodiscard]] const std::vector<InteractionProblem>& lasting_findings() const;
	// Object files may read differently now (an editor's, slice 5a): the next tick asks InteractionSetup::object for each again, and
	// goes by those that do. Whoever uses such an object, or whose own character file it is, is let go as if the object had been
	// removed; what is held stays in the hand while the file has a `carry hand`. Its parts are at once where its states have them. A
	// state keeps its value while the file has it; else it goes to the scene's or the file's first one, which is a problem and an
	// event. A file that cannot be read now changes nothing and is a problem.
	void files_changed();

	// ---- For pictures ----
	// False for a part that its `show` lines do not have drawn now, and for all under it: nor do they light, or throw particles.
	[[nodiscard]] bool drawn(EntityId entity) const;
	[[nodiscard]] InteractionPicture picture(EntityId actor) const;
	// Where the body will be so many ticks on, if nothing changes; with the part it goes along with.
	[[nodiscard]] CharacterPlace place_in(EntityId actor, int ticks) const;
	// A point of an object in the world, on its part, and how it is turned (x, y, z, w) if it says.
	struct Point {
		physics::Vec3 at;
		std::optional<std::array<double, 4>> rotation;
	};
	[[nodiscard]] std::optional<Point> point(EntityId object, std::string_view name) const;
	// The same with the parts where they are when `action` can begin: as the states in its `when` have them.
	[[nodiscard]] std::optional<Point> point_for(EntityId object, const assets::ObjectAction& action, std::string_view name) const;
	// Where somebody would stand for an action at the nth of its `stand` points, on the floor under it; the parts as for point_for().
	[[nodiscard]] std::optional<CharacterPlace> stand_place(EntityId object, const assets::ObjectAction& action, std::size_t nth) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace engine::gameplay
