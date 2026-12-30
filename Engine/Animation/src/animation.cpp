#include "engine/animation/animation.h"
#include "engine/animation/character_rig.h"

#include "joint_math.h"

#include <engine/assets/importers.h>

#include <ozz/animation/offline/additive_animation_builder.h>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/ik_two_bone_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/containers/vector.h>
#include <ozz/base/maths/quaternion.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/simd_quaternion.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/maths/transform.h>
#include <ozz/base/maths/vec_float.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace engine::animation {
namespace {

namespace offline = ozz::animation::offline;

constexpr double max_step = 10;
// ozz blends rotation keys with nlerp, which lags glTF's slerp between keys far apart (0.9 degrees a quarter of the
// way through a quarter turn). Keys are added so no segment turns more than this, where nlerp is within 0.001 degrees.
constexpr double max_segment_turn = 0.2;
constexpr std::size_t max_crossed = 64;
constexpr std::size_t max_queued_issues = 256;
// A graph animator blends at most this many states at once (plan 2.2); pushing another drops the lightest older one.
constexpr std::size_t max_fading_states = 3;
// Exit times are sums of fixed steps: 66 steps of 1/60 s fall a hair short of 1.1 s.
constexpr double exit_tolerance = 1e-9;
// Clips one action slot keeps while they fade into each other; another drops the one that shows least.
constexpr std::size_t max_action_clips = 4;
// Where the palm ends depends on the turn of the hand, and that on where the wrist goes: solved again until both agree.
constexpr int reach_rounds = 6;

bool finite(std::span<const float> values)
{
	return std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); });
}

ozz::math::Transform transform_of(const assets::Joint& joint)
{
	ozz::math::Transform t;
	t.translation = ozz::math::Float3(joint.translation[0], joint.translation[1], joint.translation[2]);
	t.rotation = ozz::math::Normalize(
		ozz::math::Quaternion(joint.rotation[0], joint.rotation[1], joint.rotation[2], joint.rotation[3]));
	t.scale = ozz::math::Float3(joint.scale[0], joint.scale[1], joint.scale[2]);
	return t;
}

JointMatrix joint_matrix(const ozz::math::Float4x4& m)
{
	JointMatrix out{};
	for (int c = 0; c < 4; ++c) {
		ozz::math::StorePtrU(m.cols[c], out.data() + 4 * c);
	}
	return out;
}

Matrix multiply(const Matrix& a, const JointMatrix& b)
{
	Matrix out{};
	for (int c = 0; c < 4; ++c) {
		for (int r = 0; r < 4; ++r) {
			double sum = 0;
			for (int k = 0; k < 4; ++k) {
				sum += a[static_cast<std::size_t>(k * 4 + r)] * static_cast<double>(b[static_cast<std::size_t>(c * 4 + k)]);
			}
			out[static_cast<std::size_t>(c * 4 + r)] = sum;
		}
	}
	return out;
}

// Inverse of an affine matrix; nullopt when it is singular.
std::optional<Matrix> inverse_affine(const Matrix& m)
{
	const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
	const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
	if (!std::isfinite(det) || std::abs(det) < 1e-12) {
		return std::nullopt;
	}
	const double inv[9] = {(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det,
		(f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
		(d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
	Matrix out = identity;
	// inv is row-major: inv[r * 3 + col].
	for (int r = 0; r < 3; ++r) {
		for (int col = 0; col < 3; ++col) {
			out[static_cast<std::size_t>(col * 4 + r)] = inv[r * 3 + col];
		}
	}
	for (int r = 0; r < 3; ++r) {
		out[static_cast<std::size_t>(12 + r)] = -(out[static_cast<std::size_t>(r)] * m[12] +
			out[static_cast<std::size_t>(4 + r)] * m[13] + out[static_cast<std::size_t>(8 + r)] * m[14]);
	}
	return out;
}

Point transform(const Matrix& m, const Point& p, double w)
{
	return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12] * w, m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13] * w,
		m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14] * w};
}

using Quat = std::array<double, 4>;

Quat slerp(Quat a, Quat b, double t)
{
	double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	if (dot < 0) {
		dot = -dot;
		for (auto& v : b) {
			v = -v;
		}
	}
	double wa = 1 - t, wb = t;
	if (dot < 0.9999) {
		const double angle = std::acos(std::min(dot, 1.0));
		wa = std::sin((1 - t) * angle) / std::sin(angle);
		wb = std::sin(t * angle) / std::sin(angle);
	}
	Quat out{};
	double length = 0;
	for (std::size_t i = 0; i < 4; ++i) {
		out[i] = wa * a[i] + wb * b[i];
		length += out[i] * out[i];
	}
	length = std::sqrt(length);
	for (auto& v : out) {
		v /= length;
	}
	return out;
}

// Rotation keys as ozz takes them, with keys added between ones far apart so nlerp follows slerp.
void add_rotations(const std::vector<assets::RotationKey>& keys, ozz::vector<offline::RawAnimation::RotationKey>& out)
{
	const auto quat = [](const assets::RotationKey& k) { return Quat{double(k.value[0]), double(k.value[1]), double(k.value[2]), double(k.value[3])}; };
	const auto push = [&](float time, const Quat& q) {
		out.push_back({time, ozz::math::Normalize(ozz::math::Quaternion(static_cast<float>(q[0]), static_cast<float>(q[1]),
			static_cast<float>(q[2]), static_cast<float>(q[3])))});
	};
	for (std::size_t k = 0; k < keys.size(); ++k) {
		if (k > 0) {
			const Quat a = quat(keys[k - 1]), b = quat(keys[k]);
			const double dot = std::abs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]) /
				std::sqrt((a[0] * a[0] + a[1] * a[1] + a[2] * a[2] + a[3] * a[3]) * (b[0] * b[0] + b[1] * b[1] + b[2] * b[2] + b[3] * b[3]));
			const double turn = 2 * std::acos(std::min(dot, 1.0));
			const double t0 = double(keys[k - 1].time), t1 = double(keys[k].time);
			const int parts = static_cast<int>(std::ceil(turn / max_segment_turn));
			// A held STEP key (1 ms apart) jumps; keys closer than float time can tell apart are not split either.
			if (parts > 1 && (t1 - t0) / parts > 1e-4 * std::max(1.0, t1)) {
				for (int p = 1; p < parts; ++p) {
					const double f = static_cast<double>(p) / parts;
					push(static_cast<float>(t0 + (t1 - t0) * f), slerp(a, b, f));
				}
			}
		}
		push(keys[k].time, quat(keys[k]));
	}
}

// Multiplies one joint's local rotation, inside its SoA lane, by a correction.
void correct_rotation(ozz::span<ozz::math::SoaTransform> locals, int joint, const ozz::math::SimdQuaternion& correction)
{
	auto& soa = locals[static_cast<std::size_t>(joint / 4)];
	const int lane = joint % 4;
	float x[4], y[4], z[4], w[4], c[4];
	ozz::math::StorePtrU(soa.rotation.x, x);
	ozz::math::StorePtrU(soa.rotation.y, y);
	ozz::math::StorePtrU(soa.rotation.z, z);
	ozz::math::StorePtrU(soa.rotation.w, w);
	ozz::math::StorePtrU(correction.xyzw, c);
	const auto turned = ozz::math::Normalize(
		ozz::math::Quaternion(x[lane], y[lane], z[lane], w[lane]) * ozz::math::Quaternion(c[0], c[1], c[2], c[3]));
	x[lane] = turned.x;
	y[lane] = turned.y;
	z[lane] = turned.z;
	w[lane] = turned.w;
	soa.rotation.x = ozz::math::simd_float4::LoadPtrU(x);
	soa.rotation.y = ozz::math::simd_float4::LoadPtrU(y);
	soa.rotation.z = ozz::math::simd_float4::LoadPtrU(z);
	soa.rotation.w = ozz::math::simd_float4::LoadPtrU(w);
}

// One joint's local rotation in its SoA lane, read and written.
detail::Quaternion local_rotation(ozz::span<const ozz::math::SoaTransform> locals, int joint)
{
	const auto& q = locals[static_cast<std::size_t>(joint / 4)].rotation;
	const ozz::math::SimdFloat4 lanes[4] = {q.x, q.y, q.z, q.w};
	detail::Quaternion out{};
	for (std::size_t k = 0; k < 4; ++k) {
		float v[4];
		ozz::math::StorePtrU(lanes[k], v);
		out[k] = double(v[joint % 4]);
	}
	return out;
}

void set_local_rotation(ozz::span<ozz::math::SoaTransform> locals, int joint, const detail::Quaternion& rotation)
{
	auto& q = locals[static_cast<std::size_t>(joint / 4)].rotation;
	ozz::math::SimdFloat4* const lanes[4] = {&q.x, &q.y, &q.z, &q.w};
	for (std::size_t k = 0; k < 4; ++k) {
		float v[4];
		ozz::math::StorePtrU(*lanes[k], v);
		v[joint % 4] = static_cast<float>(rotation[k]);
		*lanes[k] = ozz::math::simd_float4::LoadPtrU(v);
	}
}

double wrap(double time, double duration, bool loop)
{
	if (!(duration > 0)) {
		return 0;
	}
	if (!loop) {
		return std::clamp(time, 0.0, duration);
	}
	double t = std::fmod(time, duration);
	if (t < 0) {
		t += duration;
	}
	return t >= duration ? 0 : t;
}

} // namespace

// ---- Rig ----

struct Rig::Impl {
	ozz::unique_ptr<ozz::animation::Skeleton> skeleton;
	std::vector<assets::Joint> joints; // Ours, in our order.
	std::vector<int> ozz_of;           // Our joint -> ozz joint.
	std::vector<int> ours_of;          // ozz joint -> our joint.
	std::map<std::string, std::size_t, std::less<>> by_name;
	Pose rest;
};

Rig::Rig(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Rig::~Rig() = default;

Result<std::shared_ptr<const Rig>> Rig::build(const assets::MeshSkin& skin)
{
	const auto& joints = skin.joints;
	if (joints.empty()) {
		return fail(ErrorCode::InvalidArgument, "the model has no skeleton");
	}
	if (joints.size() > assets::max_skeleton_joints) {
		return fail(ErrorCode::InvalidArgument, "the skeleton has more than " + std::to_string(assets::max_skeleton_joints) + " joints");
	}
	auto impl = std::make_unique<Impl>();
	std::vector<std::vector<std::size_t>> children(joints.size());
	std::vector<std::size_t> roots;
	for (std::size_t i = 0; i < joints.size(); ++i) {
		const auto& joint = joints[i];
		if (joint.parent < -1 || joint.parent >= static_cast<int>(i)) {
			return fail(ErrorCode::InvalidArgument, "joint '" + joint.name + "' has a parent that does not come before it");
		}
		if (!impl->by_name.emplace(joint.name, i).second) {
			return fail(ErrorCode::InvalidArgument, "two joints are called '" + joint.name + "'");
		}
		const auto& q = joint.rotation;
		const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
		if (!finite(joint.translation) || !finite(joint.rotation) || !finite(joint.scale) || !(length > 1e-6f)) {
			return fail(ErrorCode::InvalidArgument, "joint '" + joint.name + "' has a rest transform that is not finite");
		}
		(joint.parent < 0 ? roots : children[static_cast<std::size_t>(joint.parent)]).push_back(i);
	}
	offline::RawSkeleton raw;
	const auto fill = [&](auto& self, offline::RawSkeleton::Joint& out, std::size_t index) -> void {
		out.name = joints[index].name.c_str();
		out.transform = transform_of(joints[index]);
		out.children.resize(children[index].size());
		for (std::size_t c = 0; c < children[index].size(); ++c) {
			self(self, out.children[c], children[index][c]);
		}
	};
	raw.roots.resize(roots.size());
	for (std::size_t r = 0; r < roots.size(); ++r) {
		fill(fill, raw.roots[r], roots[r]);
	}
	if (!raw.Validate()) {
		return fail(ErrorCode::InvalidArgument, "the skeleton cannot be built");
	}
	impl->skeleton = offline::SkeletonBuilder()(raw);
	if (!impl->skeleton || impl->skeleton->num_joints() != static_cast<int>(joints.size())) {
		return fail(ErrorCode::InvalidArgument, "the skeleton cannot be built");
	}
	impl->joints = joints;
	impl->ozz_of.assign(joints.size(), -1);
	impl->ours_of.assign(joints.size(), -1);
	const auto names = impl->skeleton->joint_names();
	for (std::size_t o = 0; o < names.size(); ++o) {
		const std::size_t ours = impl->by_name.at(std::string(names[o]));
		impl->ozz_of[ours] = static_cast<int>(o);
		impl->ours_of[o] = static_cast<int>(ours);
	}
	ozz::vector<ozz::math::Float4x4> models(joints.size());
	ozz::animation::LocalToModelJob job;
	job.skeleton = impl->skeleton.get();
	job.input = impl->skeleton->joint_rest_poses();
	job.output = ozz::make_span(models);
	if (!job.Run()) {
		return fail(ErrorCode::InvalidArgument, "the skeleton's rest pose cannot be computed");
	}
	auto rest = std::make_shared<std::vector<JointMatrix>>(joints.size());
	for (std::size_t i = 0; i < joints.size(); ++i) {
		(*rest)[i] = joint_matrix(models[static_cast<std::size_t>(impl->ozz_of[i])]);
	}
	impl->rest = std::move(rest);
	return std::shared_ptr<const Rig>(new Rig(std::move(impl)));
}

std::size_t Rig::joint_count() const noexcept { return impl_->joints.size(); }
const std::string& Rig::joint_name(std::size_t joint) const { return impl_->joints.at(joint).name; }
int Rig::joint_parent(std::size_t joint) const { return impl_->joints.at(joint).parent; }
std::optional<std::size_t> Rig::find_joint(std::string_view name) const
{
	const auto found = impl_->by_name.find(name);
	return found == impl_->by_name.end() ? std::nullopt : std::optional<std::size_t>(found->second);
}
const Pose& Rig::rest_pose() const noexcept { return impl_->rest; }

// ---- ClipSet ----

struct ClipSet::Impl {
	struct Clip {
		std::string name;
		double duration = 0;
		// `additive`: what the clip adds to a pose, for the clips build() was asked to make it for; else null.
		ozz::unique_ptr<ozz::animation::Animation> animation, additive;
	};
	std::shared_ptr<const Rig> rig;
	std::vector<Clip> clips;
	std::map<std::string, std::size_t, std::less<>> by_name;
	std::size_t matched = 0;
};

ClipSet::ClipSet(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
ClipSet::~ClipSet() = default;

Result<std::shared_ptr<const ClipSet>> ClipSet::build(std::shared_ptr<const Rig> rig, const assets::MeshSkin& source,
	std::span<const assets::AnimationClip> clips, const std::function<bool(std::string_view)>& layered)
{
	if (!rig) {
		return fail(ErrorCode::InvalidArgument, "clips need a skeleton to play on");
	}
	const auto& r = rig->impl();
	const std::size_t count = r.joints.size();
	std::map<std::string_view, std::size_t> source_index;
	for (std::size_t j = 0; j < source.joints.size(); ++j) {
		source_index.emplace(source.joints[j].name, j);
	}
	// For each ozz joint, the source joint of the same name, or -1.
	std::vector<int> source_of(count, -1);
	auto impl = std::make_unique<Impl>();
	for (std::size_t o = 0; o < count; ++o) {
		const auto found = source_index.find(r.joints[static_cast<std::size_t>(r.ours_of[o])].name);
		if (found != source_index.end()) {
			source_of[o] = static_cast<int>(found->second);
			++impl->matched;
		}
	}
	if (impl->matched == 0) {
		return fail(ErrorCode::InvalidArgument, "no joint of the clips' model has the name of a joint of this skeleton");
	}
	impl->rig = rig;
	for (const auto& clip : clips) {
		if (clip.keys_released) {
			return fail(ErrorCode::InvalidState, "the keys of clip '" + clip.name + "' are no longer in memory");
		}
		if (!std::isfinite(clip.duration) || clip.duration < 0) {
			return fail(ErrorCode::InvalidArgument, "clip '" + clip.name + "' has no valid duration");
		}
		offline::RawAnimation raw;
		raw.name = clip.name.c_str();
		// ozz needs a duration above zero; a single pose has all its keys at 0.
		raw.duration = std::max(clip.duration, 1e-3f);
		raw.tracks.resize(count);
		for (std::size_t o = 0; o < count; ++o) {
			auto& track = raw.tracks[o];
			const auto rest = transform_of(r.joints[static_cast<std::size_t>(r.ours_of[o])]);
			const int s = source_of[o];
			const assets::JointTrack* keys =
				s >= 0 && static_cast<std::size_t>(s) < clip.tracks.size() ? &clip.tracks[static_cast<std::size_t>(s)] : nullptr;
			// An empty ozz track means identity, not rest, so a channel without keys gets one key holding the rest value.
			if (keys && !keys->translation.empty()) {
				for (const auto& k : keys->translation) {
					track.translations.push_back({k.time, ozz::math::Float3(k.value[0], k.value[1], k.value[2])});
				}
			} else {
				track.translations.push_back({0.0f, rest.translation});
			}
			if (keys && !keys->rotation.empty()) {
				add_rotations(keys->rotation, track.rotations);
			} else {
				track.rotations.push_back({0.0f, rest.rotation});
			}
			if (keys && !keys->scale.empty()) {
				for (const auto& k : keys->scale) {
					track.scales.push_back({k.time, ozz::math::Float3(k.value[0], k.value[1], k.value[2])});
				}
			} else {
				track.scales.push_back({0.0f, rest.scale});
			}
		}
		if (!raw.Validate()) {
			return fail(ErrorCode::InvalidArgument, "clip '" + clip.name + "' has keys out of order or outside its duration");
		}
		Impl::Clip built;
		built.name = clip.name;
		built.duration = double(clip.duration);
		built.animation = offline::AnimationBuilder()(raw);
		bool made = built.animation != nullptr;
		if (made && (!layered || layered(clip.name))) {
			offline::RawAnimation delta;
			made = offline::AdditiveAnimationBuilder()(raw, &delta) && (built.additive = offline::AnimationBuilder()(delta));
		}
		if (!made) {
			return fail(ErrorCode::InvalidArgument, "clip '" + clip.name + "' cannot be built");
		}
		if (!impl->by_name.emplace(clip.name, impl->clips.size()).second) {
			return fail(ErrorCode::InvalidArgument, "two clips are called '" + clip.name + "'");
		}
		impl->clips.push_back(std::move(built));
	}
	return std::shared_ptr<const ClipSet>(new ClipSet(std::move(impl)));
}

std::size_t ClipSet::size() const noexcept { return impl_->clips.size(); }
std::size_t ClipSet::byte_size() const noexcept
{
	std::size_t bytes = 0;
	for (const auto& clip : impl_->clips) {
		bytes += clip.animation->size() + (clip.additive ? clip.additive->size() : 0);
	}
	return bytes;
}
const std::string& ClipSet::name(std::size_t clip) const { return impl_->clips.at(clip).name; }
double ClipSet::duration(std::size_t clip) const { return impl_->clips.at(clip).duration; }
std::optional<std::size_t> ClipSet::find(std::string_view name) const
{
	const auto found = impl_->by_name.find(name);
	return found == impl_->by_name.end() ? std::nullopt : std::optional<std::size_t>(found->second);
}
std::size_t ClipSet::matched_joints() const noexcept { return impl_->matched; }
const std::shared_ptr<const Rig>& ClipSet::rig() const noexcept { return impl_->rig; }

// ---- Events ----

std::vector<std::size_t> crossed_events(std::span<const double> times, double from, double delta, double duration, bool loop,
	bool inclusive)
{
	std::vector<std::size_t> out;
	const auto take = [&](std::size_t i) {
		if (out.size() < max_crossed) {
			out.push_back(i);
		}
	};
	if (!(duration > 0) || !std::isfinite(from) || !std::isfinite(delta)) {
		// A single pose: what is at its start fires when it starts.
		if (inclusive) {
			for (std::size_t i = 0; i < times.size(); ++i) {
				if (times[i] <= 0) {
					take(i);
				}
			}
		}
		return out;
	}
	const auto after = [&](double u) { return inclusive ? u >= from : u > from; };
	const auto before = [&](double u) { return inclusive ? u <= from : u < from; };
	if (!loop) {
		const double to = std::clamp(from + delta, 0.0, duration);
		if (delta >= 0) {
			for (std::size_t i = 0; i < times.size(); ++i) {
				if (after(times[i]) && times[i] <= to) {
					take(i);
				}
			}
		} else {
			for (std::size_t i = times.size(); i-- > 0;) {
				if (before(times[i]) && times[i] >= to) {
					take(i);
				}
			}
		}
		return out;
	}
	const double to = from + delta;
	if (delta >= 0) {
		for (double lap = 0; lap <= to && out.size() < max_crossed; lap += duration) {
			for (std::size_t i = 0; i < times.size(); ++i) {
				const double u = times[i] + lap;
				if (after(u) && u <= to) {
					take(i);
				}
			}
		}
	} else {
		for (double lap = 0; lap + duration >= to && out.size() < max_crossed; lap -= duration) {
			for (std::size_t i = times.size(); i-- > 0;) {
				const double u = times[i] + lap;
				if (before(u) && u >= to) {
					take(i);
				}
			}
		}
	}
	return out;
}

// ---- AnimationSystem ----

namespace {

struct Layer {
	int clip = -1;
	double time = 0;
	bool loop = true;
	bool fresh = false; // Started and not advanced yet: an event at its start time still fires.
};

struct Layered {
	int clip = -1;
	double time = 0, weight = 1, blend = 0.1;
	bool fresh = false;
};

struct Chain {
	TwoBoneIK spec;
	int start = 0, middle = 0, end = 0; // ozz joints.
};

struct Buffers {
	ozz::vector<ozz::math::SoaTransform> current, previous, layered, blended;
	// The first pose of the layered clip, which its motion is counted from, and which clip that is.
	ozz::vector<ozz::math::SoaTransform> layered_start;
	int layered_start_of = -1;
	ozz::vector<ozz::math::Float4x4> models;
	ozz::animation::SamplingJob::Context current_context, previous_context, layered_context;
	explicit Buffers(const ozz::animation::Skeleton& skeleton)
		: current(static_cast<std::size_t>(skeleton.num_soa_joints())), previous(current.size()), layered(current.size()), blended(current.size()),
		  layered_start(current.size()), models(static_cast<std::size_t>(skeleton.num_joints())),
		  current_context(skeleton.num_joints()), previous_context(skeleton.num_joints()), layered_context(skeleton.num_joints())
	{
	}
};

// ---- Animation graphs at run time (Milestone 11, plan 2.2) ----

struct Slot {
	ozz::vector<ozz::math::SoaTransform> locals;
	ozz::animation::SamplingJob::Context context;
	explicit Slot(const ozz::animation::Skeleton& skeleton)
		: locals(static_cast<std::size_t>(skeleton.num_soa_joints())), context(skeleton.num_joints())
	{
	}
};

struct GraphPoint {
	int clip = -1; // In the clip set; -1 when the model has no clip of that name.
	double value = 0, speed = 1;
};

// A graph state bound to a clip set. A clip state is one point.
struct GraphState {
	std::string name;
	bool blend = false, loop = true, sync = false;
	bool resting = false; // A clip is missing: the state holds the rest pose.
	int param = -1;       // Blend spaces: the float parameter.
	std::vector<GraphPoint> points;
};

struct GraphCondition {
	int param = 0;
	assets::AnimCompare compare = assets::AnimCompare::Set;
	double value = 0;
};

struct GraphTransition {
	int to = 0;
	double blend = 0;
	assets::AnimExit exit = assets::AnimExit::None;
	double exit_value = 0;
	std::vector<GraphCondition> conditions;
};

// A state on the fade stack.
struct GraphEntry {
	int state = -1;         // -1: a clip `play` started.
	int clip = -1;          // That clip, and whether it loops.
	bool loop = true;
	double elapsed = 0;     // Seconds as the target or fading.
	double phase = 0;       // Synced blend spaces: the shared normalized phase.
	double base = 1;        // Its share of what the target does not take, fixed when a newer state was pushed.
	std::vector<double> times; // Per point, in its clip.
	bool fresh = true;      // Not advanced yet: an event at its start still fires.
};

struct Graph {
	std::vector<assets::AnimGraphParam> params;
	std::vector<double> values; // Per parameter; bools and triggers 0 or 1.
	std::vector<GraphState> states;
	std::vector<GraphTransition> any;
	std::vector<std::vector<GraphTransition>> own; // Per state, in file order.
	int start = 0;
	std::vector<GraphEntry> stack; // Oldest first; the last is the target.
	double fade = 0, fade_elapsed = 0; // The target's weight ramp while fade > 0.
	bool cut = false; // A state pushed with no blend since the last pose: drawn where it lands (render interpolation).
};

int find_index(const auto& items, std::string_view name)
{
	for (std::size_t i = 0; i < items.size(); ++i) {
		if (items[i].name == name) {
			return static_cast<int>(i);
		}
	}
	return -1;
}

// The graph checked and its clip names looked up in `clips`. Null when the graph is not valid.
std::unique_ptr<Graph> bind_graph(const assets::AnimGraphData& data, const ClipSet& clips, std::vector<std::string>& issues)
{
	if (const auto valid = assets::validate_animgraph(data); !valid) {
		issues.push_back("its animation graph cannot be used: " + valid.error().message);
		return nullptr;
	}
	auto g = std::make_unique<Graph>();
	g->params = data.params;
	for (const auto& p : data.params) {
		g->values.push_back(p.type == assets::AnimParamType::Trigger ? 0.0 : p.initial);
	}
	const auto clip_of = [&](const assets::AnimGraphState& state, const std::string& name, GraphState& out) {
		const auto found = clips.find(name);
		if (!found) {
			issues.push_back("state '" + state.name + "': clip '" + name + "' is not in the model, so the state holds the rest pose");
			out.resting = true;
			return -1;
		}
		return static_cast<int>(*found);
	};
	for (const auto& state : data.states) {
		GraphState out;
		out.name = state.name;
		out.loop = state.loop;
		if (state.kind == assets::AnimStateKind::Blend1D) {
			out.blend = true;
			out.sync = state.sync;
			out.param = find_index(data.params, state.param);
			for (const auto& point : state.points) {
				out.points.push_back({clip_of(state, point.clip, out), point.value, point.speed});
			}
		} else {
			out.points.push_back({clip_of(state, state.clip, out), 0.0, state.speed});
		}
		g->states.push_back(std::move(out));
	}
	g->own.resize(g->states.size());
	for (const auto& t : data.transitions) {
		GraphTransition out;
		out.to = find_index(data.states, t.to);
		out.blend = t.blend.value_or(data.blend);
		out.exit = t.exit;
		out.exit_value = t.exit_value;
		for (const auto& c : t.conditions) {
			out.conditions.push_back({find_index(data.params, c.param), c.compare, c.value});
		}
		if (t.from_any()) {
			g->any.push_back(std::move(out));
		} else {
			g->own[static_cast<std::size_t>(find_index(data.states, t.from))].push_back(std::move(out));
		}
	}
	g->start = std::max(find_index(data.states, data.start), 0);
	return g;
}

std::size_t point_count(const Graph& g, const GraphEntry& e)
{
	return e.state < 0 ? 1 : g.states[static_cast<std::size_t>(e.state)].points.size();
}

int point_clip(const Graph& g, const GraphEntry& e, std::size_t point)
{
	if (e.state < 0) {
		return e.clip;
	}
	const auto& state = g.states[static_cast<std::size_t>(e.state)];
	return state.resting ? -1 : state.points[point].clip;
}

double point_speed(const Graph& g, const GraphEntry& e, std::size_t point)
{
	return e.state < 0 ? 1.0 : g.states[static_cast<std::size_t>(e.state)].points[point].speed;
}

bool entry_loop(const Graph& g, const GraphEntry& e)
{
	return e.state < 0 ? e.loop : g.states[static_cast<std::size_t>(e.state)].loop;
}

bool entry_sync(const Graph& g, const GraphEntry& e)
{
	return e.state >= 0 && g.states[static_cast<std::size_t>(e.state)].blend && g.states[static_cast<std::size_t>(e.state)].sync;
}

// Each point's share of its state: piecewise linear between the two neighbours of the parameter, clamped at the ends.
std::vector<double> point_weights(const Graph& g, const GraphEntry& e)
{
	const std::size_t n = point_count(g, e);
	std::vector<double> w(n, 0.0);
	if (n == 1) {
		w[0] = 1;
		return w;
	}
	const auto& state = g.states[static_cast<std::size_t>(e.state)];
	const auto& p = state.points;
	const double x = g.values[static_cast<std::size_t>(state.param)];
	if (!(x > p.front().value)) {
		w.front() = 1;
	} else if (x >= p.back().value) {
		w.back() = 1;
	} else {
		for (std::size_t i = 0; i + 1 < n; ++i) {
			if (x < p[i + 1].value) {
				const double t = (x - p[i].value) / (p[i + 1].value - p[i].value);
				w[i] = 1 - t;
				w[i + 1] = t;
				break;
			}
		}
	}
	return w;
}

// The heaviest point; the first of equals.
std::size_t heaviest(const std::vector<double>& weights)
{
	std::size_t h = 0;
	for (std::size_t i = 1; i < weights.size(); ++i) {
		if (weights[i] > weights[h]) {
			h = i;
		}
	}
	return h;
}

// Each state's weight on the stack: the target its ramp, the older ones their shares of the rest. They sum to 1.
std::vector<double> entry_weights(const Graph& g)
{
	std::vector<double> w(g.stack.size(), 0.0);
	if (w.empty()) {
		return w;
	}
	const double target = g.fade > 0 ? std::clamp(g.fade_elapsed / g.fade, 0.0, 1.0) : 1.0;
	for (std::size_t i = 0; i + 1 < w.size(); ++i) {
		w[i] = g.stack[i].base * (1 - target);
	}
	w.back() = target;
	return w;
}

GraphEntry make_entry(const Graph& g, int state)
{
	GraphEntry e;
	e.state = state;
	e.times.assign(point_count(g, e), 0.0);
	return e;
}

// Makes `e` the target, fading in over `blend` seconds (0 cuts). The states fading out keep the weights they have now
// as their shares, so nothing jumps; past max_fading_states the lightest older one goes.
void push(Graph& g, GraphEntry e, double blend)
{
	if (!(blend > 0) || g.stack.empty()) {
		g.stack.clear();
		g.stack.push_back(std::move(e));
		g.fade = g.fade_elapsed = 0;
		g.cut = true;
		return;
	}
	const auto w = entry_weights(g);
	for (std::size_t i = 0; i < w.size(); ++i) {
		g.stack[i].base = w[i];
	}
	std::erase_if(g.stack, [](const GraphEntry& old) { return !(old.base > 0); });
	bool dropped = false;
	while (g.stack.size() >= max_fading_states) {
		std::size_t lightest = 0;
		for (std::size_t i = 1; i < g.stack.size(); ++i) {
			if (g.stack[i].base < g.stack[lightest].base) {
				lightest = i;
			}
		}
		g.stack.erase(g.stack.begin() + static_cast<std::ptrdiff_t>(lightest));
		dropped = true;
	}
	if (dropped) {
		double sum = 0;
		for (const auto& old : g.stack) {
			sum += old.base;
		}
		for (auto& old : g.stack) {
			old.base = sum > 0 ? old.base / sum : 1.0 / static_cast<double>(g.stack.size());
		}
	}
	g.stack.push_back(std::move(e));
	g.fade = blend;
	g.fade_elapsed = 0;
}

void reset_graph(Graph& g)
{
	for (std::size_t i = 0; i < g.params.size(); ++i) {
		g.values[i] = g.params[i].type == assets::AnimParamType::Trigger ? 0.0 : g.params[i].initial;
	}
	g.stack.clear();
	g.stack.push_back(make_entry(g, g.start));
	g.fade = g.fade_elapsed = 0;
}

double wrap_phase(double phase, bool loop)
{
	if (!loop) {
		return std::clamp(phase, 0.0, 1.0);
	}
	const double f = phase - std::floor(phase);
	return f >= 1 ? 0 : f;
}

bool compare(double value, const GraphCondition& c)
{
	switch (c.compare) {
	case assets::AnimCompare::Set:
		return value != 0;
	case assets::AnimCompare::Less:
		return value < c.value;
	case assets::AnimCompare::LessEqual:
		return value <= c.value;
	case assets::AnimCompare::Greater:
		return value > c.value;
	case assets::AnimCompare::GreaterEqual:
		return value >= c.value;
	case assets::AnimCompare::Equal:
		return value == c.value;
	case assets::AnimCompare::NotEqual:
		return value != c.value;
	}
	return false;
}

// ---- The action layer (Milestone 14, slice 1b) ----

// One clip of an action slot. The oldest shows in full, each newer one over it by its `ramp`, so nothing jumps when one
// comes while others still fade.
struct ActionEntry {
	int clip = -1;
	double time = 0, blend = 0, ramp = 1;
	bool loop = false, hold = false, mirrored = false, stopped = false;
	bool fresh = true; // Not advanced yet: an event at its start still fires.
	std::unique_ptr<Slot> slot;
};

struct ActionLayer {
	std::vector<ActionEntry> stack; // Oldest first.
	double weight = 0, rate = 0;    // Of the slot, and how fast it changes, a second.
	bool releasing = false;
	bool ending = false; // Releasing because its clip ends, not because somebody asked.
};

// What a pose had a hand solved for, in the model, before the reach's weight; `turned` when that gave the hand's turn too.
struct Aim {
	double weight = 0; // 0: no pose has shown the hand reaching.
	detail::Vec point{};
	detail::Quaternion turn{0, 0, 0, 1};
	bool turned = false;
};

// A hand reaching. Its grip is in the world, but what it leaves (`from`) and what it is let go at is on the character.
struct Reach {
	bool active = false, releasing = false;
	HandTarget grip;             // In the world.
	double weight = 0, rate = 0;
	double over = 1, over_rate = 0; // The way from `from` to the grip.
	detail::Vec from_point{};
	detail::Quaternion from_turn{0, 0, 0, 1};
	// The newest pose's, and the last update()'s. A change goes on from the second: what was only asked for since, or drawn by a
	// frame, never was where the hand is.
	Aim aim, seen;
	double miss = 0; // World metres from the palm to the grip in that pose.
	std::optional<HandTarget> in_clips; // The grip's frame in the model before this moved it.
};

struct Instance {
	std::shared_ptr<const ClipSet> clips;
	std::string authored_clip;
	bool authored_loop = true;
	double authored_start = 0;
	double speed = 1;
	bool playing = true, paused = false;
	Matrix world = identity;
	std::vector<assets::ClipEvent> events;
	// Per clip of the set: event times (ascending) and names.
	std::vector<std::vector<double>> event_times;
	std::vector<std::vector<std::string>> event_names;
	Layer current, previous;
	double fade = 0, fade_elapsed = 0; // A crossfade from `previous` while fade > 0.
	Layered layered;
	std::vector<Chain> chains;
	bool ik_reached = true;
	std::unique_ptr<Buffers> buffers;
	Pose pose;
	Pose previous_pose; // Before the last update, for how fast the pose moves (D7).
	bool dirty = true;
	// Render interpolation (Milestone 11): `cut` says previous_pose to pose is a jump, never drawn between; `cut_next`
	// that the next pose made is one (a play() with no crossfade). The blend drawn, kept per tick and alpha.
	bool cut = false, cut_next = false;
	mutable PoseBlend drawn;
	// An animation graph (Milestone 11): its data as given, bound to the clips; null without one.
	std::shared_ptr<const assets::AnimGraphData> graph_data;
	std::unique_ptr<Graph> graph;
	bool graph_held = false;
	std::vector<std::unique_ptr<Slot>> slots; // Sampling buffers for a graph's layers, grown as needed.
	// The action layer (Milestone 14).
	std::shared_ptr<const CharacterRig> character;
	std::array<ActionLayer, 2> actions; // By ActionSlot.
	std::array<Reach, 2> reaches;       // By Hand.
	bool placed = false; // `world` comes from place(), each tick; frames leave it alone.
	std::vector<LocalJoint> locals, layer_pose, mirror_pose; // In the rig's order; used only while an action plays.

	[[nodiscard]] bool reaching() const { return reaches[0].active || reaches[1].active; }
	[[nodiscard]] bool solved() const { return reaching() || !chains.empty(); }
	[[nodiscard]] bool acting() const { return !actions[0].stack.empty() || !actions[1].stack.empty(); }
};

const ClipSet::Impl& set_of(const Instance& inst) { return inst.clips->impl(); }
const Rig::Impl& rig_of(const Instance& inst) { return set_of(inst).rig->impl(); }

// Whether a cut waits for the next pose made (a play() or a graph's state with no blend), forgetting it.
bool take_cut(Instance& inst)
{
	const bool cut = inst.cut_next || (inst.graph && inst.graph->cut);
	inst.cut_next = false;
	if (inst.graph) {
		inst.graph->cut = false;
	}
	return cut;
}

double clip_duration(const Instance& inst, int clip)
{
	return clip < 0 ? 0 : set_of(inst).clips[static_cast<std::size_t>(clip)].duration;
}

void index_events(Instance& inst)
{
	const auto& set = set_of(inst);
	inst.event_times.assign(set.clips.size(), {});
	inst.event_names.assign(set.clips.size(), {});
	for (const auto& event : inst.events) {
		const auto found = set.by_name.find(event.clip);
		// An event past its clip's end could never be reached.
		if (found == set.by_name.end() || double(event.time) > set.clips[found->second].duration + 1e-4) {
			continue;
		}
		// The asset database keeps events sorted by clip, then time.
		inst.event_times[found->second].push_back(double(event.time));
		inst.event_names[found->second].push_back(event.name);
	}
}

void end_actions(Instance& inst)
{
	inst.actions = {};
	inst.reaches = {};
	inst.placed = false;
	inst.dirty = true;
}

// ozz keeps joints four to a block, in its own order.
void unpack(const Rig::Impl& rig, ozz::span<const ozz::math::SoaTransform> soa, std::vector<LocalJoint>& out)
{
	out.resize(rig.joints.size());
	for (std::size_t block = 0; block < soa.size(); ++block) {
		const auto& b = soa[block];
		const ozz::math::SimdFloat4 lanes[10] = {b.translation.x, b.translation.y, b.translation.z, b.rotation.x, b.rotation.y,
			b.rotation.z, b.rotation.w, b.scale.x, b.scale.y, b.scale.z};
		float v[10][4];
		for (int k = 0; k < 10; ++k) {
			ozz::math::StorePtrU(lanes[k], v[k]);
		}
		for (std::size_t lane = 0; lane < 4 && block * 4 + lane < out.size(); ++lane) {
			auto& j = out[static_cast<std::size_t>(rig.ours_of[block * 4 + lane])];
			j.translation = {double(v[0][lane]), double(v[1][lane]), double(v[2][lane])};
			j.rotation = {double(v[3][lane]), double(v[4][lane]), double(v[5][lane]), double(v[6][lane])};
			j.scale = {double(v[7][lane]), double(v[8][lane]), double(v[9][lane])};
		}
	}
}

void pack(const Rig::Impl& rig, const std::vector<LocalJoint>& in, ozz::span<ozz::math::SoaTransform> soa)
{
	for (std::size_t block = 0; block < soa.size(); ++block) {
		auto& b = soa[block];
		ozz::math::SimdFloat4* const lanes[10] = {&b.translation.x, &b.translation.y, &b.translation.z, &b.rotation.x, &b.rotation.y,
			&b.rotation.z, &b.rotation.w, &b.scale.x, &b.scale.y, &b.scale.z};
		float v[10][4];
		for (int k = 0; k < 10; ++k) {
			ozz::math::StorePtrU(*lanes[k], v[k]);
		}
		for (std::size_t lane = 0; lane < 4 && block * 4 + lane < in.size(); ++lane) {
			const auto& j = in[static_cast<std::size_t>(rig.ours_of[block * 4 + lane])];
			for (std::size_t k = 0; k < 3; ++k) {
				v[k][lane] = static_cast<float>(j.translation[k]);
				v[7 + k][lane] = static_cast<float>(j.scale[k]);
			}
			for (std::size_t k = 0; k < 4; ++k) {
				v[3 + k][lane] = static_cast<float>(j.rotation[k]);
			}
		}
		for (int k = 0; k < 10; ++k) {
			*lanes[k] = ozz::math::simd_float4::LoadPtrU(v[k]);
		}
	}
}

LocalJoint blended(const LocalJoint& a, const LocalJoint& b, double t)
{
	return {detail::mix(a.translation, b.translation, t), detail::slerped(a.rotation, b.rotation, t), detail::mix(a.scale, b.scale, t)};
}

// A joint's rotation in the model.
detail::Quaternion turned_in_model(const Rig::Impl& rig, const std::vector<LocalJoint>& locals, int joint)
{
	detail::Quaternion q{0, 0, 0, 1};
	for (int j = joint; j >= 0; j = rig.joints[static_cast<std::size_t>(j)].parent) {
		q = detail::multiply(locals[static_cast<std::size_t>(j)].rotation, q);
	}
	return detail::normalized(q);
}

void reset(Instance& inst)
{
	const auto found = inst.clips->find(inst.authored_clip);
	inst.current = Layer{};
	if (found) {
		inst.current.clip = static_cast<int>(*found);
		inst.current.loop = inst.authored_loop;
		inst.current.time = wrap(inst.authored_start, clip_duration(inst, inst.current.clip), inst.authored_loop);
		inst.current.fresh = true;
	}
	inst.previous = Layer{};
	inst.fade = inst.fade_elapsed = 0;
	inst.layered = Layered{};
	inst.paused = false;
	inst.dirty = true;
	if (inst.graph) {
		// The graph, not the authored clip, picks what plays.
		inst.current = Layer{};
		reset_graph(*inst.graph);
	}
}

// Advances one state on the stack; returns how far its heaviest point's clip time moved (unwrapped), for its events.
double advance_entry(const Instance& inst, const Graph& g, GraphEntry& e, const std::vector<double>& weights, double dt)
{
	const double mult = inst.speed;
	const bool loop = entry_loop(g, e);
	const std::size_t h = heaviest(weights);
	double moved = 0;
	if (entry_sync(g, e)) {
		// The state's length is the blend of its clips' lengths, so every point keeps one normalized phase.
		double length = 0;
		for (std::size_t i = 0; i < e.times.size(); ++i) {
			const double d = clip_duration(inst, point_clip(g, e, i));
			if (d > 0) {
				length += weights[i] * d / point_speed(g, e, i);
			}
		}
		const double step = length > 0 ? dt * mult / length : 0.0;
		e.phase = wrap_phase(e.phase + step, loop);
		for (std::size_t i = 0; i < e.times.size(); ++i) {
			e.times[i] = e.phase * clip_duration(inst, point_clip(g, e, i));
		}
		moved = step * clip_duration(inst, point_clip(g, e, h));
	} else {
		for (std::size_t i = 0; i < e.times.size(); ++i) {
			const double step = dt * mult * point_speed(g, e, i);
			e.times[i] = wrap(e.times[i] + step, clip_duration(inst, point_clip(g, e, i)), loop);
			if (i == h) {
				moved = step;
			}
		}
	}
	// `exit` counts playback seconds, so a slowed animator leaves when as much of its clip has played.
	e.elapsed += dt * std::abs(mult);
	return moved;
}

bool transition_holds(const Instance& inst, const Graph& g, const GraphTransition& t)
{
	const auto& e = g.stack.back();
	if (t.exit == assets::AnimExit::Seconds && e.elapsed + exit_tolerance < t.exit_value) {
		return false;
	}
	if (t.exit == assets::AnimExit::Ratio) {
		const double d = clip_duration(inst, point_clip(g, e, 0));
		const double ratio = d > 0 && !e.times.empty() ? e.times[0] / d : 1.0;
		if (ratio + exit_tolerance < t.exit_value) {
			return false;
		}
	}
	return std::all_of(t.conditions.begin(), t.conditions.end(),
		[&](const GraphCondition& c) { return compare(g.values[static_cast<std::size_t>(c.param)], c); });
}

void clear_triggers(Graph& g)
{
	for (std::size_t i = 0; i < g.params.size(); ++i) {
		if (g.params[i].type == assets::AnimParamType::Trigger) {
			g.values[i] = 0;
		}
	}
}

// Takes at most one transition (`any` first, never into the target state; then the target's own), then clears triggers.
void evaluate(const Instance& inst, Graph& g)
{
	const int target = g.stack.back().state;
	const GraphTransition* taken = nullptr;
	for (const auto& t : g.any) {
		if (t.to != target && transition_holds(inst, g, t)) {
			taken = &t;
			break;
		}
	}
	if (!taken && target >= 0) {
		for (const auto& t : g.own[static_cast<std::size_t>(target)]) {
			if (transition_holds(inst, g, t)) {
				taken = &t;
				break;
			}
		}
	}
	if (taken) {
		push(g, make_entry(g, taken->to), taken->blend);
	}
	clear_triggers(g);
}

// What a graph animator blends now, oldest state first: (stack entry, point, weight) with weight above 0.
struct LayerRef {
	std::size_t entry = 0, point = 0;
	double weight = 0;
};

std::vector<LayerRef> graph_layers(const Graph& g)
{
	std::vector<LayerRef> out;
	const auto ew = entry_weights(g);
	for (std::size_t i = 0; i < g.stack.size(); ++i) {
		const auto pw = point_weights(g, g.stack[i]);
		for (std::size_t p = 0; p < pw.size(); ++p) {
			const double w = ew[i] * pw[p];
			if (w > 0) {
				out.push_back({i, p, w});
			}
		}
	}
	return out;
}

double layered_envelope(const Instance& inst, double duration)
{
	const auto& l = inst.layered;
	if (!(l.blend > 0)) {
		return 1;
	}
	return std::clamp(std::min(l.time / l.blend, (duration - l.time) / l.blend), 0.0, 1.0);
}

} // namespace

struct AnimationSystem::Impl {
	std::map<std::uint64_t, Instance> instances;
	std::vector<AnimationEvent> events;
	std::uint64_t dropped_events = 0;
	std::vector<AnimationIssue> issues;

	void issue(std::uint64_t entity, std::string message)
	{
		if (issues.size() < max_queued_issues) {
			issues.push_back({entity, std::move(message)});
		}
	}

	// The animator's graph, or an error naming why there is none.
	Result<Instance*> graph_of(std::uint64_t entity)
	{
		auto* inst = find(entity);
		if (!inst) {
			return fail(ErrorCode::NotFound, "the entity has no animator");
		}
		if (!inst->graph) {
			return fail(ErrorCode::NotFound, "the animator has no animation graph");
		}
		return inst;
	}

	void queue(std::uint64_t entity, const Instance& inst, int clip, const std::vector<std::size_t>& crossed)
	{
		for (const std::size_t i : crossed) {
			const auto c = static_cast<std::size_t>(clip);
			events.push_back({entity, set_of(inst).clips[c].name, inst.event_names[c][i], inst.event_times[c][i]});
		}
		if (events.size() > max_queued_events) {
			dropped_events += events.size() - max_queued_events;
			events.erase(events.begin(), events.begin() + static_cast<std::ptrdiff_t>(events.size() - max_queued_events));
		}
	}

	void advance_graph(std::uint64_t entity, Instance& inst, double dt)
	{
		auto& g = *inst.graph;
		if (inst.graph_held) {
			// Held (a ragdoll): nothing set meanwhile is acted on later, so a trigger lasts this update only.
			clear_triggers(g);
		} else {
			evaluate(inst, g);
		}
		for (std::size_t i = 0; i < g.stack.size(); ++i) {
			auto& e = g.stack[i];
			const auto weights = point_weights(g, e);
			const std::size_t h = heaviest(weights);
			const int clip = point_clip(g, e, h);
			const double from = e.times[h];
			const double moved = advance_entry(inst, g, e, weights, dt);
			// Only the reported clip (the target's heaviest point) is heard: a footstep once, not once per point.
			if (i + 1 == g.stack.size() && clip >= 0) {
				queue(entity, inst, clip, crossed_events(inst.event_times[static_cast<std::size_t>(clip)], from, moved,
					clip_duration(inst, clip), entry_loop(g, e), e.fresh));
			}
			e.fresh = false;
		}
		if (g.fade > 0) {
			g.fade_elapsed += dt;
			if (g.fade_elapsed >= g.fade) {
				g.stack.erase(g.stack.begin(), g.stack.end() - 1);
				g.stack.back().base = 1;
				g.fade = g.fade_elapsed = 0;
			}
		}
	}

	void advance_actions(std::uint64_t entity, Instance& inst, double dt)
	{
		const auto ramp = [dt](double& value, double rate, double to) {
			value = rate > 0 ? std::min(value + rate * dt, to) : std::max(value + rate * dt, to);
		};
		for (auto& layer : inst.actions) {
			if (layer.stack.empty()) {
				continue;
			}
			for (std::size_t i = 0; i < layer.stack.size(); ++i) {
				auto& e = layer.stack[i];
				const double duration = clip_duration(inst, e.clip);
				const double step = e.stopped ? 0.0 : dt;
				if (i + 1 == layer.stack.size() && !e.stopped) {
					// Only the newest is heard, as with a graph's states.
					queue(entity, inst, e.clip,
						crossed_events(inst.event_times[static_cast<std::size_t>(e.clip)], e.time, step, duration, e.loop, e.fresh));
					e.fresh = false;
				}
				e.time = wrap(e.time + step, duration, e.loop);
				e.ramp = e.blend > 0 ? std::min(e.ramp + dt / e.blend, 1.0) : 1.0;
			}
			while (layer.stack.size() > 1 && layer.stack.back().ramp >= 1) {
				layer.stack.erase(layer.stack.begin(), layer.stack.end() - 1); // Covered in full.
			}
			ramp(layer.weight, layer.rate, layer.releasing ? 0.0 : 1.0);
			const auto& top = layer.stack.back();
			const double duration = clip_duration(inst, top.clip);
			if (!layer.releasing && !top.loop && !top.hold && !top.stopped && duration > 0) {
				const double left = duration - top.time, fade = std::min(top.blend, duration / 2);
				if (left <= fade) {
					// It ends with its clip. One that was stopped in this stretch has less of its clip left than its fade takes, and
					// stands on its last pose for the rest.
					const double over = left + dt > fade - exit_tolerance ? left : fade;
					layer.releasing = layer.ending = true;
					layer.rate = over > 0 ? -layer.weight / over : 0;
					if (!(over > 0)) {
						layer.weight = 0; // Asked for with no fade: a cut.
						inst.cut_next = true;
					}
				}
			}
			if (layer.releasing && !(layer.weight > exit_tolerance)) {
				layer = {};
			}
		}
		for (auto& r : inst.reaches) {
			if (!r.active) {
				continue;
			}
			ramp(r.weight, r.rate, r.releasing ? 0.0 : 1.0);
			ramp(r.over, r.over_rate, 1.0);
			if (r.releasing && !(r.weight > exit_tolerance)) {
				r = {};
			}
		}
	}

	void advance(std::uint64_t entity, Instance& inst, double dt)
	{
		const double step = dt * inst.speed;
		if (inst.graph) {
			advance_graph(entity, inst, dt);
		} else if (auto& c = inst.current; c.clip >= 0) {
			const double duration = clip_duration(inst, c.clip);
			queue(entity, inst, c.clip,
				crossed_events(inst.event_times[static_cast<std::size_t>(c.clip)], c.time, step, duration, c.loop, c.fresh));
			c.time = wrap(c.time + step, duration, c.loop);
			c.fresh = false;
		}
		if (!inst.graph && inst.fade > 0) {
			auto& p = inst.previous;
			p.time = wrap(p.time + step, clip_duration(inst, p.clip), p.loop);
			inst.fade_elapsed += dt;
			if (inst.fade_elapsed >= inst.fade || p.clip < 0) {
				inst.previous = Layer{};
				inst.fade = inst.fade_elapsed = 0;
			}
		}
		advance_actions(entity, inst, dt);
		if (auto& l = inst.layered; l.clip >= 0) {
			// A layered clip plays forwards at its own pace, whatever the base clip's speed.
			const double duration = clip_duration(inst, l.clip);
			queue(entity, inst, l.clip,
				crossed_events(inst.event_times[static_cast<std::size_t>(l.clip)], l.time, dt, duration, false, l.fresh));
			l.time += dt;
			l.fresh = false;
			if (l.time >= duration) {
				l = Layered{};
			}
		}
		inst.dirty = true;
	}

	// The layered clip as what it adds to a pose: its motion since its own first pose. From the animation of these
	// differences where one was built; else they are taken here, which gives the same but for the rounding of the built
	// keys (some 1e-4), as blending two keys and taking the difference can be done in either order.
	static void sample_layered(const Instance& inst)
	{
		auto& b = *inst.buffers;
		const auto& l = inst.layered;
		if (const auto* additive = set_of(inst).clips[static_cast<std::size_t>(l.clip)].additive.get()) {
			sample(*additive, clip_duration(inst, l.clip), l.time, b.layered_context, b.layered);
			return;
		}
		if (b.layered_start_of != l.clip) {
			sample(inst, l.clip, 0, b.layered_context, b.layered_start);
			b.layered_start_of = l.clip;
		}
		sample(inst, l.clip, l.time, b.layered_context, b.layered);
		for (std::size_t i = 0; i < b.layered.size(); ++i) {
			auto& to = b.layered[i];
			const auto& from = b.layered_start[i];
			to.translation = to.translation - from.translation;
			to.rotation = Conjugate(from.rotation) * to.rotation;
			to.scale = to.scale / from.scale;
		}
	}

	static void sample(const Instance& inst, int clip, double time,
		ozz::animation::SamplingJob::Context& context, ozz::vector<ozz::math::SoaTransform>& out)
	{
		const auto& c = set_of(inst).clips[static_cast<std::size_t>(clip)];
		sample(*c.animation, c.duration, time, context, out);
	}
	static void sample(const ozz::animation::Animation& animation, double duration, double time,
		ozz::animation::SamplingJob::Context& context, ozz::vector<ozz::math::SoaTransform>& out)
	{
		ozz::animation::SamplingJob job;
		job.animation = &animation;
		job.context = &context;
		job.ratio = duration > 0 ? static_cast<float>(std::clamp(time / duration, 0.0, 1.0)) : 0.0f;
		job.output = ozz::make_span(out);
		(void)job.Run();
	}

	static void compute(Instance& inst)
	{
		const auto& rig = rig_of(inst);
		const auto& skeleton = *rig.skeleton;
		auto& b = *inst.buffers;
		ozz::animation::BlendingJob::Layer layers[2];
		ozz::animation::BlendingJob::Layer additive[1];
		int count = 0, additive_count = 0;
		std::vector<ozz::animation::BlendingJob::Layer> state_layers;
		if (inst.graph) {
			state_layers = sample_graph(inst);
		} else {
			const double w = inst.fade > 0 ? std::clamp(inst.fade_elapsed / inst.fade, 0.0, 1.0) : 1.0;
			if (inst.current.clip >= 0) {
				sample(inst, inst.current.clip, inst.current.time, b.current_context, b.current);
				layers[count].transform = ozz::make_span(std::as_const(b.current));
			} else {
				layers[count].transform = skeleton.joint_rest_poses();
			}
			layers[count++].weight = static_cast<float>(w);
			if (inst.fade > 0 && inst.previous.clip >= 0) {
				sample(inst, inst.previous.clip, inst.previous.time, b.previous_context, b.previous);
				layers[count].transform = ozz::make_span(std::as_const(b.previous));
				layers[count++].weight = static_cast<float>(1 - w);
			}
		}
		if (const auto& l = inst.layered; l.clip >= 0) {
			sample_layered(inst);
			additive[0].transform = ozz::make_span(std::as_const(b.layered));
			additive[0].weight = static_cast<float>(l.weight * layered_envelope(inst, clip_duration(inst, l.clip)));
			additive_count = 1;
		}
		ozz::animation::BlendingJob blend;
		blend.layers = inst.graph ? ozz::span<const ozz::animation::BlendingJob::Layer>(state_layers.data(), state_layers.size())
								  : ozz::span<const ozz::animation::BlendingJob::Layer>(layers, static_cast<std::size_t>(count));
		blend.additive_layers = ozz::span<const ozz::animation::BlendingJob::Layer>(additive, static_cast<std::size_t>(additive_count));
		blend.rest_pose = skeleton.joint_rest_poses();
		blend.output = ozz::make_span(b.blended);
		(void)blend.Run();
		if (inst.acting()) {
			lay_actions(inst);
		}
		ozz::animation::LocalToModelJob to_model;
		to_model.skeleton = &skeleton;
		to_model.input = ozz::make_span(std::as_const(b.blended));
		to_model.output = ozz::make_span(b.models);
		(void)to_model.Run();
		inst.ik_reached = true;
		if (!inst.chains.empty()) {
			solve(inst);
		}
		if (inst.reaching()) {
			solve_reaches(inst);
		}
		auto pose = std::make_shared<std::vector<JointMatrix>>(rig.joints.size());
		for (std::size_t i = 0; i < rig.joints.size(); ++i) {
			(*pose)[i] = joint_matrix(b.models[static_cast<std::size_t>(rig.ozz_of[i])]);
		}
		inst.pose = std::move(pose);
		inst.dirty = false;
	}

	// The action slots over what the clips and the graph made: the body, then the upper body. Joints a slot does not have, and
	// all of them where nothing plays, keep their transforms bit for bit.
	static void lay_actions(Instance& inst)
	{
		const auto& rig = rig_of(inst);
		auto& locals = inst.locals;
		unpack(rig, ozz::make_span(std::as_const(inst.buffers->blended)), locals);
		for (std::size_t s = 0; s < inst.actions.size(); ++s) {
			auto& layer = inst.actions[s];
			if (layer.stack.empty() || !(layer.weight > 0)) {
				continue;
			}
			const bool upper = static_cast<ActionSlot>(s) == ActionSlot::UpperBody;
			const std::size_t root = upper ? inst.character->upper_body() : 0;
			std::vector<LocalJoint> shown;
			for (auto& e : layer.stack) {
				auto& pose = inst.layer_pose;
				sample(inst, e.clip, e.time, e.slot->context, e.slot->locals);
				unpack(rig, ozz::make_span(std::as_const(e.slot->locals)), pose);
				if (e.mirrored) {
					inst.mirror_pose.resize(pose.size());
					inst.character->mirror(pose, inst.mirror_pose);
					pose.swap(inst.mirror_pose);
				}
				if (upper) {
					// As the clip has it in the model: its lean may come from the hips, which this slot leaves alone.
					pose[root].rotation = turned_in_model(rig, pose, static_cast<int>(root));
				}
				if (shown.empty()) {
					shown = pose;
					continue;
				}
				for (std::size_t j = 0; j < shown.size(); ++j) {
					shown[j] = blended(shown[j], pose[j], e.ramp);
				}
			}
			if (upper) {
				const auto below = turned_in_model(rig, locals, rig.joints[root].parent);
				shown[root].rotation = detail::multiply(detail::conjugate(below), shown[root].rotation);
			}
			for (std::size_t j = 0; j < locals.size(); ++j) {
				if (!upper || inst.character->in_upper_body(j)) {
					locals[j] = blended(locals[j], shown[j], layer.weight);
				}
			}
		}
		pack(rig, locals, ozz::make_span(inst.buffers->blended));
	}

	// Each reaching hand's palm onto its grip, by ozz's two-bone solver for the arm and a turn of the hand.
	static void solve_reaches(Instance& inst)
	{
		using namespace detail;
		const auto& rig = rig_of(inst);
		auto& b = *inst.buffers;
		const auto to_model = inverse_affine(inst.world);
		if (!to_model) {
			return;
		}
		const Quaternion turn_back = conjugate(rotation_of(inst.world));
		const auto model = [&](std::size_t joint) -> ozz::math::Float4x4& { return b.models[static_cast<std::size_t>(rig.ozz_of[joint])]; };
		const auto matrix = [&](std::size_t joint) { return joint_matrix(model(joint)); };
		for (std::size_t h = 0; h < inst.reaches.size(); ++h) {
			auto& r = inst.reaches[h];
			if (!r.active) {
				continue;
			}
			const Arm& arm = inst.character->arm(static_cast<Hand>(h));
			const JointMatrix shoulder = matrix(arm.upper), elbow = matrix(arm.fore), wrist = matrix(arm.hand);
			const Vec s = position_of(shoulder), e = position_of(elbow), w = position_of(wrist);
			const double size = scale_of(wrist);
			r.in_clips = HandTarget{apply(wrist, arm.palm, 1), normalized(detail::multiply(rotation_of(wrist), arm.grip))};
			// Released, the hand stays at a place on the character.
			const Vec grip = r.releasing ? r.grip.point : apply(*to_model, r.grip.point, 1);
			const auto given = r.grip.rotation
				? std::optional<Quaternion>(r.releasing ? *r.grip.rotation : normalized(detail::multiply(turn_back, *r.grip.rotation)))
				: std::nullopt;
			const Vec point = mix(r.from_point, grip, r.over);

			// Which way the elbow goes: halfway between where the clip has it, turned along with the arm, and down, a little out and
			// back, as a person's hangs. The clips' alone sticks out to the side at a near grip; a straight arm's says nothing.
			const Vec before = unit(sub(w, s), {0, -1, 0}), after = unit(sub(point, s), before);
			const Vec off = sub(e, add(s, scaled(before, dot(sub(e, s), before))));
			const double side = static_cast<Hand>(h) == Hand::Left ? 1.0 : -1.0;
			const Vec natural{0.35 * side, -0.8, -0.45};
			const double shows = std::clamp((length(off) / std::max(arm.length, 1e-9) - 0.04) / 0.1, 0.0, 1.0);
			const Vec pole = mix(natural, rotate(between(before, after), unit(off)), 0.5 * shows);
			// The axis the elbow opens about: square to the arm as the clip bends it, or the rig's while it is nearly straight.
			const Vec plane = cross(sub(w, e), sub(e, s));
			const Vec fore = unit(sub(w, e));
			const Vec rigs = rotate(rotation_of(elbow), arm.bend_axis);
			const Vec opens = unit(mix(unit(sub(rigs, scaled(fore, dot(rigs, fore)))), unit(plane), shows), rigs);
			const Vec axis = rotate(conjugate(rotation_of(elbow)), opens);

			const auto ozz_joint = [&](std::size_t joint) { return rig.ozz_of[joint]; };
			const auto upper_before = local_rotation(ozz::make_span(std::as_const(b.blended)), ozz_joint(arm.upper));
			const auto fore_before = local_rotation(ozz::make_span(std::as_const(b.blended)), ozz_joint(arm.fore));
			const auto hand_local = local_rotation(ozz::make_span(std::as_const(b.blended)), ozz_joint(arm.hand));
			const ozz::math::Float4x4 start = model(arm.upper), middle = model(arm.fore), end = model(arm.hand);
			const auto pose_again = [&] {
				ozz::animation::LocalToModelJob again;
				again.skeleton = rig.skeleton.get();
				again.input = ozz::make_span(std::as_const(b.blended));
				again.output = ozz::make_span(b.models);
				again.from = ozz_joint(arm.upper);
				(void)again.Run();
			};
			Quaternion hand = rotation_of(wrist);
			r.aim = {r.weight, point, r.aim.turn, given || r.over < 1};
			for (int round = 0; round < reach_rounds; ++round) {
				// The hand's turn: the grip's, or what the arm makes of it.
				const Quaternion frame = given.value_or(detail::multiply(hand, arm.grip));
				const Quaternion turn = r.over < 1 ? slerped(r.from_turn, frame, r.over) : frame;
				r.aim.turn = turn;
				const Quaternion wanted = detail::multiply(turn, conjugate(arm.grip));
				const Vec target = sub(point, scaled(rotate(wanted, arm.palm), size));
				ozz::animation::IKTwoBoneJob job;
				const auto load = [](const Vec& v, float last) {
					return ozz::math::simd_float4::Load(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]), last);
				};
				job.target = load(target, 1.0f);
				job.pole_vector = load(pole, 0.0f);
				job.mid_axis = load(axis, 0.0f);
				job.soften = static_cast<float>(reach_soften);
				job.start_joint = &start;
				job.mid_joint = &middle;
				job.end_joint = &end;
				ozz::math::SimdQuaternion start_correction, middle_correction;
				job.start_joint_correction = &start_correction;
				job.mid_joint_correction = &middle_correction;
				if (!job.Run()) {
					break;
				}
				const auto locals = ozz::make_span(b.blended);
				set_local_rotation(locals, ozz_joint(arm.upper), upper_before);
				set_local_rotation(locals, ozz_joint(arm.fore), fore_before);
				set_local_rotation(locals, ozz_joint(arm.hand), hand_local);
				correct_rotation(locals, ozz_joint(arm.upper), start_correction);
				correct_rotation(locals, ozz_joint(arm.fore), middle_correction);
				pose_again();
				hand = rotation_of(matrix(arm.hand));
				if (r.aim.turned) {
					const int above = rig.joints[arm.hand].parent;
					set_local_rotation(locals, ozz_joint(arm.hand),
						detail::multiply(conjugate(rotation_of(matrix(static_cast<std::size_t>(above)))), wanted));
				}
			}
			if (r.weight < 1) {
				const auto locals = ozz::make_span(b.blended);
				const auto part = [&](std::size_t joint, const Quaternion& from) {
					set_local_rotation(locals, ozz_joint(joint),
						slerped(from, local_rotation(ozz::make_span(std::as_const(b.blended)), ozz_joint(joint)), r.weight));
				};
				part(arm.upper, upper_before);
				part(arm.fore, fore_before);
				part(arm.hand, hand_local);
			}
			pose_again();
			r.miss = length(sub(apply(matrix(arm.hand), arm.palm, 1), grip)) * scale_of(inst.world);
		}
	}

	// Samples every clip a graph animator blends into its own slot; a missing clip is the rest pose.
	static std::vector<ozz::animation::BlendingJob::Layer> sample_graph(Instance& inst)
	{
		const auto& skeleton = *rig_of(inst).skeleton;
		const auto& g = *inst.graph;
		std::vector<ozz::animation::BlendingJob::Layer> out;
		std::size_t slot = 0;
		for (const auto& ref : graph_layers(g)) {
			const auto& e = g.stack[ref.entry];
			ozz::animation::BlendingJob::Layer layer;
			layer.weight = static_cast<float>(ref.weight);
			const int clip = point_clip(g, e, ref.point);
			if (clip < 0) {
				layer.transform = skeleton.joint_rest_poses();
			} else {
				if (slot == inst.slots.size()) {
					inst.slots.push_back(std::make_unique<Slot>(skeleton));
				}
				auto& s = *inst.slots[slot++];
				sample(inst, clip, e.times[ref.point], s.context, s.locals);
				layer.transform = ozz::make_span(std::as_const(s.locals));
			}
			out.push_back(layer);
		}
		if (out.empty()) {
			ozz::animation::BlendingJob::Layer rest;
			rest.transform = skeleton.joint_rest_poses();
			rest.weight = 1;
			out.push_back(rest);
		}
		return out;
	}

	static void solve(Instance& inst)
	{
		const auto& skeleton = *rig_of(inst).skeleton;
		auto& b = *inst.buffers;
		const auto to_model = inverse_affine(inst.world);
		if (!to_model) {
			inst.ik_reached = false;
			return;
		}
		for (const auto& chain : inst.chains) {
			const auto target = transform(*to_model, chain.spec.target, 1);
			const auto pole = transform(*to_model, chain.spec.pole, 0);
			const auto& axis = chain.spec.bend_axis;
			ozz::animation::IKTwoBoneJob job;
			job.target = ozz::math::simd_float4::Load(static_cast<float>(target[0]), static_cast<float>(target[1]),
				static_cast<float>(target[2]), 1.0f);
			job.pole_vector = ozz::math::simd_float4::Load(static_cast<float>(pole[0]), static_cast<float>(pole[1]),
				static_cast<float>(pole[2]), 0.0f);
			job.mid_axis = ozz::math::simd_float4::Load(axis[0], axis[1], axis[2], 0.0f);
			job.weight = static_cast<float>(chain.spec.weight);
			job.soften = static_cast<float>(chain.spec.soften);
			job.start_joint = &b.models[static_cast<std::size_t>(chain.start)];
			job.mid_joint = &b.models[static_cast<std::size_t>(chain.middle)];
			job.end_joint = &b.models[static_cast<std::size_t>(chain.end)];
			const auto clip_end = detail::rotation_of(joint_matrix(b.models[static_cast<std::size_t>(chain.end)]));
			ozz::math::SimdQuaternion start_correction, middle_correction;
			bool reached = false;
			job.start_joint_correction = &start_correction;
			job.mid_joint_correction = &middle_correction;
			job.reached = &reached;
			if (!job.Run()) {
				inst.ik_reached = false;
				continue;
			}
			inst.ik_reached = inst.ik_reached && reached;
			correct_rotation(ozz::make_span(b.blended), chain.start, start_correction);
			correct_rotation(ozz::make_span(b.blended), chain.middle, middle_correction);
			ozz::animation::LocalToModelJob again;
			again.skeleton = &skeleton;
			again.input = ozz::make_span(std::as_const(b.blended));
			again.output = ozz::make_span(b.models);
			again.from = chain.start;
			(void)again.Run();
			const auto joint = [&](int index) { return joint_matrix(b.models[static_cast<std::size_t>(index)]); };
			const auto turn_end = [&](const std::array<double, 4>& turn) {
				const auto by = detail::multiply(detail::conjugate(detail::rotation_of(joint(chain.end))), turn);
				ozz::math::SimdQuaternion correction;
				correction.xyzw = ozz::math::simd_float4::Load(float(by[0]), float(by[1]), float(by[2]), float(by[3]));
				correct_rotation(ozz::make_span(b.blended), chain.end, correction);
				again.from = chain.end;
				(void)again.Run();
			};
			if (const auto& wanted = chain.spec.end_rotation) {
				const auto model = detail::multiply(detail::conjugate(detail::rotation_of(inst.world)), *wanted);
				turn_end(detail::slerped(clip_end, model, chain.spec.weight));
			}
			if (const auto& floor = chain.spec.floor) {
				const auto start = joint(chain.start), middle = joint(chain.middle), end = joint(chain.end);
				const auto turn = detail::rotation_of(end);
				auto at = transform(inst.world, {double(end[12]), double(end[13]), double(end[14])}, 1);
				const auto tip = detail::rotate(detail::multiply(detail::rotation_of(inst.world), turn), floor->tip_at);
				const double lift = std::max(floor->end - at[1], floor->tip - (at[1] + tip[1]));
				if (!(lift > 1e-5)) {
					continue;
				}
				at[1] += lift;
				const auto lifted = transform(*to_model, at, 1);
				// The knee stays on the side it is on; a straight leg's bends as the chain says.
				const double length = std::hypot(pole[0], pole[1], pole[2]);
				std::array<float, 3> side{};
				for (std::size_t k = 0; k < 3; ++k) {
					side[k] = float(double(middle[12 + k]) - 0.5 * (double(start[12 + k]) + double(end[12 + k])) + 0.01 * pole[k] / std::max(length, 1e-9));
				}
				job.target = ozz::math::simd_float4::Load(float(lifted[0]), float(lifted[1]), float(lifted[2]), 1.0f);
				job.pole_vector = ozz::math::simd_float4::Load(side[0], side[1], side[2], 0.0f);
				job.weight = job.soften = 1;
				if (!job.Run()) {
					continue;
				}
				correct_rotation(ozz::make_span(b.blended), chain.start, start_correction);
				correct_rotation(ozz::make_span(b.blended), chain.middle, middle_correction);
				again.from = chain.start;
				(void)again.Run();
				turn_end(turn);
			}
		}
	}

	Instance* find(std::uint64_t entity)
	{
		const auto found = instances.find(entity);
		return found == instances.end() ? nullptr : &found->second;
	}
	const Instance* find(std::uint64_t entity) const
	{
		const auto found = instances.find(entity);
		return found == instances.end() ? nullptr : &found->second;
	}
};

AnimationSystem::AnimationSystem() : impl_(std::make_unique<Impl>()) {}
AnimationSystem::~AnimationSystem() = default;
AnimationSystem::AnimationSystem(AnimationSystem&&) noexcept = default;
AnimationSystem& AnimationSystem::operator=(AnimationSystem&&) noexcept = default;

void AnimationSystem::set_animators(std::span<const AnimatorInput> animators)
{
	std::map<std::uint64_t, Instance> next;
	for (const auto& input : animators) {
		if (!input.entity || !input.clips || next.contains(input.entity)) {
			continue;
		}
		auto found = impl_->instances.find(input.entity);
		Instance inst;
		if (found != impl_->instances.end()) {
			inst = std::move(found->second);
		}
		const bool new_clips = inst.clips != input.clips;
		const bool new_graph = inst.graph_data != input.graph;
		const double start_time = std::isfinite(input.start_time) ? std::max(input.start_time, 0.0) : 0.0;
		const bool new_authored = inst.authored_clip != input.clip || inst.authored_loop != input.loop || inst.authored_start != start_time;
		if (new_clips) {
			const bool new_rig = !inst.clips || inst.clips->rig() != input.clips->rig();
			inst.clips = input.clips;
			if (new_rig) {
				inst.buffers = std::make_unique<Buffers>(*input.clips->rig()->impl().skeleton);
				inst.chains.clear();
				inst.slots.clear();
				inst.character.reset();
			}
			end_actions(inst);
		}
		if (new_clips || new_graph) {
			inst.graph_data = input.graph;
			inst.graph.reset();
			if (input.graph) {
				std::vector<std::string> problems;
				inst.graph = bind_graph(*input.graph, *inst.clips, problems);
				for (auto& message : problems) {
					impl_->issue(input.entity, std::move(message));
				}
			}
		}
		inst.authored_clip = input.clip;
		inst.authored_loop = input.loop;
		inst.authored_start = start_time;
		// A graph, not the authored clip, picks what a graph animator plays, so editing that clip does not restart it.
		const bool restart = new_clips || new_graph || (new_authored && !inst.graph);
		if (new_clips || inst.events != input.events) {
			inst.events = input.events;
			index_events(inst);
		}
		if (restart) {
			reset(inst);
		}
		inst.speed = std::isfinite(input.speed) ? std::clamp(input.speed, -10.0, 10.0) : 1.0;
		inst.playing = input.playing;
		inst.placed = inst.placed && inst.solved();
		if (!inst.placed && inst.world != input.world) {
			inst.world = input.world;
			inst.dirty = inst.dirty || inst.solved();
		}
		const bool jumped = take_cut(inst);
		if (inst.dirty) {
			Impl::compute(inst);
		}
		// Starting again is a jump, not movement.
		if (restart || !inst.previous_pose) {
			inst.previous_pose = inst.pose;
		} else if (jumped) {
			inst.cut = true; // A cut asked for since the tick, posed now: drawn where it lands.
		}
		next.emplace(input.entity, std::move(inst));
	}
	impl_->instances = std::move(next);
}

void AnimationSystem::update(double seconds)
{
	const double dt = std::isfinite(seconds) ? std::clamp(seconds, 0.0, max_step) : 0.0;
	for (auto& [entity, inst] : impl_->instances) {
		inst.previous_pose = inst.pose;
		if (inst.playing && !inst.paused && dt > 0) {
			impl_->advance(entity, inst, dt);
		}
		if (inst.dirty) {
			Impl::compute(inst);
		}
		for (auto& r : inst.reaches) {
			r.seen = r.aim;
		}
		inst.cut = take_cut(inst);
	}
}

void AnimationSystem::restart()
{
	for (auto& [entity, inst] : impl_->instances) {
		(void)entity;
		reset(inst);
		end_actions(inst);
		Impl::compute(inst);
		inst.previous_pose = inst.pose;
		(void)take_cut(inst);
		inst.cut = false;
	}
	impl_->events.clear();
}

Pose AnimationSystem::pose(std::uint64_t entity) const
{
	const auto* inst = impl_->find(entity);
	return inst ? inst->pose : nullptr;
}

Pose AnimationSystem::previous_pose(std::uint64_t entity) const
{
	const auto* inst = impl_->find(entity);
	return inst ? inst->previous_pose : nullptr;
}

Pose AnimationSystem::drawn_pose(std::uint64_t entity, double alpha) const
{
	const auto* inst = impl_->find(entity);
	if (!inst) {
		return nullptr;
	}
	if (!(alpha < 1) || inst->cut || !inst->previous_pose || inst->previous_pose == inst->pose) {
		return inst->pose;
	}
	return inst->drawn.at(inst->previous_pose, inst->pose, alpha);
}

std::optional<JointMatrix> AnimationSystem::joint_model(std::uint64_t entity, std::string_view joint) const
{
	const auto* inst = impl_->find(entity);
	if (!inst || !inst->pose) {
		return std::nullopt;
	}
	const auto index = inst->clips->rig()->find_joint(joint);
	if (!index) {
		return std::nullopt;
	}
	return (*inst->pose)[*index];
}

std::optional<Matrix> AnimationSystem::joint_world(std::uint64_t entity, std::string_view joint) const
{
	const auto model = joint_model(entity, joint);
	if (!model) {
		return std::nullopt;
	}
	return multiply(impl_->find(entity)->world, *model);
}

std::optional<AnimatorStatus> AnimationSystem::status(std::uint64_t entity) const
{
	const auto* inst = impl_->find(entity);
	if (!inst) {
		return std::nullopt;
	}
	const auto& set = *inst->clips;
	AnimatorStatus s;
	if (inst->graph) {
		const auto& g = *inst->graph;
		s.graph = true;
		s.graph_held = inst->graph_held;
		const auto& target = g.stack.back();
		if (target.state >= 0) {
			s.state = g.states[static_cast<std::size_t>(target.state)].name;
		}
		const auto weights = point_weights(g, target);
		const std::size_t h = heaviest(weights);
		if (const int clip = point_clip(g, target, h); clip >= 0) {
			s.clip = set.name(static_cast<std::size_t>(clip));
			s.time = target.times[h];
			s.duration = set.duration(static_cast<std::size_t>(clip));
		}
		s.loop = entry_loop(g, target);
		const auto ew = entry_weights(g);
		if (g.stack.size() > 1) {
			std::size_t from = 0;
			for (std::size_t i = 1; i + 1 < g.stack.size(); ++i) {
				if (ew[i] >= ew[from]) {
					from = i;
				}
			}
			const auto& fading = g.stack[from];
			if (const int clip = point_clip(g, fading, heaviest(point_weights(g, fading))); clip >= 0) {
				s.fading_from = set.name(static_cast<std::size_t>(clip));
			}
			s.fade = ew.back();
		}
		for (std::size_t i = 0; i < g.params.size(); ++i) {
			s.params.push_back({g.params[i].name, g.params[i].type, g.values[i]});
		}
		for (const auto& ref : graph_layers(g)) {
			const auto& e = g.stack[ref.entry];
			const int clip = point_clip(g, e, ref.point);
			s.layers.push_back({e.state >= 0 ? g.states[static_cast<std::size_t>(e.state)].name : std::string{},
				clip >= 0 ? set.name(static_cast<std::size_t>(clip)) : std::string{}, ref.weight, e.times[ref.point]});
		}
	} else if (inst->current.clip >= 0) {
		s.clip = set.name(static_cast<std::size_t>(inst->current.clip));
		s.time = inst->current.time;
		s.duration = set.duration(static_cast<std::size_t>(inst->current.clip));
		s.loop = inst->current.loop;
	}
	s.speed = inst->speed;
	s.playing = inst->playing;
	s.paused = inst->paused;
	if (!inst->graph && inst->fade > 0 && inst->previous.clip >= 0) {
		s.fading_from = set.name(static_cast<std::size_t>(inst->previous.clip));
		s.fade = std::clamp(inst->fade_elapsed / inst->fade, 0.0, 1.0);
	}
	if (inst->layered.clip >= 0) {
		s.layered = set.name(static_cast<std::size_t>(inst->layered.clip));
		s.layered_weight = inst->layered.weight * layered_envelope(*inst, set.duration(static_cast<std::size_t>(inst->layered.clip)));
	}
	s.ik_reached = inst->ik_reached;
	for (std::size_t i = 0; i < inst->actions.size(); ++i) {
		const auto& layer = inst->actions[i];
		if (!layer.stack.empty()) {
			const auto& top = layer.stack.back();
			const auto clip = static_cast<std::size_t>(top.clip);
			s.actions.push_back({static_cast<ActionSlot>(i), set.name(clip), top.time, set.duration(clip), layer.weight, top.loop,
				top.mirrored, layer.releasing});
		}
	}
	for (std::size_t h = 0; h < inst->reaches.size(); ++h) {
		if (const auto& r = inst->reaches[h]; r.active) {
			s.hands.push_back({static_cast<Hand>(h), r.weight, r.miss, r.releasing});
		}
	}
	return s;
}

Stats AnimationSystem::stats() const
{
	Stats s;
	for (const auto& [entity, inst] : impl_->instances) {
		(void)entity;
		++s.animators;
		s.posed_joints += inst.pose ? inst.pose->size() : 0;
	}
	return s;
}

std::vector<AnimationEvent> AnimationSystem::take_events() { return std::exchange(impl_->events, {}); }
std::uint64_t AnimationSystem::dropped_events() const { return impl_->dropped_events; }
std::vector<AnimationIssue> AnimationSystem::take_issues() { return std::exchange(impl_->issues, {}); }

std::vector<std::pair<std::uint64_t, std::shared_ptr<const assets::AnimGraphData>>> AnimationSystem::graphs() const
{
	std::vector<std::pair<std::uint64_t, std::shared_ptr<const assets::AnimGraphData>>> found;
	for (const auto& [entity, inst] : impl_->instances) {
		if (inst.graph) {
			found.emplace_back(entity, inst.graph_data);
		}
	}
	return found;
}

bool AnimationSystem::contains(std::uint64_t entity) const { return impl_->find(entity) != nullptr; }

std::shared_ptr<const assets::AnimGraphData> AnimationSystem::graph(std::uint64_t entity) const
{
	const auto* inst = impl_->find(entity);
	return inst && inst->graph ? inst->graph_data : nullptr;
}

Result<void> AnimationSystem::play(std::uint64_t entity, std::string_view clip, double blend_seconds, bool loop)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	const auto found = inst->clips->find(clip);
	if (!found) {
		return fail(ErrorCode::NotFound, "clip '" + std::string(clip) + "' is not in the model");
	}
	if (!std::isfinite(blend_seconds) || blend_seconds < 0 || blend_seconds > 10) {
		return fail(ErrorCode::InvalidArgument, "a crossfade lasts 0 to 10 seconds");
	}
	if (inst->graph) {
		// The clip holds the animator, as a state of its own, until set_state or an `any` transition (decision 4).
		GraphEntry e;
		e.clip = static_cast<int>(*found);
		e.loop = loop;
		e.times.assign(1, 0.0);
		push(*inst->graph, std::move(e), blend_seconds);
		inst->dirty = true;
		return {};
	}
	if (blend_seconds > 0 && inst->current.clip >= 0) {
		inst->previous = inst->current;
		inst->fade = blend_seconds;
		inst->fade_elapsed = 0;
	} else {
		inst->previous = Layer{};
		inst->fade = inst->fade_elapsed = 0;
		inst->cut_next = true;
	}
	inst->current = Layer{static_cast<int>(*found), 0, loop, true};
	inst->dirty = true;
	return {};
}

Result<void> AnimationSystem::play_layered(std::uint64_t entity, std::string_view clip, double weight, double blend_seconds)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	const auto found = inst->clips->find(clip);
	if (!found) {
		return fail(ErrorCode::NotFound, "clip '" + std::string(clip) + "' is not in the model");
	}
	if (!std::isfinite(weight) || weight < 0 || weight > 1 || !std::isfinite(blend_seconds) || blend_seconds < 0 || blend_seconds > 10) {
		return fail(ErrorCode::InvalidArgument, "a layered clip needs a weight within [0, 1] and a blend of 0 to 10 seconds");
	}
	inst->layered = Layered{static_cast<int>(*found), 0, weight, blend_seconds, true};
	inst->buffers->layered_start_of = -1; // Its clips may be others than when one was layered last.
	inst->dirty = true;
	return {};
}

Result<void> AnimationSystem::set_time(std::uint64_t entity, double seconds)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	if (inst->graph) {
		auto& g = *inst->graph;
		auto& e = g.stack.back();
		const std::size_t h = heaviest(point_weights(g, e));
		const int clip = point_clip(g, e, h);
		if (clip < 0) {
			return fail(ErrorCode::InvalidState, "no clip is playing");
		}
		if (!std::isfinite(seconds)) {
			return fail(ErrorCode::InvalidArgument, "the time must be finite");
		}
		const bool loop = entry_loop(g, e);
		if (entry_sync(g, e)) {
			const double d = clip_duration(*inst, clip);
			e.phase = d > 0 ? wrap_phase(seconds / d, loop) : 0.0;
			for (std::size_t i = 0; i < e.times.size(); ++i) {
				e.times[i] = e.phase * clip_duration(*inst, point_clip(g, e, i));
			}
		} else {
			for (std::size_t i = 0; i < e.times.size(); ++i) {
				e.times[i] = wrap(seconds, clip_duration(*inst, point_clip(g, e, i)), loop);
			}
		}
		e.fresh = false;
		g.stack.erase(g.stack.begin(), g.stack.end() - 1);
		g.stack.back().base = 1;
		g.fade = g.fade_elapsed = 0;
		Impl::compute(*inst);
		(void)take_cut(*inst);
		inst->cut = true; // A jump in time: drawn where it lands.
		return {};
	}
	if (inst->current.clip < 0) {
		return fail(ErrorCode::InvalidState, "no clip is playing");
	}
	if (!std::isfinite(seconds)) {
		return fail(ErrorCode::InvalidArgument, "the time must be finite");
	}
	inst->current.time = wrap(seconds, clip_duration(*inst, inst->current.clip), inst->current.loop);
	inst->current.fresh = false;
	inst->previous = Layer{};
	inst->fade = inst->fade_elapsed = 0;
	Impl::compute(*inst);
	(void)take_cut(*inst);
	inst->cut = true; // A jump in time: drawn where it lands.
	return {};
}

Result<void> AnimationSystem::set_paused(std::uint64_t entity, bool paused)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	inst->paused = paused;
	return {};
}

Result<void> AnimationSystem::set_ik(std::uint64_t entity, std::vector<TwoBoneIK> chains)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	const auto& rig = rig_of(*inst);
	const auto ozz_joint = [&](const std::string& name) -> int {
		const auto found = rig.by_name.find(name);
		return found == rig.by_name.end() ? -1 : rig.ozz_of[found->second];
	};
	const auto parents = rig.skeleton->joint_parents();
	const auto above = [&](int ancestor, int joint) {
		for (int j = parents[static_cast<std::size_t>(joint)]; j >= 0; j = parents[static_cast<std::size_t>(j)]) {
			if (j == ancestor) {
				return true;
			}
		}
		return false;
	};
	std::vector<Chain> resolved;
	for (auto& spec : chains) {
		Chain chain{spec, ozz_joint(spec.start), ozz_joint(spec.middle), ozz_joint(spec.end)};
		if (chain.start < 0 || chain.middle < 0 || chain.end < 0) {
			return fail(ErrorCode::NotFound, "an IK chain names a joint the skeleton does not have");
		}
		if (!above(chain.start, chain.middle) || !above(chain.middle, chain.end)) {
			return fail(ErrorCode::InvalidArgument, "an IK chain's joints must each be above the next");
		}
		const auto& a = spec.bend_axis;
		const double length = double(std::hypot(a[0], a[1], a[2]));
		const bool finite_points = std::all_of(spec.target.begin(), spec.target.end(), [](double v) { return std::isfinite(v); }) &&
			std::all_of(spec.pole.begin(), spec.pole.end(), [](double v) { return std::isfinite(v); });
		if (!finite_points || !std::isfinite(length) || length < 1e-6 || !(spec.weight >= 0 && spec.weight <= 1) ||
			!(spec.soften > 0 && spec.soften <= 1)) {
			return fail(ErrorCode::InvalidArgument, "an IK chain needs finite points, a bend axis, a weight within [0, 1] and soften within (0, 1]");
		}
		if (const auto& turn = spec.end_rotation; turn && !(std::abs(std::hypot(std::hypot((*turn)[0], (*turn)[1]), std::hypot((*turn)[2], (*turn)[3])) - 1) < 1e-3)) {
			return fail(ErrorCode::InvalidArgument, "an IK chain's end_rotation is a rotation of unit length");
		}
		if (const auto& floor = spec.floor; floor && !std::isfinite(floor->end + floor->tip + floor->tip_at[0] + floor->tip_at[1] + floor->tip_at[2])) {
			return fail(ErrorCode::InvalidArgument, "an IK chain's floor needs finite heights");
		}
		for (auto& v : chain.spec.bend_axis) {
			v = static_cast<float>(double(v) / length);
		}
		resolved.push_back(std::move(chain));
	}
	inst->chains = std::move(resolved);
	inst->dirty = true;
	return {};
}

// ---- The action layer ----

namespace {

Result<void> valid_blend(double seconds)
{
	if (!std::isfinite(seconds) || seconds < 0 || seconds > 10) {
		return fail(ErrorCode::InvalidArgument, "a fade lasts 0 to 10 seconds");
	}
	return {};
}

Result<void> valid_grip(const HandTarget& grip)
{
	const auto is_finite = [](double v) { return std::isfinite(v); };
	if (!std::all_of(grip.point.begin(), grip.point.end(), is_finite)) {
		return fail(ErrorCode::InvalidArgument, "a grip needs a finite point");
	}
	if (grip.rotation) {
		const auto& q = *grip.rotation;
		if (!std::all_of(q.begin(), q.end(), is_finite) || !(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] > 1e-6)) {
			return fail(ErrorCode::InvalidArgument, "a grip needs a finite rotation that is not zero");
		}
	}
	return {};
}

} // namespace

Result<void> AnimationSystem::set_character(std::uint64_t entity, std::shared_ptr<const CharacterRig> character)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	if (inst->character == character) {
		return {};
	}
	if (character && character->rig() != inst->clips->rig()) {
		return fail(ErrorCode::InvalidArgument, "the character was made for another skeleton");
	}
	end_actions(*inst);
	inst->character = std::move(character);
	return {};
}

Result<void> AnimationSystem::play_action(std::uint64_t entity, ActionSlot slot, const ActionClip& action)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	const auto found = inst->clips->find(action.clip);
	if (!found) {
		return fail(ErrorCode::NotFound, "clip '" + action.clip + "' is not in the model");
	}
	if (auto valid = valid_blend(action.blend); !valid) {
		return valid;
	}
	if ((slot == ActionSlot::UpperBody || action.mirrored) && !inst->character) {
		return fail(ErrorCode::InvalidState, "an action on the upper body, or a mirrored one, needs set_character()");
	}
	if (!inst->playing) {
		return fail(ErrorCode::InvalidState, "the animator does not play, so an action would never begin");
	}
	auto& layer = inst->actions[static_cast<std::size_t>(slot)];
	ActionEntry e;
	e.clip = static_cast<int>(*found);
	e.blend = action.blend;
	e.loop = action.loop;
	e.hold = action.hold;
	e.mirrored = action.mirrored;
	e.time = std::clamp(action.start, 0.0, clip_duration(*inst, e.clip));
	e.slot = std::make_unique<Slot>(*rig_of(*inst).skeleton);
	if (!(action.blend > 0)) {
		layer = {};
		layer.weight = 1;
		inst->cut_next = true;
	} else {
		if (!layer.stack.empty() && layer.weight > 0) {
			e.ramp = 0;
		} else {
			layer = {};
		}
		if (layer.stack.size() >= max_action_clips) {
			// What each shows of itself: its ramp, less what the newer ones cover.
			std::size_t least = 0;
			double least_shown = 2, uncovered = 1;
			for (std::size_t i = layer.stack.size(); i-- > 0;) {
				const double shown = (i == 0 ? 1.0 : layer.stack[i].ramp) * uncovered;
				uncovered *= 1 - layer.stack[i].ramp;
				if (shown < least_shown) {
					least_shown = shown;
					least = i;
				}
			}
			layer.stack.erase(layer.stack.begin() + static_cast<std::ptrdiff_t>(least));
		}
		layer.releasing = layer.ending = false;
		layer.rate = (1 - layer.weight) / action.blend;
	}
	layer.stack.push_back(std::move(e));
	inst->dirty = true;
	return {};
}

Result<void> AnimationSystem::stop_action(std::uint64_t entity, ActionSlot slot, bool stopped)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	auto& layer = inst->actions[static_cast<std::size_t>(slot)];
	if (layer.stack.empty()) {
		return fail(ErrorCode::InvalidState, "no action plays there");
	}
	auto& top = layer.stack.back();
	top.stopped = stopped;
	if (stopped && layer.ending) {
		// It was already on its way out by itself: back in, as fast as it went.
		layer.releasing = layer.ending = false;
		layer.rate = (1 - layer.weight) / std::min(top.blend, clip_duration(*inst, top.clip) / 2);
	}
	return {};
}

Result<void> AnimationSystem::release_action(std::uint64_t entity, ActionSlot slot, double blend)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	if (auto valid = valid_blend(blend); !valid) {
		return valid;
	}
	auto& layer = inst->actions[static_cast<std::size_t>(slot)];
	if (layer.stack.empty()) {
		return {};
	}
	if (!(blend > 0) || !(layer.weight > 0)) {
		inst->cut_next = inst->cut_next || layer.weight > 0;
		layer = {};
		inst->dirty = true;
		return {};
	}
	layer.releasing = true;
	layer.ending = false;
	layer.rate = -layer.weight / blend;
	return {};
}

Result<void> AnimationSystem::reach(std::uint64_t entity, Hand hand, const HandTarget& grip, double blend)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	if (!inst->character) {
		return fail(ErrorCode::InvalidState, "a hand that reaches needs set_character()");
	}
	if (auto valid = valid_grip(grip); !valid) {
		return valid;
	}
	if (auto valid = valid_blend(blend); !valid) {
		return valid;
	}
	if (!inst->playing) {
		return fail(ErrorCode::InvalidState, "the animator does not play, so its hand would never move");
	}
	auto& r = inst->reaches[static_cast<std::size_t>(hand)];
	Reach next;
	next.active = true;
	next.grip = grip;
	next.aim = next.seen = r.seen;
	if (!(blend > 0)) {
		next.weight = 1;
		inst->cut_next = true;
	} else {
		next.rate = (1 - r.seen.weight) / blend;
		if (r.seen.weight > 0) {
			// From where the hand is on the character now. Its weight only grows, so that place counts as much as it did.
			next.weight = r.seen.weight;
			next.over = 0;
			next.over_rate = 1 / blend;
			next.from_point = r.seen.point;
			next.from_turn = r.seen.turn;
		}
	}
	r = next;
	inst->dirty = true;
	return {};
}

Result<void> AnimationSystem::move_grip(std::uint64_t entity, Hand hand, const HandTarget& grip)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	auto& r = inst->reaches[static_cast<std::size_t>(hand)];
	if (!r.active || r.releasing) {
		return fail(ErrorCode::InvalidState, "the hand does not reach for anything");
	}
	if (auto valid = valid_grip(grip); !valid) {
		return valid;
	}
	r.grip = grip;
	inst->dirty = true;
	return {};
}

std::optional<HandTarget> AnimationSystem::hand_in_clips(std::uint64_t entity, Hand hand) const
{
	const auto* inst = impl_->find(entity);
	if (!inst) {
		return std::nullopt;
	}
	const auto& r = inst->reaches[static_cast<std::size_t>(hand)];
	return r.active ? r.in_clips : std::nullopt;
}

Result<void> AnimationSystem::release_hand(std::uint64_t entity, Hand hand, double blend)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	if (auto valid = valid_blend(blend); !valid) {
		return valid;
	}
	auto& r = inst->reaches[static_cast<std::size_t>(hand)];
	if (!r.active) {
		return {};
	}
	inst->dirty = true;
	if (!(blend > 0) || !(r.seen.weight > 0)) {
		// A hand no pose has shown reaching has nothing to come back from.
		inst->cut_next = inst->cut_next || r.seen.weight > 0;
		r = {};
		return {};
	}
	if (!r.releasing) {
		// Where it was last posed, on the character: from here on the grip goes its own way.
		r.grip.point = r.seen.point;
		r.grip.rotation = r.seen.turned ? std::optional(r.seen.turn) : std::nullopt;
		r.over = 1;
		r.over_rate = 0;
	}
	r.releasing = true;
	r.weight = r.seen.weight;
	r.rate = -r.weight / blend;
	return {};
}

std::vector<std::uint64_t> AnimationSystem::solved() const
{
	std::vector<std::uint64_t> out;
	for (const auto& [entity, inst] : impl_->instances) {
		if (inst.solved()) {
			out.push_back(entity);
		}
	}
	return out;
}

void AnimationSystem::place(std::uint64_t entity, const Matrix& world)
{
	auto* inst = impl_->find(entity);
	if (!inst || !inst->solved()) {
		return;
	}
	inst->placed = true;
	if (inst->world != world) {
		inst->world = world;
		inst->dirty = true;
	}
}

Pose clip_pose(const ClipSet& clips, std::size_t clip, double seconds, const CharacterRig* mirrored_by)
{
	if (clip >= clips.size() || !std::isfinite(seconds) || (mirrored_by && mirrored_by->rig() != clips.rig())) {
		return nullptr;
	}
	const auto& rig = clips.rig()->impl();
	Slot slot(*rig.skeleton);
	const auto& c = clips.impl().clips[clip];
	ozz::animation::SamplingJob job;
	job.animation = c.animation.get();
	job.context = &slot.context;
	job.ratio = c.duration > 0 ? static_cast<float>(std::clamp(seconds / c.duration, 0.0, 1.0)) : 0.0f;
	job.output = ozz::make_span(slot.locals);
	(void)job.Run();
	if (mirrored_by) {
		std::vector<LocalJoint> pose, mirrored(rig.joints.size());
		unpack(rig, ozz::make_span(std::as_const(slot.locals)), pose);
		mirrored_by->mirror(pose, mirrored);
		pack(rig, mirrored, ozz::make_span(slot.locals));
	}
	ozz::vector<ozz::math::Float4x4> models(rig.joints.size());
	ozz::animation::LocalToModelJob to_model;
	to_model.skeleton = rig.skeleton.get();
	to_model.input = ozz::make_span(std::as_const(slot.locals));
	to_model.output = ozz::make_span(models);
	(void)to_model.Run();
	auto out = std::make_shared<std::vector<JointMatrix>>(rig.joints.size());
	for (std::size_t i = 0; i < rig.joints.size(); ++i) {
		(*out)[i] = joint_matrix(models[static_cast<std::size_t>(rig.ozz_of[i])]);
	}
	return out;
}

Result<void> AnimationSystem::set_param(std::uint64_t entity, std::string_view name, double value)
{
	auto inst = impl_->graph_of(entity);
	if (!inst) {
		return inst.error();
	}
	auto& g = *inst.value()->graph;
	const int p = find_index(g.params, name);
	if (p < 0) {
		return fail(ErrorCode::NotFound, "the animation graph has no parameter '" + std::string(name) + "'");
	}
	if (g.params[static_cast<std::size_t>(p)].type != assets::AnimParamType::Float) {
		return fail(ErrorCode::InvalidArgument, "parameter '" + std::string(name) + "' is not a number");
	}
	if (!std::isfinite(value)) {
		return fail(ErrorCode::InvalidArgument, "parameter '" + std::string(name) + "' needs a finite number");
	}
	g.values[static_cast<std::size_t>(p)] = value;
	inst.value()->dirty = true;
	return {};
}

Result<void> AnimationSystem::set_param(std::uint64_t entity, std::string_view name, bool value)
{
	auto inst = impl_->graph_of(entity);
	if (!inst) {
		return inst.error();
	}
	auto& g = *inst.value()->graph;
	const int p = find_index(g.params, name);
	if (p < 0) {
		return fail(ErrorCode::NotFound, "the animation graph has no parameter '" + std::string(name) + "'");
	}
	if (g.params[static_cast<std::size_t>(p)].type != assets::AnimParamType::Bool) {
		return fail(ErrorCode::InvalidArgument, "parameter '" + std::string(name) + "' is not a bool");
	}
	g.values[static_cast<std::size_t>(p)] = value ? 1.0 : 0.0;
	return {};
}

Result<void> AnimationSystem::trigger(std::uint64_t entity, std::string_view name)
{
	auto inst = impl_->graph_of(entity);
	if (!inst) {
		return inst.error();
	}
	auto& g = *inst.value()->graph;
	const int p = find_index(g.params, name);
	if (p < 0) {
		return fail(ErrorCode::NotFound, "the animation graph has no parameter '" + std::string(name) + "'");
	}
	if (g.params[static_cast<std::size_t>(p)].type != assets::AnimParamType::Trigger) {
		return fail(ErrorCode::InvalidArgument, "parameter '" + std::string(name) + "' is not a trigger");
	}
	g.values[static_cast<std::size_t>(p)] = 1.0;
	return {};
}

Result<GraphParam> AnimationSystem::param(std::uint64_t entity, std::string_view name) const
{
	const auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	if (!inst->graph) {
		return fail(ErrorCode::NotFound, "the animator has no animation graph");
	}
	const auto& g = *inst->graph;
	const int p = find_index(g.params, name);
	if (p < 0) {
		return fail(ErrorCode::NotFound, "the animation graph has no parameter '" + std::string(name) + "'");
	}
	const auto i = static_cast<std::size_t>(p);
	return GraphParam{g.params[i].name, g.params[i].type, g.values[i]};
}

Result<void> AnimationSystem::set_state(std::uint64_t entity, std::string_view state, std::optional<double> blend_seconds)
{
	auto inst = impl_->graph_of(entity);
	if (!inst) {
		return inst.error();
	}
	auto& g = *inst.value()->graph;
	const int s = find_index(g.states, state);
	if (s < 0) {
		return fail(ErrorCode::NotFound, "the animation graph has no state '" + std::string(state) + "'");
	}
	const double blend = blend_seconds.value_or(inst.value()->graph_data->blend);
	if (!std::isfinite(blend) || blend < 0 || blend > 10) {
		return fail(ErrorCode::InvalidArgument, "a crossfade lasts 0 to 10 seconds");
	}
	if (g.stack.back().state == s) {
		return {};
	}
	push(g, make_entry(g, s), blend);
	inst.value()->dirty = true;
	return {};
}

Result<void> AnimationSystem::hold_graph(std::uint64_t entity, bool held)
{
	auto* inst = impl_->find(entity);
	if (!inst) {
		return fail(ErrorCode::NotFound, "the entity has no animator");
	}
	inst->graph_held = held;
	return {};
}

Pose place_joints(std::span<const int> parents, std::span<const JointMatrix> base, std::span<const std::optional<JointMatrix>> placed)
{
	const std::size_t n = parents.size();
	if (base.size() != n || placed.size() != n) {
		return nullptr;
	}
	auto out = std::make_shared<std::vector<JointMatrix>>(n);
	auto& m = *out;
	for (std::size_t j = 0; j < n; ++j) {
		const int parent = parents[j];
		if (placed[j]) {
			m[j] = *placed[j];
		} else if (parent >= 0 && static_cast<std::size_t>(parent) < j) {
			// Its transform relative to its parent, as the base pose has it, under where its parent is now.
			const auto p = static_cast<std::size_t>(parent);
			const auto widen = [](const JointMatrix& f) {
				Matrix d{};
				std::copy(f.begin(), f.end(), d.begin());
				return d;
			};
			const auto inverse = inverse_affine(widen(base[p]));
			if (!inverse) {
				m[j] = base[j];
				continue;
			}
			const Matrix local = multiply(*inverse, base[j]);
			JointMatrix narrow{};
			std::transform(local.begin(), local.end(), narrow.begin(), [](double v) { return static_cast<float>(v); });
			const Matrix now = multiply(widen(m[p]), narrow);
			std::transform(now.begin(), now.end(), m[j].begin(), [](double v) { return static_cast<float>(v); });
		} else {
			m[j] = base[j];
		}
	}
	return out;
}

namespace {

// A model-space joint transform as translation, rotation (x, y, z, w) and scale along its own axes. A mirrored one
// (negative determinant) keeps the mirror on its x scale. `sheared`: its axes are not at right angles (a joint under a
// parent scaled unevenly), so translation, rotation and scale do not make it again.
struct Split {
	std::array<double, 3> t{}, s{};
	std::array<double, 4> q{};
	bool mirrored = false, sheared = false;
};

Split split(const JointMatrix& m)
{
	Split out;
	out.t = {double(m[12]), double(m[13]), double(m[14])};
	std::array<std::array<double, 3>, 3> c{};
	for (std::size_t k = 0; k < 3; ++k) {
		c[k] = {double(m[4 * k]), double(m[4 * k + 1]), double(m[4 * k + 2])};
		out.s[k] = std::sqrt(c[k][0] * c[k][0] + c[k][1] * c[k][1] + c[k][2] * c[k][2]);
	}
	const double det = c[0][0] * (c[1][1] * c[2][2] - c[1][2] * c[2][1]) - c[1][0] * (c[0][1] * c[2][2] - c[0][2] * c[2][1]) +
					   c[2][0] * (c[0][1] * c[1][2] - c[0][2] * c[1][1]);
	out.mirrored = det < 0;
	if (out.mirrored) {
		out.s[0] = -out.s[0];
	}
	for (std::size_t k = 0; k < 3; ++k) {
		const double len = out.s[k];
		for (auto& v : c[k]) {
			v = len != 0 ? v / len : 0;
		}
	}
	const auto dot = [&](std::size_t i, std::size_t k) { return c[i][0] * c[k][0] + c[i][1] * c[k][1] + c[i][2] * c[k][2]; };
	out.sheared = !(out.s[0] != 0 && out.s[1] != 0 && out.s[2] != 0) || std::abs(dot(0, 1)) > 1e-4 || std::abs(dot(0, 2)) > 1e-4 ||
				  std::abs(dot(1, 2)) > 1e-4;
	// Rotation matrix (columns c) to a quaternion, from its largest component for precision.
	const double m00 = c[0][0], m11 = c[1][1], m22 = c[2][2];
	const double trace = m00 + m11 + m22;
	auto& q = out.q;
	if (trace > 0) {
		const double r = std::sqrt(1 + trace) * 2;
		q = {(c[1][2] - c[2][1]) / r, (c[2][0] - c[0][2]) / r, (c[0][1] - c[1][0]) / r, r / 4};
	} else if (m00 > m11 && m00 > m22) {
		const double r = std::sqrt(1 + m00 - m11 - m22) * 2;
		q = {r / 4, (c[1][0] + c[0][1]) / r, (c[2][0] + c[0][2]) / r, (c[1][2] - c[2][1]) / r};
	} else if (m11 > m22) {
		const double r = std::sqrt(1 + m11 - m00 - m22) * 2;
		q = {(c[1][0] + c[0][1]) / r, r / 4, (c[2][1] + c[1][2]) / r, (c[2][0] - c[0][2]) / r};
	} else {
		const double r = std::sqrt(1 + m22 - m00 - m11) * 2;
		q = {(c[2][0] + c[0][2]) / r, (c[2][1] + c[1][2]) / r, r / 4, (c[0][1] - c[1][0]) / r};
	}
	return out;
}

std::array<double, 4> slerp_short(std::array<double, 4> a, std::array<double, 4> b, double t)
{
	double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	if (dot < 0) {
		for (auto& v : b) {
			v = -v;
		}
		dot = -dot;
	}
	double wa = 1 - t, wb = t;
	if (dot < 0.9995) {
		const double angle = std::acos(std::min(dot, 1.0));
		const double s = std::sin(angle);
		wa = std::sin((1 - t) * angle) / s;
		wb = std::sin(t * angle) / s;
	}
	std::array<double, 4> q{};
	double len = 0;
	for (std::size_t k = 0; k < 4; ++k) {
		q[k] = wa * a[k] + wb * b[k];
		len += q[k] * q[k];
	}
	len = std::sqrt(len);
	for (auto& v : q) {
		v = len > 0 ? v / len : 0;
	}
	if (!(len > 0)) {
		q[3] = 1;
	}
	return q;
}

JointMatrix compose(const std::array<double, 3>& t, const std::array<double, 4>& q, const std::array<double, 3>& s)
{
	const double x = q[0], y = q[1], z = q[2], w = q[3];
	const double r[3][3] = {
		{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
		{2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
		{2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)},
	}; // r[k] is column k.
	JointMatrix m{};
	for (std::size_t k = 0; k < 3; ++k) {
		for (std::size_t i = 0; i < 3; ++i) {
			m[4 * k + i] = static_cast<float>(r[k][i] * s[k]);
		}
	}
	m[12] = static_cast<float>(t[0]);
	m[13] = static_cast<float>(t[1]);
	m[14] = static_cast<float>(t[2]);
	m[15] = 1;
	return m;
}

} // namespace

Pose blend_poses(const Pose& from, const Pose& to, double t)
{
	if (!from || !to || from == to || from->size() != to->size() || !(t < 1)) {
		return to;
	}
	// Nothing moved (a ragdoll at rest, a held clip): the pose itself, so a renderer has nothing new to upload.
	if (*from == *to) {
		return to;
	}
	if (!(t > 0)) {
		return from;
	}
	auto out = std::make_shared<std::vector<JointMatrix>>(to->size());
	for (std::size_t j = 0; j < to->size(); ++j) {
		const auto& a = (*from)[j];
		const auto& b = (*to)[j];
		if (a == b) {
			(*out)[j] = b;
			continue;
		}
		const Split sa = split(a), sb = split(b);
		// Sheared, flat, or mirrored at one end only: the matrices themselves lerped, so the joint still starts at `from`
		// and ends at `to` with no jump (a split would drop the shear, or pass the scale through 0).
		if (sa.sheared || sb.sheared || sa.mirrored != sb.mirrored) {
			for (std::size_t k = 0; k < 16; ++k) {
				(*out)[j][k] = static_cast<float>(double(a[k]) + (double(b[k]) - double(a[k])) * t);
			}
			continue;
		}
		std::array<double, 3> position{}, scale{};
		for (std::size_t k = 0; k < 3; ++k) {
			position[k] = sa.t[k] + (sb.t[k] - sa.t[k]) * t;
			scale[k] = sa.s[k] + (sb.s[k] - sa.s[k]) * t;
		}
		(*out)[j] = compose(position, slerp_short(sa.q, sb.q, t), scale);
	}
	return out;
}

Pose PoseBlend::at(const Pose& from, const Pose& to, double t)
{
	if (blended_ && from == from_ && to == to_ && t == t_) {
		return blended_;
	}
	from_ = from;
	to_ = to;
	t_ = t;
	blended_ = blend_poses(from, to, t);
	return blended_;
}

} // namespace engine::animation
