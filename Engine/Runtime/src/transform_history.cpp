#include <engine/runtime/transform_history.h>
#include "matrix_tools.h"
#include <algorithm>
#include <cmath>

namespace engine::runtime {
namespace {
glm::dmat4 local_matrix(const Transform &t) {
    // As the scene composes it (Scene.cpp), so an entity that did not move is drawn where the scene has it.
    return glm::translate(glm::dmat4(1), glm::dvec3(t.position.x, t.position.y, t.position.z)) *
           glm::mat4_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z)) *
           glm::scale(glm::dmat4(1), glm::dvec3(t.scale.x, t.scale.y, t.scale.z));
}
double lerp(double a, double b, double t) { return a + (b - a) * t; }
}

void TransformHistory::refresh(const Scene &scene) {
    if (known_ && revision_ == scene.structure_revision()) return;
    ids_.clear();
    for (const auto &e : scene.snapshot().entities) ids_.push_back(e.id);
    std::sort(ids_.begin(), ids_.end());
    revision_ = scene.structure_revision();
    known_ = true;
}

void TransformHistory::begin_tick(const Scene &scene) {
    refresh(scene);
    before_.resize(ids_.size());
    for (std::size_t i = 0; i < ids_.size(); ++i) before_[i] = scene.local_transform(ids_[i]);
}

void TransformHistory::end_tick(const Scene &scene) {
    moved_.clear();
    // Entities made or removed in the tick change the list: what was there before is found by ID.
    const auto ids = ids_;
    const auto before = std::move(before_);
    before_.clear();
    refresh(scene);
    for (const EntityId id : ids_) {
        const auto at = std::lower_bound(ids.begin(), ids.end(), id);
        if (at == ids.end() || *at != id) continue; // New: drawn where it is.
        const auto &was = before[std::size_t(at - ids.begin())];
        if (!was) continue;
        const auto now = scene.local_transform(id);
        if (!now || *now == *was) continue;
        const double jump = std::hypot(now->position.x - was->position.x, now->position.y - was->position.y, now->position.z - was->position.z);
        if (!(jump <= teleport_distance)) continue; // A teleport: drawn at once.
        moved_.emplace(id, std::pair{*was, *now});
    }
}

void TransformHistory::clear() {
    moved_.clear();
    before_.clear();
}

void TransformHistory::snap(EntityId id) { moved_.erase(id); }

Transform TransformHistory::blend(const Transform &a, const Transform &b, double t) {
    Transform out;
    out.position = {lerp(a.position.x, b.position.x, t), lerp(a.position.y, b.position.y, t), lerp(a.position.z, b.position.z, t)};
    out.scale = {lerp(a.scale.x, b.scale.x, t), lerp(a.scale.y, b.scale.y, t), lerp(a.scale.z, b.scale.z, t)};
    const glm::dquat qa(a.rotation.w, a.rotation.x, a.rotation.y, a.rotation.z), qb(b.rotation.w, b.rotation.x, b.rotation.y, b.rotation.z);
    // glm's slerp takes the short way round and falls back to a lerp for nearly equal rotations.
    const glm::dquat q = glm::normalize(glm::slerp(qa, qb, t));
    out.rotation = {q.x, q.y, q.z, q.w};
    if (t <= 0) out = a;
    if (t >= 1) out = b;
    return out;
}

std::optional<Transform> TransformHistory::drawn_local(const Scene &scene, EntityId id, double alpha) const {
    if (const auto found = moved_.find(id); found != moved_.end()) {
        // The scene may have moved it since (a host's write between ticks): the scene wins then.
        const auto now = scene.local_transform(id);
        if (!now || *now != found->second.second) return now;
        return blend(found->second.first, found->second.second, std::clamp(alpha, 0.0, 1.0));
    }
    return scene.local_transform(id);
}

std::optional<WorldTransform> TransformHistory::drawn_world(const Scene &scene, EntityId id, double alpha) const {
    if (moved_.empty() || !(alpha < 1)) return std::nullopt;
    // The chain up to the root; nothing to do unless something on it moved.
    std::vector<EntityId> chain;
    bool any = false;
    for (EntityId at = id; at != 0 && chain.size() < 4096;) {
        chain.push_back(at);
        any = any || moved_.contains(at);
        const auto parent = scene.parent_of(at);
        if (!parent) return std::nullopt;
        at = *parent;
    }
    if (!any) return std::nullopt;
    glm::dmat4 world(1);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const auto local = drawn_local(scene, *it, alpha);
        if (!local) return std::nullopt;
        world = world * local_matrix(*local);
    }
    const auto out = detail::copy(world);
    for (const double v : out.matrix)
        if (!std::isfinite(v)) return std::nullopt;
    return out;
}

} // namespace engine::runtime
