#pragma once
// How a scene is drawn now (Milestone 7, D1): the pose each skinned model is in, where things attached to a joint are,
// what a Ragdoll would build, and what the scene's animators and emitters give their systems. The same answers for the
// editor's scene while editing and for a play session's, so the editor, Play and the player agree. A view holds
// references only, and answers for as long as what it names lives.
#include <engine/animation/animation.h>
#include <engine/effects/particles.h>
#include <engine/physics/ragdoll.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/game_content.h>
#include <engine/scene/Scene.hpp>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::runtime {

class SceneView {
public:
    // `host_poses` are poses a host set (tests, previews), which win over everything; `ragdoll_pose` gives the pose of an
    // entity lying as a ragdoll, null for any other.
    SceneView(const Scene &scene, const GameContent &content, const animation::AnimationSystem &animation,
              const std::map<EntityId, renderer::Pose> *host_poses = nullptr, std::function<renderer::Pose(EntityId)> ragdoll_pose = {});

    // A thing in somebody's hand (Milestone 14): the scene has it beside them, it is drawn in the hand, or before the eyes of a
    // first person. All matrices are without the thing's scale.
    struct Held {
        EntityId base = 0;      // Whose model or whose eye.
        std::string joint;      // Of its model; empty: the entity itself.
        std::array<double, 16> in = animation::identity; // Where the thing is there.
        // Less than 1: on its way between a place in the world and there, over a point between.
        double share = 1;
        std::array<double, 16> from = animation::identity;
        double over = 0;        // m above `from` that its way goes up first.
    };
    // A frame's view of a run between two ticks (Milestone 11, render interpolation; PlaySession::frame_view): the
    // animators' poses and the entities' places as drawn, in place of the tick's. Empty functions, or an empty answer
    // for an entity, keep the tick's.
    struct Drawing {
        std::function<renderer::Pose(EntityId)> animator_pose;
        std::function<std::optional<WorldTransform>(EntityId)> world;
        std::function<std::optional<Held>(EntityId)> held; // Empty while nothing is.
    };
    SceneView(const Scene &scene, const GameContent &content, const animation::AnimationSystem &animation,
              const std::map<EntityId, renderer::Pose> *host_poses, std::function<renderer::Pose(EntityId)> ragdoll_pose, Drawing drawing);

    const Scene &scene() const { return scene_; }
    const GameContent &content() const { return content_; }
    // The host's pose for the entity; null when it set none.
    renderer::Pose host_pose(EntityId) const;
    // The pose the entity is drawn with now: the host's, else its ragdoll's, else its animator's (as drawn, in a frame's
    // view). Null: its rest pose.
    renderer::Pose shown_pose(EntityId) const;
    // The model-space transform of a joint of the entity's model as drawn now; empty when it has no such joint.
    std::optional<animation::JointMatrix> joint_model(EntityId, std::string_view joint) const;
    // What an attachment on the way up from `id` does to its scene transform: drawn = correction * scene. Identity when
    // nothing is attached. `records` finds entities, so a frame can use its snapshot. In a frame's view, "scene" is where
    // the frame draws the entity and its parent, and the joint is as drawn.
    std::array<double, 16> attachment_correction(EntityId, const std::function<std::optional<EntityRecord>(EntityId)> &records) const;
    std::array<double, 16> attachment_correction(EntityId) const; // The same, reading the scene itself.
    // Where the entity is drawn: its scene transform (in a frame's view, where the frame draws it), moved by the joint it
    // or an ancestor is attached to.
    std::optional<WorldTransform> drawn_world(EntityId) const;
    // A joint of the entity's model as drawn now (its pose, or its rest pose), in world space.
    std::optional<WorldTransform> joint_world(EntityId, std::string_view joint) const;
    // The lowest joint of the entity as drawn, in the world: where a foot lands. Its origin when it has no pose.
    physics::Vec3 lowest_joint(EntityId) const;
    // The clips the entity's animator plays, bound to its model's skeleton; null with the reason in `problem`.
    std::shared_ptr<const animation::ClipSet> clip_set(EntityId, std::string *problem = nullptr) const;

    // An entity's ragdoll as the builder reads it: its model, skeleton and plan, and where it is drawn.
    struct RagdollBuild {
        std::shared_ptr<const assets::MeshData> model;
        physics::RagdollPlan plan;
        std::array<double, 16> world{};
    };
    std::optional<RagdollBuild> ragdoll_build(EntityId, std::string &problem) const;

    // The scene's animators, for its animation system; `playing` says which play now (edit mode plays only previews).
    std::vector<animation::AnimatorInput> animator_inputs(const std::vector<EntityRecord> &entities, const std::function<bool(const EntityRecord &)> &playing,
                                                          const std::function<void(const std::string &)> &problem) const;
    // The scene's emitters, for its particle system; `shown` leaves out those it does not want (edit mode's hidden ones).
    std::vector<effects::EmitterInput> emitter_inputs(const std::vector<EntityRecord> &entities, const std::function<bool(EntityId)> &shown,
                                                      const std::function<void(const std::string &)> &problem) const;

    // Whether anything may be held, so that things without an attachment are drawn elsewhere too.
    bool holding() const { return bool(drawing_.held); }

private:
    // The parents whose joints things hang from, nearest first, as one matrix. One without a joint's name is of a thing held.
    struct Link {
        EntityId parent = 0;
        std::string bone;
        std::optional<Held> held; // Of `parent`, which is the thing itself then.
    };
    std::array<double, 16> correction_of(const std::vector<Link> &links) const;
    const Scene &scene_;
    const GameContent &content_;
    const animation::AnimationSystem &animation_;
    const std::map<EntityId, renderer::Pose> *host_poses_;
    std::function<renderer::Pose(EntityId)> ragdoll_pose_;
    Drawing drawing_;
};

// What an animation system found binding its animators' graphs (AnimationSystem::take_issues, once per bind: a clip the
// model lacks, a graph that does not check), kept and reported again on every frame for as long as that bind stands,
// that is until the animator is gone or binds other clips or another graph (Milestone 11). A host holds one beside the
// animation system it fills each frame.
class GraphIssues {
public:
    // After `animation.set_animators(inputs)`: drains its issues, forgets those of binds that ended, and reports each kept
    // one through `problem` as "Animator on '<name>': <issue>".
    void update(animation::AnimationSystem &animation, std::span<const animation::AnimatorInput> inputs, const std::vector<EntityRecord> &entities,
                const std::function<void(const std::string &)> &problem);
    void clear() { binds_.clear(); }

private:
    struct Bind {
        std::weak_ptr<const assets::AnimGraphData> graph;
        std::weak_ptr<const animation::ClipSet> clips;
        std::vector<std::string> messages;
    };
    std::map<std::uint64_t, Bind> binds_;
};

} // namespace engine::runtime
