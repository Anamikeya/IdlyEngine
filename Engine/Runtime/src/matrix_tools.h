#pragma once
// Matrix helpers the runtime's sources share; glm stays out of its public headers.
#include <engine/animation/animation.h>
#include <engine/physics/physics_world.h>
#include <engine/scene/Scene.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>

namespace engine::runtime::detail {

inline WorldTransform copy(const glm::dmat4 &m) {
    WorldTransform result;
    std::copy_n(glm::value_ptr(m), 16, result.matrix.begin());
    return result;
}
inline double linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
inline Vec3 linear(const Vec3 &srgb) { return {linear(srgb.x), linear(srgb.y), linear(srgb.z)}; }
// A matrix as a rigid pose and the length of each axis.
struct Rigid {
    physics::Pose pose;
    glm::dvec3 scale{1};
};
inline Rigid rigid(const glm::dmat4 &m) {
    Rigid out;
    out.scale = {glm::length(glm::dvec3(m[0])), glm::length(glm::dvec3(m[1])), glm::length(glm::dvec3(m[2]))};
    // `= dmat3(...)`, not `r(dvec3(m[0]) ...)`: GCC reads the latter as declaring a parameter `m`.
    const glm::dmat3 r = glm::dmat3(glm::dvec3(m[0]) / out.scale.x, glm::dvec3(m[1]) / out.scale.y, glm::dvec3(m[2]) / out.scale.z);
    const glm::dquat q = glm::normalize(glm::quat_cast(r));
    out.pose.position = {float(m[3].x), float(m[3].y), float(m[3].z)};
    out.pose.rotation = {float(q.x), float(q.y), float(q.z), float(q.w)};
    return out;
}
inline glm::dmat4 widen(const animation::JointMatrix &m) { return glm::dmat4(glm::make_mat4(m.data())); }

} // namespace engine::runtime::detail
