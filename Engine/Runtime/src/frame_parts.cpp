#include <engine/runtime/frame_parts.h>
#include "matrix_tools.h"
#include <algorithm>
#include <map>

namespace engine::runtime {
using detail::copy;
using detail::linear;
namespace {
constexpr Vec3 placeholder_color{1, 0, 1}; // Marks an asset that cannot be drawn.
renderer::MeshHandle mesh_handle(BuiltinMesh mesh) {
    switch (mesh) {
    case BuiltinMesh::Sphere: return renderer::builtin_sphere;
    case BuiltinMesh::Plane: return renderer::builtin_plane;
    default: return renderer::builtin_cube;
    }
}
}

EnvironmentComponent scene_environment(const std::vector<EntityRecord> &entities) {
    for (const auto &e : entities) if (e.components.environment) return *e.components.environment;
    return {};
}

SceneParts scene_parts(const SceneView &view, const std::vector<EntityRecord> &entities, const ScenePartsOptions &options,
                       const std::function<void(const std::string &)> &problem) {
    const auto &shown = view.scene();
    const auto &content = view.content();
    SceneParts parts;
    // How a mesh renderer draws: its model, material and surface, under `key`.
    const auto look_of = [&](const MeshComponent &look, EntityId key, const std::function<void(const std::string &)> &problem) {
        const auto *m = &look;
        renderer::Surface surface{linear(m->color), m->roughness, m->metallic};
        surface.uv_scale_u = m->uv_scale_u; surface.uv_scale_v = m->uv_scale_v;
        auto handle = mesh_handle(m->mesh);
        // The built-in plane has always drawn from both sides; closed shapes cull their back faces.
        surface.double_sided = m->mesh_asset.empty() && m->mesh == BuiltinMesh::Plane;
        if (!m->mesh_asset.empty()) {
            const auto &resolved = content.resolve(m->mesh_asset, assets::AssetType::Mesh);
            handle = resolved.mesh.index ? resolved.mesh : renderer::builtin_cube;
            if (!resolved.mesh.index) { surface.linear_color = placeholder_color; problem(resolved.problem); }
        }
        if (!m->texture.empty()) {
            const auto &resolved = content.resolve(m->texture, assets::AssetType::Texture);
            surface.texture = resolved.texture;
            if (!resolved.texture.index) { surface.linear_color = placeholder_color; problem(resolved.problem); }
        }
        renderer::MaterialHandle material = renderer::builtin_lit;
        if (!m->material.empty()) {
            const auto &resolved = content.resolve(m->material, assets::AssetType::Material);
            if (resolved.material.index) material = resolved.material;
            else { surface.linear_color = placeholder_color; problem(resolved.problem); }
            if (!resolved.problem.empty() && resolved.material.index) problem(resolved.problem);
        }
        std::vector<renderer::PartMaterial> materials;
        for (const auto &slot : m->material_slots) {
            const auto &resolved = content.resolve(slot.material, assets::AssetType::Material);
            if (resolved.material.index) materials.push_back({slot.slot, resolved.material});
            if (!resolved.problem.empty()) problem(resolved.problem);
        }
        return renderer::MeshBinding{key, handle, material, true, surface, std::move(materials), nullptr, std::nullopt};
    };
    SceneLooks made;
    auto &looks = options.looks ? *options.looks : made;
    if (&looks == &made || looks.structure != shown.structure_revision() || looks.content != content.resolved_revision()) {
        looks = SceneLooks{shown.structure_revision(), content.resolved_revision(), {}, {}, {}, false, scene_environment(entities)};
        const auto note = [&](const std::string &text) { looks.problems.push_back(text); };
        for (std::size_t i = 0; i < entities.size(); ++i) {
            const auto &c = entities[i].components;
            if (c.mesh) {
                looks.meshes.push_back(look_of(*c.mesh, entities[i].id, note));
                // The placements are shared with the scene's, so this costs nothing of the set's size.
                if (c.instances)
                    looks.meshes.back().instances = std::make_shared<const renderer::InstanceSet>(renderer::InstanceSet{c.instances->placements, c.instances->cast_shadows, nullptr});
            }
            if (c.light) looks.lights.push_back(i);
            looks.attached = looks.attached || c.attach.has_value();
        }
    }
    for (const auto &text : looks.problems) problem(text);
    // Where things attached to a joint are drawn. Most scenes have none, and then nothing is worked out.
    const bool attached = looks.attached || view.holding();
    std::map<EntityId, const EntityRecord *> by_id;
    if (attached || !options.debris.empty())
        for (const auto &e : entities) by_id.emplace(e.id, &e);
    // Where an entity is drawn: where the host says (interpolated), moved by the joint it hangs from. Empty: its scene
    // transform as it is.
    const auto placed_on_joint = [&](EntityId id) -> std::optional<WorldTransform> {
        auto base = options.world ? options.world(id) : std::nullopt;
        if (!attached) return base;
        const auto correction = view.attachment_correction(id, [&](EntityId at) -> std::optional<EntityRecord> {
            const auto found = by_id.find(at);
            return found == by_id.end() ? std::nullopt : std::optional<EntityRecord>(*found->second);
        });
        if (correction == animation::identity) return base;
        const auto world = base ? base : shown.world_transform(id);
        if (!world) return std::nullopt;
        return copy(glm::make_mat4(correction.data()) * glm::make_mat4(world->matrix.data()));
    };
    const auto drawn = [&](EntityId id) { return !options.shown || options.shown(id); };
    if (&looks == &made) parts.meshes = std::move(made.meshes);
    else parts.meshes = looks.meshes;
    for (auto &binding : parts.meshes) {
        binding.visible = drawn(binding.entity);
        binding.pose = view.shown_pose(binding.entity);
        binding.world = placed_on_joint(binding.entity);
        binding.outline = options.outline ? options.outline(binding.entity) : renderer::Outline::None;
        if (binding.instances && options.instance_marks)
            if (auto marks = options.instance_marks(binding.entity))
                binding.instances = std::make_shared<const renderer::InstanceSet>(renderer::InstanceSet{binding.instances->placements, binding.instances->cast_shadows, std::move(marks)});
    }
    for (const auto at : looks.lights) {
        const auto &e = entities[at];
        if (const auto &l = e.components.light; drawn(e.id)) {
            const auto kind = l->type == LightType::Point ? renderer::LightKind::Point : l->type == LightType::Spot ? renderer::LightKind::Spot : renderer::LightKind::Directional;
            parts.lights.push_back({e.id, kind, linear(l->color), l->intensity, l->range, glm::radians(l->inner_cone_degrees), glm::radians(l->outer_cone_degrees), l->cast_shadows,
                                    placed_on_joint(e.id)});
        }
    }
    // Debris looks like the entity it was made from, at that entity's scale, wherever its body is (Milestone 5, D11).
    for (const auto &piece : options.debris) {
        const auto look = by_id.find(piece.look);
        if (look == by_id.end() || !look->second->components.mesh) continue;
        const auto world = shown.world_transform(piece.look);
        if (!world) continue;
        const glm::dmat4 m = glm::make_mat4(world->matrix.data());
        const glm::dvec3 scale(glm::length(glm::dvec3(m[0])), glm::length(glm::dvec3(m[1])), glm::length(glm::dvec3(m[2])));
        const auto &p = piece.pose;
        const glm::dmat4 at = glm::translate(glm::dmat4(1), glm::dvec3(p.position.x, p.position.y, p.position.z)) *
                              glm::mat4_cast(glm::dquat(double(p.rotation.w), double(p.rotation.x), double(p.rotation.y), double(p.rotation.z))) * glm::scale(glm::dmat4(1), scale);
        auto binding = look_of(*look->second->components.mesh, renderer::runtime_object_base + piece.id, problem);
        binding.world = copy(at);
        parts.meshes.push_back(std::move(binding));
    }
    const EnvironmentComponent &authored = looks.environment;
    auto &environment = parts.environment;
    environment.source = authored.source;
    environment.sky_color = linear(authored.sky_color);
    environment.horizon_color = linear(authored.horizon_color);
    environment.ground_color = linear(authored.ground_color);
    environment.intensity = authored.intensity;
    environment.rotation_radians = glm::radians(authored.rotation_degrees);
    environment.show_skybox = authored.show_skybox && options.skybox;
    environment.ev100 = authored.ev100;
    environment.tone_mapping = authored.tone_mapping;
    environment.shadow_quality = options.shadows ? std::min(authored.shadow_quality, options.max_shadow_quality) : ShadowQuality::Off;
    environment.shadow_distance = options.max_shadow_distance > 0 ? std::min(authored.shadow_distance, options.max_shadow_distance) : authored.shadow_distance;
    environment.ambient_occlusion = authored.ambient_occlusion && options.ambient_occlusion;
    environment.bloom = authored.bloom && options.bloom;
    if (authored.source == EnvironmentSource::Image) {
        const auto &resolved = content.resolve(authored.image, assets::AssetType::Environment);
        environment.image = resolved.environment;
        // Graceful: without its image the scene is still lit, by the procedural sky.
        if (!resolved.environment.index) { environment.source = EnvironmentSource::Procedural; problem(resolved.problem); }
    }
    return parts;
}

std::vector<renderer::RenderParticles> particle_parts(effects::ParticleSystem &particles, const GameContent &content,
                                                      const std::function<void(const std::string &)> &problem) {
    std::vector<renderer::RenderParticles> batches;
    std::size_t total = 0;
    for (auto &batch : particles.batches()) {
        renderer::RenderParticles drawn;
        drawn.key = batch.key;
        drawn.blend = batch.effect->blend == assets::ParticleBlend::Alpha ? renderer::ParticleBlendMode::Alpha : renderer::ParticleBlendMode::Additive;
        drawn.strength = batch.effect->emissive_strength;
        drawn.stretch = batch.effect->stretch;
        if (const auto &image = batch.effect->texture; !image.empty()) {
            const auto &resolved = content.resolve(AssetRef{image.id.value, image.path}, assets::AssetType::Texture);
            drawn.texture = resolved.texture;
            if (!resolved.texture.index) problem(resolved.problem);
        }
        drawn.particles.reserve(batch.particles.size());
        for (const auto &p : batch.particles) drawn.particles.push_back({p.position, p.velocity, p.size, p.rotation, p.color});
        total += drawn.particles.size();
        batches.push_back(std::move(drawn));
    }
    // A frame draws at most renderer::max_frame_particles (clean_particles cuts the rest): said, not done silently
    // (Milestone 12, fix F5). One text whatever the count, so it is reported once while it lasts.
    if (total > renderer::max_frame_particles)
        problem("Effects: more than " + std::to_string(renderer::max_frame_particles) + " particles are alive at once; a frame draws " +
                std::to_string(renderer::max_frame_particles) + " and leaves the rest out");
    return batches;
}

const EntityRecord *primary_camera(const std::vector<EntityRecord> &entities) {
    const auto primary = std::find_if(entities.begin(), entities.end(), [](const EntityRecord &e) { return e.components.camera && e.components.camera->primary; });
    return primary == entities.end() ? nullptr : &*primary;
}

} // namespace engine::runtime
