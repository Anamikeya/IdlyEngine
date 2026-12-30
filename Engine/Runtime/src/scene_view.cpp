#include <engine/runtime/scene_view.h>
#include "matrix_tools.h"
#include <engine/assets/skeleton.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace engine::runtime {
using detail::copy;
using detail::rigid;
using detail::widen;
namespace {
physics::RagdollSettings ragdoll_settings(const RagdollComponent &r) {
    physics::RagdollSettings s;
    s.density = float(r.density);
    s.cone = float(glm::radians(r.swing_degrees));
    s.twist = float(glm::radians(r.twist_degrees));
    s.joint_friction = float(r.joint_friction);
    for (const auto &b : r.bones)
        s.bones.push_back({b.bone, b.body == RagdollBody::Own ? 1 : b.body == RagdollBody::None ? 0 : -1, float(b.radius), float(b.density),
                           b.swing_degrees < 0 ? -1.0f : float(glm::radians(b.swing_degrees)),
                           b.twist_degrees < 0 ? -1.0f : float(glm::radians(b.twist_degrees))});
    return s;
}
}

SceneView::SceneView(const Scene &scene, const GameContent &content, const animation::AnimationSystem &animation,
                     const std::map<EntityId, renderer::Pose> *host_poses, std::function<renderer::Pose(EntityId)> ragdoll_pose)
    : scene_(scene), content_(content), animation_(animation), host_poses_(host_poses), ragdoll_pose_(std::move(ragdoll_pose)) {}
SceneView::SceneView(const Scene &scene, const GameContent &content, const animation::AnimationSystem &animation,
                     const std::map<EntityId, renderer::Pose> *host_poses, std::function<renderer::Pose(EntityId)> ragdoll_pose, Drawing drawing)
    : scene_(scene), content_(content), animation_(animation), host_poses_(host_poses), ragdoll_pose_(std::move(ragdoll_pose)), drawing_(std::move(drawing)) {}

renderer::Pose SceneView::host_pose(EntityId id) const {
    if (!host_poses_) return nullptr;
    const auto found = host_poses_->find(id);
    return found == host_poses_->end() ? nullptr : found->second;
}
renderer::Pose SceneView::shown_pose(EntityId id) const {
    if (auto host = host_pose(id)) return host;
    if (ragdoll_pose_)
        if (auto lying = ragdoll_pose_(id)) return lying;
    if (drawing_.animator_pose) return drawing_.animator_pose(id);
    return animation_.pose(id);
}
std::optional<animation::JointMatrix> SceneView::joint_model(EntityId id, std::string_view joint) const {
    const auto record = scene_.inspect(id);
    if (!record || !record->components.mesh) return std::nullopt;
    const auto data = content_.model(record->components.mesh->mesh_asset);
    if (!data || data->skin.empty()) return std::nullopt;
    const auto &joints = data->skin.joints;
    const auto at = std::find_if(joints.begin(), joints.end(), [&](const assets::Joint &j) { return j.name == joint; });
    if (at == joints.end()) return std::nullopt;
    const auto index = static_cast<std::size_t>(at - joints.begin());
    const renderer::Pose posed = shown_pose(id);
    if (posed && posed->size() == joints.size()) return (*posed)[index];
    std::string why;
    if (const auto skeleton = content_.rig_for(data, why)) return (*skeleton->rest_pose())[index];
    return std::nullopt;
}
std::array<double, 16> SceneView::attachment_correction(EntityId id, const std::function<std::optional<EntityRecord>(EntityId)> &records) const {
    // Each attachment moves its subtree by W(parent) * joint * W(parent)^-1; outer ones apply first (Milestone 5, D2).
    // In a frame's view W is the parent where the frame draws it, so the item follows the drawn parent and joint.
    std::vector<Link> attachments;
    std::set<EntityId> seen;
    for (auto record = records(id); record && seen.insert(record->id).second; record = record->parent ? records(record->parent) : std::nullopt)
        if (auto held = drawing_.held ? drawing_.held(record->id) : std::nullopt) attachments.push_back({record->id, {}, std::move(held)});
        else if (record->components.attach && record->parent) attachments.push_back({record->parent, record->components.attach->bone, {}});
    return correction_of(attachments);
}
std::array<double, 16> SceneView::attachment_correction(EntityId id) const {
    std::vector<Link> attachments;
    // A committed scene has no cycles, so the way up ends.
    for (auto e = scene_.view(id); e; e = e->parent() ? scene_.view(e->parent()) : std::nullopt)
        if (auto held = drawing_.held ? drawing_.held(e->id()) : std::nullopt) attachments.push_back({e->id(), {}, std::move(held)});
        else if (const auto *attach = e->get<AttachToBoneComponent>(); attach && e->parent()) attachments.push_back({e->parent(), attach->bone, {}});
    return correction_of(attachments);
}
std::array<double, 16> SceneView::correction_of(const std::vector<Link> &attachments) const {
    if (attachments.empty()) return animation::identity;
    glm::dmat4 correction(1);
    for (auto it = attachments.rbegin(); it != attachments.rend(); ++it) {
        const auto placed = [&](EntityId id) {
            auto world = drawing_.world ? drawing_.world(id) : std::nullopt;
            return world ? world : scene_.world_transform(id);
        };
        if (it->held) { // Whatever the scene says of its place goes: it is where the hand has it, in its own size.
            const auto &h = *it->held;
            const auto base = placed(h.base), thing = placed(it->parent);
            const auto joint = h.joint.empty() ? std::optional(animation::JointMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}) : joint_model(h.base, h.joint);
            if (!base || !thing || !joint) continue;
            const auto stiff = [](const glm::dmat4 &m) {
                glm::dmat4 out(m);
                for (int i = 0; i < 3; ++i) out[i] /= std::max(glm::length(glm::dvec3(m[i])), 1e-9);
                return out;
            };
            const glm::dmat4 there = correction * glm::make_mat4(base->matrix.data()) * glm::dmat4(glm::make_mat4(joint->data()));
            glm::dmat4 at = stiff(there) * glm::make_mat4(h.in.data());
            if (h.share < 1) {
                const glm::dmat4 from = glm::make_mat4(h.from.data());
                const double t = h.share;
                const glm::dvec3 a(from[3]), b = a + glm::dvec3(0, h.over, 0), c(at[3]);
                const auto turn = glm::slerp(glm::quat_cast(from), glm::quat_cast(at), std::clamp(t * 1.5 - 0.5, 0.0, 1.0));
                at = glm::mat4_cast(turn);
                at[3] = glm::dvec4((a * (1 - t) + b * t) * (1 - t) + (b * (1 - t) + c * t) * t, 1);
            }
            const glm::dmat4 now = glm::make_mat4(thing->matrix.data());
            glm::dvec3 scale(glm::length(glm::dvec3(now[0])), glm::length(glm::dvec3(now[1])), glm::length(glm::dvec3(now[2])));
            correction = glm::scale(at, scale) * glm::inverse(now);
            continue;
        }
        const auto joint = joint_model(it->parent, it->bone);
        const auto parent = placed(it->parent);
        if (!joint || !parent) continue; // An unknown joint leaves it on its parent.
        const auto w = glm::make_mat4(parent->matrix.data());
        correction = correction * w * glm::dmat4(glm::make_mat4(joint->data())) * glm::inverse(w);
    }
    std::array<double, 16> out{};
    std::copy_n(glm::value_ptr(correction), 16, out.begin());
    return out;
}
std::optional<WorldTransform> SceneView::drawn_world(EntityId id) const {
    auto world = drawing_.world ? drawing_.world(id) : std::nullopt;
    if (!world) world = scene_.world_transform(id);
    if (!world) return std::nullopt;
    const auto correction = attachment_correction(id);
    if (correction == animation::identity) return world;
    return copy(glm::make_mat4(correction.data()) * glm::make_mat4(world->matrix.data()));
}
std::optional<WorldTransform> SceneView::joint_world(EntityId id, std::string_view joint) const {
    const auto model_space = joint_model(id, joint);
    const auto world = drawn_world(id);
    if (!model_space || !world) return std::nullopt;
    return copy(glm::make_mat4(world->matrix.data()) * glm::dmat4(glm::make_mat4(model_space->data())));
}
physics::Vec3 SceneView::lowest_joint(EntityId id) const {
    const auto world = drawn_world(id);
    if (!world) return {};
    const glm::dmat4 m = glm::make_mat4(world->matrix.data());
    glm::dvec3 lowest(m[3]);
    if (const auto posed = shown_pose(id); posed && !posed->empty()) {
        lowest.y = std::numeric_limits<double>::max();
        for (const auto &joint : *posed) {
            const glm::dvec3 p(m * glm::dvec4(joint[12], joint[13], joint[14], 1));
            if (p.y < lowest.y) lowest = p;
        }
    }
    return {float(lowest.x), float(lowest.y), float(lowest.z)};
}
std::shared_ptr<const animation::ClipSet> SceneView::clip_set(EntityId id, std::string *problem) const {
    const auto record = scene_.inspect(id);
    std::string why = "it has no animator";
    std::shared_ptr<const animation::ClipSet> clips;
    if (record && record->components.animator) clips = content_.clips_for(*record, why);
    if (problem) *problem = why;
    return clips;
}
std::optional<SceneView::RagdollBuild> SceneView::ragdoll_build(EntityId id, std::string &problem) const {
    problem.clear();
    const auto record = scene_.inspect(id);
    if (!record || !record->components.ragdoll) { problem = "it has no ragdoll"; return std::nullopt; }
    const auto say = [&](const std::string &why) -> std::optional<RagdollBuild> {
        problem = "Ragdoll on '" + record->name + "' cannot be built: " + why;
        return std::nullopt;
    };
    const auto &m = record->components.mesh;
    if (!m || m->mesh_asset.empty()) return say("its entity draws no model");
    const auto data = content_.model(m->mesh_asset);
    if (!data) return say("its model cannot be loaded");
    if (data->skin.empty()) return say("model '" + m->mesh_asset.path + "' has no skeleton");
    const auto drawn = drawn_world(id);
    if (!drawn) return say("it has no place in the world");
    const glm::dmat4 world = glm::make_mat4(drawn->matrix.data());
    const auto split = rigid(world);
    const double s = split.scale.x;
    if (!(s > 1e-9) || std::abs(split.scale.y - s) > 1e-4 * s || std::abs(split.scale.z - s) > 1e-4 * s)
        return say("its scale must be the same on every axis");
    // The skeleton at rest as it stands in the world, in meters, with the box of the skin each joint moves.
    const auto rest = assets::rest_pose(data->skin);
    const auto &flesh = content_.flesh_for(data);
    std::vector<physics::RagdollJoint> skeleton;
    skeleton.reserve(rest.size());
    for (std::size_t j = 0; j < rest.size(); ++j) {
        const auto joint = rigid(glm::scale(glm::dmat4(1), glm::dvec3(s)) * widen(rest[j]));
        physics::RagdollJoint out;
        out.name = data->skin.joints[j].name;
        out.parent = data->skin.joints[j].parent;
        out.rest = joint.pose;
        if (flesh.any[j]) {
            out.skinned = true;
            // The joint's own space is scaled as the joint is; the builder wants meters.
            const auto &box = flesh.boxes[j];
            const glm::dvec3 lo = glm::dvec3(box.min[0], box.min[1], box.min[2]) * joint.scale.x;
            const glm::dvec3 hi = glm::dvec3(box.max[0], box.max[1], box.max[2]) * joint.scale.x;
            out.flesh_min = {float(lo.x), float(lo.y), float(lo.z)};
            out.flesh_max = {float(hi.x), float(hi.y), float(hi.z)};
        }
        skeleton.push_back(std::move(out));
    }
    RagdollBuild build;
    build.model = data;
    build.plan = physics::plan_ragdoll(skeleton, ragdoll_settings(*record->components.ragdoll));
    if (!build.plan.ok()) return say(build.plan.problem);
    std::copy_n(glm::value_ptr(world), 16, build.world.begin());
    return build;
}
std::vector<animation::AnimatorInput> SceneView::animator_inputs(const std::vector<EntityRecord> &entities, const std::function<bool(const EntityRecord &)> &playing,
                                                                 const std::function<void(const std::string &)> &problem) const {
    std::vector<animation::AnimatorInput> inputs;
    for (const auto &e : entities) {
        const auto &a = e.components.animator;
        if (!a) continue;
        std::string why;
        auto clips = content_.clips_for(e, why);
        if (!why.empty()) problem(why);
        if (!clips) continue;
        animation::AnimatorInput in;
        in.entity = e.id;
        in.clips = std::move(clips);
        in.clip = a->clip;
        in.speed = a->speed;
        in.loop = a->loop;
        in.start_time = a->start_time;
        in.playing = playing(e);
        if (const auto world = drawn_world(e.id)) in.world = world->matrix;
        if (const auto source = content_.asset_meta(a->clips.empty() ? e.components.mesh->mesh_asset : a->clips)) in.events = source->events;
        // Its graph (Milestone 11). One that cannot be read is reported, and the animator plays as if it had none.
        if (!a->graph.empty()) {
            in.graph = content_.animgraph(a->graph, why);
            if (!in.graph) problem("Animator on '" + e.name + "': " + why + "; it plays its clip instead");
        }
        inputs.push_back(std::move(in));
    }
    return inputs;
}
void GraphIssues::update(animation::AnimationSystem &animation, std::span<const animation::AnimatorInput> inputs, const std::vector<EntityRecord> &entities,
                         const std::function<void(const std::string &)> &problem) {
    std::map<std::uint64_t, const animation::AnimatorInput *> bound;
    for (const auto &in : inputs)
        if (in.graph) bound.emplace(in.entity, &in);
    // Issues come once, when an animator binds: they replace what its earlier bind said.
    std::map<std::uint64_t, std::vector<std::string>> fresh;
    for (auto &issue : animation.take_issues()) fresh[issue.entity].push_back(std::move(issue.message));
    for (auto &[entity, messages] : fresh) {
        const auto found = bound.find(entity);
        if (found == bound.end()) continue;
        binds_[entity] = Bind{found->second->graph, found->second->clips, std::move(messages)};
    }
    std::erase_if(binds_, [&](const auto &entry) {
        const auto found = bound.find(entry.first);
        return found == bound.end() || entry.second.graph.lock() != found->second->graph || entry.second.clips.lock() != found->second->clips;
    });
    if (binds_.empty()) return;
    std::map<std::uint64_t, const std::string *> names;
    for (const auto &e : entities) names.emplace(e.id, &e.name);
    for (const auto &[entity, bind] : binds_) {
        const auto name = names.find(entity);
        const std::string who = name == names.end() ? "entity " + std::to_string(entity) : "'" + *name->second + "'";
        for (const auto &message : bind.messages) problem("Animator on " + who + ": " + message);
    }
}
std::vector<effects::EmitterInput> SceneView::emitter_inputs(const std::vector<EntityRecord> &entities, const std::function<bool(EntityId)> &shown,
                                                             const std::function<void(const std::string &)> &problem) const {
    std::vector<effects::EmitterInput> inputs;
    for (const auto &e : entities) {
        const auto &emitter = e.components.emitter;
        if (!emitter || emitter->effect.empty() || !shown(e.id)) continue;
        std::string why;
        const auto source = content_.effect_source(emitter->effect, why);
        if (!source) { problem(why); continue; }
        effects::EmitterInput in;
        in.entity = e.id;
        in.effect = source->data;
        in.asset = source->id.value;
        in.revision = source->revision;
        if (const auto world = drawn_world(e.id)) in.world = world->matrix;
        in.auto_play = emitter->auto_play;
        in.loop = emitter->loop;
        in.rate_scale = emitter->rate_scale;
        inputs.push_back(std::move(in));
    }
    return inputs;
}

} // namespace engine::runtime
