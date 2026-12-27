#include "engine/gameplay/character_mover.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <span>

namespace engine::gameplay {
namespace {

using physics::MoverCapsule;
using physics::MoverPlane;
using physics::RaycastFilter;
using physics::ScenePhysics;
using V = physics::Vec3;

V operator+(V a, V b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
float dot(V a, V b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

constexpr std::size_t max_planes = 16;
// The mover sample's loop: at most five sweeps a tick, and a sweep shorter than a centimetre ends it.
constexpr int max_iterations = 5;
constexpr float tolerance = 0.01f;
// A step is measured from the feet, which rest up to Box3D's linear slop (5 mm) inside the ground.
constexpr float step_tolerance = 0.01f;

using Planes = std::array<MoverPlane, max_planes>;

struct Footing {
	bool grounded = false;
	V normal{0, 1, 0};
	V point;
	EntityId entity = 0;
};

// One tick's queries for one capsule.
struct Query {
	ScenePhysics& physics;
	MoverCapsule capsule;
	RaycastFilter filter;
	float walkable;    // cos(max_slope): the least normal.y of ground.
	float step_height;

	V lower_end() const { return capsule.a.y < capsule.b.y ? capsule.a : capsule.b; }
	float feet(V p) const { return p.y + lower_end().y - capsule.radius; }

	// Whether a touched surface can be stood on, and its normal. On an edge (of a step, of a ledge) the plane's normal is
	// that of the capsule's rounded bottom, not of the surface, so a short ray beside the touching point, away from the
	// capsule's axis, finds the surface itself. That ray also tells a slope too steep from an edge to stand on.
	bool ground(const MoverPlane& plane, V p, V& normal) const
	{
		if (plane.normal.y >= walkable) {
			normal = plane.normal;
			return true;
		}
		if (plane.normal.y <= 0.01f || plane.point.y - feet(p) > step_height) {
			return false;
		}
		const V axis = p + lower_end();
		V away{plane.point.x - axis.x, 0, plane.point.z - axis.z};
		const float flat = std::sqrt(away.x * away.x + away.z * away.z);
		if (flat < 1e-4f) {
			return false;
		}
		away = away * (0.02f / flat);
		const auto hit = physics.raycast({plane.point.x + away.x, plane.point.y + 0.05f, plane.point.z + away.z}, {0, -1, 0}, 0.1f, filter);
		if (hit && hit->normal.y >= walkable) {
			normal = hit->normal;
			return true;
		}
		return false;
	}

	Footing footing(V p) const
	{
		Planes planes;
		const std::size_t count = physics.collide_mover(p, capsule, filter, planes);
		Footing best;
		for (std::size_t i = 0; i < count; ++i) {
			V normal;
			// The most level of what it stands on.
			if (ground(planes[i], p, normal) && (!best.grounded || normal.y > best.normal.y)) {
				best = {true, normal, planes[i].point, EntityId(planes[i].user_key)};
			}
		}
		return best;
	}

	// The footing at most `snap` below p; found, p is on it.
	Footing below(V& p, float snap) const
	{
		const V down{0, -snap, 0};
		const float fraction = physics.cast_mover(p, capsule, down, filter);
		if (fraction < 1.0f) {
			const V snapped = p + down * fraction;
			if (const Footing found = footing(snapped); found.grounded) {
				p = snapped;
				return found;
			}
		}
		return {};
	}

	// Moves p towards p + delta, sliding along what it touches. Walking, surfaces too steep to stand on are walls: a
	// rounded capsule would otherwise ride up them. Returns the planes of the last sweep, whose pushes say what stopped it.
	std::size_t slide(V& p, V delta, bool walking, Planes& planes) const
	{
		const V target = p + delta;
		std::size_t count = 0;
		for (int i = 0; i < max_iterations; ++i) {
			count = physics.collide_mover(p, capsule, filter, planes);
			if (walking) {
				for (std::size_t k = 0; k < count; ++k) {
					V& n = planes[k].normal;
					V unused;
					if (n.y > 0.01f && !ground(planes[k], p, unused)) {
						const float flat = std::sqrt(n.x * n.x + n.z * n.z);
						if (flat > 1e-4f) n = {n.x / flat, 0, n.z / flat};
					}
				}
			}
			V move = physics::solve_planes(target - p, std::span<MoverPlane>(planes.data(), count));
			move = move * physics.cast_mover(p, capsule, move, filter);
			p = p + move;
			if (dot(move, move) < tolerance * tolerance) {
				break;
			}
		}
		return count;
	}

	// Up by step_height, across, then down onto what is there. It counts when that is ground at most step_height above
	// the feet were.
	std::optional<V> step_up(V start, V across, float snap, Planes& planes, std::size_t& count) const
	{
		V p = start;
		const V up{0, step_height, 0};
		p = p + up * physics.cast_mover(p, capsule, up, filter);
		count = slide(p, across, true, planes);
		const V down{0, -(step_height + snap), 0};
		const float fraction = physics.cast_mover(p, capsule, down, filter);
		if (fraction >= 1.0f) {
			return std::nullopt;
		}
		p = p + down * fraction;
		const Footing landed = footing(p);
		if (!landed.grounded || landed.point.y - feet(start) > step_height + step_tolerance) {
			return std::nullopt;
		}
		return p;
	}
};

Query query_for(ScenePhysics& physics, EntityId self, const MoverCapsule& capsule, const CharacterSettings& settings)
{
	// Ragdolls and debris are visual leftovers; the character walks through them. A slope of max_slope itself can be
	// walked (Milestone 11): a normal Box3D gives for exactly that angle can be a rounding below its cosine, so the limit
	// is a hundred-thousandth lower (under a thousandth of a degree).
	return {physics, capsule, {~std::uint64_t{0}, ~(physics::ragdoll_category | physics::debris_category), self},
		float(std::cos(settings.max_slope * std::numbers::pi / 180)) - 1e-5f, float(std::max(settings.step_height, 0.0))};
}

} // namespace

double facing_of_view(double view_yaw) noexcept { return std::remainder(view_yaw + std::numbers::pi, 2 * std::numbers::pi); }
double view_of_facing(double facing) noexcept { return std::remainder(facing + std::numbers::pi, 2 * std::numbers::pi); }

HeldPose step_held(V position, double facing, V to, double to_facing, double speed, double turn_rate, double dt) noexcept
{
	HeldPose next{to, std::remainder(to_facing, 2 * std::numbers::pi), true};
	const double x = double(position.x), y = double(position.y), z = double(position.z);
	const double dx = double(to.x) - x, dy = double(to.y) - y, dz = double(to.z) - z;
	const double left = std::hypot(dx, dy, dz), most = speed * dt;
	if (left > most) {
		const double share = most / left;
		next.position = {float(x + dx * share), float(y + dy * share), float(z + dz * share)};
		next.arrived = false;
	}
	const double turn = std::remainder(to_facing - facing, 2 * std::numbers::pi), most_turn = turn_rate * dt;
	if (std::abs(turn) > most_turn) {
		next.facing = std::remainder(facing + std::copysign(most_turn, turn), 2 * std::numbers::pi);
		next.arrived = false;
	}
	return next;
}

double approach_speed(double left, double speed, double acceleration, double dt) noexcept
{
	return std::min({speed, std::sqrt(std::max(acceleration * left, 0.0)), left / dt});
}

CharacterMover::CharacterMover(CharacterSettings settings, double yaw) : settings_(settings)
{
	state_.yaw = yaw;
}

void CharacterMover::tick(ScenePhysics& physics, EntityId self, V position, V wish, bool jump, double dt)
{
	auto& s = state_;
	s.position = position;
	s.jumped = s.stepped = false;
	const auto capsule = physics.character_capsule(self);
	if (!capsule || !(dt > 0)) {
		return;
	}
	const float h = float(dt);
	const Query q = query_for(physics, self, *capsule, settings_);

	// A jump needs the ground, or to have left it less than coyote_time ago; a press waits jump_buffer for the ground.
	const bool was_grounded = s.grounded;
	s.coyote = was_grounded ? settings_.coyote_time : std::max(s.coyote - dt, 0.0);
	s.buffer = jump ? settings_.jump_buffer : std::max(s.buffer - dt, 0.0);
	const bool jumped = (jump || s.buffer > 0) && (was_grounded || s.coyote > 0);

	// Horizontally towards the wanted velocity, less sharply in the air. In the air with no wish it keeps its momentum:
	// braking there would also hold it back sliding down a slope too steep to stand on.
	V v = s.velocity;
	const bool steering = was_grounded || wish.x != 0 || wish.z != 0;
	const double rate = settings_.acceleration * (was_grounded ? 1.0 : settings_.air_control) * dt;
	const float dx = wish.x - v.x, dz = wish.z - v.z, gap = std::sqrt(dx * dx + dz * dz);
	const float share = !steering ? 0.0f : double(gap) > rate ? float(rate) / gap : 1.0f;
	v.x += dx * share;
	v.z += dz * share;

	// Vertically: nothing while walking, which keeps to the ground by snapping; gravity otherwise.
	const float g = -physics.config().gravity.y * float(settings_.gravity_scale);
	float vy0 = was_grounded ? 0.0f : v.y;
	if (jumped) {
		vy0 = std::sqrt(2 * std::max(g, 0.0f) * float(std::max(settings_.jump_height, 0.0)));
		s.buffer = s.coyote = 0;
	}
	const bool walking = was_grounded && !jumped;
	const float vy1 = walking ? 0.0f : std::max(vy0 - g * h, -float(settings_.terminal_speed));
	v.y = vy1;
	// The mean of the two is the arc constant gravity draws exactly, so a jump rises jump_height.
	const float rise = 0.5f * (vy0 + vy1) * h;

	// Riding: what it stands on carries it (position only).
	V carry;
	if (was_grounded && s.ground != 0) {
		if (const auto body = physics.body_state(s.ground); body && body->type != physics::BodyType::Static) {
			carry = body->linear_velocity * h;
		}
	}

	const V start = position;
	// The ground's vertical carry waits until the footing is found (below): the queries see the ground where it is
	// before its step, so carried up first the character would be off it and snap back down, and the step would then
	// move the ground into it.
	const V delta{v.x * h + carry.x, rise, v.z * h + carry.z};
	V p = start;
	Planes planes;
	std::size_t count = q.slide(p, delta, walking, planes);

	// Blocked while walking: perhaps a step.
	const float wanted = std::sqrt(delta.x * delta.x + delta.z * delta.z);
	if (walking && wanted > 1e-4f && q.step_height > 0) {
		const auto progress = [&](V at) { return ((at.x - start.x) * delta.x + (at.z - start.z) * delta.z) / wanted; };
		const float plain = progress(p);
		if (plain < 0.9f * wanted) {
			Planes raised;
			std::size_t raised_count = 0;
			const auto stepped = q.step_up(start, {delta.x, 0, delta.z}, float(std::max(settings_.snap_distance, 0.0)), raised, raised_count);
			if (stepped && progress(*stepped) > plain + 0.001f) {
				p = *stepped;
				planes = raised;
				count = raised_count;
				s.stepped = true;
			}
		}
	}

	// Going down slopes and steps, keep to the ground.
	Footing footing = q.footing(p);
	if (walking && !footing.grounded && settings_.snap_distance > 0) {
		if (const Footing below = q.below(p, float(settings_.snap_distance)); below.grounded) {
			footing = below;
		}
	}

	// Still on what carries it: up as far as nothing above stops it; down with it, which is under the character and goes
	// as far (a cast down would stop on it at once).
	if (footing.grounded && footing.entity == s.ground && carry.y != 0) {
		if (carry.y > 0) {
			const V up{0, carry.y, 0};
			p = p + up * physics.cast_mover(p, *capsule, up, q.filter);
		} else {
			p.y += carry.y;
		}
	}

	// Push what it ran into, as the mover sample does, but with at most push_force: the character's own body does not
	// touch dynamic bodies (ScenePhysics::set_character).
	const float most = float(settings_.push_force * dt);
	for (std::size_t i = 0; i < count && most > 0; ++i) {
		const MoverPlane& plane = planes[i];
		if (!plane.dynamic || plane.user_key == 0) {
			continue;
		}
		const auto body = physics.body_state(EntityId(plane.user_key));
		if (!body || body->type != physics::BodyType::Dynamic) {
			continue;
		}
		const V into = plane.normal * -1.0f;
		const float approach = dot(body->linear_velocity - v, into);
		const float impulse = std::min(std::max(-body->mass * approach, 0.0f), most);
		if (impulse > 0) {
			physics.apply_impulse(EntityId(plane.user_key), into * impulse, plane.point);
		}
	}

	// What stopped it takes that part of the velocity away.
	v = physics::clip_vector(v, std::span<const MoverPlane>(planes.data(), count));
	if (footing.grounded && v.y < 0) {
		v.y = 0;
	}

	// Turn towards where it goes, unless it keeps its facing.
	const float flat = std::sqrt(v.x * v.x + v.z * v.z);
	if (settings_.turn && flat > 0.1f && settings_.turn_rate > 0) {
		const double turn = std::remainder(std::atan2(double(v.x), double(v.z)) - s.yaw, 2 * std::numbers::pi);
		const double most_turn = settings_.turn_rate * dt;
		s.yaw = std::remainder(s.yaw + std::clamp(turn, -most_turn, most_turn), 2 * std::numbers::pi);
	}

	s.position = p;
	s.velocity = v;
	s.grounded = footing.grounded;
	s.air_time = footing.grounded ? 0.0 : s.air_time + dt;
	s.ground_normal = footing.normal;
	s.ground = footing.grounded ? footing.entity : 0;
	s.jumped = jumped;
}

void CharacterMover::teleport(V position)
{
	auto& s = state_;
	s.position = position;
	s.velocity = {};
	s.ground_normal = {0, 1, 0};
	s.coyote = s.buffer = 0;
	s.grounded = false;
	s.air_time = 0;
	s.ground = 0;
	s.jumped = s.stepped = false;
}

void CharacterMover::hold(V position, V velocity, double facing)
{
	teleport(position);
	state_.velocity = velocity;
	state_.grounded = true;
	if (settings_.turn) {
		state_.yaw = facing;
	}
}

void CharacterMover::let_go(ScenePhysics& physics, EntityId self, V position)
{
	teleport(position);
	const auto capsule = physics.character_capsule(self);
	if (!capsule) {
		return;
	}
	// On the ground its next tick walks and keeps to it, with no tick of falling between. In the air it falls, and Jump
	// has nothing to jump from.
	const Query q = query_for(physics, self, *capsule, settings_);
	state_.grounded = q.footing(position).grounded || (settings_.snap_distance > 0 && q.below(position, float(settings_.snap_distance)).grounded);
}

} // namespace engine::gameplay
