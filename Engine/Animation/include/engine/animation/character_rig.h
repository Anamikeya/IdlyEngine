#pragma once

// What a rig is as a person (Milestone 14, slice 1b, plan 2.5): which joints are the upper body, which are the left and the
// right side of each other, and what its arms and palms are. The action layer of AnimationSystem needs it to play a clip on
// the upper body only, to play one mirrored, and to put a palm on a grip.

#include <engine/animation/animation.h>

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace engine::animation {

// The left arm as a person writes it down; the right one is made from it.
struct ArmSpec {
	std::string upper, fore, hand; // Joint names, from the shoulder to the wrist; each an ancestor of the next.
	// In the forearm's own space: turning the forearm about it opens the elbow. Used only while the arm is nearly straight;
	// a bent one shows its own axis, which is steadier: a twisted forearm takes this one with it.
	std::array<float, 3> bend_axis{0, 0, 1};
	// In the hand's own space, metres: the middle of what a closed hand holds, where its fingers point, and where its palm faces.
	std::array<float, 3> palm{0, 0, 0}, fingers{0, 1, 0}, palm_faces{1, 0, 0};
};

// The model stands with +Y up, faces +Z and so has its left at +X, as glTF has it: elbows hang down, outwards and back by these
// axes, and left and right are mirrored in x = 0. A left arm at -X is refused; which way the model looks cannot be told from
// its joints.
struct CharacterSpec {
	std::string upper_body; // This joint and all under it: spine, head and arms.
	ArmSpec left;
	std::string left_mark = ".L", right_mark = ".R"; // What tells the two sides apart in joint names.
};

// An arm by joint index, in the rig's order.
struct Arm {
	std::size_t upper = 0, fore = 0, hand = 0;
	std::array<double, 3> bend_axis{}, palm{};
	std::array<double, 4> grip{0, 0, 0, 1}; // The grip frame (HandTarget) in the hand's space.
	double length = 0;                      // Shoulder to wrist when straight.
};

// A joint relative to its parent.
struct LocalJoint {
	std::array<double, 3> translation{};
	std::array<double, 4> rotation{0, 0, 0, 1};
	std::array<double, 3> scale{1, 1, 1};
};

// Immutable once built, so characters share it.
class CharacterRig {
public:
	// NotFound for a joint the rig lacks, also the partner of a joint marked as one side's; InvalidArgument when an arm's joints
	// are not above each other, a vector is zero or not finite, the two sides hang on different joints, or the left one is at -X.
	static Result<std::shared_ptr<const CharacterRig>> build(std::shared_ptr<const Rig> rig, const CharacterSpec& spec);

	[[nodiscard]] const std::shared_ptr<const Rig>& rig() const noexcept { return rig_; }
	[[nodiscard]] std::size_t upper_body() const noexcept { return upper_body_; }
	[[nodiscard]] bool in_upper_body(std::size_t joint) const { return in_upper_body_.at(joint); }
	// The joint on the other side; the joint itself in the middle.
	[[nodiscard]] std::size_t partner(std::size_t joint) const { return partner_.at(joint); }
	[[nodiscard]] const Arm& arm(Hand hand) const noexcept { return hand == Hand::Left ? left_ : right_; }
	// The pose seen in a mirror that stands along the character's middle (model x = 0). What moves is mirrored, not the joints'
	// own axes: each joint turns from its rest as its partner does in the mirror, so a rig whose sides have other axes works.
	// `pose` and `out` in the rig's order, one entry a joint.
	void mirror(std::span<const LocalJoint> pose, std::span<LocalJoint> out) const;

private:
	CharacterRig() = default;
	std::shared_ptr<const Rig> rig_;
	std::size_t upper_body_ = 0;
	std::vector<bool> in_upper_body_;
	std::vector<std::size_t> partner_;
	std::vector<LocalJoint> rest_;
	std::vector<std::array<double, 4>> axes_; // Per joint: its own rest rotation as seen from its partner's mirrored one.
	Arm left_, right_;
};

// The most a palm may be expected to stay off its grip, in world metres. A palm within 2 cm counts as on it, and this asks for
// less because the check guesses. For a grip that turns the hand it is at most 0.3 mm short. For one that does not, 3.5 mm next
// to this limit (such a palm ends 18.2 mm off at worst) and up to 9.7 mm where it expects next to no miss. Measured on the
// mannequin at scale 1, also for a larger one: docs/evidence/m14-proof/.
inline constexpr double reach_tolerance = 0.015;
// The furthest an elbow bends, degrees from a straight arm: a person's limit, just past the most in the mannequin's clips (139).
inline constexpr double elbow_limit = 145;

// Whether a hand can have its palm on a grip, asked before it tries.
struct ReachCheck {
	// From the shoulder to where the wrist has to be, and the straight arm's length to it, in world metres. For a grip with no
	// rotation: to the grip, and to the palm of a hand held straight.
	double distance = 0, arm = 0;
	double miss = 0;      // How far from the grip the palm will stay.
	bool reaches = false; // No further than reach_tolerance, with no more bend than elbow_limit: neither too far nor too near.
	// How far the elbow has to bend, degrees: 0 is a straight arm.
	double bend = 0;
};

// `pose`: the character at the moment of touching, from clip_pose() or AnimationSystem::pose(); `world`: where it stands, its
// scale the same on every axis. Nothing is moved but the arm: what the body does to help is in the clip.
[[nodiscard]] ReachCheck check_reach(const CharacterRig& character, const Pose& pose, const Matrix& world, Hand hand, const HandTarget& grip);

} // namespace engine::animation
