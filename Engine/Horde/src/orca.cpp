// Reciprocal avoidance for the horde (Milestone 12, slice 6). See orca.h.
#include <engine/horde/orca.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace engine::horde {

namespace {

constexpr float tiny = 1e-5f;

float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.z * b.z; }
float cross(Vec2 a, Vec2 b) { return a.x * b.z - a.z * b.x; }

// The velocities left of a line through `point` along the unit `along` are allowed.
struct Side {
	Vec2 point, along;
};
using Sides = std::array<Side, orca_neighbours>;

// The best velocity on the edge of sides[at], within the circle and all sides before it. With `furthest` the best is the one
// furthest along `wanted`, a unit vector; else the one nearest `wanted`.
bool on_edge(const Sides &sides, std::size_t at, float radius, Vec2 wanted, bool furthest, Vec2 &out)
{
	const Side &side = sides[at];
	const float middle = dot(side.point, side.along);
	const float inside = middle * middle + radius * radius - dot(side.point, side.point);
	if (inside < 0) return false; // The edge misses the circle.
	const float half = std::sqrt(inside);
	float low = -middle - half, high = -middle + half;
	for (std::size_t i = 0; i < at; ++i) {
		const float below = cross(side.along, sides[i].along), above = cross(sides[i].along, side.point - sides[i].point);
		if (std::abs(below) <= tiny) {
			if (above < 0) return false; // Parallel, and all of it ruled out.
			continue;
		}
		const float t = above / below;
		if (below >= 0) high = std::min(high, t);
		else low = std::max(low, t);
		if (low > high) return false;
	}
	const float t = furthest ? (dot(wanted, side.along) > 0 ? high : low) : std::clamp(dot(side.along, wanted - side.point), low, high);
	out = side.point + side.along * t;
	return true;
}

// Takes the sides one after another; how many could be kept to, which is `count` when all were.
std::size_t within(const Sides &sides, std::size_t count, float radius, Vec2 wanted, bool furthest, Vec2 &out)
{
	if (furthest) {
		out = wanted * radius;
	} else if (dot(wanted, wanted) > radius * radius) {
		out = wanted * (radius / std::sqrt(dot(wanted, wanted)));
	} else {
		out = wanted;
	}
	for (std::size_t i = 0; i < count; ++i) {
		if (cross(sides[i].along, sides[i].point - out) <= 0) continue;
		const Vec2 before = out;
		if (!on_edge(sides, i, radius, wanted, furthest, out)) {
			out = before;
			return i;
		}
	}
	return count;
}

// No velocity keeps to all of them: the one that breaks the worst broken one least.
void least_bad(const Sides &sides, std::size_t count, std::size_t from, float radius, Vec2 &out)
{
	float worst = 0;
	for (std::size_t i = from; i < count; ++i) {
		if (cross(sides[i].along, sides[i].point - out) <= worst) continue;
		Sides between;
		std::size_t made = 0;
		for (std::size_t j = 0; j < i; ++j) {
			Side s;
			const float turn = cross(sides[i].along, sides[j].along);
			if (std::abs(turn) <= tiny) {
				if (dot(sides[i].along, sides[j].along) > 0) continue; // The same way: neither is worse than the other.
				s.point = (sides[i].point + sides[j].point) * 0.5f;
			} else {
				s.point = sides[i].point + sides[i].along * (cross(sides[j].along, sides[i].point - sides[j].point) / turn);
			}
			const Vec2 along = sides[j].along - sides[i].along;
			const float l = length(along);
			if (l <= tiny) continue;
			s.along = along * (1 / l);
			between[made++] = s;
		}
		const Vec2 before = out;
		// It can fail by rounding alone; then the velocity so far is as good.
		if (within(between, made, radius, {-sides[i].along.z, sides[i].along.x}, true, out) < made) out = before;
		worst = cross(sides[i].along, sides[i].point - out);
	}
}

} // namespace

Vec2 orca_velocity(Vec2 velocity, Vec2 wanted, float most_speed, std::span<const OrcaNeighbour> neighbours, float horizon, float part)
{
	Sides sides;
	const std::size_t count = std::min(neighbours.size(), orca_neighbours);
	for (std::size_t k = 0; k < count; ++k) {
		const OrcaNeighbour &n = neighbours[k];
		const Vec2 closing = velocity - n.velocity;
		const float apart_sq = dot(n.offset, n.offset), reach_sq = n.reach * n.reach;
		Vec2 change;
		Side &side = sides[k];
		const bool touching = apart_sq <= reach_sq;
		// The velocities that lead to touching are a cone, cut off by a circle at its tip.
		const float scale = 1 / (touching ? part : horizon);
		const Vec2 from_tip = closing - n.offset * scale;
		const float from_tip_sq = dot(from_tip, from_tip), towards = dot(from_tip, n.offset);
		if (touching || (towards < 0 && towards * towards > reach_sq * from_tip_sq)) {
			const float l = std::sqrt(from_tip_sq);
			const Vec2 out = l > tiny ? from_tip * (1 / l) : Vec2{1, 0};
			side.along = {out.z, -out.x};
			change = out * (n.reach * scale - l);
		} else {
			const float leg = std::sqrt(apart_sq - reach_sq);
			if (cross(n.offset, from_tip) > 0) {
				side.along = Vec2{n.offset.x * leg - n.offset.z * n.reach, n.offset.x * n.reach + n.offset.z * leg} * (1 / apart_sq);
			} else {
				side.along = Vec2{n.offset.x * leg + n.offset.z * n.reach, -n.offset.x * n.reach + n.offset.z * leg} * (-1 / apart_sq);
			}
			change = side.along * dot(closing, side.along) - closing;
		}
		side.point = velocity + change * n.share;
	}
	Vec2 out;
	const std::size_t kept = within(sides, count, most_speed, wanted, false, out);
	if (kept < count) least_bad(sides, count, kept, most_speed, out);
	return out;
}

} // namespace engine::horde
