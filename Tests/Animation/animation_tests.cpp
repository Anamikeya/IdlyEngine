// Engine/Animation: rigs and clips built from the plain asset types, then played, blended, layered and solved by the
// animation system. Skeletons and clips are written in code, as the importer produces them from a GLB, and Fox comes
// from the dependency tree. Poses are compared at 1 mm per metre: ozz stores rotations in 16 bits (see
// ozz_smoke_tests.cpp).
#include "engine/test/test.h"

#include <engine/animation/animation.h>
#include <engine/assets/importers.h>
#include <engine/assets/skeleton.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace engine;
using namespace engine::animation;
namespace fs = std::filesystem;

constexpr double precision = 1e-3;
constexpr float quarter_turn = 1.57079632679f;

std::array<float, 4> about_z(float angle) { return {0, 0, std::sin(angle / 2), std::cos(angle / 2)}; }

assets::Joint joint(std::string name, int parent, std::array<float, 3> translation)
{
	assets::Joint j;
	j.name = std::move(name);
	j.parent = parent;
	j.translation = translation;
	return j;
}

// shoulder at the origin, elbow 1 m up, hand 1 m above that.
assets::MeshSkin arm()
{
	assets::MeshSkin skin;
	skin.joints = {joint("shoulder", -1, {0, 0, 0}), joint("elbow", 0, {0, 1, 0}), joint("hand", 1, {0, 1, 0})};
	return skin;
}

// A clip turning the shoulder about +Z from `from` to `to` radians over `duration` seconds (one key when they match).
assets::AnimationClip turn(std::string name, std::size_t joints, float from, float to, float duration = 1)
{
	assets::AnimationClip clip;
	clip.name = std::move(name);
	clip.duration = duration;
	clip.tracks.resize(joints);
	clip.tracks[0].rotation.push_back({0, about_z(from)});
	if (from != to || duration > 0) {
		clip.tracks[0].rotation.push_back({duration, about_z(to)});
	}
	return clip;
}

std::shared_ptr<const Rig> rig_of(const assets::MeshSkin& skin)
{
	auto built = Rig::build(skin);
	ENGINE_REQUIRE(static_cast<bool>(built));
	return built.value();
}

std::shared_ptr<const ClipSet> clips_of(const std::shared_ptr<const Rig>& rig, const assets::MeshSkin& skin,
	const std::vector<assets::AnimationClip>& clips)
{
	auto built = ClipSet::build(rig, skin, clips);
	ENGINE_REQUIRE(static_cast<bool>(built));
	return built.value();
}

// rest, up (a quarter turn held), raise (rest to a quarter turn over 1 s).
std::shared_ptr<const ClipSet> arm_clips()
{
	const auto skin = arm();
	return clips_of(rig_of(skin), skin, {turn("rest", 3, 0, 0), turn("up", 3, quarter_turn, quarter_turn), turn("raise", 3, 0, quarter_turn)});
}

AnimatorInput animator(std::uint64_t entity, std::shared_ptr<const ClipSet> clips, std::string clip)
{
	AnimatorInput in;
	in.entity = entity;
	in.clips = std::move(clips);
	in.clip = std::move(clip);
	return in;
}

std::array<double, 3> position(const Pose& pose, std::size_t joint)
{
	const auto& m = pose->at(joint);
	return {double(m[12]), double(m[13]), double(m[14])};
}

void check_at(const Pose& pose, std::size_t joint, double x, double y, double z = 0, double tolerance = precision)
{
	ENGINE_REQUIRE(pose != nullptr);
	const auto p = position(pose, joint);
	ENGINE_CHECK_NEAR(p[0], x, tolerance);
	ENGINE_CHECK_NEAR(p[1], y, tolerance);
	ENGINE_CHECK_NEAR(p[2], z, tolerance);
}

double distance(const std::array<double, 3>& a, const std::array<double, 3>& b)
{
	return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

const double half = std::sqrt(0.5);

} // namespace

ENGINE_TEST(a_rig_keeps_its_joint_order_whatever_order_ozz_uses)
{
	// ozz numbers joints depth first (root, a, a_tip, b); the model's order is root, a, b, a_tip.
	assets::MeshSkin skin;
	skin.joints = {joint("root", -1, {0, 1, 0}), joint("a", 0, {1, 0, 0}), joint("b", 0, {-1, 0, 0}), joint("a_tip", 1, {0, 0, 2})};
	skin.joints[2].rotation = about_z(quarter_turn);
	const auto rig = rig_of(skin);
	ENGINE_CHECK_EQ(rig->joint_count(), std::size_t{4});
	ENGINE_CHECK_EQ(rig->joint_name(2), std::string("b"));
	ENGINE_CHECK_EQ(rig->joint_parent(3), 1);
	ENGINE_CHECK_EQ(rig->find_joint("a_tip").value_or(99), std::size_t{3});
	ENGINE_CHECK(!rig->find_joint("nope"));
	const auto expected = assets::rest_pose(skin);
	const auto& rest = rig->rest_pose();
	ENGINE_REQUIRE(rest && rest->size() == 4);
	for (std::size_t j = 0; j < 4; ++j) {
		for (std::size_t k = 0; k < 16; ++k) {
			ENGINE_CHECK_NEAR((*rest)[j][k], expected[j][k], precision);
		}
	}
	check_at(rest, 3, 1, 1, 2);
	check_at(rest, 2, -1, 1, 0);
}

ENGINE_TEST(a_rig_refuses_a_broken_skeleton)
{
	ENGINE_CHECK(!Rig::build({}));
	assets::MeshSkin late;
	late.joints = {joint("child", 1, {}), joint("parent", -1, {})};
	ENGINE_CHECK(!Rig::build(late));
	assets::MeshSkin twins;
	twins.joints = {joint("same", -1, {}), joint("same", 0, {})};
	ENGINE_CHECK(!Rig::build(twins));
	assets::MeshSkin broken = arm();
	broken.joints[1].translation[0] = std::nanf("");
	ENGINE_CHECK(!Rig::build(broken));
}

ENGINE_TEST(an_animator_plays_a_clip_at_known_times)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	const AnimatorInput in[] = {animator(7, clips, "raise")};
	system.set_animators(in);
	// The pose is there before any update: the clip's start.
	check_at(system.pose(7), 1, 0, 1);
	check_at(system.pose(7), 2, 0, 2);
	system.update(0.25);
	system.update(0.25);
	ENGINE_CHECK_NEAR(system.status(7)->time, 0.5, 1e-9);
	check_at(system.pose(7), 1, -half, half);
	check_at(system.pose(7), 2, -2 * half, 2 * half);
	// It loops: 1.25 s in is a quarter of the way again.
	system.update(0.25);
	system.update(0.25);
	system.update(0.25);
	ENGINE_CHECK_NEAR(system.status(7)->time, 0.25, 1e-9);
	ENGINE_CHECK_EQ(system.stats().animators, std::size_t{1});
	ENGINE_CHECK_EQ(system.stats().posed_joints, std::size_t{3});
}

ENGINE_TEST(a_clip_that_does_not_loop_stops_at_its_end_and_speed_scales_time)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	auto in = animator(1, clips, "raise");
	in.loop = false;
	in.speed = 2;
	system.set_animators({&in, 1});
	system.update(0.25);
	ENGINE_CHECK_NEAR(system.status(1)->time, 0.5, 1e-9);
	for (int i = 0; i < 4; ++i) {
		system.update(0.25);
	}
	ENGINE_CHECK_NEAR(system.status(1)->time, 1.0, 1e-9);
	check_at(system.pose(1), 1, -1, 0);
	// Backwards from the end.
	in.speed = -1;
	system.set_animators({&in, 1});
	system.update(0.25);
	ENGINE_CHECK_NEAR(system.status(1)->time, 0.75, 1e-9);
	// Not playing (the editor's preview off) holds still; a start time is where it holds.
	in.playing = false;
	in.start_time = 0.5;
	system.set_animators({&in, 1});
	system.update(0.25);
	ENGINE_CHECK_NEAR(system.status(1)->time, 0.5, 1e-9);
	check_at(system.pose(1), 1, -half, half);
}

ENGINE_TEST(a_crossfade_blends_the_old_clip_into_the_new_one)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	const AnimatorInput in[] = {animator(3, clips, "rest")};
	system.set_animators(in);
	ENGINE_REQUIRE(static_cast<bool>(system.play(3, "up", 1.0)));
	system.update(0.5);
	const auto halfway = system.status(3);
	ENGINE_CHECK_EQ(halfway->clip, std::string("up"));
	ENGINE_CHECK_EQ(halfway->fading_from, std::string("rest"));
	ENGINE_CHECK_NEAR(halfway->fade, 0.5, 1e-9);
	// Half of a quarter turn.
	check_at(system.pose(3), 1, -half, half);
	system.update(0.6);
	ENGINE_CHECK(system.status(3)->fading_from.empty());
	check_at(system.pose(3), 1, -1, 0);
	// No blend cuts at once.
	ENGINE_REQUIRE(static_cast<bool>(system.play(3, "rest", 0)));
	system.update(0.01);
	check_at(system.pose(3), 1, 0, 1);
	ENGINE_CHECK(!system.play(3, "missing"));
	ENGINE_CHECK(!system.play(3, "up", -1));
	ENGINE_CHECK(!system.play(99, "up"));
}

ENGINE_TEST(a_layered_clip_adds_its_motion_on_top_and_ends_by_itself)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	const AnimatorInput in[] = {animator(4, clips, "up")};
	system.set_animators(in);
	// "raise" as a difference from its first frame: up to a further quarter turn over 1 s, on top of "up".
	ENGINE_REQUIRE(static_cast<bool>(system.play_layered(4, "raise", 1, 0)));
	system.update(0.5);
	ENGINE_CHECK_EQ(std::string(system.status(4)->layered), std::string("raise"));
	// 90 + 45 degrees.
	check_at(system.pose(4), 1, -half, -half);
	system.update(0.25);
	system.update(0.3);
	ENGINE_CHECK(system.status(4)->layered.empty());
	check_at(system.pose(4), 1, -1, 0);
	// Half the weight, half the motion.
	ENGINE_REQUIRE(static_cast<bool>(system.play_layered(4, "raise", 0.5, 0)));
	system.update(0.5);
	const double angle = 1.5707963 + 0.5 * 0.78539816;
	check_at(system.pose(4), 1, -std::sin(angle), std::cos(angle));
	ENGINE_CHECK(!system.play_layered(4, "raise", 2));
	ENGINE_CHECK(!system.play_layered(4, "missing"));
}

ENGINE_TEST(crossed_events_wrap_with_a_loop_and_stop_without_one)
{
	const std::vector<double> times{0.25, 0.75};
	using List = std::vector<std::size_t>;
	ENGINE_CHECK(crossed_events(times, 0.5, 0.6, 1, true, false) == List({1}));
	ENGINE_CHECK(crossed_events(times, 0.5, 0.8, 1, true, false) == List({1, 0}));
	ENGINE_CHECK(crossed_events(times, 0.5, 2.0, 1, true, false) == List({1, 0, 1, 0}));
	ENGINE_CHECK(crossed_events(times, 0.5, 2.0, 1, false, false) == List({1}));
	ENGINE_CHECK(crossed_events(times, 0.5, -0.6, 1, true, false) == List({0}));
	ENGINE_CHECK(crossed_events(times, 0.5, -0.8, 1, true, false) == List({0, 1}));
	ENGINE_CHECK(crossed_events(times, 0.5, -0.8, 1, false, false) == List({0}));
	// An event exactly where a clip starts fires only when it starts.
	ENGINE_CHECK(crossed_events(times, 0.25, 0.1, 1, true, true) == List({0}));
	ENGINE_CHECK(crossed_events(times, 0.25, 0.1, 1, true, false).empty());
	ENGINE_CHECK(crossed_events(times, 0.1, 0, 1, true, false).empty());
	// Very short laps cannot flood the queue.
	ENGINE_CHECK_EQ(crossed_events(times, 0, 100, 0.01, true, false).size(), std::size_t{64});
	// A single pose has only its start.
	ENGINE_CHECK(crossed_events(std::vector<double>{0}, 0, 0.5, 0, true, true) == List({0}));
}

ENGINE_TEST(clip_events_fire_as_playback_crosses_them_across_loops)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	auto in = animator(5, clips, "raise");
	in.events = {{"raise", 0, "start"}, {"raise", 0.25f, "left"}, {"raise", 0.75f, "right"}, {"up", 0.5f, "other"},
		{"raise", 5, "never"}};
	system.set_animators({&in, 1});
	for (int i = 0; i < 4; ++i) {
		system.update(0.2);
	}
	auto events = system.take_events();
	ENGINE_REQUIRE(events.size() == 3);
	ENGINE_CHECK_EQ(events[0].name, std::string("start"));
	ENGINE_CHECK_EQ(events[1].name, std::string("left"));
	ENGINE_CHECK_EQ(events[2].name, std::string("right"));
	ENGINE_CHECK_EQ(events[2].entity, std::uint64_t{5});
	ENGINE_CHECK_EQ(events[2].clip, std::string("raise"));
	ENGINE_CHECK_NEAR(events[2].time, 0.75, 1e-6);
	ENGINE_CHECK(system.take_events().empty());
	// Into the second lap: the start again (at 1.0), then the left foot (at 1.25).
	system.update(0.2);
	system.update(0.2);
	events = system.take_events();
	ENGINE_REQUIRE(events.size() == 1);
	ENGINE_CHECK_EQ(events[0].name, std::string("start"));
	system.update(0.1);
	events = system.take_events();
	ENGINE_REQUIRE(events.size() == 1);
	ENGINE_CHECK_EQ(events[0].name, std::string("left"));
	// Scrubbing fires nothing.
	ENGINE_REQUIRE(static_cast<bool>(system.set_time(5, 0.9)));
	ENGINE_CHECK(system.take_events().empty());
	// A layered clip's events fire too.
	ENGINE_REQUIRE(static_cast<bool>(system.play_layered(5, "up")));
	system.update(0.1);
	system.update(0.5);
	bool other = false;
	for (const auto& e : system.take_events()) {
		other = other || e.name == "other";
	}
	ENGINE_CHECK(other);
}

// Milestone 12, fix F5 (LIMITS.md issue 14): past max_queued_events waiting, the oldest events are still dropped, but
// counted, so a host can say so.
ENGINE_TEST(clip_events_past_the_queue_limit_are_dropped_oldest_first_and_counted)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	std::vector<AnimatorInput> inputs;
	for (std::uint64_t id = 1; id <= 1100; ++id) {
		inputs.push_back(animator(id, clips, "raise"));
		inputs.back().events = {{"raise", 0.1f, "step"}};
	}
	system.set_animators(inputs);
	system.update(0.05);
	ENGINE_CHECK(system.take_events().empty());
	ENGINE_CHECK_EQ(system.dropped_events(), std::uint64_t(0));
	system.update(0.1); // Every animator crosses its step: 1,100 events.
	const auto events = system.take_events();
	ENGINE_REQUIRE(events.size() == max_queued_events);
	ENGINE_CHECK_EQ(system.dropped_events(), std::uint64_t(1100 - max_queued_events));
	// The newest are kept: entities 77 to 1,100, in order.
	const std::uint64_t first = events.front().entity, last = events.back().entity;
	ENGINE_CHECK_EQ(first, std::uint64_t(1100 - max_queued_events + 1));
	ENGINE_CHECK_EQ(last, std::uint64_t(1100));
	// Taken in time, 1,000 a tick drop none.
	inputs.resize(1000);
	AnimationSystem fewer;
	fewer.set_animators(inputs);
	fewer.update(0.05);
	fewer.update(0.1);
	ENGINE_CHECK_EQ(fewer.take_events().size(), std::size_t(1000));
	ENGINE_CHECK_EQ(fewer.dropped_events(), std::uint64_t(0));
}

ENGINE_TEST(joint_world_places_a_joint_where_the_entity_is)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	auto in = animator(2, clips, "up");
	in.world[12] = 5;
	in.world[13] = 1;
	system.set_animators({&in, 1});
	const auto hand = system.joint_world(2, "hand");
	ENGINE_REQUIRE(hand.has_value());
	ENGINE_CHECK_NEAR((*hand)[12], 5 - 2, precision);
	ENGINE_CHECK_NEAR((*hand)[13], 1, precision);
	const auto model = system.joint_model(2, "elbow");
	ENGINE_REQUIRE(model.has_value());
	ENGINE_CHECK_NEAR((*model)[12], -1, precision);
	ENGINE_CHECK(!system.joint_world(2, "missing"));
	ENGINE_CHECK(!system.joint_world(3, "hand"));
}

ENGINE_TEST(clips_from_another_model_play_on_the_joints_whose_names_match)
{
	const auto target = arm();
	const auto rig = rig_of(target);
	// Another model: an extra root, the shoulder below it, and no hand. Its elbow channel has no keys.
	assets::MeshSkin source;
	source.joints = {joint("pelvis", -1, {0, 3, 0}), joint("shoulder", 0, {0, 0, 0}), joint("elbow", 1, {0, 9, 0})};
	assets::AnimationClip clip;
	clip.name = "wave";
	clip.duration = 1;
	clip.tracks.resize(3);
	clip.tracks[1].rotation.push_back({0, about_z(quarter_turn)});
	auto bound = ClipSet::build(rig, source, std::span<const assets::AnimationClip>(&clip, 1));
	ENGINE_REQUIRE(static_cast<bool>(bound));
	ENGINE_CHECK_EQ(bound.value()->matched_joints(), std::size_t{2});
	AnimationSystem system;
	const AnimatorInput in[] = {animator(1, bound.value(), "wave")};
	system.set_animators(in);
	// The arm's own lengths, turned by the other model's shoulder.
	check_at(system.pose(1), 1, -1, 0);
	check_at(system.pose(1), 2, -2, 0);
	assets::MeshSkin stranger;
	stranger.joints = {joint("tail", -1, {})};
	ENGINE_CHECK(!ClipSet::build(rig, stranger, std::span<const assets::AnimationClip>(&clip, 1)));
	ENGINE_CHECK(!ClipSet::build(nullptr, target, {}));
}

ENGINE_TEST(two_bone_ik_puts_the_end_of_a_leg_on_its_target)
{
	// hip 2 m up, knee bent slightly forward (+Z), ankle at the ground.
	assets::MeshSkin leg;
	leg.joints = {joint("hip", -1, {0, 2, 0}), joint("knee", 0, {0, -1, 0.05f}), joint("ankle", 1, {0, -1, -0.05f})};
	const auto rig = rig_of(leg);
	const auto clips = clips_of(rig, leg, {turn("stand", 3, 0, 0)});
	AnimationSystem system;
	auto in = animator(9, clips, "stand");
	in.world[12] = 10; // The IK target is in world space.
	system.set_animators({&in, 1});
	TwoBoneIK chain;
	chain.start = "hip";
	chain.middle = "knee";
	chain.end = "ankle";
	chain.target = {10, 0.5, 0.3};
	chain.pole = {0, 0, 1};
	chain.bend_axis = {-1, 0, 0};
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	const auto pose = system.pose(9);
	check_at(pose, 2, 0, 0.5, 0.3, 2e-3);
	ENGINE_CHECK(system.status(9)->ik_reached);
	// The bones keep their lengths, and the knee bends towards the pole.
	const double thigh = std::hypot(1.0, 0.05);
	ENGINE_CHECK_NEAR(distance(position(pose, 0), position(pose, 1)), thigh, 2e-3);
	ENGINE_CHECK_NEAR(distance(position(pose, 1), position(pose, 2)), thigh, 2e-3);
	ENGINE_CHECK(position(pose, 1)[2] > 0.3);
	// Out of reach: the leg points at the target, straight, and says so.
	chain.target = {10, -5, 0};
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	ENGINE_CHECK(!system.status(9)->ik_reached);
	ENGINE_CHECK(position(system.pose(9), 2)[1] < 2 - 1.9);
	// Weight 0 leaves the animation alone.
	chain.weight = 0;
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	check_at(system.pose(9), 2, 0, 0, 0);
	ENGINE_CHECK(!system.set_ik(9, {TwoBoneIK{"hip", "ankle", "knee"}}));
	ENGINE_CHECK(!system.set_ik(9, {TwoBoneIK{"hip", "knee", "toe"}}));
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {})));
}

// Milestone 14, slice 1c: a planted foot keeps its place and its turn while the body above it moves and turns.
ENGINE_TEST(two_bone_ik_gives_the_end_joint_the_turn_it_is_asked_for)
{
	assets::MeshSkin leg;
	leg.joints = {joint("hip", -1, {0, 2, 0}), joint("knee", 0, {0, -1, 0.05f}), joint("ankle", 1, {0, -1, -0.05f}), joint("toe", 2, {0, 0, 0.2f})};
	const auto rig = rig_of(leg);
	const auto clips = clips_of(rig, leg, {turn("stand", 3, 0, 0)});
	AnimationSystem system;
	auto in = animator(9, clips, "stand");
	in.world[12] = 10;
	system.set_animators({&in, 1});
	TwoBoneIK chain;
	chain.start = "hip";
	chain.middle = "knee";
	chain.end = "ankle";
	chain.target = {10, 0.5, 0.3};
	chain.pole = {0, 0, 1};
	chain.bend_axis = {-1, 0, 0};
	chain.end_rotation = {0, half, 0, half}; // A quarter turn about +Y: the toe, ahead at +Z, points to +X.
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	check_at(system.pose(9), 2, 0, 0.5, 0.3, 2e-3); // The ankle is where it was asked to be all the same.
	check_at(system.pose(9), 3, 0.2, 0.5, 0.3, 2e-3);
	// No turn asked for: the ankle goes along with the shin, as before.
	chain.end_rotation.reset();
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	ENGINE_CHECK_NEAR(position(system.pose(9), 3)[0], 0.0, 2e-3);
	chain.end_rotation = {0, 1, 0, 1}; // Not of unit length.
	ENGINE_CHECK(!system.set_ik(9, {chain}));
	// A floor holds whatever the weight, for the end and for what goes along with it; and one that is lower changes nothing.
	chain.end_rotation.reset();
	chain.weight = 0;
	chain.floor = TwoBoneIK::Floor{0.2, 0, {0, 0, 0.2}};
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	check_at(system.pose(9), 2, 0, 0.2, 0, 2e-3);
	check_at(system.pose(9), 3, 0, 0.2, 0.2, 2e-3); // Turned as the clip has it.
	ENGINE_CHECK(position(system.pose(9), 1)[2] > 0.3); // The knee goes to its own side.
	chain.floor = TwoBoneIK::Floor{-1, 0.3, {0, 0, 0.2}};
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	check_at(system.pose(9), 3, 0, 0.3, 0.2, 2e-3);
	chain.floor = TwoBoneIK::Floor{-0.1, -0.1, {0, 0, 0.2}};
	ENGINE_REQUIRE(static_cast<bool>(system.set_ik(9, {chain})));
	system.update(0.016);
	check_at(system.pose(9), 2, 0, 0, 0);
	chain.floor->tip = std::numeric_limits<double>::infinity();
	ENGINE_CHECK(!system.set_ik(9, {chain}));
}

ENGINE_TEST(the_scene_side_restarts_an_animator_only_when_its_authored_clip_changes)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	auto in = animator(6, clips, "rest");
	system.set_animators({&in, 1});
	// Gameplay plays something else; the scene still says "rest", which changes nothing.
	ENGINE_REQUIRE(static_cast<bool>(system.play(6, "raise", 0)));
	system.update(0.5);
	system.set_animators({&in, 1});
	ENGINE_CHECK_EQ(std::string(system.status(6)->clip), std::string("raise"));
	in.speed = 0.5;
	system.set_animators({&in, 1});
	ENGINE_CHECK_EQ(std::string(system.status(6)->clip), std::string("raise"));
	ENGINE_CHECK_NEAR(system.status(6)->speed, 0.5, 1e-12);
	// A new authored clip starts again from the start time.
	in.clip = "up";
	in.start_time = 0.25;
	system.set_animators({&in, 1});
	ENGINE_CHECK_EQ(std::string(system.status(6)->clip), std::string("up"));
	ENGINE_CHECK_NEAR(system.status(6)->time, 0.25, 1e-9);
	// An unknown clip rests; restart() goes back to the authored start; a missing entity is dropped.
	in.clip = "nope";
	system.set_animators({&in, 1});
	ENGINE_CHECK(system.status(6)->clip.empty());
	ENGINE_CHECK(!system.set_time(6, 0.5));
	for (std::size_t k = 0; k < 16; ++k) {
		ENGINE_CHECK_NEAR((*system.pose(6))[2][k], (*clips->rig()->rest_pose())[2][k], 1e-6);
	}
	in.clip = "raise";
	system.set_animators({&in, 1});
	system.update(0.5);
	ENGINE_REQUIRE(static_cast<bool>(system.set_paused(6, true)));
	system.update(0.5);
	ENGINE_CHECK_NEAR(system.status(6)->time, 0.5, 1e-9);
	ENGINE_CHECK(system.status(6)->paused);
	system.restart();
	ENGINE_CHECK_NEAR(system.status(6)->time, 0.25, 1e-9);
	ENGINE_CHECK(!system.status(6)->paused);
	system.set_animators({});
	ENGINE_CHECK(system.pose(6) == nullptr);
	ENGINE_CHECK_EQ(system.stats().animators, std::size_t{0});
}

ENGINE_TEST(the_same_inputs_give_the_same_poses_bit_for_bit)
{
	const auto clips = arm_clips();
	const auto run = [&] {
		AnimationSystem system;
		auto in = animator(1, clips, "raise");
		in.events = {{"raise", 0.5f, "mid"}};
		system.set_animators({&in, 1});
		std::vector<JointMatrix> trace;
		for (int i = 0; i < 120; ++i) {
			if (i == 30) {
				(void)system.play(1, "up", 0.4);
			}
			if (i == 60) {
				(void)system.play_layered(1, "raise", 0.7, 0.2);
			}
			system.update(1.0 / 60);
			trace.insert(trace.end(), system.pose(1)->begin(), system.pose(1)->end());
		}
		return std::make_pair(trace, system.take_events().size());
	};
	const auto a = run(), b = run();
	ENGINE_CHECK(a.first == b.first);
	ENGINE_CHECK_EQ(a.second, b.second);
}

ENGINE_TEST(fox_plays_every_clip_from_its_own_file)
{
	if (!assets::gltf_import_available()) {
		return;
	}
	const fs::path fox = fs::path(GAMEENGINE_TEST_RESOURCES_DIR) / "filament/third_party/models/Fox/Fox.glb";
	if (!fs::exists(fox)) {
		return;
	}
	std::ifstream file(fox, std::ios::binary);
	const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	const auto mesh = assets::import_glb(bytes);
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	const auto& data = mesh.value();
	const auto rig = rig_of(data.skin);
	const auto clips = clips_of(rig, data.skin, data.clips);
	ENGINE_REQUIRE(clips->size() == 3);
	ENGINE_CHECK_EQ(clips->name(1), std::string("Walk"));
	ENGINE_CHECK_NEAR(clips->duration(1), 0.7083333, 1e-5);
	// The rest pose agrees with the asset library's skeleton math (Fox is in centimetres).
	const auto expected = assets::rest_pose(data.skin);
	for (std::size_t j = 0; j < expected.size(); ++j) {
		for (std::size_t k = 12; k < 15; ++k) {
			ENGINE_CHECK_NEAR((*rig->rest_pose())[j][k], expected[j][k], 0.05);
		}
	}
	for (std::size_t c = 0; c < clips->size(); ++c) {
		AnimationSystem system;
		const AnimatorInput in[] = {animator(1, clips, clips->name(c))};
		system.set_animators(in);
		const auto start = system.pose(1);
		for (int i = 0; i < 20; ++i) {
			system.update(1.0 / 60);
		}
		const auto later = system.pose(1);
		ENGINE_REQUIRE(start && later && later->size() == data.skin.joints.size());
		double moved = 0;
		for (std::size_t j = 0; j < later->size(); ++j) {
			for (std::size_t k = 0; k < 16; ++k) {
				ENGINE_CHECK(std::isfinite((*later)[j][k]));
			}
			moved = std::max(moved, distance(position(start, j), position(later, j)));
		}
		// A third of a second into any of its clips, some joint has moved over a centimetre.
		ENGINE_CHECK(moved > 1.0);
	}
}

// ---- Animation graphs (Milestone 11, plan 2.2) ----

namespace {

// The arm with clips named as the Third Person character's: Idle holds the rest, Walk, Jog and Sprint raise the arm a
// quarter turn over 1, 0.5 and 0.4 s, Up and Half hold 90 and 45 degrees, Roll raises it once over 1 s.
std::shared_ptr<const ClipSet> character_clips()
{
	const auto skin = arm();
	return clips_of(rig_of(skin), skin,
		{turn("Idle_Loop", 3, 0, 0), turn("Walk_Loop", 3, 0, quarter_turn, 1.0f), turn("Jog_Fwd_Loop", 3, 0, quarter_turn, 0.5f),
			turn("Sprint_Loop", 3, 0, quarter_turn, 0.4f), turn("Up", 3, quarter_turn, quarter_turn),
			turn("Half", 3, quarter_turn / 2, quarter_turn / 2), turn("Roll", 3, 0, quarter_turn, 1.0f)});
}

std::shared_ptr<const assets::AnimGraphData> graph_from(std::string_view text)
{
	auto parsed = assets::parse_animgraph(text);
	if (!parsed) {
		ENGINE_CHECK_EQ(parsed.error().message, std::string());
	}
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	return std::make_shared<const assets::AnimGraphData>(parsed.value());
}

AnimatorInput graph_animator(std::uint64_t entity, std::shared_ptr<const ClipSet> clips,
	std::shared_ptr<const assets::AnimGraphData> graph)
{
	AnimatorInput in;
	in.entity = entity;
	in.clips = std::move(clips);
	in.graph = std::move(graph);
	return in;
}

// The shoulder's turn about +Z in degrees, read from where the elbow is.
double arm_angle(const Pose& pose)
{
	const auto elbow = position(pose, 1);
	return std::atan2(-elbow[0], elbow[1]) * 180 / 3.14159265358979;
}

// A layer's weight and time, by clip; -1 when the clip is not blended.
std::pair<double, double> layer_of(const AnimatorStatus& status, const std::string& clip)
{
	for (const auto& layer : status.layers) {
		if (layer.clip == clip) {
			return {layer.weight, layer.time};
		}
	}
	return {-1, -1};
}

constexpr std::string_view locomotion_graph = R"(ENGINE_ANIMGRAPH 1
param speed float 0 from character.speed
param grounded bool 1 from character.grounded
param roll trigger
blend 0.2
start idle
state idle clip "Idle_Loop" loop 1
state locomotion blend1d speed sync 1 loop 1
point locomotion 0.3 "Walk_Loop"
point locomotion 3.5 "Jog_Fwd_Loop"
point locomotion 6.5 "Sprint_Loop"
state roll clip "Roll" loop 0
transition any roll blend 0.1 when roll and grounded
transition roll locomotion exit 1.1
transition idle locomotion when speed > 0.3
transition locomotion idle when speed <= 0.3
)";

} // namespace

ENGINE_TEST(a_blend_space_weighs_its_neighbouring_points_and_syncs_their_phase)
{
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
param speed float 0
state locomotion blend1d speed sync 1
point locomotion 0.3 "Walk_Loop"
point locomotion 3.5 "Jog_Fwd_Loop"
point locomotion 6.5 "Sprint_Loop"
)");
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(1, clips, graph)};
	system.set_animators(in);
	ENGINE_CHECK(system.take_issues().empty());
	auto status = system.status(1);
	ENGINE_REQUIRE(status.has_value());
	ENGINE_CHECK(status->graph);
	ENGINE_CHECK_EQ(status->state, std::string("locomotion"));
	// Clamped below the first point and above the last.
	ENGINE_CHECK_NEAR(layer_of(*status, "Walk_Loop").first, 1.0, 1e-12);
	ENGINE_CHECK_EQ(status->layers.size(), std::size_t{1});
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", 10.0)));
	status = system.status(1);
	ENGINE_CHECK_NEAR(layer_of(*status, "Sprint_Loop").first, 1.0, 1e-12);
	ENGINE_CHECK_EQ(status->clip, std::string("Sprint_Loop"));
	// Piecewise linear between neighbours; at 5.0 m/s the weights tie exactly and the first of the two is reported.
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", 5.0)));
	status = system.status(1);
	ENGINE_CHECK_NEAR(layer_of(*status, "Jog_Fwd_Loop").first, 0.5, 1e-12);
	ENGINE_CHECK_NEAR(layer_of(*status, "Sprint_Loop").first, 0.5, 1e-12);
	ENGINE_CHECK_EQ(status->clip, std::string("Jog_Fwd_Loop"));
	// At 1.9 m/s Jog's weight, (1.9 - 0.3) / 3.2, rounds just below a half in doubles and Walk's 1 minus that just
	// above, so Walk is reported by its weight, not by a tie.
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", 1.9)));
	status = system.status(1);
	ENGINE_CHECK(layer_of(*status, "Walk_Loop").first > layer_of(*status, "Jog_Fwd_Loop").first);
	ENGINE_CHECK_NEAR(layer_of(*status, "Walk_Loop").first, 0.5, 1e-12);
	ENGINE_CHECK_NEAR(layer_of(*status, "Jog_Fwd_Loop").first, 0.5, 1e-12);
	ENGINE_CHECK_EQ(status->clip, std::string("Walk_Loop"));
	ENGINE_CHECK_NEAR(system.param(1, "speed").value().value, 1.9, 1e-12);
	// Synced: the state lasts 0.5 x 1 s + 0.5 x 0.5 s, so 0.375 s is half its phase, and both clips are half-way: 45
	// degrees each, where unsynced they would be at 34 and 68 degrees.
	system.update(0.375);
	status = system.status(1);
	ENGINE_CHECK_NEAR(layer_of(*status, "Walk_Loop").second, 0.5, 1e-9);
	ENGINE_CHECK_NEAR(layer_of(*status, "Jog_Fwd_Loop").second, 0.25, 1e-9);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(1)), 45.0, 0.2);
	// A full phase later both are back where they were.
	system.update(0.75);
	status = system.status(1);
	ENGINE_CHECK_NEAR(layer_of(*status, "Walk_Loop").second, 0.5, 1e-9);
	ENGINE_CHECK_NEAR(layer_of(*status, "Jog_Fwd_Loop").second, 0.25, 1e-9);

	// Without sync each clip keeps its own time.
	const auto own_time = graph_from(R"(ENGINE_ANIMGRAPH 1
param speed float 1.9
state locomotion blend1d speed
point locomotion 0.3 "Walk_Loop"
point locomotion 3.5 "Jog_Fwd_Loop"
)");
	const AnimatorInput unsynced[] = {graph_animator(2, clips, own_time)};
	system.set_animators(unsynced);
	system.update(0.375);
	status = system.status(2);
	ENGINE_CHECK_NEAR(layer_of(*status, "Walk_Loop").second, 0.375, 1e-9);
	ENGINE_CHECK_NEAR(layer_of(*status, "Jog_Fwd_Loop").second, 0.375, 1e-9);
	ENGINE_CHECK(!system.status(1));
}

ENGINE_TEST(an_interrupted_graph_fade_keeps_every_fading_state_and_does_not_pop)
{
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
param to_b trigger
param to_c trigger
blend 1
state a clip "Idle_Loop"
state b clip "Up"
state c clip "Half"
transition any b when to_b
transition any c when to_c
)");
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(1, clips, graph)};
	system.set_animators(in);
	ENGINE_REQUIRE(static_cast<bool>(system.trigger(1, "to_b")));
	// The transition is taken in the update that sees the trigger, then the target fades in over 1 s.
	for (int i = 0; i < 50; ++i) {
		system.update(0.01);
	}
	auto status = system.status(1);
	ENGINE_CHECK_EQ(status->state, std::string("b"));
	ENGINE_CHECK_EQ(status->clip, std::string("Up"));
	ENGINE_CHECK_EQ(status->fading_from, std::string("Idle_Loop"));
	ENGINE_CHECK_NEAR(status->fade, 0.5, 1e-9);
	const double before = arm_angle(system.pose(1));
	ENGINE_CHECK_NEAR(before, 45.0, 0.5);
	// Interrupt half-way: a, b and c are all blended, a and b keeping their halves of what c does not take.
	ENGINE_REQUIRE(static_cast<bool>(system.set_state(1, "c")));
	system.update(0.01);
	status = system.status(1);
	ENGINE_CHECK_EQ(status->state, std::string("c"));
	ENGINE_CHECK_EQ(status->clip, std::string("Half"));
	ENGINE_CHECK_EQ(status->layers.size(), std::size_t{3});
	ENGINE_CHECK_NEAR(layer_of(*status, "Idle_Loop").first, 0.5 * 0.99, 1e-9);
	ENGINE_CHECK_NEAR(layer_of(*status, "Up").first, 0.5 * 0.99, 1e-9);
	ENGINE_CHECK_NEAR(layer_of(*status, "Half").first, 0.01, 1e-9);
	double sum = 0;
	for (const auto& layer : status->layers) {
		sum += layer.weight;
	}
	ENGINE_CHECK_NEAR(sum, 1.0, 1e-12);
	// No pop: the two-layer blender would have dropped `a` and jumped to 90 degrees.
	ENGINE_CHECK(std::abs(arm_angle(system.pose(1)) - before) < 1.0);
	// A fourth state drops the lightest on the stack (here `c`, the target until now, at 0.01) and the others share its
	// weight: a pop of at most the dropped weight, which with three on the stack is a third or less.
	const double before_fourth = arm_angle(system.pose(1));
	ENGINE_REQUIRE(static_cast<bool>(system.trigger(1, "to_b")));
	system.update(0.01);
	status = system.status(1);
	ENGINE_CHECK_EQ(status->state, std::string("b"));
	ENGINE_CHECK_EQ(status->layers.size(), std::size_t{3});
	ENGINE_CHECK_NEAR(layer_of(*status, "Half").first, -1.0, 0);
	ENGINE_CHECK_NEAR(layer_of(*status, "Idle_Loop").first, 0.5 * 0.99, 1e-9);
	// `c` held 45 degrees at 0.01: the arm moves by about 0.01 x 45 = 0.45 degrees, nothing near a pop.
	ENGINE_CHECK(std::abs(arm_angle(system.pose(1)) - before_fourth) < 1.0);
	// Once the fade is done only the target is left.
	for (int i = 0; i < 101; ++i) {
		system.update(0.01);
	}
	status = system.status(1);
	ENGINE_CHECK_EQ(status->layers.size(), std::size_t{1});
	ENGINE_CHECK(status->fading_from.empty());
	ENGINE_CHECK_NEAR(status->fade, 1.0, 1e-12);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(1)), 90.0, 0.2);
	// set_state cuts with 0, refuses an unknown state or a bad blend, and does nothing for the target already.
	ENGINE_REQUIRE(static_cast<bool>(system.set_state(1, "a", 0.0)));
	system.update(0.01);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(1)), 0.0, 0.2);
	ENGINE_REQUIRE(static_cast<bool>(system.set_state(1, "a")));
	ENGINE_CHECK_EQ(system.status(1)->layers.size(), std::size_t{1});
	ENGINE_CHECK(!system.set_state(1, "nope"));
	ENGINE_CHECK(!system.set_state(1, "b", -1.0));
	ENGINE_CHECK(!system.set_state(2, "b"));
}

ENGINE_TEST(graph_transitions_go_in_file_order_one_a_tick_with_exits_and_triggers_used_once)
{
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
param go trigger
param flag bool 0
param x float 0
blend 0
start idle
state idle clip "Idle_Loop"
state a clip "Up"
state b clip "Half"
state roll clip "Roll" loop 0
transition any roll when go
transition idle a when x > 1
transition idle b when x > 1
transition a b when flag
transition b idle exit 0.5
transition roll idle exit_ratio 0.5
)");
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(4, clips, graph)};
	system.set_animators(in);
	const auto state = [&] { return system.status(4)->state; };
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(4, "x", 2.0)));
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(4, "flag", true)));
	// idle to a (first in file order), and not on to b in the same tick.
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("a"));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("b"));
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(4, "x", 0.0)));
	// `exit 0.5`: half a second in b, counted in fixed steps.
	for (int i = 0; i < 4; ++i) {
		system.update(0.1);
		ENGINE_CHECK_EQ(state(), std::string("b"));
	}
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	// A trigger is taken by the update that sees it and is used up.
	ENGINE_REQUIRE(static_cast<bool>(system.trigger(4, "go")));
	ENGINE_CHECK_NEAR(system.param(4, "go").value().value, 1.0, 0);
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("roll"));
	ENGINE_CHECK_NEAR(system.param(4, "go").value().value, 0.0, 0);
	ENGINE_CHECK_NEAR(system.status(4)->time, 0.1, 1e-9);
	// Set again during the roll: `any` does not take it into the state already targeted, and the update clears it.
	ENGINE_REQUIRE(static_cast<bool>(system.trigger(4, "go")));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("roll"));
	ENGINE_CHECK_NEAR(system.status(4)->time, 0.2, 1e-9);
	ENGINE_CHECK_NEAR(system.param(4, "go").value().value, 0.0, 0);
	// `exit_ratio 0.5` of a 1 s clip.
	system.update(0.1);
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("roll"));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("roll"));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	// The cleared trigger does not come back.
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	// Held (a ragdoll): no transition is taken until it is let go.
	ENGINE_REQUIRE(static_cast<bool>(system.hold_graph(4, true)));
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(4, "x", 2.0)));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	ENGINE_CHECK(system.status(4)->graph_held);
	// A trigger set while held is dropped by the held update, so standing up does not roll.
	ENGINE_REQUIRE(static_cast<bool>(system.trigger(4, "go")));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	ENGINE_CHECK_NEAR(system.param(4, "go").value().value, 0.0, 0);
	ENGINE_REQUIRE(static_cast<bool>(system.hold_graph(4, false)));
	system.update(0.1);
	ENGINE_CHECK_EQ(state(), std::string("a"));
	// Wrong types and unknown names.
	ENGINE_CHECK((system.set_param(4, "x", true)).error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK((system.set_param(4, "flag", 1.0)).error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK((system.set_param(4, "go", 1.0)).error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK((system.trigger(4, "flag")).error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK((system.set_param(4, "x", std::nan(""))).error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK((system.set_param(4, "nope", 1.0)).error().code == ErrorCode::NotFound);
	ENGINE_CHECK((system.param(4, "nope")).error().code == ErrorCode::NotFound);
	ENGINE_CHECK((system.trigger(9, "go")).error().code == ErrorCode::NotFound);
	ENGINE_CHECK((system.hold_graph(9, true)).error().code == ErrorCode::NotFound);
	// restart() goes back to the start state and the initial values.
	system.restart();
	ENGINE_CHECK_EQ(state(), std::string("idle"));
	ENGINE_CHECK_NEAR(system.param(4, "x").value().value, 0.0, 0);
	ENGINE_CHECK_NEAR(system.param(4, "flag").value().value, 0.0, 0);
}

ENGINE_TEST(a_30_m_s2_speed_ramp_reports_walk_jog_and_sprint_each_for_a_tick_at_least)
{
	// Points at 0.3, 3.5 and 6.5 m/s: Walk leads below 1.9 m/s, Jog to 5.0, Sprint above. The Third Person character
	// accelerates at 30 m/s^2, 0.5 m/s a tick; `clip` is the target state's heaviest point from the tick it is the target.
	const auto clips = character_clips();
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(1, clips, graph_from(locomotion_graph))};
	system.set_animators(in);
	const double dt = 1.0 / 60;
	std::vector<std::string> reported;
	bool crossfade_seen = false;
	for (int tick = 0; tick <= 30; ++tick) {
		const double speed = std::min(30.0 * dt * tick, 8.0);
		ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", speed)));
		system.update(dt);
		const auto status = system.status(1);
		reported.push_back(status->clip);
		if (status->clip == "Walk_Loop" && status->fading_from == "Idle_Loop" && status->fade < 1) {
			crossfade_seen = true;
		}
		if (speed > 0.3) {
			ENGINE_CHECK_EQ(status->state, std::string("locomotion"));
		}
	}
	const auto ticks_of = [&](const std::string& clip) { return std::count(reported.begin(), reported.end(), clip); };
	ENGINE_CHECK_EQ(reported.front(), std::string("Idle_Loop"));
	ENGINE_CHECK(ticks_of("Walk_Loop") >= 1);
	ENGINE_CHECK(ticks_of("Jog_Fwd_Loop") >= 1);
	ENGINE_CHECK(ticks_of("Sprint_Loop") >= 1);
	ENGINE_CHECK_EQ(ticks_of("Walk_Loop"), std::ptrdiff_t{3});
	ENGINE_CHECK_EQ(ticks_of("Jog_Fwd_Loop"), std::ptrdiff_t{7});
	ENGINE_CHECK(crossfade_seen);
	// In order: Idle, then Walk, Jog and Sprint, never back.
	const std::vector<std::string> order{"Idle_Loop", "Walk_Loop", "Jog_Fwd_Loop", "Sprint_Loop"};
	std::size_t at = 0;
	for (const auto& clip : reported) {
		while (at < order.size() && order[at] != clip) {
			++at;
		}
		ENGINE_CHECK(at < order.size());
	}
}

ENGINE_TEST(graph_clip_events_come_only_from_the_reported_clip)
{
	const auto clips = character_clips();
	AnimationSystem system;
	auto in = graph_animator(1, clips, graph_from(locomotion_graph));
	// Every locomotion clip has a footstep; Idle has one at its start.
	in.events = {{"Idle_Loop", 0, "idle"}, {"Jog_Fwd_Loop", 0.25f, "step"}, {"Roll", 0.5f, "roll_mid"},
		{"Sprint_Loop", 0.2f, "step"}, {"Walk_Loop", 0.5f, "step"}};
	system.set_animators({&in, 1});
	system.update(1.0 / 60);
	auto events = system.take_events();
	ENGINE_REQUIRE(events.size() == 1);
	ENGINE_CHECK_EQ(events[0].name, std::string("idle"));
	// At 1.9 m/s Walk and Jog weigh half each, synced: one cycle lasts 0.75 s and has one footstep, Walk's.
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", 1.9)));
	system.update(1.0 / 60);
	(void)system.take_events();
	// Past the fade from Idle, then exactly four cycles.
	for (int i = 0; i < 59; ++i) {
		system.update(1.0 / 60);
	}
	(void)system.take_events();
	for (int i = 0; i < 180; ++i) {
		system.update(1.0 / 60);
	}
	events = system.take_events();
	ENGINE_CHECK_EQ(events.size(), std::size_t{4});
	for (const auto& e : events) {
		ENGINE_CHECK_EQ(e.clip, std::string("Walk_Loop"));
		ENGINE_CHECK_EQ(e.name, std::string("step"));
	}
	// A layered clip on a graph animator still plays and is heard.
	ENGINE_REQUIRE(static_cast<bool>(system.play_layered(1, "Roll", 1, 0)));
	for (int i = 0; i < 40; ++i) {
		system.update(1.0 / 60);
	}
	bool roll_mid = false;
	for (const auto& e : system.take_events()) {
		roll_mid = roll_mid || e.name == "roll_mid";
	}
	ENGINE_CHECK(roll_mid);
	ENGINE_CHECK_EQ(std::string(system.status(1)->layered), std::string("Roll"));
}

ENGINE_TEST(play_on_a_graph_animator_holds_its_clip_until_set_state_or_an_any_transition)
{
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
param go trigger
param x float 0
state idle clip "Idle_Loop"
state a clip "Up"
transition any a when go
transition idle a when x > 1
)");
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(1, clips, graph)};
	system.set_animators(in);
	ENGINE_REQUIRE(static_cast<bool>(system.play(1, "Roll", 0.2, false)));
	system.update(0.1);
	auto status = system.status(1);
	ENGINE_CHECK(status->graph);
	ENGINE_CHECK(status->state.empty());
	ENGINE_CHECK_EQ(status->clip, std::string("Roll"));
	ENGINE_CHECK_EQ(status->fading_from, std::string("Idle_Loop"));
	ENGINE_CHECK(!status->loop);
	// The idle state's own transitions no longer apply.
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "x", 2.0)));
	system.update(0.1);
	ENGINE_CHECK(system.status(1)->state.empty());
	// An `any` transition takes it out.
	ENGINE_REQUIRE(static_cast<bool>(system.trigger(1, "go")));
	system.update(0.1);
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("a"));
	// So does set_state; a cut play replaces the stack at once.
	ENGINE_REQUIRE(static_cast<bool>(system.play(1, "Half", 0)));
	system.update(0.1);
	status = system.status(1);
	ENGINE_CHECK(status->state.empty());
	ENGINE_CHECK_EQ(status->layers.size(), std::size_t{1});
	ENGINE_CHECK_NEAR(arm_angle(system.pose(1)), 45.0, 0.2);
	ENGINE_REQUIRE(static_cast<bool>(system.set_state(1, "idle", 0.0)));
	system.update(0.1);
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("a")); // x > 1 still holds: idle goes on to a.
	ENGINE_CHECK(!system.play(1, "missing"));
	// set_time sets the target's clip and ends the fade.
	ENGINE_REQUIRE(static_cast<bool>(system.play(1, "Roll", 0.5, false)));
	system.update(0.1);
	ENGINE_REQUIRE(static_cast<bool>(system.set_time(1, 0.5)));
	status = system.status(1);
	ENGINE_CHECK_NEAR(status->time, 0.5, 1e-12);
	ENGINE_CHECK_EQ(status->layers.size(), std::size_t{1});
	ENGINE_CHECK_NEAR(arm_angle(system.pose(1)), 45.0, 0.2);
}

ENGINE_TEST(a_graph_clip_the_model_lacks_is_an_issue_and_its_state_rests)
{
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
param x float 0
blend 0
state idle clip "Up"
state broken blend1d x
point broken 0 "Walk_Loop"
point broken 1 "Nowhere"
transition idle broken when x > 0.5
)");
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(3, clips, graph)};
	system.set_animators(in);
	auto issues = system.take_issues();
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK_EQ(issues[0].entity, std::uint64_t{3});
	ENGINE_CHECK(issues[0].message.find("'broken'") != std::string::npos);
	ENGINE_CHECK(issues[0].message.find("'Nowhere'") != std::string::npos);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(3)), 90.0, 0.2);
	// The same inputs again bind nothing new.
	system.set_animators(in);
	ENGINE_CHECK(system.take_issues().empty());
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(3, "x", 1.0)));
	system.update(0.1);
	const auto status = system.status(3);
	ENGINE_CHECK_EQ(status->state, std::string("broken"));
	ENGINE_CHECK(status->clip.empty());
	for (std::size_t k = 0; k < 16; ++k) {
		ENGINE_CHECK_NEAR((*system.pose(3))[2][k], (*clips->rig()->rest_pose())[2][k], 1e-6);
	}
	// A graph that is not valid is an issue too, and the animator plays its clip as if it had none.
	auto bad = std::make_shared<assets::AnimGraphData>();
	auto fallback = graph_animator(5, clips, bad);
	fallback.clip = "Up";
	system.set_animators({&fallback, 1});
	issues = system.take_issues();
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK_EQ(issues[0].entity, std::uint64_t{5});
	ENGINE_CHECK(!system.status(5)->graph);
	ENGINE_CHECK_EQ(std::string(system.status(5)->clip), std::string("Up"));
	ENGINE_CHECK((system.set_param(5, "x", 1.0)).error().code == ErrorCode::NotFound);
}

ENGINE_TEST(a_new_graph_starts_the_animator_again_and_the_same_one_does_not)
{
	const auto clips = character_clips();
	auto graph = graph_from(locomotion_graph);
	AnimationSystem system;
	auto in = graph_animator(1, clips, graph);
	system.set_animators({&in, 1});
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", 4.0)));
	system.update(0.1);
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("locomotion"));
	system.set_animators({&in, 1});
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("locomotion"));
	// A reloaded revision is another pointer: back to the start state and the initial values.
	in.graph = graph_from(locomotion_graph);
	system.set_animators({&in, 1});
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("idle"));
	ENGINE_CHECK_NEAR(system.param(1, "speed").value().value, 0.0, 0);
	// No graph: the authored clip again.
	in.graph = nullptr;
	in.clip = "Half";
	system.set_animators({&in, 1});
	ENGINE_CHECK(!system.status(1)->graph);
	ENGINE_CHECK_EQ(std::string(system.status(1)->clip), std::string("Half"));
}

ENGINE_TEST(graph_poses_are_the_same_bit_for_bit)
{
	const auto clips = character_clips();
	const auto graph = graph_from(locomotion_graph);
	const auto run = [&] {
		AnimationSystem system;
		auto in = graph_animator(1, clips, graph);
		in.events = {{"Walk_Loop", 0.5f, "step"}, {"Jog_Fwd_Loop", 0.25f, "step"}, {"Roll", 0.3f, "tuck"}};
		system.set_animators({&in, 1});
		std::vector<JointMatrix> trace;
		std::vector<std::string> states;
		for (int i = 0; i < 240; ++i) {
			const double speed = i < 120 ? 0.07 * i : 8.4 - 0.05 * (i - 120);
			(void)system.set_param(1, "speed", speed);
			if (i == 70 || i == 75) {
				(void)system.trigger(1, "roll");
			}
			if (i == 150) {
				(void)system.play(1, "Half", 0.3);
			}
			if (i == 170) {
				(void)system.set_state(1, "locomotion");
			}
			if (i == 200) {
				(void)system.play_layered(1, "Roll", 0.6, 0.1);
			}
			system.update(1.0 / 60);
			trace.insert(trace.end(), system.pose(1)->begin(), system.pose(1)->end());
			states.push_back(system.status(1)->state + "/" + system.status(1)->clip);
		}
		std::vector<std::string> heard;
		for (const auto& e : system.take_events()) {
			heard.push_back(e.clip + ":" + e.name);
		}
		return std::make_tuple(trace, states, heard);
	};
	const auto a = run(), b = run();
	ENGINE_CHECK(std::get<0>(a) == std::get<0>(b));
	ENGINE_CHECK(std::get<1>(a) == std::get<1>(b));
	ENGINE_CHECK(std::get<2>(a) == std::get<2>(b));
	ENGINE_CHECK(!std::get<2>(a).empty());
	// The roll was taken.
	ENGINE_CHECK(std::find(std::get<1>(a).begin(), std::get<1>(a).end(), std::string("roll/Roll")) != std::get<1>(a).end());
}

ENGINE_TEST(an_animator_without_a_graph_is_posed_exactly_as_before)
{
	// The two-layer path is untouched: the same trace alone and beside a graph animator, and nothing of a graph reported.
	const auto clips = arm_clips();
	const auto graph_clips = character_clips();
	const auto graph = graph_from(locomotion_graph);
	const auto run = [&](bool with_graph) {
		AnimationSystem system;
		std::vector<AnimatorInput> in{animator(1, clips, "raise")};
		in[0].events = {{"raise", 0.5f, "mid"}};
		if (with_graph) {
			in.push_back(graph_animator(2, graph_clips, graph));
		}
		system.set_animators(in);
		std::vector<JointMatrix> trace;
		for (int i = 0; i < 120; ++i) {
			if (i == 30) {
				(void)system.play(1, "up", 0.4);
			}
			if (i == 45) {
				(void)system.play(1, "rest", 0.4); // Interrupts the fade: the old path still drops the oldest clip.
			}
			if (i == 60) {
				(void)system.play_layered(1, "raise", 0.7, 0.2);
			}
			if (with_graph) {
				(void)system.set_param(2, "speed", 0.05 * i);
			}
			system.update(1.0 / 60);
			trace.insert(trace.end(), system.pose(1)->begin(), system.pose(1)->end());
		}
		std::size_t heard = 0;
		for (const auto& e : system.take_events()) {
			heard += e.entity == 1 ? 1 : 0;
		}
		return std::make_pair(trace, heard);
	};
	const auto alone = run(false), beside = run(true);
	ENGINE_CHECK(alone.first == beside.first);
	ENGINE_CHECK_EQ(alone.second, beside.second);
	// And the trace is the one the code before graphs gave (recorded from a build of 9a8c075): the elbow and the hand
	// every sixth tick, through the fade, its interruption and the layered clip, and the one event heard.
	struct Recorded {
		int tick;
		double elbow_x, elbow_y, hand_x, hand_y;
	};
	// ozz takes 1/x and 1/sqrt(x) from SSE's estimates on x64, and has no such instructions on arm64, where its portable maths gives
	// poses up to 1.9e-4 from those. So arm64 has numbers of its own, held to the same 1e-6: recorded on the PC from this case built with
	// that maths (OZZ_BUILD_SIMD_REF), from code whose ordinary build gives the numbers of 9a8c075 below.
#if defined(__aarch64__) || defined(_M_ARM64)
	constexpr Recorded before_graphs[] = {{5, -0.1564884931, 0.9876797795, -0.3129343688, 1.9753663540},
		{11, -0.3090631664, 0.9510415196, -0.6180852652, 1.9020963907}, {17, -0.4539819658, 0.8910108805, -0.9079254866, 1.7820413113},
		{23, -0.5877394080, 0.8090502620, -1.1754438877, 1.6181259155}, {29, -0.7070943117, 0.7071192265, -1.4141581059, 1.4142689705},
		{35, -0.8905819654, 0.4548227191, -1.7811443806, 0.9096838832}, {41, -0.9723739028, 0.2334286571, -1.9447376728, 0.4668992758},
		{47, -0.9833044410, 0.1819675565, -1.9666010141, 0.3639775515}, {53, -0.8369869590, 0.5472227335, -1.6739503145, 1.0944815874},
		{59, -0.5471863151, 0.8370108008, -1.0943365097, 1.6740452051}, {65, -0.2356909364, 0.9718280435, -0.4713252485, 1.9436697960},
		{71, -0.2182403952, 0.9758950472, -0.4364091754, 1.9518060684}, {77, -0.3242180943, 0.9459823370, -0.6483668089, 1.8919885159},
		{83, -0.4264954627, 0.9044896960, -0.8529245853, 1.8090107441}, {89, -0.5239133835, 0.8517715931, -1.0477643013, 1.7035815716},
		{95, -0.6152554154, 0.7883278131, -1.2304530144, 1.5767006874}, {101, -0.6993113160, 0.7148171663, -1.3985701799, 1.4296855927},
		{107, -0.7750212550, 0.6319350600, -1.5499961376, 1.2639269829}, {113, -0.4673970938, 0.8840474486, -0.9347426891, 1.7681221962},
		{119, 0.0000431549, 1.0000000000, 0.0001294665, 2.0000000000}};
#else
	constexpr Recorded before_graphs[] = {{5, -0.1564485282, 0.9876860976, -0.3128544092, 1.9753789902},
		{11, -0.3090403676, 0.9510489106, -0.6180397272, 1.9021111727}, {17, -0.4539893270, 0.8910071254, -0.9079402089, 1.7820339203},
		{23, -0.5877456069, 0.8090457916, -1.1754562855, 1.6181169748}, {29, -0.7070338130, 0.7071797848, -1.4140371084, 1.4143900871},
		{35, -0.8905709386, 0.4548441768, -1.7811222076, 0.9097267985}, {41, -0.9723525643, 0.2335178256, -1.9446949959, 0.4670776129},
		{47, -0.9832869768, 0.1820619106, -1.9665660858, 0.3641662598}, {53, -0.8369493484, 0.5472802520, -1.6738750935, 1.0945966244},
		{59, -0.5471547246, 0.8370314837, -1.0942733288, 1.6740865707}, {65, -0.2356669307, 0.9718338847, -0.4712772369, 1.9436814785},
		{71, -0.2182240188, 0.9758986831, -0.4363764524, 1.9518134594}, {77, -0.3242237270, 0.9459804296, -0.6483780146, 1.8919847012},
		{83, -0.4265003502, 0.9044873714, -0.8529343605, 1.8090059757}, {89, -0.5238617659, 0.8518033028, -1.0476610661, 1.7036449909},
		{95, -0.6152570248, 0.7883265615, -1.2304562330, 1.5766983032}, {101, -0.6992722154, 0.7148555517, -1.3984919786, 1.4297623634},
		{107, -0.7749601007, 0.6320101023, -1.5498738289, 1.2640770674}, {113, -0.4673736691, 0.8840599060, -0.9346958399, 1.7681469917},
		{119, 0.0000431600, 1.0000000000, 0.0001294817, 2.0000000000}};
#endif
	const std::size_t joints = alone.first.size() / 120;
	ENGINE_REQUIRE(joints == std::size_t{3});
	for (const auto& r : before_graphs) {
		const auto& elbow = alone.first[static_cast<std::size_t>(r.tick) * joints + 1];
		const auto& hand = alone.first[static_cast<std::size_t>(r.tick) * joints + 2];
		ENGINE_CHECK_NEAR(double(elbow[12]), r.elbow_x, 1e-6);
		ENGINE_CHECK_NEAR(double(elbow[13]), r.elbow_y, 1e-6);
		ENGINE_CHECK_NEAR(double(hand[12]), r.hand_x, 1e-6);
		ENGINE_CHECK_NEAR(double(hand[13]), r.hand_y, 1e-6);
	}
	ENGINE_CHECK_EQ(alone.second, std::size_t{1});
	AnimationSystem system;
	const AnimatorInput in[] = {animator(1, clips, "raise")};
	system.set_animators(in);
	ENGINE_REQUIRE(static_cast<bool>(system.play(1, "up", 1.0)));
	system.update(0.25);
	const auto status = system.status(1);
	ENGINE_CHECK(!status->graph);
	ENGINE_CHECK(status->state.empty());
	ENGINE_CHECK(status->params.empty());
	ENGINE_CHECK(status->layers.empty());
	ENGINE_CHECK_EQ(status->fading_from, std::string("raise"));
	ENGINE_CHECK_NEAR(status->fade, 0.25, 1e-9);
	ENGINE_CHECK((system.set_param(1, "speed", 1.0)).error().code == ErrorCode::NotFound);
	ENGINE_CHECK((system.set_state(1, "idle")).error().code == ErrorCode::NotFound);
	// hold_graph succeeds on any animator (a ragdoll holds whatever it has) and does nothing without a graph.
	ENGINE_REQUIRE(static_cast<bool>(system.hold_graph(1, true)));
	ENGINE_CHECK(system.take_issues().empty());
}

ENGINE_TEST(a_graph_exit_counts_playback_seconds_at_the_animator_speed)
{
	// `exit 1.1` from a 1 s roll: 66 ticks of 1/60 s at speed 1, twice as many at half speed, so the roll is done
	// either way when the state is left.
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
blend 0
start roll
state roll clip "Roll" loop 0
state idle clip "Idle_Loop"
transition roll idle exit 1.1
)");
	for (const double speed : {1.0, 0.5}) {
		AnimationSystem system;
		auto in = graph_animator(1, clips, graph);
		in.speed = speed;
		system.set_animators({&in, 1});
		const int ticks = static_cast<int>(std::lround(66 / speed));
		for (int i = 0; i < ticks; ++i) {
			system.update(1.0 / 60);
		}
		// Evaluated before advancing: the update after the 1.1 s have played leaves.
		ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("roll"));
		ENGINE_CHECK_NEAR(system.status(1)->time, 1.0, 1e-9);
		system.update(1.0 / 60);
		ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("idle"));
	}
}

ENGINE_TEST(a_graph_animator_ignores_its_authored_clip_and_a_bad_start_time_restarts_nothing)
{
	const auto clips = character_clips();
	const auto graph = graph_from(locomotion_graph);
	AnimationSystem system;
	auto in = graph_animator(1, clips, graph);
	in.clip = "Half";
	system.set_animators({&in, 1});
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "speed", 4.0)));
	system.update(0.1);
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("locomotion"));
	// The Inspector's clip, loop and start time are not what a graph plays: changing them restarts nothing.
	in.clip = "Up";
	in.loop = false;
	in.start_time = 0.5;
	system.set_animators({&in, 1});
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("locomotion"));
	ENGINE_CHECK_NEAR(system.param(1, "speed").value().value, 4.0, 0);

	// Without a graph a start time read as 0 (negative or not a number) is the same each call, so the clip plays on.
	for (const double start : {-1.0, std::nan("")}) {
		AnimationSystem plain;
		auto clip = animator(2, clips, "Walk_Loop");
		clip.start_time = start;
		plain.set_animators({&clip, 1});
		for (int i = 0; i < 3; ++i) {
			plain.update(0.1);
			plain.set_animators({&clip, 1});
		}
		ENGINE_CHECK_NEAR(plain.status(2)->time, 0.3, 1e-9);
		// A real change still starts it again.
		clip.start_time = 0.25;
		plain.set_animators({&clip, 1});
		ENGINE_CHECK_NEAR(plain.status(2)->time, 0.25, 1e-9);
	}
}

// ---- Drawing between ticks (Milestone 11, slice 7) ----
namespace {

// A model-space joint: turned `degrees` about +Z, scaled by `scale` along its own axes, at `at`.
JointMatrix joint_at(double degrees, std::array<double, 3> scale, std::array<double, 3> at)
{
	const double a = degrees * 3.14159265358979 / 180, c = std::cos(a), s = std::sin(a);
	return {float(c * scale[0]), float(s * scale[0]), 0, 0, float(-s * scale[1]), float(c * scale[1]), 0, 0, 0, 0, float(scale[2]), 0,
		float(at[0]), float(at[1]), float(at[2]), 1};
}

Pose pose_of(std::vector<JointMatrix> joints) { return std::make_shared<const std::vector<JointMatrix>>(std::move(joints)); }

double column_length(const JointMatrix& m, std::size_t column)
{
	const double x = double(m[4 * column]), y = double(m[4 * column + 1]), z = double(m[4 * column + 2]);
	return std::sqrt(x * x + y * y + z * z);
}

// A joint's turn about +Z in degrees, from its x axis.
double turn_of(const JointMatrix& m) { return std::atan2(double(m[1]), double(m[0])) * 180 / 3.14159265358979; }

} // namespace

ENGINE_TEST(a_pose_blend_is_exact_at_its_ends_turns_the_short_way_and_keeps_scale)
{
	// Joint 0 turns from 10 to 350 degrees (20 degrees the short way, through 0) and moves 2 m along x; joint 1 is scaled
	// twice its size in both and turns 30 degrees; joint 2 is scaled 1, 2 and 3 along its axes and turns 60 degrees.
	const auto a = pose_of({joint_at(10, {1, 1, 1}, {0, 0, 0}), joint_at(0, {2, 2, 2}, {0, 1, 0}), joint_at(0, {1, 2, 3}, {1, 0, 0})});
	const auto b = pose_of({joint_at(350, {1, 1, 1}, {2, 0, 0}), joint_at(30, {2, 2, 2}, {0, 1, 0}), joint_at(60, {1, 2, 3}, {1, 0, 0})});
	// The ends are the poses themselves, to the pointer.
	ENGINE_CHECK(blend_poses(a, b, 0) == a);
	ENGINE_CHECK(blend_poses(a, b, -1) == a);
	ENGINE_CHECK(blend_poses(a, b, 1) == b);
	ENGINE_CHECK(blend_poses(a, b, 2) == b);
	// The same pose, the same matrices, sizes that differ, or a pose missing: the newer pose.
	ENGINE_CHECK(blend_poses(a, a, 0.5) == a);
	const auto same_matrices = pose_of(*b);
	ENGINE_CHECK(blend_poses(same_matrices, b, 0.5) == b);
	const auto shorter = pose_of({joint_at(0, {1, 1, 1}, {0, 0, 0})});
	ENGINE_CHECK(blend_poses(shorter, b, 0.5) == b);
	ENGINE_CHECK(blend_poses(nullptr, b, 0.5) == b);
	ENGINE_CHECK(blend_poses(a, nullptr, 0.5) == nullptr);
	// Half way: through 0 degrees, not 180; a quarter of the way, 5 degrees and half a metre.
	const auto mid = blend_poses(a, b, 0.5);
	ENGINE_REQUIRE(mid && mid != a && mid != b && mid->size() == 3);
	ENGINE_CHECK_NEAR(turn_of((*mid)[0]), 0.0, 1e-4);
	ENGINE_CHECK_NEAR((*mid)[0][12], 1.0, 1e-6);
	const auto quarter = blend_poses(a, b, 0.25);
	ENGINE_CHECK_NEAR(turn_of((*quarter)[0]), 5.0, 1e-4);
	ENGINE_CHECK_NEAR((*quarter)[0][12], 0.5, 1e-6);
	// Scale kept along each axis while it turns.
	ENGINE_CHECK_NEAR(turn_of((*mid)[1]), 15.0, 1e-4);
	for (std::size_t k = 0; k < 3; ++k) ENGINE_CHECK_NEAR(column_length((*mid)[1], k), 2.0, 1e-5);
	ENGINE_CHECK_NEAR(turn_of((*mid)[2]), 30.0, 1e-4);
	ENGINE_CHECK_NEAR(column_length((*mid)[2], 0), 1.0, 1e-5);
	ENGINE_CHECK_NEAR(column_length((*mid)[2], 1), 2.0, 1e-5);
	ENGINE_CHECK_NEAR(column_length((*mid)[2], 2), 3.0, 1e-5);
	ENGINE_CHECK_NEAR((*mid)[2][12], 1.0, 1e-6);
	// A sheared joint (under a parent scaled unevenly) and one mirrored at one end only: no jump as t leaves 0 or nears
	// 1, and half way the matrices lerped.
	JointMatrix sheared = joint_at(0, {1, 1, 1}, {0, 0, 0});
	sheared[4] = 0.5f; // Its y axis leans along x.
	JointMatrix mirrored = joint_at(0, {1, 1, 1}, {0, 0, 0});
	for (std::size_t k = 0; k < 3; ++k) mirrored[k] = -mirrored[k];
	const auto c = pose_of({sheared, mirrored});
	const auto d = pose_of({joint_at(20, {1, 1, 1}, {1, 0, 0}), joint_at(20, {1, 1, 1}, {1, 0, 0})});
	const auto nearly_c = blend_poses(c, d, 1e-4), nearly_d = blend_poses(c, d, 1 - 1e-4), halfway = blend_poses(c, d, 0.5);
	ENGINE_REQUIRE(nearly_c && nearly_d && halfway && halfway->size() == 2);
	for (std::size_t j = 0; j < 2; ++j)
		for (std::size_t k = 0; k < 16; ++k) {
			ENGINE_CHECK_NEAR((*nearly_c)[j][k], (*c)[j][k], 1e-3);
			ENGINE_CHECK_NEAR((*nearly_d)[j][k], (*d)[j][k], 1e-3);
			ENGINE_CHECK_NEAR((*halfway)[j][k], ((*c)[j][k] + (*d)[j][k]) / 2, 1e-6);
		}
	// A blend asked for again at the same point is the same pose; another point is a new one.
	PoseBlend kept;
	const auto first = kept.at(a, b, 0.5);
	ENGINE_CHECK(kept.at(a, b, 0.5) == first);
	ENGINE_CHECK((*first) == (*mid));
	ENGINE_CHECK(kept.at(a, b, 0.75) != first);
	ENGINE_CHECK(kept.at(a, b, 1) == b);
}

ENGINE_TEST(an_animator_is_drawn_between_its_ticks_and_a_cut_where_it_lands)
{
	const auto clips = arm_clips();
	AnimationSystem system;
	AnimatorInput in[] = {animator(7, clips, "raise")};
	system.set_animators(in);
	// Just started: nothing to draw between.
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == system.pose(7));
	ENGINE_CHECK(system.drawn_pose(99, 0.5) == nullptr);
	system.update(0.25);
	system.update(0.25); // 22.5 degrees before the tick, 45 after it.
	ENGINE_CHECK_NEAR(arm_angle(system.previous_pose(7)), 22.5, 0.2);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(7)), 45.0, 0.2);
	const auto half_way = system.drawn_pose(7, 0.5);
	ENGINE_CHECK_NEAR(arm_angle(half_way), 33.75, 0.2);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == half_way); // Kept: a frame drawn at the same point makes nothing new.
	ENGINE_CHECK(system.drawn_pose(7, 0) == system.previous_pose(7));
	ENGINE_CHECK(system.drawn_pose(7, 1) == system.pose(7));
	// A cut (play with no crossfade) is drawn where it lands, in the tick that poses it.
	ENGINE_REQUIRE(static_cast<bool>(system.play(7, "up", 0)));
	system.update(0.25);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(7)), 90.0, 0.2);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == system.pose(7));
	// The tick after it blends again.
	ENGINE_REQUIRE(static_cast<bool>(system.play(7, "raise", 0.5)));
	system.update(0.25);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) != system.pose(7));
	// A cut a host's frame poses before the tick (set_animators) is drawn where it lands too, and the tick after blends.
	ENGINE_REQUIRE(static_cast<bool>(system.play(7, "up", 0)));
	system.set_animators(in);
	ENGINE_CHECK_NEAR(arm_angle(system.pose(7)), 90.0, 0.2);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == system.pose(7));
	ENGINE_REQUIRE(static_cast<bool>(system.play(7, "raise", 0.5)));
	system.update(0.25);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) != system.pose(7));
	// set_time jumps: drawn where it lands.
	ENGINE_REQUIRE(static_cast<bool>(system.set_time(7, 0.5)));
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == system.pose(7));
	system.update(0.25);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) != system.pose(7));
	// A restart too.
	system.restart();
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == system.pose(7));
	// An animator that does not play is drawn as it is.
	in[0].playing = false;
	system.set_animators(in);
	system.update(0.25);
	ENGINE_CHECK(system.drawn_pose(7, 0.5) == system.pose(7));
}

ENGINE_TEST(a_graph_state_taken_with_no_blend_is_drawn_where_it_lands)
{
	const auto clips = character_clips();
	const auto graph = graph_from(R"(ENGINE_ANIMGRAPH 1
param x float 0
start walk
state walk clip "Walk_Loop"
state up clip "Up"
state half clip "Half"
transition walk up blend 0 when x > 1
transition up half when x > 5
transition half walk when x > 5
)");
	AnimationSystem system;
	const AnimatorInput in[] = {graph_animator(1, clips, graph)};
	system.set_animators(in);
	system.update(0.1);
	system.update(0.1);
	ENGINE_CHECK(system.drawn_pose(1, 0.5) != system.pose(1)); // Walking: drawn between.
	// A transition with no blend, taken in the tick: a cut.
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "x", 2.0)));
	system.update(0.1);
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("up"));
	ENGINE_CHECK(system.drawn_pose(1, 0.5) == system.pose(1));
	// set_state with no blend is one too; with a blend it is drawn between.
	ENGINE_REQUIRE(static_cast<bool>(system.set_state(1, "half", 0.0)));
	system.update(0.1);
	ENGINE_CHECK(system.drawn_pose(1, 0.5) == system.pose(1));
	ENGINE_REQUIRE(static_cast<bool>(system.set_param(1, "x", 0.0)));
	ENGINE_REQUIRE(static_cast<bool>(system.set_state(1, "walk", 0.3)));
	system.update(0.1);
	ENGINE_CHECK_EQ(std::string(system.status(1)->state), std::string("walk"));
	ENGINE_CHECK(system.drawn_pose(1, 0.5) != system.pose(1));
	ENGINE_CHECK_NEAR(arm_angle(system.drawn_pose(1, 0.5)), (arm_angle(system.previous_pose(1)) + arm_angle(system.pose(1))) / 2, 0.5);
}
