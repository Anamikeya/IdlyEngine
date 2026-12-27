#pragma once

// Quaternions (x, y, z, w) and vectors in doubles for the action layer: mirrored clips, joint masks and hands. Inside the
// library only.

#include "engine/animation/animation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace engine::animation::detail {

// A reaching arm slows down over its last 3 % instead of snapping straight: at full stretch it is 5 mm short on a 0.55 m arm.
inline constexpr double reach_soften = 0.97;

using Vec = std::array<double, 3>;
using Quaternion = std::array<double, 4>;

inline Vec add(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec scaled(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(const Vec& a, const Vec& b)
{
	return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline double length(const Vec& a) { return std::sqrt(dot(a, a)); }
// Unit length, or `otherwise` when it has none.
inline Vec unit(const Vec& a, const Vec& otherwise = {0, 0, 0})
{
	const double l = length(a);
	return l > 1e-9 ? scaled(a, 1 / l) : otherwise;
}
inline Vec mix(const Vec& a, const Vec& b, double t) { return add(a, scaled(sub(b, a), t)); }

inline Quaternion normalized(const Quaternion& q)
{
	const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	return l > 1e-12 ? Quaternion{q[0] / l, q[1] / l, q[2] / l, q[3] / l} : Quaternion{0, 0, 0, 1};
}
inline Quaternion conjugate(const Quaternion& q) { return {-q[0], -q[1], -q[2], q[3]}; }
inline Quaternion multiply(const Quaternion& a, const Quaternion& b)
{
	return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
		a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
inline Vec rotate(const Quaternion& q, const Vec& v)
{
	const Vec u{q[0], q[1], q[2]};
	const Vec t = scaled(cross(u, v), 2);
	return add(add(v, scaled(t, q[3])), cross(u, t));
}
// The way from `a` to `b` (shorter side), `a` itself at 0 and `b` at 1.
inline Quaternion slerped(const Quaternion& a, Quaternion b, double t)
{
	if (!(t > 0)) {
		return a;
	}
	if (t >= 1) {
		return b;
	}
	double d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	if (d < 0) {
		d = -d;
		for (auto& v : b) {
			v = -v;
		}
	}
	double wa = 1 - t, wb = t;
	if (d < 0.9999) {
		const double angle = std::acos(std::min(d, 1.0)), s = std::sin(angle);
		wa = std::sin((1 - t) * angle) / s;
		wb = std::sin(t * angle) / s;
	}
	return normalized({wa * a[0] + wb * b[0], wa * a[1] + wb * b[1], wa * a[2] + wb * b[2], wa * a[3] + wb * b[3]});
}
// The smallest turn that takes unit vector `a` to unit vector `b`.
inline Quaternion between(const Vec& a, const Vec& b)
{
	const double d = dot(a, b);
	if (d < -0.999999) {
		// Opposite: half a turn about anything square to them.
		const Vec side = unit(cross(a, std::abs(a[0]) < 0.9 ? Vec{1, 0, 0} : Vec{0, 1, 0}));
		return {side[0], side[1], side[2], 0};
	}
	const Vec c = cross(a, b);
	return normalized({c[0], c[1], c[2], 1 + d});
}
// The rotation whose axes are these three unit vectors, at right angles and right-handed.
inline Quaternion from_axes(const Vec& x, const Vec& y, const Vec& z)
{
	const double trace = x[0] + y[1] + z[2];
	if (trace > 0) {
		const double r = std::sqrt(1 + trace) * 2;
		return normalized({(y[2] - z[1]) / r, (z[0] - x[2]) / r, (x[1] - y[0]) / r, r / 4});
	}
	if (x[0] > y[1] && x[0] > z[2]) {
		const double r = std::sqrt(1 + x[0] - y[1] - z[2]) * 2;
		return normalized({r / 4, (y[0] + x[1]) / r, (z[0] + x[2]) / r, (y[2] - z[1]) / r});
	}
	if (y[1] > z[2]) {
		const double r = std::sqrt(1 + y[1] - x[0] - z[2]) * 2;
		return normalized({(y[0] + x[1]) / r, r / 4, (z[1] + y[2]) / r, (z[0] - x[2]) / r});
	}
	const double r = std::sqrt(1 + z[2] - x[0] - y[1]) * 2;
	return normalized({(z[0] + x[2]) / r, (z[1] + y[2]) / r, r / 4, (x[1] - y[0]) / r});
}

// Of a joint's or an entity's matrix (column-major), whose scale is the same on every axis.
template <typename Matrix16> Vec position_of(const Matrix16& m) { return {double(m[12]), double(m[13]), double(m[14])}; }
template <typename Matrix16> double scale_of(const Matrix16& m)
{
	return length({double(m[0]), double(m[1]), double(m[2])});
}
template <typename Matrix16> Quaternion rotation_of(const Matrix16& m)
{
	return from_axes(unit({double(m[0]), double(m[1]), double(m[2])}, {1, 0, 0}), unit({double(m[4]), double(m[5]), double(m[6])}, {0, 1, 0}),
		unit({double(m[8]), double(m[9]), double(m[10])}, {0, 0, 1}));
}
template <typename Matrix16> Vec apply(const Matrix16& m, const Vec& p, double w)
{
	Vec out{};
	for (std::size_t r = 0; r < 3; ++r) {
		out[r] = double(m[r]) * p[0] + double(m[4 + r]) * p[1] + double(m[8 + r]) * p[2] + double(m[12 + r]) * w;
	}
	return out;
}

} // namespace engine::animation::detail
