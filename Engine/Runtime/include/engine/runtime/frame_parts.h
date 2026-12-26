#pragma once
// What a frame of a scene draws (Milestone 7, D1): its models and lights as drawn now, the environment, debris and the
// particles alive. The editor and the player put these in front of their own camera with renderer::extract_frame, so a
// game looks the same in both.
#include <engine/effects/particles.h>
#include <engine/physics/scene_physics.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/scene_view.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace engine::runtime {

struct SceneParts {
    std::vector<renderer::MeshBinding> meshes;
    std::vector<renderer::LightBinding> lights;
    renderer::RenderEnvironment environment;
};

// How a scene's models look (mesh, material and surface of each, resolved), kept by a host between frames (Milestone 12,
// slice 1a). scene_parts fills it, and works it out again when a component changed (Scene::structure_revision()) or the
// content's references were forgotten (GameContent::resolved_revision()): a move is neither. One per host and content.
struct SceneLooks {
    std::uint64_t structure = 0, content = 0; // What it was made from; 0: nothing yet.
    std::vector<renderer::MeshBinding> meshes; // In entity order, without what changes from frame to frame.
    std::vector<std::string> problems;         // What resolving them found, reported again every frame.
    std::vector<std::size_t> lights;           // Where the lights are in the entities given.
    bool attached = false;                     // Something hangs from a joint.
    EnvironmentComponent environment;
};

struct ScenePartsOptions {
    // An entity drawn at all; empty draws every one. Edit mode leaves out what is hidden.
    std::function<bool(EntityId)> shown;
    // How a model is outlined; empty outlines none.
    std::function<renderer::Outline(EntityId)> outline;
    // Which placements of an entity's instance set are hidden or outlined by themselves; empty, or null for an entity: none.
    std::function<std::shared_ptr<const renderer::InstanceMarks>(EntityId)> instance_marks;
    // The view's switches over what the scene's environment asks for.
    bool skybox = true, shadows = true, ambient_occlusion = true, bloom = true;
    // The most this view affords, under what the scene asks for (a phone): the best shadows it draws, and how far from
    // the camera they reach at most (0: as far as the scene says).
    ShadowQuality max_shadow_quality = ShadowQuality::High;
    double max_shadow_distance = 0;
    // Pieces of debris, drawn like the entity they look like (Milestone 5, D11).
    std::vector<physics::DebrisState> debris;
    // Where an entity is drawn when that is not its scene transform: a run's render interpolation (Milestone 10,
    // PlaySession::drawn_world). Empty, or empty for an entity: its scene transform. Joint attachments apply on top.
    std::function<std::optional<WorldTransform>(EntityId)> world;
    // Kept between frames by a host that draws a scene again and again; null: everything is worked out each time.
    SceneLooks *looks = nullptr;
};

// The environment in force for a scene: its first by entity ID, or the defaults.
EnvironmentComponent scene_environment(const std::vector<EntityRecord> &entities);

// Models, lights, debris and the environment of `entities` as `view` draws them. A reference that cannot be resolved
// draws as a magenta cube, or leaves its map out, and is reported through `problem`. `entities` are the view's scene's;
// their transforms are not read (the scene's are), so a list kept since the last structure revision will do.
SceneParts scene_parts(const SceneView &view, const std::vector<EntityRecord> &entities, const ScenePartsOptions &options,
                       const std::function<void(const std::string &)> &problem);

// The particle system's batches, ready to draw, with their images resolved through `content`.
std::vector<renderer::RenderParticles> particle_parts(effects::ParticleSystem &particles, const GameContent &content,
                                                      const std::function<void(const std::string &)> &problem);

// The first entity, by ID, with a primary camera; null when there is none.
const EntityRecord *primary_camera(const std::vector<EntityRecord> &entities);

} // namespace engine::runtime
