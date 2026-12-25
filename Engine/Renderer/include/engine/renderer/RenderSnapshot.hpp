#pragma once
#include <engine/scene/Scene.hpp>
#include <memory>
#include <span>

namespace engine::renderer {
// Zero is invalid. The eventual asset owner checks generation/liveness and retains
// resources until submitted frames finish; extraction only checks handle shape.
struct MeshHandle {
    std::uint32_t index = 0, generation = 0;
    bool operator==(const MeshHandle &) const = default;
};
struct MaterialHandle {
    std::uint32_t index = 0, generation = 0;
    bool operator==(const MaterialHandle &) const = default;
};
struct TextureHandle {
    std::uint32_t index = 0, generation = 0;
    bool operator==(const TextureHandle &) const = default;
};
struct EnvironmentHandle {
    std::uint32_t index = 0, generation = 0;
    bool operator==(const EnvironmentHandle &) const = default;
};
// Built-in resources every renderer provides. Unit size, centered at the origin; the plane lies in XZ facing +Y.
inline constexpr MeshHandle builtin_cube{1, 1}, builtin_sphere{2, 1}, builtin_plane{3, 1};
inline constexpr MaterialHandle builtin_lit{1, 1}; // Lit PBR material driven by Surface.
enum class AlphaMode : std::uint8_t { Opaque, Mask, Blend };
// A material asset, resolved. Colors are linear. Base color and emissive maps are read as sRGB, the others as linear.
struct MaterialDesc {
    Vec3 base_color{1, 1, 1};
    double alpha = 1, roughness = 0.65, metallic = 0;
    Vec3 emissive; // May exceed 1.
    double normal_scale = 1, occlusion_strength = 1, alpha_cutoff = 0.5;
    AlphaMode alpha_mode = AlphaMode::Opaque;
    bool double_sided = false;
    double uv_scale_u = 1, uv_scale_v = 1;
    TextureHandle base_color_map, metallic_roughness_map, normal_map, occlusion_map, emissive_map; // Zero: none.
    bool operator==(const MaterialDesc &) const = default;
};
// Per-object parameters of the material. Color is linear, components in [0, 1]. For a model with its own materials
// the color tints each part, and the part's roughness and metallic win. A texture replaces every base color image.
struct Surface {
    Vec3 linear_color{1, 1, 1};
    double roughness = 0.65, metallic = 0;
    TextureHandle texture; // Zero: none.
    double uv_scale_u = 1, uv_scale_v = 1;
    bool double_sided = false; // For surfaces without a material; models and material assets say for themselves.
    bool operator==(const Surface &) const = default;
};
// A material asset for one part of a mesh, overriding the object's material.
struct PartMaterial {
    std::uint32_t part = 0;
    MaterialHandle material;
    bool operator==(const PartMaterial &) const = default;
};
// A skeleton's pose: the model-space transform of each joint, column-major, in the order of the mesh's skeleton.
// Shared, so a frame copies a pointer; whoever animates makes a new one each tick. Null: the mesh as it rests.
using JointMatrix = std::array<float, 16>;
using Pose = std::shared_ptr<const std::vector<JointMatrix>>;
inline constexpr std::size_t max_pose_joints = 1024;
// Keys from here up are not scene entities but things the run owns and draws with a scene entity's look, such as
// pieces of debris (Milestone 5, D11). Their bindings must give `world`.
inline constexpr EntityId runtime_object_base = EntityId{1} << 62;
// A vertex animation (Milestone 9): a model's vertices baked at every frame of its clips, for crowds. Frame f of vertex
// v is texel (v % width, f * rows_per_frame + v / width): `positions` in model space (RGBA16F, 4 halves a texel),
// `normals` as n * 0.5 + 0.5 (RGBA8). The renderer makes its textures once per `id`.
struct VertexAnimation {
    std::uint64_t id = 0;
    std::uint32_t vertex_count = 0, width = 0, rows_per_frame = 0, frames = 0;
    std::vector<std::uint16_t> positions;
    std::vector<std::uint8_t> normals;
};
// One copy in a crowd: where it is, and the two baked frames it is between.
struct CrowdInstance {
    std::array<float, 16> world{}; // Column-major.
    float frame_a = 0, frame_b = 0, blend = 0;
    float tint = 1;                // Multiplies its colour, so a crowd is not all one shade.
};
// Many copies of the binding's mesh, instanced, each posed by `animation` instead of a skeleton. The binding's own
// transform and pose are not used; its key needs only to be its own.
struct Crowd {
    std::shared_ptr<const VertexAnimation> animation;
    std::vector<CrowdInstance> instances;
};
inline constexpr std::size_t max_crowd_instances = 4096;
// The binding's mesh placed many times (Milestone 12, slice 2b): an entity's InstancesComponent, as the renderer takes it.
// One object of the frame, however many placements: they are shared with the scene, never copied, and a set whose list is
// the one last drawn costs the renderer no upload. Placements are relative to the binding's transform. A skinned mesh is
// drawn as it rests; the binding's pose is not used.
// What the editor says of single placements of a set (slice 2c), by index, each list ascending and within the set.
struct InstanceMarks {
    std::vector<std::uint32_t> hidden;    // Not drawn, and they shade nothing.
    std::vector<std::uint32_t> selected;  // Outlined, each alone. An outline of the whole binding goes before these.
    std::optional<std::uint32_t> primary; // The selected one outlined as Outline::Primary.
    bool operator==(const InstanceMarks &) const = default;
};
struct InstanceSet {
    InstanceList placements;
    bool cast_shadows = true;
    std::shared_ptr<const InstanceMarks> marks; // Null: none.
};
// A selection outline: the editor's highlight, drawn around the object's silhouette and never across it (slice 7).
enum class Outline : std::uint8_t { None, Selected, Primary };
struct MeshBinding {
    EntityId entity = 0;
    MeshHandle mesh;
    MaterialHandle material; // builtin_lit: the Surface values and the mesh's own materials. Otherwise a material asset.
    bool visible = true;
    Surface surface;
    std::vector<PartMaterial> parts;
    Pose pose; // For a skinned mesh; a pose whose size is not the skeleton's draws the rest pose.
    // Where to draw instead of the entity's scene transform: something attached to a bone (D2). Must be finite.
    std::optional<WorldTransform> world;
    Outline outline = Outline::None;
    std::shared_ptr<const Crowd> crowd; // Set: drawn as a crowd (Milestone 9).
    std::shared_ptr<const InstanceSet> instances; // Set: drawn at each placement, not at the entity (Milestone 12).
};
struct PerspectiveCamera {
    EntityId entity = 0;
    double vertical_fov_radians = 1.0471975511965976;
    double aspect_ratio = 1;
    double near_plane = 0.1, far_plane = 1000;
    double orthographic_half_height = 0; // Above zero: an orthographic view this many meters from the middle to the top.
};
enum class LightKind { Directional, Point, Spot };
struct LightBinding {
    EntityId entity = 0;
    LightKind kind = LightKind::Directional;
    Vec3 linear_color{1, 1, 1};
    double intensity = 1; // Directional: lux; point and spot: lumens.
    double range = 10;    // Point and spot influence radius in meters; ignored for directional.
    double inner_cone_radians = 0.4363, outer_cone_radians = 0.6109; // Spot half angles.
    bool cast_shadows = false;
    std::optional<WorldTransform> world; // As for MeshBinding.
};
struct RenderObject {
    EntityId entity;
    MeshHandle mesh;
    MaterialHandle material;
    WorldTransform world;
    Surface surface;
    std::vector<PartMaterial> parts;
    Pose pose;
    Outline outline = Outline::None;
    std::shared_ptr<const Crowd> crowd;
    std::shared_ptr<const InstanceSet> instances;
};
struct RenderLight {
    EntityId entity;
    LightKind kind;
    Vec3 linear_color;
    double intensity, range;
    Vec3 position, direction; // Direction is local -Z transformed and normalized.
    double inner_cone_radians, outer_cone_radians;
    bool cast_shadows;
};
struct RenderCamera {
    PerspectiveCamera lens;
    WorldTransform world, view, projection;
};
// Image-based lighting, sky and exposure. Colors are linear; the renderer rebuilds its IBL when the source changes.
struct RenderEnvironment {
    EnvironmentSource source = EnvironmentSource::Procedural;
    EnvironmentHandle image; // For EnvironmentSource::Image.
    Vec3 sky_color{0.0843, 0.2140, 0.6376}, horizon_color{0.5711, 0.6724, 0.8228}, ground_color{0.0742, 0.0595, 0.0467};
    double intensity = 25000, rotation_radians = 0;
    bool show_skybox = true;
    double ev100 = 15;
    ToneMapping tone_mapping = ToneMapping::Aces;
    ShadowQuality shadow_quality = ShadowQuality::Medium;
    double shadow_distance = 60;
    bool ambient_occlusion = true, bloom = true;
    bool operator==(const RenderEnvironment &) const = default;
};
// Particles of one emitter, from a particle system. Drawn as quads facing the camera, or stretched along their velocity,
// with an unlit material that adds light or blends over the scene. Colors are linear, not premultiplied.
enum class ParticleBlendMode : std::uint8_t { Additive, Alpha };
struct RenderParticle {
    std::array<float, 3> position{}, velocity{};
    float size = 0, rotation = 0; // Quad width in metres; radians around the view direction.
    std::array<float, 4> color{};
};
struct RenderParticles {
    std::uint64_t key = 0; // Stable while the batch lives, so the renderer can keep its buffers.
    ParticleBlendMode blend = ParticleBlendMode::Additive;
    TextureHandle texture; // Zero: a soft round dot.
    double strength = 1;   // Multiplies the color; above 1 it blooms.
    double stretch = 0;    // Above 0: quads lie along the velocity, speed times this many seconds long.
    std::vector<RenderParticle> particles;
};
struct FrameStamp {
    std::uint64_t scene = 0; // Host-issued nonzero session identity, never a Flecs ID.
    std::uint64_t revision = 0, frame = 0;
};
struct FrameSnapshot {
    FrameStamp stamp;
    RenderCamera camera;
    std::vector<RenderObject> objects; // Ascending stable entity IDs.
    std::vector<RenderLight> lights;
    RenderEnvironment environment;
    bool show_grid = true;
    double grid_spacing = 1; // Meters between grid lines.
    std::vector<RenderParticles> particles; // Ascending by key.
};
using Frame = std::shared_ptr<const FrameSnapshot>;

// Call at a quiescent boundary on the Scene owner thread. The trusted host supplies
// bindings and stamp for this scene. No live world/resource pointers escape.
// All bindings, including hidden objects, must be valid. Failure publishes no frame.
// Matrices: column-major, right-handed, camera -Z forward, clip depth [-1,+1].
// Backend adapters convert projection/depth conventions as necessary.
Result<Frame> extract_frame(const Scene &, FrameStamp, const PerspectiveCamera &,
                            std::span<const MeshBinding>, std::span<const LightBinding>,
                            const RenderEnvironment & = {}, bool show_grid = true, double grid_spacing = 1,
                            std::vector<RenderParticles> particles = {});
// Editor navigation is host state, not a managed scene entity or undo operation.
// The same rigid-camera validation applies. lens.entity is zero for the editor's own camera; a run's camera entity
// drawn where render interpolation puts it (Milestone 10) keeps its ID, which the frame only carries.
Result<Frame> extract_frame(const Scene &, FrameStamp, const PerspectiveCamera &,
                            const WorldTransform &camera_world,
                            std::span<const MeshBinding>, std::span<const LightBinding>,
                            const RenderEnvironment & = {}, bool show_grid = true, double grid_spacing = 1,
                            std::vector<RenderParticles> particles = {});
// Particle batches as a frame takes them: sorted by key, a later duplicate key dropped, non-finite particles removed,
// and the total capped at max_frame_particles. Throws nothing.
inline constexpr std::size_t max_frame_particles = 200000;
std::vector<RenderParticles> clean_particles(std::vector<RenderParticles> particles);

// ---- What Filament can light and shadow of a frame (Milestone 12, fix F5; LIMITS.md issue 16) ----
// Filament keeps the 255 point and spot lights nearest the camera among those whose range reaches the view; the rest light
// nothing. Shadows: one directional light gets them; point and spot lights share 60 shadow maps (64 less the sun's
// cascades), a point light taking 6 and a spot light 1, and those past that cast none.
inline constexpr std::size_t max_lights_in_view = 255;
inline constexpr std::size_t max_punctual_shadow_maps = 60;
struct LightLoad {
    std::size_t in_view = 0;               // Point and spot lights whose range reaches the camera's frustum.
    std::size_t shadow_maps = 0;           // Shadow maps the shadow-casting ones among them ask for.
    std::size_t shadowed_directional = 0;  // Directional lights that cast shadows.
};
// A sphere of the light's range against the frustum: a spot light pointing away still counts, as for Filament's
// shadow maps, so this can count a few more than Filament lights. Throws nothing.
LightLoad light_load(const FrameSnapshot &frame);
// What a load past those limits leaves out, one line each; empty within them.
std::vector<std::string> light_load_problems(const LightLoad &load);
} // namespace engine::renderer
