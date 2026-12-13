#pragma once
// What a frame of a scene draws (Milestone 7, D1): its models and lights as drawn now, the environment, debris and the
// particles alive. The editor and the player put these in front of their own camera with renderer::extract_frame, so a
// game looks the same in both.
#include <engine/effects/particles.h>
#include <engine/physics/scene_physics.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/scene_view.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace engine::runtime {

struct SceneParts {
    std::vector<renderer::MeshBinding> meshes;
    std::vector<renderer::LightBinding> lights;
    renderer::RenderEnvironment environment;
};

struct ScenePartsOptions {
    // An entity drawn at all; empty draws every one. Edit mode leaves out what is hidden.
    std::function<bool(EntityId)> shown;
    // How a model is outlined; empty outlines none.
    std::function<renderer::Outline(EntityId)> outline;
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
};

// The environment in force for a scene: its first by entity ID, or the defaults.
EnvironmentComponent scene_environment(const std::vector<EntityRecord> &entities);

// Models, lights, debris and the environment of `entities` as `view` draws them. A reference that cannot be resolved
// draws as a magenta cube, or leaves its map out, and is reported through `problem`.
SceneParts scene_parts(const SceneView &view, const std::vector<EntityRecord> &entities, const ScenePartsOptions &options,
                       const std::function<void(const std::string &)> &problem);

// The particle system's batches, ready to draw, with their images resolved through `content`.
std::vector<renderer::RenderParticles> particle_parts(effects::ParticleSystem &particles, const GameContent &content,
                                                      const std::function<void(const std::string &)> &problem);

// The first entity, by ID, with a primary camera; null when there is none.
const EntityRecord *primary_camera(const std::vector<EntityRecord> &entities);

} // namespace engine::runtime
