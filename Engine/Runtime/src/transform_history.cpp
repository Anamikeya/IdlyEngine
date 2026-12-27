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

void TransformHistory::begin_tick(const Scene &scene) {
    if (!touched_ || !touched_->of(scene)) touched_ = scene.watch(TransformWatch::What::Locals);
    touched_->locals.clear(); // What a host wrote between ticks is not this tick's.
}

void TransformHistory::end_tick(const Scene &scene) {
    moved_.clear();
    ++epoch_;
    if (!touched_ || !touched_->of(scene)) return; // No tick of this scene began.
    for (const auto &[id, was] : touched_->locals) {
        if (!was) continue; // New: drawn where it is.
        const auto now = scene.local_transform(id);
        if (!now || *now == *was) continue; // Gone, or back where it was.
        const double jump = std::hypot(now->position.x - was->position.x, now->position.y - was->position.y, now->position.z - was->position.z);
        if (!(jump <= teleport_distance)) continue; // A teleport: drawn at once.
        moved_.emplace_hint(moved_.end(), id, std::pair{*was, *now});
    }
    touched_->locals.clear();
}

void TransformHistory::clear() {
    moved_.clear();
    if (touched_) touched_->locals.clear();
    ++epoch_;
}

void TransformHistory::snap(EntityId id) {
    if (moved_.erase(id)) ++epoch_;
}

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
        // The scene may have moved it since (a host's write between ticks): the scene wins then. Only turned, as a look turns
        // a camera that the tick turned too (Milestone 14), it goes on through the tick's blend with that turn on top.
        const auto now = scene.local_transform(id);
        const auto &[was, left] = found->second;
        if (!now || now->position != left.position || now->scale != left.scale) return now;
        auto drawn = blend(was, left, std::clamp(alpha, 0.0, 1.0));
        if (now->rotation != left.rotation) {
            const auto quat = [](const Quaternion &q) { return glm::dquat(q.w, q.x, q.y, q.z); };
            const auto q = glm::normalize(quat(drawn.rotation) * glm::inverse(quat(left.rotation)) * quat(now->rotation));
            drawn.rotation = {q.x, q.y, q.z, q.w};
        }
        return drawn;
    }
    return scene.local_transform(id);
}

void TransformHistory::draw_frame(const Scene &scene, double alpha) const {
    if (frame_.known && frame_.scene == scene.revision() && frame_.epoch == epoch_ && frame_.alpha == alpha) return;
    frame_.known = true;
    frame_.scene = scene.revision();
    frame_.epoch = epoch_;
    frame_.alpha = alpha;
    frame_.worlds.clear();
    // Everything strictly under a moved entity, found down from each (each subtree once): the moved entities not among
    // them are the topmost, whose parents are drawn where the scene has them.
    std::unordered_map<EntityId, bool> under; // Entity -> under a moved one; present once its subtree is walked.
    std::vector<EntityId> pending;
    for (const auto &entry : moved_) {
        if (under.contains(entry.first)) continue;
        under.emplace(entry.first, false);
        pending.push_back(entry.first);
        while (!pending.empty()) {
            const auto at = pending.back();
            pending.pop_back();
            const auto *kids = scene.children_of(at);
            if (!kids) continue;
            for (const auto kid : *kids) {
                const auto [it, added] = under.try_emplace(kid, true);
                if (!added) {
                    it->second = true; // A moved entity walked before, under this one: its subtree is done.
                    continue;
                }
                pending.push_back(kid);
            }
        }
    }
    // Down from each topmost moved entity, each world its parent's drawn world times its own drawn local, in the order
    // the scene composes them, so an entity is drawn as the whole chain composed.
    std::vector<std::pair<EntityId, const Drawn *>> down;
    for (const auto &entry : moved_) {
        const auto top = under.find(entry.first);
        if (top == under.end() || top->second) continue;
        const auto parent = scene.parent_of(entry.first);
        if (!parent) continue; // Gone since the tick.
        Drawn above;
        if (*parent) {
            const auto world = scene.world_transform(*parent);
            if (!world) continue;
            above.world = *world;
        }
        down.clear();
        down.emplace_back(entry.first, *parent ? &above : nullptr);
        while (!down.empty()) {
            const auto [at, from] = down.back();
            down.pop_back();
            const auto local = drawn_local(scene, at, alpha);
            if (!local) continue;
            const glm::dmat4 matrix = local_matrix(*local);
            const glm::dmat4 world = from ? glm::make_mat4(from->world.matrix.data()) * matrix : matrix;
            Drawn drawn;
            drawn.world = detail::copy(world);
            drawn.finite = !from || from->finite;
            for (const double v : drawn.world.matrix) drawn.finite = drawn.finite && std::isfinite(v);
            const auto [it, added] = frame_.worlds.insert_or_assign(at, drawn);
            (void)added;
            if (const auto *kids = scene.children_of(at))
                for (auto kid = kids->rbegin(); kid != kids->rend(); ++kid) down.emplace_back(*kid, &it->second);
        }
    }
}

std::optional<WorldTransform> TransformHistory::drawn_world(const Scene &scene, EntityId id, double alpha) const {
    if (moved_.empty() || !(alpha < 1)) return std::nullopt;
    draw_frame(scene, alpha);
    const auto found = frame_.worlds.find(id);
    if (found == frame_.worlds.end() || !found->second.finite) return std::nullopt;
    return found->second.world;
}

} // namespace engine::runtime
