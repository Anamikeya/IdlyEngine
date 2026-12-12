// Baking clips into a vertex animation (Milestone 9, slice 4): halves, where each clip's frames are, and that a baked
// frame is the pose the skeleton gives at that time.
#include "engine/test/test.h"

#include <engine/runtime/vertex_animation.h>

#include <cmath>

namespace {

using namespace engine;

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

// An arm: shoulder at the origin, elbow 1 m up, hand 1 m above that; one vertex at (1, 2, 0) facing +X, on the hand.
assets::MeshData arm()
{
	assets::MeshData mesh;
	mesh.skin.joints = {joint("shoulder", -1, {0, 0, 0}), joint("elbow", 0, {0, 1, 0}), joint("hand", 1, {0, 1, 0})};
	assets::SkinBinding hand;
	hand.joint = 2;
	hand.inverse_bind[13] = -2;
	mesh.skin.bindings = {hand};
	assets::MeshVertex v;
	v.position = {1, 2, 0};
	v.normal = {1, 0, 0};
	mesh.vertices = {v};
	mesh.skin.influences = {assets::VertexInfluence{}};
	return mesh;
}

// "raise": the shoulder from rest to a quarter turn about +Z over 1 s.
std::shared_ptr<const animation::ClipSet> raise_clips(const assets::MeshSkin &skin)
{
	assets::AnimationClip clip;
	clip.name = "raise";
	clip.duration = 1;
	clip.tracks.resize(skin.joints.size());
	clip.tracks[0].rotation = {{0, about_z(0)}, {1, about_z(quarter_turn)}};
	auto rig = animation::Rig::build(skin);
	ENGINE_REQUIRE(static_cast<bool>(rig));
	const std::vector<assets::AnimationClip> list{clip};
	auto set = animation::ClipSet::build(rig.value(), skin, list);
	ENGINE_REQUIRE(static_cast<bool>(set));
	return set.value();
}

std::array<float, 3> position_at(const renderer::VertexAnimation &vat, std::uint32_t frame, std::uint32_t vertex)
{
	const std::size_t at = (std::size_t(frame) * vat.rows_per_frame * vat.width + vertex) * 4;
	return {runtime::from_half(vat.positions[at]), runtime::from_half(vat.positions[at + 1]), runtime::from_half(vat.positions[at + 2])};
}

std::array<float, 3> normal_at(const renderer::VertexAnimation &vat, std::uint32_t frame, std::uint32_t vertex)
{
	const std::size_t at = (std::size_t(frame) * vat.rows_per_frame * vat.width + vertex) * 4;
	return {vat.normals[at] / 255.0f * 2 - 1, vat.normals[at + 1] / 255.0f * 2 - 1, vat.normals[at + 2] / 255.0f * 2 - 1};
}

void check_point(const std::array<float, 3> &p, float x, float y, float z, double tolerance)
{
	ENGINE_CHECK_NEAR(p[0], x, tolerance);
	ENGINE_CHECK_NEAR(p[1], y, tolerance);
	ENGINE_CHECK_NEAR(p[2], z, tolerance);
}

} // namespace

ENGINE_TEST(halves_round_trip_what_they_can_hold)
{
	ENGINE_CHECK_EQ(int(runtime::to_half(1.0f)), 0x3c00);
	ENGINE_CHECK_EQ(int(runtime::to_half(-2.0f)), 0xc000);
	ENGINE_CHECK_EQ(int(runtime::to_half(0.0f)), 0);
	ENGINE_CHECK_EQ(int(runtime::to_half(65504.0f)), 0x7bff);
	ENGINE_CHECK_EQ(int(runtime::to_half(1e6f)), 0x7c00); // Too big: infinity.
	for (const float v : {0.1f, -3.75f, 12.34f, 0.0003f, 1000.5f}) {
		ENGINE_CHECK_NEAR(runtime::from_half(runtime::to_half(v)), v, double(std::abs(v)) / 1024.0);
	}
	ENGINE_CHECK_NEAR(runtime::from_half(runtime::to_half(3e-6f)), 3e-6, 1e-7); // A subnormal half.
}

ENGINE_TEST(a_baked_clip_names_the_frames_a_time_is_between)
{
	runtime::BakedClip walk;
	walk.first = 10;
	walk.count = 20;
	walk.fps = 20;
	walk.duration = 1;
	float a = 0, b = 0, blend = 0;
	walk.frames_at(0.125, a, b, blend);
	ENGINE_CHECK_EQ(a, 12.0f);
	ENGINE_CHECK_EQ(b, 13.0f);
	ENGINE_CHECK_NEAR(blend, 0.5, 1e-5);
	walk.frames_at(1.98, a, b, blend); // Looping: the last frame blends into the first.
	ENGINE_CHECK_EQ(a, 29.0f);
	ENGINE_CHECK_EQ(b, 10.0f);
	walk.frames_at(-0.05, a, b, blend); // Before the start wraps too.
	ENGINE_CHECK_EQ(a, 29.0f);

	runtime::BakedClip die = walk;
	die.loop = false;
	die.count = 21;
	die.frames_at(5.0, a, b, blend); // Past its end: held on the last frame.
	ENGINE_CHECK_EQ(a, 30.0f);
	ENGINE_CHECK_EQ(b, 30.0f);

	runtime::BakedClip rest;
	rest.first = 3;
	rest.count = 1;
	rest.frames_at(0.7, a, b, blend);
	ENGINE_CHECK_EQ(a, 3.0f);
	ENGINE_CHECK_EQ(b, 3.0f);
	ENGINE_CHECK_EQ(blend, 0.0f);
}

ENGINE_TEST(a_baked_frame_is_the_skeletons_pose_at_that_time)
{
	const auto mesh = arm();
	const auto clips = raise_clips(mesh.skin);
	auto baked = runtime::bake_vertex_animation(mesh, clips, {{"", true}, {"raise", false}, {"missing", true}}, 77);
	ENGINE_REQUIRE(static_cast<bool>(baked));
	const auto &vat = *baked.value().animation;
	const auto &parts = baked.value().clips;
	ENGINE_CHECK_EQ(vat.id, std::uint64_t(77));
	ENGINE_CHECK_EQ(vat.vertex_count, 1u);
	ENGINE_CHECK_EQ(vat.width, 1u);
	ENGINE_CHECK_EQ(vat.rows_per_frame, 1u);
	ENGINE_REQUIRE(parts.size() == 3);
	// The rest pose: one frame. raise, not looping: 0 s to 1 s at 20 a second, both ends. A clip the set lacks: one.
	ENGINE_CHECK_EQ(parts[0].first, 0u);
	ENGINE_CHECK_EQ(parts[0].count, 1u);
	ENGINE_CHECK_EQ(parts[1].first, 1u);
	ENGINE_CHECK_EQ(parts[1].count, 21u);
	ENGINE_CHECK(!parts[1].loop);
	ENGINE_CHECK_EQ(parts[2].first, 22u);
	ENGINE_CHECK_EQ(parts[2].count, 1u);
	ENGINE_CHECK_EQ(vat.frames, 23u);
	ENGINE_CHECK_EQ(vat.positions.size(), std::size_t(23 * 4));
	ENGINE_CHECK_EQ(vat.normals.size(), vat.positions.size());

	const double tolerance = 4e-3; // Halves near 2 m, and ozz's 16-bit rotations.
	check_point(position_at(vat, 0, 0), 1, 2, 0, tolerance);
	check_point(position_at(vat, 1, 0), 1, 2, 0, tolerance);
	// Halfway, the shoulder is an eighth turn round: (1, 2) turned 45 degrees.
	const float h = std::sqrt(0.5f);
	check_point(position_at(vat, 11, 0), h * (1 - 2), h * (1 + 2), 0, tolerance);
	// At the end a quarter turn: (1, 2, 0) to (-2, 1, 0), and the normal from +X to +Y.
	check_point(position_at(vat, 21, 0), -2, 1, 0, tolerance);
	check_point(normal_at(vat, 21, 0), 0, 1, 0, 0.01);
	check_point(normal_at(vat, 0, 0), 1, 0, 0, 0.01);
	check_point(position_at(vat, 22, 0), 1, 2, 0, tolerance);
}

ENGINE_TEST(only_a_skinned_model_with_clips_bakes)
{
	assets::MeshData plain;
	plain.vertices.resize(3);
	ENGINE_CHECK(!runtime::bake_vertex_animation(plain, nullptr, {{"", true}}, 1));
	const auto mesh = arm();
	ENGINE_CHECK(!runtime::bake_vertex_animation(mesh, nullptr, {{"", true}}, 1));
	// Too many rows: 1 row a frame, 20 frames a second, a 4 s clip is 80; ask for more than 8192 in all.
	const auto clips = raise_clips(mesh.skin);
	std::vector<runtime::ClipToBake> many(400, {"raise", false});
	ENGINE_CHECK(!runtime::bake_vertex_animation(mesh, clips, many, 1));
}
