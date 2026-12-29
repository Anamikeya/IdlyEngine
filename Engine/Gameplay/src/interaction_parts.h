#pragma once
// Where the parts of an object are (Milestone 14, slice 2c): a pose of an object file is a shift and a turn from where the part was
// authored, in the part's own axes. Only the sums; who moves what and when is in interactions.cpp.

#include <engine/assets/object_file.h>
#include <engine/scene/Scene.hpp>

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace engine::gameplay {

using Quat4 = std::array<double, 4>; // x, y, z, w.
using Matrix16 = std::array<double, 16>; // By columns, as WorldTransform has it.

[[nodiscard]] double ease(double s); // 0 to 1, slow at both ends.
[[nodiscard]] Quat4 operator*(const Quat4& a, const Quat4& b);
[[nodiscard]] Quat4 from_euler(const assets::ObjectVector& degrees); // As Quat.from_euler() has them.
[[nodiscard]] Quat4 turn_of(const Matrix16& m);
[[nodiscard]] double length_of(const Matrix16& m, std::size_t column);

struct PartOffset {
	assets::ObjectVector at{};
	Quat4 turn{0, 0, 0, 1};
	friend bool operator==(const PartOffset&, const PartOffset&) = default;
};
[[nodiscard]] PartOffset offset_of(const assets::ObjectPose& pose);
// `t` of the way from one to the other, turning the shorter way round.
[[nodiscard]] PartOffset between(const PartOffset& from, const PartOffset& to, double t);
// Something that has `b` in the axes of `a`, both without a scale; and the offset that undoes one.
[[nodiscard]] PartOffset operator*(const PartOffset& a, const PartOffset& b);
[[nodiscard]] PartOffset undone(const PartOffset& a);
[[nodiscard]] assets::ObjectVector turned_by(const Quat4& q, const assets::ObjectVector& v);
// Where an offset in the space of a matrix is in the world: the place scaled with it, the turn as it is. And back.
[[nodiscard]] PartOffset in_world(const Matrix16& m, const PartOffset& local);
[[nodiscard]] PartOffset out_of_world(const Matrix16& m, const PartOffset& world);
// A part's local transform with an offset from `rest`; without one it is `rest` to the bit.
[[nodiscard]] Transform posed(const Transform& rest, const PartOffset& offset);
// The other way: the rest from which `now` has the offset.
[[nodiscard]] Transform rest_of(const Transform& now, const PartOffset& offset);

// Parts of one object that are taken to be elsewhere than the scene has them.
using PartPlaces = std::vector<std::pair<EntityId, Transform>>; // Local transforms.
// An entity's world matrix with them.
[[nodiscard]] Matrix16 world_with(const Scene& scene, EntityId entity, const PartPlaces& places);

} // namespace engine::gameplay
