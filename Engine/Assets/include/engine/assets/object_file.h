#pragma once
// Object files (.object): what one kind of thing is and what can be done with it, and what a character is (Milestone 14,
// plan 2.1; the format is in docs/architecture/006-scene-format.md). Many entities share one file. This header holds the
// data and the text's reader, writer and checks; the database loads and shares them (load_object).

#include "engine/core/Result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::assets {

inline constexpr std::size_t max_object_bytes = 64 * 1024;
inline constexpr std::size_t max_object_name = 64; // Bytes of a state, value, part, point, place, tag or action name.
inline constexpr std::size_t max_object_states = 16;
inline constexpr std::size_t max_object_state_values = 8;
inline constexpr std::size_t max_object_parts = 32; // Besides `self`.
inline constexpr std::size_t max_object_points = 64;
inline constexpr std::size_t max_object_places = 32;
inline constexpr std::size_t max_object_actions = 32;
inline constexpr std::size_t max_object_pages = 32;
inline constexpr std::size_t max_object_tags = 16;
inline constexpr std::size_t max_object_conditions = 8; // Of one `when`.
inline constexpr std::size_t max_object_sets = 16;      // Of one action.
inline constexpr std::size_t max_object_reaches = 16;   // Of one character; as many postures.

// Metres in the space of the object or its part (+Y up, +Z its front), or degrees about X, Y and Z as Quat.from_euler() has them.
using ObjectVector = std::array<double, 3>;

inline constexpr std::string_view object_self = "self"; // The part that is the entity itself.

struct ObjectState {
	std::string name;
	std::vector<std::string> values; // 2 to 8; the first is the default.

	[[nodiscard]] bool has(std::string_view value) const noexcept;
	friend bool operator==(const ObjectState&, const ObjectState&) = default;
};

struct ObjectValue {
	std::string state;
	std::string value;
	friend bool operator==(const ObjectValue&, const ObjectValue&) = default;
};

enum class ObjectCollide : std::uint8_t { None, Box, Hull };

struct ObjectPart {
	std::string name;
	std::string child;                           // The name of an entity under the object's.
	std::string model;                           // An asset path or empty. Like `collide`, only Place Object reads it.
	ObjectCollide collide = ObjectCollide::None;
	friend bool operator==(const ObjectPart&, const ObjectPart&) = default;
};

// Where a part is while a state has a value, from where it was authored.
struct ObjectPose {
	std::string part;
	ObjectValue when;
	ObjectVector at{};
	ObjectVector rotation{};
	double time = 0; // Seconds to get there.
	friend bool operator==(const ObjectPose&, const ObjectPose&) = default;
};

// The part is drawn only while the state has the value. Several lines for one part and state add up.
struct ObjectShow {
	std::string part;
	ObjectValue when;
	friend bool operator==(const ObjectShow&, const ObjectShow&) = default;
};

struct ObjectPoint {
	std::string name;
	std::string part = std::string(object_self);
	ObjectVector at{};
	std::optional<ObjectVector> rotation; // `yaw d` is {0, d, 0}. None: a point without a direction.
	friend bool operator==(const ObjectPoint&, const ObjectPoint&) = default;
};

struct ObjectCondition {
	enum class Kind : std::uint8_t {
		State,    // `when`: a state of the object itself
		SelfFree, // nobody holds it
		SelfHeld, // the one who acts holds it
		Holding,  // the hand holds a thing with `tag`, and its state is `when` if that is not empty
		Actor,    // `when`: a state of the one who acts
		Clear,    // nothing in the box but the object itself
	};
	Kind kind = Kind::State;
	ObjectValue when;
	std::string tag;
	ObjectVector at{};
	ObjectVector size{};
	friend bool operator==(const ObjectCondition&, const ObjectCondition&) = default;
};

// A surface things are put on: `at` is the middle of its underside.
struct ObjectPlace {
	std::string name;
	std::string part = std::string(object_self);
	ObjectVector at{};
	std::optional<ObjectVector> rotation;
	ObjectVector size{};
	std::vector<ObjectCondition> when; // States of the object itself only.
	friend bool operator==(const ObjectPlace&, const ObjectPlace&) = default;
};

struct ObjectCarry {
	enum class Where : std::uint8_t { Hand, Chest, View };
	Where where = Where::Hand;
	ObjectVector at{};
	ObjectVector rotation{};
	friend bool operator==(const ObjectCarry&, const ObjectCarry&) = default;
};

struct ObjectPage {
	std::string text;  // One of the two.
	std::string image; // An asset path.
	friend bool operator==(const ObjectPage&, const ObjectPage&) = default;
};

enum class ObjectHand : std::uint8_t { Left, Right, Any };

// A tick of an action: seconds of its enter clip, or the moment its reach clip touches.
struct ObjectMoment {
	bool touch = false;
	double seconds = 0;
	friend bool operator==(const ObjectMoment&, const ObjectMoment&) = default;
};

struct ObjectReachFor {
	ObjectHand hand = ObjectHand::Any;
	std::vector<std::string> points;            // One, or one for each point to stand on.
	std::vector<std::string> other;             // As many, for the other hand where this one is not free. Empty: it does not do.
	std::optional<std::array<double, 2>> times; // From, to.
	friend bool operator==(const ObjectReachFor&, const ObjectReachFor&) = default;
};

struct ObjectSet {
	enum class Of : std::uint8_t { Self, Held, Actor };
	Of of = Of::Self;
	ObjectValue to;
	ObjectMoment at;
	friend bool operator==(const ObjectSet&, const ObjectSet&) = default;
};

struct ObjectTake {
	ObjectHand hand = ObjectHand::Any;
	ObjectMoment at;
	friend bool operator==(const ObjectTake&, const ObjectTake&) = default;
};

struct ObjectAction {
	enum class Kind : std::uint8_t { Once, Stay, Take, Put };
	std::string id;
	std::string text;
	Kind kind = Kind::Once;
	std::vector<ObjectCondition> when;
	std::vector<std::string> from{"standing"}; // Postures.
	bool hands_only = false;                   // `uses hands`: only the upper body acts.
	std::string first;                         // Another action's id, or empty.
	std::vector<std::string> stand;            // Points.
	std::vector<std::string> exit;
	std::string hold;                          // A point, or empty.
	std::string posture;                       // What the body then is, or empty.
	std::optional<double> reach;               // Metres, for `uses hands`.
	bool enter_reach = false;                  // The character's reach clip for the grip's height; `enter` is then empty.
	std::string enter;                         // Clip names, or empty.
	std::string loop;
	std::string leave;
	std::vector<ObjectReachFor> hands;
	std::vector<ObjectSet> sets;
	std::vector<ObjectValue> after;
	std::optional<ObjectTake> take;
	std::optional<ObjectMoment> put;
	bool hold_at_chest = false;
	bool read = false;
	std::string say;
	friend bool operator==(const ObjectAction&, const ObjectAction&) = default;
};

// What a character's skeleton is and what it can do. Only the left arm is written; the right is made by mirroring.
struct ObjectCharacter {
	struct Arm {
		std::string upper; // Joints.
		std::string fore;
		std::string hand;
		ObjectVector bend{};    // The elbow's axis, in the space of the forearm's joint.
		ObjectVector palm{};    // The palm's middle, in the space of the hand's joint. Metres.
		ObjectVector fingers{}; // Where the fingers point, in the same space.
		ObjectVector faces{};   // Where the palm faces.
		friend bool operator==(const Arm&, const Arm&) = default;
	};
	// With it the feet of a character that is held stay where they are set down, and step (slice 2b). The right leg is made by
	// mirroring too.
	struct Leg {
		std::string thigh; // Joints.
		std::string shin;
		std::string foot;
		std::string toe;
		ObjectVector bend{}; // The knee's axis, in the space of the shin's joint.
		std::string stand;   // The clip it stands still in: where its feet and hands then are.
		friend bool operator==(const Leg&, const Leg&) = default;
	};
	// The clip that reaches for things between two heights above the floor.
	struct Reach {
		std::string name;
		double low = 0;
		double high = 0;
		std::string clip;
		ObjectHand hand = ObjectHand::Left; // The hand the clip reaches with; never Any.
		double touch = 0;                   // Seconds into the clip.
		friend bool operator==(const Reach&, const Reach&) = default;
	};
	struct Posture {
		std::string name;
		double camera = 0; // Height above the feet, metres.
		double cone = 0;   // Degrees one may look around in.
		double pitch = 0;  // Degrees up and down.
		friend bool operator==(const Posture&, const Posture&) = default;
	};
	std::string upper_body; // A joint, or empty.
	std::optional<Arm> left_arm;
	std::optional<Leg> left_leg;
	std::string left_mark; // What tells a left joint's name from the right one's; both or neither.
	std::string right_mark;
	std::vector<Reach> reaches;
	std::vector<Posture> postures;
	friend bool operator==(const ObjectCharacter&, const ObjectCharacter&) = default;
};

// A file as it is after `based_on`: nothing in it names the base.
struct ObjectData {
	std::string name;
	std::optional<ObjectCharacter> character; // Set: a character's file, which has only a name, states and this.
	std::vector<ObjectState> states;
	std::vector<ObjectPart> parts;
	std::vector<ObjectPose> poses;
	std::vector<ObjectShow> shows;
	std::vector<ObjectPoint> points;
	std::vector<ObjectPlace> places;
	std::vector<ObjectCarry> carries;
	std::optional<ObjectVector> size;
	std::vector<std::string> tags;
	std::vector<ObjectPage> pages;
	std::vector<ObjectAction> actions;

	[[nodiscard]] const ObjectState* state(std::string_view name) const noexcept;
	[[nodiscard]] const ObjectPart* part(std::string_view name) const noexcept; // Null for `self` too.
	[[nodiscard]] const ObjectPoint* point(std::string_view name) const noexcept;
	[[nodiscard]] const ObjectPlace* place(std::string_view name) const noexcept;
	[[nodiscard]] const ObjectAction* action(std::string_view id) const noexcept;
	[[nodiscard]] const ObjectCarry* carry(ObjectCarry::Where where) const noexcept;
	friend bool operator==(const ObjectData&, const ObjectData&) = default;
};

// A name as object files use them: letters, digits and _, not starting with a digit, at most 64 bytes, and none of the
// format's own words (self, held, actor, holding, clear, var, and, from, when).
[[nodiscard]] bool valid_object_name(std::string_view name) noexcept;

// Gives the file a `based_on` line names. Its error is told with that line.
using ObjectLoader = std::function<Result<std::shared_ptr<const ObjectData>>(const std::string& path)>;

// Errors name the line. A file with `based_on` needs the loader; what breaks through what the base says is told with the
// line of `based_on`.
Result<ObjectData> parse_object(std::string_view text, const ObjectLoader& base = {});
// Text that parse_object() reads as equal data. The base's lines are written out: it says nothing of `based_on`.
[[nodiscard]] std::string write_object(const ObjectData& object);
// What parse_object() checks once it has read the lines.
Result<void> validate_object(const ObjectData& object);

enum class ObjectPathUse : std::uint8_t { BasedOn, PartModel, PageImage };
// The text with every asset path in it as `path` answers. Everything else stays byte for byte, comments too, and so does
// a line that cannot be read.
[[nodiscard]] std::string rewrite_object_paths(
	std::string_view text, const std::function<std::string(ObjectPathUse use, const std::string& path)>& path);

// Where a point or a place is: metres and degrees on its part. No rotation: it does not say one.
struct ObjectSpot {
	ObjectVector at{};
	std::optional<ObjectVector> rotation;
	friend bool operator==(const ObjectSpot&, const ObjectSpot&) = default;
};
// To the millimetre and the tenth of a degree, as set_object_spot() writes it.
[[nodiscard]] ObjectSpot rounded(const ObjectSpot& spot) noexcept;
// The text with a point, or else a place, put elsewhere: only the numbers of its line are others, rounded, and those that stay the
// same stay as they are written. Comments, spaces and all other lines stay, and a comment behind the line stays in its column
// while there is room. `object` is what the text reads as: a point that comes from the file it is based on gets a line of its own
// here. A rotation of nothing leaves what the line says of it.
Result<std::string> set_object_spot(std::string_view text, const ObjectData& object, std::string_view name, const ObjectSpot& spot, bool place = false);

} // namespace engine::assets
