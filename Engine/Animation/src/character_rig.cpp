#include "engine/animation/character_rig.h"

#include "joint_math.h"

#include <cctype>
#include <optional>
#include <string_view>

namespace engine::animation {
namespace {

using namespace detail;

// A mirror along the character's middle turns points and rotations over in x.
Vec mirrored(const Vec& v) { return {-v[0], v[1], v[2]}; }
Quaternion mirrored(const Quaternion& q) { return {q[0], -q[1], -q[2], q[3]}; }

Vec wide(const std::array<float, 3>& v) { return {double(v[0]), double(v[1]), double(v[2])}; }
bool finite(const Vec& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

struct Partner {
	std::optional<std::size_t> joint; // None: the joint is in the middle.
	bool missing = false;             // Its name ends in a side's mark, and the other side has no such joint.
};

// The joint whose name differs only in the side's mark. A mark counts anywhere in the name, but only one at the end
// ("hand.L") makes a joint without a partner an error: "DEF.Leg" is no left side.
Partner partner_of(const Rig& rig, const std::string& name, const std::string& mark, const std::string& other)
{
	Partner out;
	for (std::size_t at = name.rfind(mark); at != std::string::npos; at = at > 0 ? name.rfind(mark, at - 1) : std::string::npos) {
		std::string swapped = name;
		swapped.replace(at, mark.size(), other);
		if (const auto found = rig.find_joint(swapped)) {
			out.joint = found;
			return out;
		}
		out.missing = out.missing || at + mark.size() == name.size();
	}
	return out;
}

} // namespace

Result<std::shared_ptr<const CharacterRig>> CharacterRig::build(std::shared_ptr<const Rig> rig, const CharacterSpec& spec)
{
	if (!rig) {
		return fail(ErrorCode::InvalidArgument, "a character needs a skeleton");
	}
	if (spec.left_mark.empty() || spec.right_mark.empty() || spec.left_mark == spec.right_mark) {
		return fail(ErrorCode::InvalidArgument, "a character needs two different marks for its left and right joints");
	}
	const std::size_t count = rig->joint_count();
	std::shared_ptr<CharacterRig> out(new CharacterRig());
	const auto upper = rig->find_joint(spec.upper_body);
	if (!upper) {
		return fail(ErrorCode::NotFound, "the upper body's joint '" + spec.upper_body + "' is not in the skeleton");
	}
	out->upper_body_ = *upper;
	out->in_upper_body_.assign(count, false);
	out->partner_.resize(count);
	for (std::size_t j = 0; j < count; ++j) {
		const int parent = rig->joint_parent(j);
		out->in_upper_body_[j] = j == *upper || (parent >= 0 && out->in_upper_body_[static_cast<std::size_t>(parent)]);
		auto other = partner_of(*rig, rig->joint_name(j), spec.left_mark, spec.right_mark);
		if (!other.joint) {
			const auto back = partner_of(*rig, rig->joint_name(j), spec.right_mark, spec.left_mark);
			other.joint = back.joint;
			other.missing = other.missing || back.missing;
		}
		if (!other.joint && other.missing) {
			return fail(ErrorCode::NotFound, "joint '" + rig->joint_name(j) + "' has no partner on the other side");
		}
		out->partner_[j] = other.joint.value_or(j);
	}
	const auto parent_of = [&](std::size_t j) { return rig->joint_parent(j); };
	for (std::size_t j = 0; j < count; ++j) {
		const std::size_t p = out->partner_[j];
		const int up = parent_of(j), across = parent_of(p);
		if (out->partner_[p] != j || (up < 0) != (across < 0) ||
			(up >= 0 && out->partner_[static_cast<std::size_t>(up)] != static_cast<std::size_t>(across))) {
			return fail(ErrorCode::InvalidArgument, "joints '" + rig->joint_name(j) + "' and '" + rig->joint_name(p) +
				"' do not hang on joints that are each other's partners");
		}
	}
	// The rest pose apart, joint by joint, and how each joint's axes lie to its partner's seen in the mirror.
	const auto& rest = *rig->rest_pose();
	out->rest_.resize(count);
	out->axes_.resize(count);
	for (std::size_t j = 0; j < count; ++j) {
		const Quaternion own = rotation_of(rest[j]);
		out->axes_[j] = detail::multiply(conjugate(mirrored(rotation_of(rest[out->partner_[j]]))), own);
		auto& local = out->rest_[j];
		if (const int up = parent_of(j); up >= 0) {
			const auto& above = rest[static_cast<std::size_t>(up)];
			const Quaternion back = conjugate(rotation_of(above));
			const double size = std::max(scale_of(above), 1e-12);
			local.rotation = detail::multiply(back, own);
			local.translation = scaled(rotate(back, sub(position_of(rest[j]), position_of(above))), 1 / size);
			local.scale.fill(scale_of(rest[j]) / size);
		} else {
			local.rotation = own;
			local.translation = position_of(rest[j]);
			local.scale.fill(scale_of(rest[j]));
		}
	}

	const auto above = [&](std::size_t ancestor, std::size_t joint) {
		for (int j = parent_of(joint); j >= 0; j = parent_of(static_cast<std::size_t>(j))) {
			if (static_cast<std::size_t>(j) == ancestor) {
				return true;
			}
		}
		return false;
	};
	auto& left = out->left_;
	const std::string* names[] = {&spec.left.upper, &spec.left.fore, &spec.left.hand};
	std::size_t* joints[] = {&left.upper, &left.fore, &left.hand};
	for (std::size_t k = 0; k < 3; ++k) {
		const auto found = rig->find_joint(*names[k]);
		if (!found) {
			return fail(ErrorCode::NotFound, "the arm's joint '" + *names[k] + "' is not in the skeleton");
		}
		if (out->partner_[*found] == *found) {
			return fail(ErrorCode::InvalidArgument, "the arm's joint '" + *names[k] + "' has no partner on the other side");
		}
		*joints[k] = *found;
	}
	if (!above(left.upper, left.fore) || !above(left.fore, left.hand)) {
		return fail(ErrorCode::InvalidArgument, "an arm's joints must each be above the next");
	}
	const Vec bend = wide(spec.left.bend_axis), palm = wide(spec.left.palm);
	const Vec fingers = unit(wide(spec.left.fingers));
	const Vec faces = wide(spec.left.palm_faces);
	const Vec back = unit(sub(scaled(fingers, dot(faces, fingers)), faces)); // Square to the fingers.
	if (!finite(bend) || !finite(palm) || !finite(fingers) || !finite(faces) || !(length(bend) > 1e-6) || !(length(fingers) > 0.5) ||
		!(length(back) > 0.5)) {
		return fail(ErrorCode::InvalidArgument, "an arm needs a bend axis, a palm point, and a palm that faces across its fingers");
	}
	// The grip frame: fingers along -Z, the back of the hand +Y.
	const auto grip_of = [](const Vec& along, const Vec& up) {
		const Vec z = scaled(along, -1);
		return from_axes(cross(up, z), up, z);
	};
	const auto length_of = [&](const Arm& arm) {
		return length(sub(position_of(rest[arm.fore]), position_of(rest[arm.upper]))) +
			length(sub(position_of(rest[arm.hand]), position_of(rest[arm.fore])));
	};
	left.bend_axis = unit(bend);
	left.palm = palm;
	left.grip = grip_of(fingers, back);
	left.length = length_of(left);
	auto& right = out->right_;
	right.upper = out->partner_[left.upper];
	right.fore = out->partner_[left.fore];
	right.hand = out->partner_[left.hand];
	if (!(position_of(rest[left.upper])[0] > position_of(rest[right.upper])[0])) {
		return fail(ErrorCode::InvalidArgument, "the left arm must be on the model's +X side, as of a person who faces +Z");
	}
	// The left arm's vectors, seen in the mirror, in the right joints' own axes. A turn's axis points the other way in a mirror.
	const auto across = [&](std::size_t joint, const Vec& v) { return rotate(conjugate(out->axes_[joint]), mirrored(v)); };
	right.bend_axis = scaled(across(right.fore, left.bend_axis), -1);
	right.palm = across(right.hand, left.palm);
	right.grip = grip_of(across(right.hand, fingers), across(right.hand, back));
	right.length = length_of(right);
	out->rig_ = std::move(rig);
	return std::shared_ptr<const CharacterRig>(std::move(out));
}

void CharacterRig::mirror(std::span<const LocalJoint> pose, std::span<LocalJoint> out) const
{
	if (pose.size() != partner_.size() || out.size() != partner_.size()) {
		return;
	}
	for (std::size_t j = 0; j < partner_.size(); ++j) {
		const std::size_t p = partner_[j];
		const int up = rig_->joint_parent(j);
		// Model space: this joint's rotation is its partner's in the mirror, times `axes_`. Both parents' cancel but for theirs.
		const Quaternion from_parent = up >= 0 ? conjugate(axes_[static_cast<std::size_t>(up)]) : Quaternion{0, 0, 0, 1};
		out[j].rotation = normalized(detail::multiply(detail::multiply(from_parent, mirrored(pose[p].rotation)), axes_[j]));
		// How far the partner is from its rest, so a rig whose sides differ a little keeps its own bones.
		out[j].translation = add(rest_[j].translation, rotate(from_parent, mirrored(sub(pose[p].translation, rest_[p].translation))));
		out[j].scale = pose[p].scale;
	}
}

ReachCheck check_reach(const CharacterRig& character, const Pose& pose, const Matrix& world, Hand hand, const HandTarget& grip)
{
	ReachCheck out;
	if (!pose || pose->size() != character.rig()->joint_count()) {
		return out;
	}
	const Arm& arm = character.arm(hand);
	const auto& joints = *pose;
	const double entity_scale = scale_of(world), size = entity_scale * scale_of(joints[arm.hand]);
	const auto placed = [&](std::size_t joint) { return apply(world, position_of(joints[joint]), 1); };
	const Vec shoulder = placed(arm.upper), elbow = placed(arm.fore), wrist = placed(arm.hand);
	const double upper = length(sub(elbow, shoulder)), fore = length(sub(wrist, elbow));
	double last = fore; // From the elbow to what has to arrive: the wrist, or the palm of a hand held as it is.
	if (grip.rotation) {
		const Quaternion turned = detail::multiply(normalized(*grip.rotation), conjugate(arm.grip));
		const Vec wanted = sub(grip.point, scaled(rotate(turned, arm.palm), size));
		out.distance = length(sub(wanted, shoulder));
		out.arm = upper + fore;
	} else {
		out.distance = length(sub(grip.point, shoulder));
		const Vec to_wrist = sub(wrist, elbow);
		const Vec palm = scaled(rotate(detail::multiply(rotation_of(world), rotation_of(joints[arm.hand])), arm.palm), size);
		last = length(add(to_wrist, palm));
		out.arm = length(add(scaled(unit(to_wrist), upper + fore), palm));
	}
	// What the solver leaves: it slows down over the arm's last part (as ozz's `soften` does), and a folded arm is as short as
	// its two bones differ.
	const double slow = (upper + fore) * (1 - reach_soften), from = out.arm - slow;
	if (out.distance > from) {
		const double t = 3 / ((out.distance - from) / slow + 3);
		out.miss = out.distance - (out.arm - slow * t * t * t * t);
	} else {
		out.miss = std::max(std::abs(upper - last) - out.distance, 0.0);
	}
	const double inner = (upper * upper + last * last - out.distance * out.distance) / std::max(2 * upper * last, 1e-12);
	out.bend = 180 - std::acos(std::clamp(inner, -1.0, 1.0)) * 180 / 3.14159265358979323846;
	out.reaches = out.miss <= reach_tolerance && out.bend <= elbow_limit;
	return out;
}

} // namespace engine::animation
