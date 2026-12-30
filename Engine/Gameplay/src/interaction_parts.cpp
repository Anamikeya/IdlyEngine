#include "interaction_parts.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace engine::gameplay {
namespace {

Quat4 unit(const Quat4& q)
{
	const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	return {q[0] / l, q[1] / l, q[2] / l, q[3] / l};
}
Quat4 of(const Quaternion& q) { return {q.x, q.y, q.z, q.w}; }
Vec3 turned(const Quat4& q, const Vec3& v)
{
	const Vec3 t{2 * (q[1] * v.z - q[2] * v.y), 2 * (q[2] * v.x - q[0] * v.z), 2 * (q[0] * v.y - q[1] * v.x)};
	return {v.x + q[3] * t.x + q[1] * t.z - q[2] * t.y, v.y + q[3] * t.y + q[2] * t.x - q[0] * t.z, v.z + q[3] * t.z + q[0] * t.y - q[1] * t.x};
}
Matrix16 matrix_of(const Transform& t)
{
	const Quat4 q = unit(of(t.rotation));
	const Vec3 x = turned(q, {t.scale.x, 0, 0}), y = turned(q, {0, t.scale.y, 0}), z = turned(q, {0, 0, t.scale.z});
	return {x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, z.x, z.y, z.z, 0, t.position.x, t.position.y, t.position.z, 1};
}
Matrix16 product(const Matrix16& a, const Matrix16& b)
{
	Matrix16 out{};
	for (std::size_t column = 0; column < 4; ++column) {
		for (std::size_t row = 0; row < 4; ++row) {
			for (std::size_t k = 0; k < 4; ++k) {
				out[4 * column + row] += a[4 * k + row] * b[4 * column + k];
			}
		}
	}
	return out;
}

} // namespace

double ease(double s)
{
	s = std::clamp(s, 0.0, 1.0);
	return s * s * (3 - 2 * s);
}
Quat4 operator*(const Quat4& a, const Quat4& b)
{
	return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
		a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
Quat4 from_euler(const assets::ObjectVector& degrees)
{
	constexpr double degree = std::numbers::pi / 180;
	const double cx = std::cos(degrees[0] * degree / 2), cy = std::cos(degrees[1] * degree / 2), cz = std::cos(degrees[2] * degree / 2);
	const double sx = std::sin(degrees[0] * degree / 2), sy = std::sin(degrees[1] * degree / 2), sz = std::sin(degrees[2] * degree / 2);
	return {sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz};
}
double length_of(const Matrix16& m, std::size_t column) { return std::hypot(m[4 * column], m[4 * column + 1], m[4 * column + 2]); }
Quat4 turn_of(const Matrix16& m)
{
	const double lx = length_of(m, 0), ly = length_of(m, 1), lz = length_of(m, 2);
	const double x0 = m[0] / lx, x1 = m[1] / lx, x2 = m[2] / lx, y0 = m[4] / ly, y1 = m[5] / ly, y2 = m[6] / ly, z0 = m[8] / lz, z1 = m[9] / lz, z2 = m[10] / lz;
	if (const double trace = x0 + y1 + z2; trace > 0) {
		return unit({y2 - z1, z0 - x2, x1 - y0, 1 + trace});
	}
	if (x0 > y1 && x0 > z2) {
		return unit({1 + x0 - y1 - z2, y0 + x1, z0 + x2, y2 - z1});
	}
	if (y1 > z2) {
		return unit({y0 + x1, 1 + y1 - x0 - z2, z1 + y2, z0 - x2});
	}
	return unit({z0 + x2, z1 + y2, 1 + z2 - x0 - y1, x1 - y0});
}

PartOffset offset_of(const assets::ObjectPose& pose) { return {pose.at, from_euler(pose.rotation)}; }
PartOffset between(const PartOffset& from, const PartOffset& to, double t)
{
	if (t <= 0 || from == to) {
		return from;
	}
	if (t >= 1) {
		return to;
	}
	PartOffset out;
	for (std::size_t i = 0; i < 3; ++i) {
		out.at[i] = from.at[i] + (to.at[i] - from.at[i]) * t;
	}
	if (from.turn == to.turn) {
		out.turn = from.turn;
		return out;
	}
	Quat4 b = to.turn;
	double cos = from.turn[0] * b[0] + from.turn[1] * b[1] + from.turn[2] * b[2] + from.turn[3] * b[3];
	if (cos < 0) {
		cos = -cos;
		for (double& v : b) {
			v = -v;
		}
	}
	double wa = 1 - t, wb = t;
	if (cos < 0.9999) {
		const double angle = std::acos(cos), s = std::sin(angle);
		wa = std::sin((1 - t) * angle) / s;
		wb = std::sin(t * angle) / s;
	}
	for (std::size_t i = 0; i < 4; ++i) {
		out.turn[i] = wa * from.turn[i] + wb * b[i];
	}
	out.turn = unit(out.turn);
	return out;
}

assets::ObjectVector turned_by(const Quat4& q, const assets::ObjectVector& v)
{
	const Vec3 out = turned(q, {v[0], v[1], v[2]});
	return {out.x, out.y, out.z};
}
PartOffset operator*(const PartOffset& a, const PartOffset& b)
{
	const auto way = turned_by(a.turn, b.at);
	return {{a.at[0] + way[0], a.at[1] + way[1], a.at[2] + way[2]}, unit(a.turn * b.turn)};
}
PartOffset undone(const PartOffset& a)
{
	const Quat4 back{-a.turn[0], -a.turn[1], -a.turn[2], a.turn[3]};
	const auto way = turned_by(back, a.at);
	return {{-way[0], -way[1], -way[2]}, back};
}
PartOffset in_world(const Matrix16& m, const PartOffset& local)
{
	PartOffset out;
	for (std::size_t row = 0; row < 3; ++row) {
		out.at[row] = m[row] * local.at[0] + m[4 + row] * local.at[1] + m[8 + row] * local.at[2] + m[12 + row];
	}
	out.turn = unit(turn_of(m) * local.turn);
	return out;
}
PartOffset out_of_world(const Matrix16& m, const PartOffset& world)
{
	const PartOffset frame{{m[12], m[13], m[14]}, turn_of(m)};
	PartOffset out = undone(frame) * world;
	for (std::size_t axis = 0; axis < 3; ++axis) {
		out.at[axis] /= length_of(m, axis);
	}
	return out;
}

Transform posed(const Transform& rest, const PartOffset& offset)
{
	if (offset == PartOffset{}) {
		return rest;
	}
	Transform out = rest;
	const Vec3 way = turned(of(rest.rotation), {offset.at[0] * rest.scale.x, offset.at[1] * rest.scale.y, offset.at[2] * rest.scale.z});
	out.position = {rest.position.x + way.x, rest.position.y + way.y, rest.position.z + way.z};
	const Quat4 q = unit(of(rest.rotation) * offset.turn);
	out.rotation = {q[0], q[1], q[2], q[3]};
	return out;
}
Transform rest_of(const Transform& now, const PartOffset& offset)
{
	if (offset == PartOffset{}) {
		return now;
	}
	Transform out = now;
	const Quat4 q = unit(of(now.rotation) * Quat4{-offset.turn[0], -offset.turn[1], -offset.turn[2], offset.turn[3]});
	out.rotation = {q[0], q[1], q[2], q[3]};
	const Vec3 way = turned(q, {offset.at[0] * now.scale.x, offset.at[1] * now.scale.y, offset.at[2] * now.scale.z});
	out.position = {now.position.x - way.x, now.position.y - way.y, now.position.z - way.z};
	return out;
}

Matrix16 world_with(const Scene& scene, EntityId entity, const PartPlaces& places)
{
	Matrix16 out{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	for (EntityId at = entity; at;) {
		const auto view = scene.view(at);
		if (!view) {
			break;
		}
		const auto other = std::ranges::find(places, at, &std::pair<EntityId, Transform>::first);
		out = product(matrix_of(other == places.end() ? view->transform() : other->second), out);
		at = view->parent();
	}
	return out;
}

} // namespace engine::gameplay
