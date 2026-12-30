#pragma once

// Skeletal animation on ozz-animation (Milestone 5, D1, D2, D4 to D6). It turns a model's skeleton and clips into
// poses: model-space joint transforms a renderer skins with. Poses live here, never in the scene, its history or its
// file. No scene, renderer, physics or editor dependency, and ozz stays behind this header. One thread: the caller's.

#include <engine/assets/asset_types.h>
#include <engine/core/Result.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::animation {

using Matrix = std::array<double, 16>;     // Column-major world transform, like engine::WorldTransform.
using JointMatrix = std::array<float, 16>; // Column-major model-space joint transform.
// One matrix per joint of assets::MeshSkin::joints, in that order: what renderer::Pose holds.
using Pose = std::shared_ptr<const std::vector<JointMatrix>>;
using Point = std::array<double, 3>;
inline constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// A model's skeleton, ready to animate. Immutable once built, so animators share it.
class Rig {
public:
	// Fails for an empty skeleton, more than assets::max_skeleton_joints joints, a parent that does not come before its
	// child, a repeated name or a non-finite rest transform.
	static Result<std::shared_ptr<const Rig>> build(const assets::MeshSkin& skin);
	~Rig();
	Rig(const Rig&) = delete;
	Rig& operator=(const Rig&) = delete;

	[[nodiscard]] std::size_t joint_count() const noexcept;
	[[nodiscard]] const std::string& joint_name(std::size_t joint) const;
	[[nodiscard]] int joint_parent(std::size_t joint) const; // -1 for a root.
	[[nodiscard]] std::optional<std::size_t> find_joint(std::string_view name) const;
	// Model-space transforms as the skeleton rests.
	[[nodiscard]] const Pose& rest_pose() const noexcept;

	struct Impl;
	[[nodiscard]] const Impl& impl() const noexcept { return *impl_; }

private:
	explicit Rig(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

class CharacterRig; // character_rig.h

// The clips of a model bound to a rig: the rig's own model, or another whose joints have the same names (D4; there is
// no retargeting). A joint the clips do not move holds its rest transform. Rotations between keys follow glTF's
// spherical interpolation: keys are added where ozz's normalized lerp would lag it. Immutable once built.
class ClipSet {
public:
	// Fails when no joint name of the source skeleton is in the rig, or a clip cannot be built (keys out of order, or
	// released: AssetDatabase::release_clip_keys). `layered` says by name which clips also get the animation of what they
	// add to a pose, as large as the clip itself (Milestone 14, slice 6c); null: all. The others can be layered too: the
	// difference is then taken as they play, within some 1e-4 of the same pose.
	static Result<std::shared_ptr<const ClipSet>> build(std::shared_ptr<const Rig> rig, const assets::MeshSkin& source,
		std::span<const assets::AnimationClip> clips, const std::function<bool(std::string_view)>& layered = {});
	~ClipSet();
	ClipSet(const ClipSet&) = delete;
	ClipSet& operator=(const ClipSet&) = delete;

	[[nodiscard]] std::size_t size() const noexcept;
	[[nodiscard]] std::size_t byte_size() const noexcept; // What the built animations take.
	[[nodiscard]] const std::string& name(std::size_t clip) const;
	[[nodiscard]] double duration(std::size_t clip) const; // Seconds; 0 for a single pose.
	[[nodiscard]] std::optional<std::size_t> find(std::string_view name) const;
	// Joints of the rig that the source skeleton has too.
	[[nodiscard]] std::size_t matched_joints() const noexcept;
	[[nodiscard]] const std::shared_ptr<const Rig>& rig() const noexcept;

	struct Impl;
	[[nodiscard]] const Impl& impl() const noexcept { return *impl_; }

private:
	explicit ClipSet(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

// An animated entity as the host reads it from the scene each frame.
struct AnimatorInput {
	std::uint64_t entity = 0;
	std::shared_ptr<const ClipSet> clips; // Null: the entity is dropped. Its rig is the entity's model's.
	std::string clip;                     // Played from start_time. Empty or unknown: the rest pose.
	double speed = 1;                     // Within [-10, 10].
	bool loop = true;
	double start_time = 0;
	bool playing = true;                  // False holds the start pose: the editor with its preview off.
	Matrix world = identity;              // Where the entity is; joint_world() and IK targets use it.
	std::vector<assets::ClipEvent> events; // Of the clip source, for any of its clips.
	// An animation graph (Milestone 11) picks the clips instead of `clip`, `loop` and `start_time`. A new graph (another
	// pointer: a hot-reloaded revision too) starts the animator again, as new clips do. Null: today's clip and crossfade.
	std::shared_ptr<const assets::AnimGraphData> graph;
};

// Something wrong found when an animator binds its graph to its clips (a clip the model does not have), once per bind.
struct AnimationIssue {
	std::uint64_t entity = 0;
	std::string message;
};

// A parameter of a graph animator and its value now (bools and triggers 0 or 1).
struct GraphParam {
	std::string name;
	assets::AnimParamType type = assets::AnimParamType::Float;
	double value = 0;
};

// One clip a graph animator blends now: its state (empty for a clip `play` started), clip, weight (the state's share of
// the fade times the point's share of its blend space) and time in the clip.
struct GraphLayer {
	std::string state;
	std::string clip; // Empty where a missing clip holds the rest pose.
	double weight = 0, time = 0;
};

// A clip event a tick crossed, in the order they happened.
struct AnimationEvent {
	std::uint64_t entity = 0;
	std::string clip;
	std::string name;
	double time = 0; // The event's time in its clip.
};

// Turns a chain of three joints (hip, knee, ankle) so its end reaches a world point, as for planting a foot.
struct TwoBoneIK {
	std::string start, middle, end; // Joint names; each an ancestor of the next, not necessarily the parent.
	Point target{};                 // World space.
	Point pole{0, 0, 1};            // World direction the middle joint bends towards.
	std::array<float, 3> bend_axis{0, 0, 1}; // In the middle joint's own space: turning about it opens the chain.
	double weight = 1;              // 0 leaves the chain as animated; within [0, 1].
	double soften = 1;              // Below 1 the chain stops short of straight; within (0, 1].
	// Set, how the end joint is turned in the world (x, y, z, w), as far as `weight` says: a foot stays flat on the floor, and
	// keeps its heading while the body above it turns (Milestone 14, slice 1c). Not set, it goes along with the joint above it,
	// as a foot at the end of a shin.
	std::optional<std::array<double, 4>> end_rotation;
	// Set, neither the end joint nor a point that goes along with it is lower in the world than this, however little `weight`
	// says: two clips whose feet are both on the floor have them in it half way from one to the other (Milestone 14, slice 5b).
	struct Floor {
		double end = 0, tip = 0;           // World heights.
		std::array<double, 3> tip_at{};    // From the end joint, turned as it is, in the world's metres: the ball of a foot.
	};
	std::optional<Floor> floor;
};

// ---- The action layer (Milestone 14, slice 1b, plan 2.5) ----

// Where an action's clip plays, over what the animator does by itself: on every joint, or on the upper body only, over that.
enum class ActionSlot { Body, UpperBody };
enum class Hand { Left, Right };

struct ActionClip {
	std::string clip;
	double blend = 0.2;    // Seconds to fade in over what the slot shows; 0 cuts. A clip that ends by itself fades out as long.
	bool loop = false;
	bool hold = false;     // Stays on its last pose. Else a clip that does not loop fades out so that it ends with it.
	bool mirrored = false; // Left and right changed over (CharacterRig::mirror).
	double start = 0;      // Seconds into the clip where it begins, at most its length.
};

// A grip as a hand takes it. `rotation` (x, y, z, w) turns the grip's frame into the world: its -Z is where the fingers point
// and its +Y is the back of the hand, the same for both hands, so a handle on a front that faces +Z needs none. Without it the
// hand is turned as the clip has it.
struct HandTarget {
	Point point{}; // World space; the palm goes here, not the wrist.
	std::optional<std::array<double, 4>> rotation;
};

struct ActionStatus {
	ActionSlot slot = ActionSlot::Body;
	std::string clip; // The newest one.
	double time = 0, duration = 0;
	double weight = 0; // Of the slot over what is below it.
	bool loop = false, mirrored = false;
	bool releasing = false;
};

struct HandStatus {
	Hand hand = Hand::Left;
	double weight = 0; // Of the reach over the clip.
	double miss = 0;   // World metres from the palm to its grip, as posed. Not small before the weight is 1.
	bool releasing = false;
};

struct AnimatorStatus {
	std::string clip;          // Empty when resting.
	double time = 0, duration = 0, speed = 1;
	bool loop = true, playing = true, paused = false;
	std::string fading_from;   // The clip fading out, during a crossfade.
	double fade = 1;           // Crossfade progress, 1 when there is none.
	std::string layered;       // The additive clip playing on top, if any.
	double layered_weight = 0;
	bool ik_reached = true;    // Every IK chain reached its target on the last update.
	// With a graph, `clip` is the heaviest point of the target state (the one being faded into) from the tick it becomes
	// the target, `fading_from` the heaviest clip of the heaviest state fading out, and `fade` the target's weight.
	bool graph = false;        // Driven by an animation graph.
	bool graph_held = false;   // Its transitions are held (hold_graph: a ragdoll).
	std::string state;         // The target state; empty while a clip `play` started holds the animator.
	std::vector<GraphParam> params;  // In the graph's order.
	std::vector<GraphLayer> layers;  // Oldest state first, then each state's points in order; weights sum to 1.
	std::vector<ActionStatus> actions; // The slots in use; the fields above say what plays underneath.
	std::vector<HandStatus> hands;     // The hands reaching, left first.
};

struct Stats {
	std::size_t animators = 0, posed_joints = 0;
};

// Clip events waiting to be taken; past this the oldest are dropped (dropped_events() counts them).
inline constexpr std::size_t max_queued_events = 1024;

class AnimationSystem {
public:
	AnimationSystem();
	~AnimationSystem();
	AnimationSystem(AnimationSystem&&) noexcept;
	AnimationSystem& operator=(AnimationSystem&&) noexcept;

	// The animators that exist now; the rest are dropped. A new one, or one whose clips, clip, loop or start time changed,
	// starts its clip again and has its pose at once. Speed, world, events and `playing` change in place, so what
	// gameplay played keeps playing. Entities must be unique and nonzero.
	void set_animators(std::span<const AnimatorInput> animators);
	// Advances every playing animator by `seconds` (clamped to [0, 10]) and poses it. Clip events crossed are queued.
	void update(double seconds);
	// Starts every animator again from its authored clip and start time, and drops queued events.
	void restart();

	// ---- What gameplay and tools ask for (D2) ----
	[[nodiscard]] Pose pose(std::uint64_t entity) const;
	// The pose before the last update(): with pose(), how fast each joint was moving, which a ragdoll starts with (D7).
	// The same as pose() for an animator just started or not playing.
	[[nodiscard]] Pose previous_pose(std::uint64_t entity) const;
	// The pose drawn `alpha` of the way through the next tick (Milestone 11, render interpolation): between
	// previous_pose() and pose(), as blend_poses() makes it. pose() itself at alpha >= 1, for an animator whose pose did
	// not change, and across a cut (play() with no crossfade, set_time(), a restart, a graph's transition or set_state
	// with no blend), so a cut is drawn where it lands, never smeared. The blend is kept while the tick and alpha are the
	// same. Only frames read it: nothing a tick does depends on it.
	[[nodiscard]] Pose drawn_pose(std::uint64_t entity, double alpha) const;
	[[nodiscard]] std::optional<JointMatrix> joint_model(std::uint64_t entity, std::string_view joint) const;
	// The joint's world transform this tick: the entity's world times its model-space transform.
	[[nodiscard]] std::optional<Matrix> joint_world(std::uint64_t entity, std::string_view joint) const;
	[[nodiscard]] std::optional<AnimatorStatus> status(std::uint64_t entity) const;
	[[nodiscard]] Stats stats() const;
	// Events crossed since the last call, oldest first. At most max_queued_events (1,024) are kept: the oldest past that
	// are dropped, and counted in dropped_events() (Milestone 12, fix F5), so a host can say so.
	std::vector<AnimationEvent> take_events();
	[[nodiscard]] std::uint64_t dropped_events() const;

	// ---- Control at run time; none of it changes the scene ----
	// Crossfades to a clip over `blend_seconds` (0 cuts), starting it from its beginning.
	Result<void> play(std::uint64_t entity, std::string_view clip, double blend_seconds = 0.2, bool loop = true);
	// Plays a clip once on top of the current one, as the difference from its first frame (a flinch over a walk). It
	// fades in and out over `blend_seconds`; playing it again starts it over. `weight` within [0, 1].
	Result<void> play_layered(std::uint64_t entity, std::string_view clip, double weight = 1, double blend_seconds = 0.1);
	// Jumps the current clip to a time (wrapped when it loops, otherwise clamped) and poses at once. Fires no event and
	// ends a crossfade.
	Result<void> set_time(std::uint64_t entity, double seconds);
	Result<void> set_paused(std::uint64_t entity, bool paused);
	// Replaces the entity's IK chains; empty removes them. Applied after the clips on every update.
	Result<void> set_ik(std::uint64_t entity, std::vector<TwoBoneIK> chains);

	// ---- The action layer (Milestone 14, slice 1b) ----
	// Over the graph or the clip (and a layered flinch), which play on underneath and hear nothing of it: when an action ends
	// or is released they show again, with no transition to write. An action plays at its own pace, one second a second
	// whatever the animator's speed, so its time can be counted in ticks. Its clip's events are heard. The upper body is
	// turned as its clip has it in the model, not on the hips below it: a clip that leans from the hips leans there too.
	// New clips and restart() end all of it; a new authored clip or graph does not. set_paused() holds it all with the rest, and
	// an animator that does not play (AnimatorInput::playing) refuses actions and reaches with InvalidState.
	//
	// Who the animator is: needed for the upper body, a mirrored clip and the hands. Built on the animator's own rig. Null
	// takes it away and ends its actions. The same one again: nothing. Clips on another rig take it away too, also on an equal
	// one built again, as after the model was imported again: then it has to be given again.
	Result<void> set_character(std::uint64_t entity, std::shared_ptr<const CharacterRig> character);
	Result<void> play_action(std::uint64_t entity, ActionSlot slot, const ActionClip& action);
	// Stops the newest clip where it is, or lets it go on: a reaching clip straightens up again right after its touch, so it
	// waits there while the hand pulls. Fades go on meanwhile, but one the clip began itself because it ends is taken back;
	// let go on, it then takes its whole fade. One asked for with release_action() is not. InvalidState for an empty slot.
	Result<void> stop_action(std::uint64_t entity, ActionSlot slot, bool stopped);
	// Fades a slot out over `blend` seconds, from whatever weight it has. An empty slot: nothing.
	Result<void> release_action(std::uint64_t entity, ActionSlot slot, double blend = 0.2);
	// Puts a palm on a grip, over the clips, in `blend` seconds; a hand that reached for something else goes over from there.
	// Asked for twice before an update(), only the last counts: a hand goes on from where the last update() posed it.
	// Ask 0.25 s before the clip touches: for PickUp_Table, which touches at 0.28 s, that is as it begins. 0.15 s in the
	// middle of that arm's own swing makes a jerk of it (docs/evidence/m14-proof/).
	Result<void> reach(std::uint64_t entity, Hand hand, const HandTarget& grip, double blend = 0.25);
	// The grip now, for one that moves, as a drawer's: given each tick before update(). InvalidState when the hand does not reach.
	Result<void> move_grip(std::uint64_t entity, Hand hand, const HandTarget& grip);
	// Where the clips alone had the grip's frame of a reaching hand in the newest pose, in the model: what a hand that carries
	// something swings along with. Nothing for a hand that does not reach, or before its first pose.
	[[nodiscard]] std::optional<HandTarget> hand_in_clips(std::uint64_t entity, Hand hand) const;
	// Gives the hand back to the clips. Meanwhile it stays where the last update() posed it on the character, and follows the
	// grip no longer. One that no update() has posed yet is the clips' at once.
	Result<void> release_hand(std::uint64_t entity, Hand hand, double blend = 0.2);
	// Animators whose joints are solved for points in the world, and where such an entity is in this tick, which a host says
	// before update(). From then on, while they are solved, set_animators() does not move it: poses follow ticks, not frames.
	[[nodiscard]] std::vector<std::uint64_t> solved() const;
	void place(std::uint64_t entity, const Matrix& world);

	// ---- Animation graphs (Milestone 11, plan 2.2) ----
	// On a graph animator, update() first takes at most one transition (`any` ones first, then the target state's own,
	// each in file order; an `any` one never into the state already targeted), then clears every trigger, then advances
	// each fading state. A transition pushes its state on a fade stack of at most three: the states fading out keep their
	// shares, so an interrupted fade does not pop (a fourth drops the lightest, a pop of at most its weight, a third or
	// less). `exit` counts playback seconds (scaled by the animator's speed). Clip events come only from the clip
	// reported in `clip`. `play` moves a graph animator into a clip of its own (state "") until set_state or an `any`
	// transition takes it out; `set_time` sets the target's time and ends the fade. Each call but hold_graph: NotFound for no animator, no graph or an unknown
	// name, InvalidArgument for a value of the wrong type or out of range.
	Result<void> set_param(std::uint64_t entity, std::string_view name, double value); // A float parameter; finite.
	Result<void> set_param(std::uint64_t entity, std::string_view name, bool value);   // A bool parameter.
	// Sets a trigger until a transition uses it or the next update ends (a held graph's update too).
	Result<void> trigger(std::uint64_t entity, std::string_view name);
	[[nodiscard]] Result<GraphParam> param(std::uint64_t entity, std::string_view name) const;
	// Fades to a state over `blend_seconds` (none: the graph's default blend; 0 cuts). The target state already: nothing.
	Result<void> set_state(std::uint64_t entity, std::string_view state, std::optional<double> blend_seconds = std::nullopt);
	// Holds the graph's transitions (a ragdoll); its clips keep their place and triggers set meanwhile are dropped.
	// NotFound only for no animator: on an animator with no graph it is recorded and does nothing.
	Result<void> hold_graph(std::uint64_t entity, bool held);
	// Issues found binding graphs since the last call, oldest first.
	std::vector<AnimationIssue> take_issues();
	// The animators running a graph (bound and checked), by ascending entity, with that graph: what a host feeds the
	// `from character.*` parameters of (Milestone 11, plan 2.3).
	[[nodiscard]] std::vector<std::pair<std::uint64_t, std::shared_ptr<const assets::AnimGraphData>>> graphs() const;
	// The entity has an animator (set_animators bound it), and the graph it runs: null without one, or when its graph
	// could not be bound (Milestone 11). Cheaper than status() for a host that only asks which.
	[[nodiscard]] bool contains(std::uint64_t entity) const;
	[[nodiscard]] std::shared_ptr<const assets::AnimGraphData> graph(std::uint64_t entity) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// A clip's pose at a time, clamped to its length; mirrored when a character is given. Null for no such clip, or a character
// of another rig. What a character will look like when a hand has to touch, asked before anything plays.
[[nodiscard]] Pose clip_pose(const ClipSet& clips, std::size_t clip, double seconds, const CharacterRig* mirrored_by = nullptr);

// A pose in which something else places some joints, as a ragdoll's bodies do (D7). `placed` holds a model-space
// transform for each joint it moves and nothing for the rest, which keep their transform relative to their parent from
// `base`. All three in the skeleton's order, parents first, as assets::MeshSkin::joints are. Null when the sizes differ.
[[nodiscard]] Pose place_joints(std::span<const int> parents, std::span<const JointMatrix> base,
	std::span<const std::optional<JointMatrix>> placed);

// A pose between two (Milestone 11, render interpolation): each joint's model-space transform `t` of the way from
// `from`'s to `to`'s, its translation and scale lerped and its rotation slerped the short way. A joint sheared at
// either end (under a parent scaled unevenly), or mirrored at one end only, has its matrix lerped instead, so it never
// jumps as t leaves 0 or reaches 1. `to` itself at t >= 1,
// when both are the same pose or hold the same matrices, when either is null and when their sizes differ; `from` itself
// at t <= 0.
[[nodiscard]] Pose blend_poses(const Pose& from, const Pose& to, double t);

// The last blend_poses() result, given again while it is asked for with the same poses and t, so frames drawn at one
// point (a paused run) make no new pose and upload nothing new.
class PoseBlend {
public:
	[[nodiscard]] Pose at(const Pose& from, const Pose& to, double t);
	void clear() { *this = {}; }

private:
	Pose from_, to_, blended_;
	double t_ = -1;
};

// Which events a clip's time crosses moving from `from` by `delta` seconds (negative plays backwards): indices into
// `event_times` (ascending), in the order crossed. A looping clip wraps and crosses an event once per lap; one that
// does not stops at its ends. `inclusive` also counts an event exactly at `from`, as when a clip starts. At most 64.
[[nodiscard]] std::vector<std::size_t> crossed_events(std::span<const double> event_times, double from, double delta,
	double duration, bool loop, bool inclusive);

} // namespace engine::animation
