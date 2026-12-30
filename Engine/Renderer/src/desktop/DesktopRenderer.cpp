#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/InstanceTiles.hpp>
#include <engine/renderer/LevelsOfDetail.hpp>
#include <engine/renderer/ResourceRegistry.hpp>
#include <engine/assets/packed_texture.h>
#include <engine/assets/skeleton.h>
#include "FilamentUtilities.hpp"
#include "ImGuiRenderer.hpp"
#include "ThreadTime.hpp"
#ifdef _WIN32
#include "WglPlatform.hpp"
#endif
#include <filament/Camera.h>
#include <filament/Color.h>
#include <filament/ColorGrading.h>
#include <filament/Fence.h>
#include <filament/IndexBuffer.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/MaterialInstance.h>
#include <filament/Options.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/RenderTarget.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/SwapChain.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/ToneMapper.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <filament/Viewport.h>
#include <filament-iblprefilter/IBLPrefilterContext.h>
#include <utils/EntityManager.h>
#include <math/mat3.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <limits>
#include <numbers>
#include <optional>
#include <set>
#include <tuple>
#include <atomic>
#include <utility>

namespace engine::renderer {
using namespace filament;
using namespace filament::math;
namespace {
mat4 matrix(const WorldTransform &w) {
    mat4 m;
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) m[c][r] = w.matrix[c * 4 + r];
    return m;
}
float3 vec(const Vec3 &v) { return {float(v.x), float(v.y), float(v.z)}; }
struct Vertex { float3 position; quatf tangent; float4 color; float2 uv; };
struct Mesh { VertexBuffer *vertices = nullptr; IndexBuffer *indices = nullptr; uint32_t count = 0; Box bounds; std::size_t bytes = 0; };
// The bytes of a texture on the GPU that is not compressed, by its format, all its mips and, for a cube, its six faces.
std::size_t bytes_of(const Texture *texture) {
    if (!texture) return 0;
    std::size_t texel = 4; // RGBA8, sRGB or not, R11F_G11F_B10F, R32F, and DEPTH24, which drivers keep in 4 bytes.
    if (texture->getFormat() == Texture::InternalFormat::RGBA16F) texel = 8;
    if (texture->getFormat() == Texture::InternalFormat::RGBA32F) texel = 16;
    std::size_t texels = 0;
    for (std::size_t level = 0; level < texture->getLevels(); ++level) texels += texture->getWidth(level) * texture->getHeight(level);
    return texels * texel * (texture->getTarget() == Texture::Sampler::SAMPLER_CUBEMAP ? 6 : 1);
}
// How Filament names a compressed texture's format.
Texture::InternalFormat card_format(assets::BlockFormat format, bool srgb) {
    using assets::BlockFormat;
    using Format = Texture::InternalFormat;
    switch (format) {
    case BlockFormat::Astc4x4: return srgb ? Format::SRGB8_ALPHA8_ASTC_4x4 : Format::RGBA_ASTC_4x4;
    case BlockFormat::Astc5x5: return srgb ? Format::SRGB8_ALPHA8_ASTC_5x5 : Format::RGBA_ASTC_5x5;
    case BlockFormat::Astc6x6: return srgb ? Format::SRGB8_ALPHA8_ASTC_6x6 : Format::RGBA_ASTC_6x6;
    case BlockFormat::Astc8x8: return srgb ? Format::SRGB8_ALPHA8_ASTC_8x8 : Format::RGBA_ASTC_8x8;
    case BlockFormat::Bc1: return srgb ? Format::DXT1_SRGB : Format::DXT1_RGB;
    case BlockFormat::Bc3: return srgb ? Format::DXT5_SRGBA : Format::DXT5_RGBA;
    case BlockFormat::Bc5: break;
    }
    return Format::RED_GREEN_RGTC2; // Normals only, which are never colours.
}
Texture::CompressedType given_format(assets::BlockFormat format, bool srgb) {
    using assets::BlockFormat;
    using Type = Texture::CompressedType;
    switch (format) {
    case BlockFormat::Astc4x4: return srgb ? Type::SRGB8_ALPHA8_ASTC_4x4 : Type::RGBA_ASTC_4x4;
    case BlockFormat::Astc5x5: return srgb ? Type::SRGB8_ALPHA8_ASTC_5x5 : Type::RGBA_ASTC_5x5;
    case BlockFormat::Astc6x6: return srgb ? Type::SRGB8_ALPHA8_ASTC_6x6 : Type::RGBA_ASTC_6x6;
    case BlockFormat::Astc8x8: return srgb ? Type::SRGB8_ALPHA8_ASTC_8x8 : Type::RGBA_ASTC_8x8;
    case BlockFormat::Bc1: return srgb ? Type::DXT1_SRGB : Type::DXT1_RGB;
    case BlockFormat::Bc3: return srgb ? Type::DXT5_SRGBA : Type::DXT5_RGBA;
    case BlockFormat::Bc5: break;
    }
    return Type::RED_GREEN_RGTC2;
}
// Where a normal map has its x and y; the shader's `normalIn`.
enum class NormalIn : int { Rgb = 0, RedAlpha = 1, RedGreen = 2 };
// A texture to draw with, or none, and how to read it when it is a normal map.
struct Picture { Texture *texture = nullptr; NormalIn normal_in = NormalIn::Rgb; };
// A picture of the game's pack on the GPU, once in each color space however many models and materials show it. One that could
// not be read or taken stays without a texture, so that it is tried and told of once.
struct PackedPicture : Picture { std::size_t bytes = 0; std::shared_ptr<const assets::PackedTexture> source; };
enum Slot : std::size_t { BaseColorSlot, MetallicRoughnessSlot, NormalSlot, OcclusionSlot, EmissiveSlot, SlotCount };
constexpr std::array<const char *, SlotCount> slot_names{"baseColorMap", "metallicRoughnessMap", "normalMap", "occlusionMap", "emissiveMap"};
// Everything a material instance is set to; compared to skip writes when nothing changed.
struct Parameters {
    float4 base_color{1, 1, 1, 1};
    float roughness = 0.65f, metallic = 0;
    float3 emissive{0, 0, 0};
    float normal_scale = 1, occlusion_strength = 1, alpha_cutoff = 0.5f;
    float2 uv_scale{1, 1};
    AlphaMode alpha_mode = AlphaMode::Opaque;
    bool double_sided = false;
    std::array<Texture *, SlotCount> maps{}; // Null: the slot's fallback.
    NormalIn normal_in = NormalIn::Rgb;
    bool operator==(const Parameters &o) const {
        return base_color == o.base_color && roughness == o.roughness && metallic == o.metallic && emissive == o.emissive &&
               normal_scale == o.normal_scale && occlusion_strength == o.occlusion_strength && alpha_cutoff == o.alpha_cutoff &&
               uv_scale == o.uv_scale && alpha_mode == o.alpha_mode && double_sided == o.double_sided && maps == o.maps && normal_in == o.normal_in;
    }
};
// A range of the index buffer with its own material. `own_material` parts (GLB) use the values here; others take
// roughness and metallic from the object's Surface.
struct Part {
    uint32_t first = 0, count = 0;
    bool own_material = false;
    Parameters own;
};
// Bone indices and weights, in a vertex buffer of their own beside the main one.
struct SkinVertex { ushort4 bones; float4 weights; };
struct GpuMesh : Mesh {
    uint32_t generation = 1;
    std::vector<Part> parts;
    std::vector<Texture *> images; // Its own, from pixels.
    std::size_t image_bytes = 0;
    std::vector<std::shared_ptr<PackedPicture>> packed; // Out of the pack, perhaps another model's too.
    // Levels of detail (Milestone 12, slice 3): the ranges of the index buffer that draw each, by part. The first is the
    // model itself; most meshes have no other. A level the next one always comes before is left out. `thresholds`: LevelsOfDetail.hpp, one for each level after the first.
    struct Level { std::vector<assets::IndexRange> parts; std::uint32_t triangles = 0; };
    std::vector<Level> levels;
    std::vector<double> thresholds;
    double longest = 0; // The longest side of `bounds`, in metres.
    const assets::IndexRange &range(std::size_t level, std::size_t part) const { return levels[level].parts[part]; }
    // Skinned meshes: the skeleton and bones without per-vertex data, the rest pose's palette and its box.
    assets::MeshSkin rig;
    std::vector<mat4f> rest_palette;
    bool skinned() const { return !rest_palette.empty(); }
};
mat4f matrix(const std::array<float, 16> &m) {
    mat4f out;
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) out[c][r] = m[std::size_t(c * 4 + r)];
    return out;
}
std::vector<mat4f> matrices(const std::vector<assets::Matrix4> &palette) {
    std::vector<mat4f> out;
    out.reserve(palette.size());
    for (const auto &m : palette) out.push_back(matrix(m));
    return out;
}
Box box(const assets::Bounds &b) {
    Box out;
    out.set(float3{b.min[0], b.min[1], b.min[2]}, float3{b.max[0], b.max[1], b.max[2]});
    out.halfExtent = max(out.halfExtent, float3(0.001f)); // A flat model still needs a volume to pass culling.
    return out;
}
// The model itself as its first level, once its parts are known.
void first_level(GpuMesh &mesh) {
    GpuMesh::Level whole;
    for (const auto &part : mesh.parts) {
        whole.parts.push_back({part.first, part.count});
        whole.triangles += part.count / 3;
    }
    mesh.levels.insert(mesh.levels.begin(), std::move(whole));
    mesh.longest = 2 * double(max(mesh.bounds.halfExtent));
}
// A standalone image, uploaded once per color space it is used in; one from a pack of compressed textures is there by use.
struct GpuTexture {
    Texture *srgb = nullptr, *linear = nullptr;
    uint32_t generation = 0;
    std::size_t bytes = 0;
    std::array<std::shared_ptr<PackedPicture>, assets::texture_uses> packed;
};
// What an asset's compressed pictures take, each counted once.
template <typename Pictures> std::size_t packed_bytes(const Pictures &pictures) {
    std::set<const PackedPicture *> seen;
    std::size_t bytes = 0;
    for (const auto &picture : pictures) if (picture && seen.insert(picture.get()).second) bytes += picture->bytes;
    return bytes;
}
struct ParticleVertex { float3 position; float4 color; float2 uv; };
// One particle batch on the GPU: a quad per particle, rewritten every frame. Capacity grows by doubling.
struct GpuParticles {
    utils::Entity entity;
    VertexBuffer *vertices = nullptr;
    IndexBuffer *indices = nullptr;
    uint32_t capacity = 0;
    MaterialInstance *instance = nullptr;
    ParticleBlendMode blend = ParticleBlendMode::Additive;
    Texture *image = nullptr;
    float strength = -1;
};
Mesh mesh(Engine &engine, const std::vector<Vertex> &vertices, const std::vector<uint16_t> &indices, Box bounds) {
    Mesh result;
    result.vertices = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(vertices.size())).bufferCount(1)
        .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(Vertex, position), sizeof(Vertex))
        .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, offsetof(Vertex, tangent), sizeof(Vertex))
        .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, offsetof(Vertex, color), sizeof(Vertex))
        .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(Vertex, uv), sizeof(Vertex)).build(engine);
    result.indices = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(indices.size())).bufferType(IndexBuffer::IndexType::USHORT).build(engine);
    result.count = static_cast<uint32_t>(indices.size());
    result.bounds = bounds;
    result.bytes = vertices.size() * sizeof(Vertex) + indices.size() * sizeof(uint16_t);
    result.vertices->setBufferAt(engine, 0, detail::upload(vertices.data(), vertices.size() * sizeof(Vertex)));
    result.indices->setBuffer(engine, detail::upload(indices.data(), indices.size() * sizeof(uint16_t)));
    return result;
}
// The shader's bitangent is cross(n, t) * sign(q.w), and it must point at the top of the image: a normal map's +Y (glTF's
// convention). packTangentFrame makes w positive when the matrix's second column is along cross(t, n), hence that column.
// Checked by readback: the "normal map +Y" case of --render-test.
quatf tangent_frame(float3 t, float3 n, float handedness = 1) { return mat3f::packTangentFrame(mat3f(t, cross(t, n) * handedness, n)); }
GpuMesh builtin(Mesh mesh) {
    GpuMesh result; static_cast<Mesh &>(result) = mesh;
    Part part; part.count = mesh.count; result.parts = {part};
    first_level(result);
    return result;
}
Mesh cube(Engine &engine) {
    std::vector<Vertex> vertices; std::vector<uint16_t> indices;
    for (float3 n : {float3{1,0,0}, float3{-1,0,0}, float3{0,1,0}, float3{0,-1,0}, float3{0,0,1}, float3{0,0,-1}}) {
        const float3 t = normalize(cross(std::abs(n.y) > 0.5f ? float3{0,0,1} : float3{0,1,0}, n));
        const float3 b = cross(n, t);
        const auto q = tangent_frame(t, n);
        const auto start = static_cast<uint16_t>(vertices.size());
        // The image's first row (v = 0) is at +b, so an image reads upright on the sides.
        for (float2 corner : {float2{-0.5f,-0.5f}, float2{0.5f,-0.5f}, float2{0.5f,0.5f}, float2{-0.5f,0.5f}})
            vertices.push_back({n * 0.5f + t * corner.x + b * corner.y, q, {1,1,1,1}, {corner.x + 0.5f, 0.5f - corner.y}});
        for (int index : {0,1,2,0,2,3}) indices.push_back(static_cast<uint16_t>(start + index));
    }
    return mesh(engine, vertices, indices, {{0,0,0},{0.5f,0.5f,0.5f}});
}
// UV sphere of radius 0.5; the tangent follows increasing longitude, which stays defined at the poles.
Mesh sphere(Engine &engine) {
    constexpr int slices = 32, stacks = 16;
    std::vector<Vertex> vertices; std::vector<uint16_t> indices;
    for (int i = 0; i <= stacks; ++i) {
        const float theta = float(std::numbers::pi) * float(i) / stacks;
        for (int j = 0; j <= slices; ++j) {
            const float phi = 2 * float(std::numbers::pi) * float(j) / slices;
            const float3 n{std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi)};
            // The first row is at the north pole; cross(n, t) points south, hence the handedness.
            vertices.push_back({n * 0.5f, tangent_frame(float3{-std::sin(phi), 0, std::cos(phi)}, n, -1), {1,1,1,1}, {float(j) / slices, float(i) / stacks}});
        }
    }
    for (int i = 0; i < stacks; ++i) for (int j = 0; j < slices; ++j) {
        const auto a = static_cast<uint16_t>(i * (slices + 1) + j), b = static_cast<uint16_t>(a + slices + 1);
        // Counter-clockwise seen from outside.
        for (int index : {int(a), a + 1, int(b), a + 1, b + 1, int(b)}) indices.push_back(static_cast<uint16_t>(index));
    }
    return mesh(engine, vertices, indices, {{0,0,0},{0.5f,0.5f,0.5f}});
}
Mesh plane(Engine &engine) {
    const auto q = tangent_frame({1,0,0}, {0,1,0});
    // v grows with +Z, so looking down with -Z up the screen shows an image upright.
    const std::vector<Vertex> vertices{{{-0.5f,0,-0.5f}, q, {1,1,1,1}, {0,0}}, {{0.5f,0,-0.5f}, q, {1,1,1,1}, {1,0}},
                                       {{0.5f,0,0.5f}, q, {1,1,1,1}, {1,1}}, {{-0.5f,0,0.5f}, q, {1,1,1,1}, {0,1}}};
    return mesh(engine, vertices, {0,2,1,0,3,2}, {{0,0,0},{0.5f,0.01f,0.5f}});
}
// Filament clamps each of these, so a wide EV range needs all three. EV100 = log2(aperture^2 / shutter * 100 / ISO).
void set_exposure(Camera &camera, double ev100) {
    const float aperture = ev100 > 14 ? 16.f : 1.f;
    double shutter = double(aperture) * aperture / std::pow(2.0, ev100);
    double iso = 100;
    if (shutter > 30) { iso = 100 * shutter / 30; shutter = 30; }
    camera.setExposure(aperture, float(shutter), float(iso));
}
// Equirectangular RGBA, rows top to bottom: a vertical gradient from sky through horizon to ground, sharper near the horizon.
std::vector<float> procedural_sky(const RenderEnvironment &e, uint32_t width, uint32_t height) {
    std::vector<float> pixels(std::size_t(width) * height * 4);
    const auto mix = [](const Vec3 &a, const Vec3 &b, double t) { return Vec3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; };
    for (uint32_t y = 0; y < height; ++y) {
        const double elevation = 1 - 2 * (y + 0.5) / height; // +1 at the zenith, -1 at the nadir.
        const Vec3 c = elevation >= 0 ? mix(e.horizon_color, e.sky_color, std::pow(elevation, 0.55)) : mix(e.horizon_color, e.ground_color, std::pow(-elevation, 0.3));
        for (uint32_t x = 0; x < width; ++x) {
            float *p = pixels.data() + (std::size_t(y) * width + x) * 4;
            p[0] = float(c.x); p[1] = float(c.y); p[2] = float(c.z); p[3] = 1;
        }
    }
    return pixels;
}
const ToneMapper *new_tone_mapper(ToneMapping tone) {
    switch (tone) {
    case ToneMapping::Filmic: return new FilmicToneMapper;
    case ToneMapping::Agx: return new AgxToneMapper;
    case ToneMapping::PbrNeutral: return new PBRNeutralToneMapper;
    case ToneMapping::Linear: return new LinearToneMapper;
    default: return new ACESLegacyToneMapper;
    }
}
}
struct DesktopRenderer::Impl {
    struct PartState { MaterialInstance *instance = nullptr; Parameters applied; bool written = false; };
    // `pose`: what its bones were last set from; null is the rest pose it is built with.
    // `level`: the level of detail it was last given, colour and shadow alike; `triangles` that level's and the model's.
    struct Object {
        utils::Entity entity; std::vector<PartState> parts; MeshHandle mesh; bool shadows = true; bool skinned = false; Pose pose;
        std::uint8_t level = 0;
        std::uint32_t triangles = 0, full_triangles = 0;
    };
    struct Light { utils::Entity entity; LightKind kind; bool shadows = false; };
    using Key = std::pair<std::uint64_t, EntityId>; // Frame scene identity, entity.
#ifdef _WIN32
    detail::WglPlatform wgl; // Outlives the engine, which ~Impl destroys first.
#endif
    Engine *engine = nullptr;
    Renderer *renderer = nullptr;
    SwapChain *swap = nullptr;
    filament::Scene *scene = nullptr;
    View *view = nullptr;
    Camera *camera = nullptr;
    Skybox *flat_sky = nullptr, *image_sky = nullptr;
    Material *grid_material = nullptr;
    std::array<Material *, 3> pbr{}; // By AlphaMode.
    std::array<Material *, 2> particle_materials{}; // By ParticleBlendMode.
    Texture *particle_dot = nullptr;
    std::map<std::uint64_t, GpuParticles> particles; // By batch key.
    std::size_t particles_drawn = 0;
    Texture *color = nullptr, *depth = nullptr;
    std::array<Texture *, SlotCount> fallbacks{};
    RenderTarget *target = nullptr;
    utils::Entity camera_entity, grid, sun, fill;
    bool editor_lights = true, grid_shown = true;
    double grid_spacing = 1;
    Mesh grid_mesh;
    std::map<uint32_t, GpuMesh> meshes; // By handle index: the built-ins, then uploaded assets.
    std::map<uint32_t, GpuTexture> textures;
    std::vector<GpuMesh> retired_meshes; // Replaced this sync; freed once no object draws them.
    std::vector<Texture *> retired_textures;
    TextureHandle ui_shown; // ui_picture()'s.
    std::vector<std::string> issues;
    // Filament's command stream (Milestone 12 limits, issue 1). Commands for its render thread go into a ring buffer,
    // and only when a batch is handed over (Engine::flush, or the end of a frame) does Filament check that the batch
    // fits the part of the ring the render thread has finished with. At least minCommandBufferSizeMB of it is free
    // when a batch starts; more is luck. setBones copies every bone into the stream (64 bytes a bone, about 3.4 KB a
    // Mannequin), and nothing handed the bones over between two frames, so 750-820 animated Mannequins (2.7 MB)
    // overflowed it when the render thread was behind, and from about 1,900 every frame did: Filament aborts then.
    // What this renderer adds to the stream in bulk is counted in `stream`, and the batch is handed over at half the
    // guaranteed size. A flush waits while the render thread is behind, so a frame with very many characters gets
    // slower; none aborts. Frames that keep needing several flushes (half a second of them in a row; the first frames,
    // which also create every renderable, do not count alone) are said once, as a renderer issue (the editor's
    // notifications, the player's game log); every frame's count is in stats() for the perf logs.
    static constexpr std::size_t stream_flushes_heavy = 4, stream_heavy_frames_warned = 30;
    std::size_t stream_bytes = 0, stream_budget = 0;
    std::size_t stream_flushes = 0, last_stream_flushes = 0; // This frame's so far; the latest finished frame's.
    std::size_t stream_heavy_frames = 0;                     // Frames in a row with stream_flushes_heavy or more.
    bool stream_warned = false;
    void stream(std::size_t bytes) {
        stream_bytes += bytes;
        if (stream_bytes < stream_budget) return;
        engine->flush();
        stream_bytes = 0;
        ++stream_flushes;
    }
    // At the end of each frame: the count kept, and said once when it stays high.
    void end_stream_frame() {
        stream_heavy_frames = stream_flushes >= stream_flushes_heavy ? stream_heavy_frames + 1 : 0;
        if (stream_heavy_frames >= stream_heavy_frames_warned && !stream_warned) {
            stream_warned = true;
            issues.push_back("Each frame sends about " + std::to_string((stream_flushes * stream_budget) >> 20) +
                             " MB of bone and object data to Filament's command stream, more than it takes at once: it is sent in " +
                             std::to_string(stream_flushes + 1) + " parts, each waiting for the GPU, so frames are slower (" +
                             std::to_string(objects.size()) + " objects). Said once.");
        }
        last_stream_flushes = stream_flushes;
        stream_flushes = 0;
        stream_bytes = 0;
    }
    // What a setBones of `bones` bones adds: Filament's BoneData (three rows and a cofactor, 64 bytes) a bone, plus the
    // command and its alignment.
    static constexpr std::size_t bone_stream_bytes(std::size_t bones) { return bones * 64 + 256; }
    std::map<Key, Object> objects;
    std::map<Key, Light> lights;
    double level_bias = default_level_bias;
    LevelView level_eye; // This frame's.
    std::uint64_t level_switches = 0;
    // Light limits a frame went past (bits: lights in view, punctual shadow maps, shadowed directional lights), said once
    // a scene identity (Milestone 12, fix F5).
    std::uint64_t light_limits_scene = 0;
    unsigned light_limits_said = 0;
    // Crowds (Milestone 9): an instanced renderable each, posed from a vertex animation's textures.
    Material *crowd_material = nullptr;
    struct CrowdRecord {
        utils::Entity entity;
        std::size_t capacity = 0;
        std::vector<MaterialInstance *> parts;
        Texture *instances = nullptr; // Four texels per instance, 256 a row: its matrix's rows; frame a, frame b, blend, tint.
        MeshHandle mesh;
        std::uint64_t animation = 0;
    };
    std::map<Key, CrowdRecord> crowds;
    struct VatTextures { Texture *positions = nullptr, *normals = nullptr; };
    std::map<std::uint64_t, VatTextures> vat_textures;
    std::size_t crowds_drawn = 0, crowd_instances_drawn = 0;
    // ---- Instance sets (Milestone 12, slice 2b) ----
    // A set is cut into tiles (InstanceTiles.hpp). A tile is two renderables: one the camera sees, which casts no shadow,
    // and one for shadow maps, its colour pass culled away (Filament then drops the draw). So each draws a list of
    // placements of its own, and what stands behind the camera and shadows the view is not drawn for the camera. Ambient
    // occlusion's depth pass culls as shadows do, not as colour does, and would draw the second one too; it leaves out
    // what is blended, so an opaque part's shadows are drawn with the blended material (set_material). Three
    // things say where an instance is, each written only when it changes: the renderable's transform (the set's own), the
    // set's `placements` texture, and `slots`, one texture for all sets with each renderable's list of placements.
    static constexpr std::size_t slots_a_row = 1024, placements_a_row = 256; // As instance_placement.glsl reads them.
    enum class SetPass : std::uint8_t { Camera, Shadow, Mask };
    struct SetBatch {
        utils::Entity entity;
        SetPass pass = SetPass::Camera;
        std::size_t tile = 0;
        std::uint8_t level = 0;            // Of detail: each has a list, and so a renderable, of its own.
        bool in_scene = false;             // Of a mesh with levels only batches that draw something are.
        std::uint32_t base = 0, count = 0; // Its places in `slots`, and how many of them hold something to draw.
        std::vector<std::uint32_t> only;   // A mask of placements outlined by themselves: it lists those of these, by index,
                                           // that are drawn in its level. Else empty.
        std::vector<MaterialInstance *> parts;
    };
    struct SetRecord {
        MeshHandle mesh;
        InstanceList placements;
        bool cast_shadows = true;
        bool shadows = false;  // Has shadow batches: it casts, and a part of it is not blended.
        bool blended = false;  // A part of it is: its instances are listed back to front.
        WorldTransform world;
        std::array<double, 3> mesh_center{}, mesh_half{};
        InstanceTiles tiles;
        // Levels of detail (slice 3): how many it is drawn in, and by place, each placement's longest side and the level it
        // was last listed in. Colour and shadow use the same one, or a surface would shade itself where the two differ. A set
        // with a blended part has one level: its placements are drawn back to front, which one list can do and several cannot.
        std::size_t levels = 1;
        std::vector<float> longest;
        std::vector<std::uint8_t> level;
        std::vector<double> thresholds;             // The mesh's, as are the next.
        std::vector<std::uint32_t> level_triangles; // By level.
        std::size_t moved = 0; // Placements changed since it was cut into tiles, which then fit less well.
        Texture *placed = nullptr;
        std::vector<Parameters> applied; // By part.
        std::vector<SetBatch> batches;
        Outline outline = Outline::None;
        std::shared_ptr<const InstanceMarks> marks;
        std::vector<char> hidden; // By index, 1 for a hidden placement; empty when none is.
        bool stale = true;     // What it draws has to be worked out again.
        bool made = false;
    };
    std::map<Key, SetRecord> sets;
    std::array<Material *, 3> pbr_instanced{}; // By AlphaMode.
    Material *mask_instanced_material = nullptr;
    Texture *slots = nullptr;
    std::vector<float> slot_values;  // What `slots` holds.
    bool slots_moved = false;        // Batches came or went: their places are given out anew.
    std::vector<CullVolume> set_camera_volume, set_shadow_volumes; // What the lists were made for.
    LevelView set_level_eye;
    std::map<uint32_t, GpuMesh> rested_meshes; // Skinned meshes as they rest, without bones, for sets of them.
    std::uint64_t set_uploads = 0;
    std::unique_ptr<detail::ImGuiRenderer> ui;
    unsigned viewport_width = 0, viewport_height = 0;
    // What time_pictures() draws into, made when it is first asked for: the scene alone with as many bits as the picture
    // before tone mapping has, and the whole picture in the window's place.
    struct TimedTarget { Texture *color = nullptr, *depth = nullptr; RenderTarget *target = nullptr; unsigned width = 0, height = 0; };
    TimedTarget timed_scene, timed_window;
    void destroy(TimedTarget &t) {
        engine->destroy(t.target); destroy(t.color); destroy(t.depth);
        t = {};
    }
    RenderTarget *timed(TimedTarget &t, unsigned width, unsigned height, Texture::InternalFormat format, bool depth_too) {
        if (t.target && t.width == width && t.height == height) return t.target;
        destroy(t);
        t.width = width; t.height = height;
        t.color = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
            .format(format).usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE | Texture::Usage::BLIT_SRC).build(*engine);
        RenderTarget::Builder builder;
        builder.texture(RenderTarget::AttachmentPoint::COLOR, t.color);
        if (depth_too) {
            t.depth = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
                .format(Texture::InternalFormat::DEPTH24).usage(Texture::Usage::DEPTH_ATTACHMENT).build(*engine);
            builder.texture(RenderTarget::AttachmentPoint::DEPTH, t.depth);
        }
        return t.target = builder.build(*engine);
    }
    // Image-based lighting, rebuilt when its source changes.
    std::unique_ptr<IBLPrefilterContext> ibl_context;
    Texture *sky_cubemap = nullptr, *reflections = nullptr, *irradiance = nullptr;
    IndirectLight *indirect = nullptr;
    std::optional<RenderEnvironment> applied_environment;
    std::uint64_t environment_builds = 0;
    ColorGrading *grading = nullptr;
    // The material preview: a sphere in its own scene and view, drawn into its own texture.
    static constexpr uint32_t preview_size = 256;
    filament::Scene *preview_scene = nullptr;
    View *preview_view = nullptr;
    Camera *preview_camera = nullptr;
    utils::Entity preview_camera_entity, preview_object, preview_light;
    std::array<MaterialInstance *, 3> preview_instances{};
    AlphaMode preview_mode = AlphaMode::Opaque;
    Texture *preview_color = nullptr, *preview_depth = nullptr;
    RenderTarget *preview_target = nullptr;
    Skybox *preview_sky = nullptr;
    MaterialHandle preview_material;
    std::optional<Parameters> preview_applied;
    // Thumbnails share one scene, view and depth buffer; each has its own color texture.
    static constexpr uint32_t thumbnail_size = 128;
    struct ThumbnailRequest { uint64_t key; MeshHandle mesh; MaterialHandle material; };
    struct ThumbnailImage { Texture *color = nullptr; RenderTarget *target = nullptr; bool flipped = false; };
    std::vector<ThumbnailRequest> thumbnail_requests;
    std::map<uint64_t, ThumbnailImage> thumbnails;
    std::vector<ThumbnailImage> retired_thumbnails;
    filament::Scene *thumbnail_scene = nullptr;
    View *thumbnail_view = nullptr;
    Camera *thumbnail_camera = nullptr;
    Skybox *thumbnail_sky = nullptr;
    Texture *thumbnail_depth = nullptr;
    utils::Entity thumbnail_camera_entity, thumbnail_light, thumbnail_object;
    std::vector<MaterialInstance *> thumbnail_instances;
    std::optional<ThumbnailRequest> thumbnail_drawing; // In case the frame that should draw it is skipped.
    // The selection outline (slice 7). Outlined objects are drawn again, as flat values, into a mask the viewport's size,
    // sharing their meshes and bones; then a full-screen pass over the viewport's image draws what lies just outside the
    // mask. Both views use the main camera.
    struct MaskObject { utils::Entity entity; MeshHandle mesh; Outline outline = Outline::None; Pose pose; std::uint8_t level = 0; };
    std::map<Key, MaskObject> masks;
    filament::Scene *mask_scene = nullptr, *outline_scene = nullptr;
    View *mask_view = nullptr, *outline_view = nullptr;
    Skybox *mask_sky = nullptr; // Black: what clears the mask each frame.
    Material *mask_material = nullptr, *outline_material = nullptr;
    std::array<MaterialInstance *, 2> mask_instances{}; // Selected, Primary.
    MaterialInstance *outline_instance = nullptr;
    Texture *mask_color = nullptr, *mask_depth = nullptr;
    RenderTarget *mask_target = nullptr;
    Mesh outline_mesh;
    utils::Entity outline_object;
    float outline_width = 0;

    // The pictures of the pack that are on the GPU, by their pack, file and color space; swept once no asset holds one.
    std::map<std::tuple<const assets::ContentSource *, std::string, bool>, std::shared_ptr<PackedPicture>> packed_pictures;
    std::size_t blocks_under_way = 0; // Bytes handed to Filament since it was last waited for.

    bool too_large(std::uint32_t width, std::uint32_t height) {
        const auto limit = Texture::getMaxTextureSize(*engine, Texture::Sampler::SAMPLER_2D);
        if (width <= limit && height <= limit) return false;
        issues.push_back("A " + std::to_string(width) + "x" + std::to_string(height) + " image exceeds the GPU limit of " + std::to_string(limit) + " and is shown white");
        return true;
    }
    // A compressed texture with the mips it came with. Null when the GPU cannot take it.
    Texture *upload(assets::BlockTexture data, const std::string &file, bool srgb) {
        if (too_large(data.width, data.height)) return nullptr;
        const auto format = card_format(data.format, srgb);
        if (!Texture::isTextureFormatSupported(*engine, format)) {
            issues.push_back(file + " is compressed as " + assets::to_string(data.format) + ", which this graphics chip cannot read, and is shown white");
            return nullptr;
        }
        // One copy in main memory, let go when the last level is with the driver.
        struct Held { std::vector<std::uint8_t> blocks; std::atomic<std::size_t> levels; };
        const auto levels = data.levels(); // Views, which stay where they are as the blocks move.
        auto *held = new Held{std::move(data.blocks), levels.size()};
        const auto let_go = [](void *, std::size_t, void *user) {
            auto *of = static_cast<Held *>(user);
            if (--of->levels == 0) delete of;
        };
        blocks_under_way += held->blocks.size();
        auto *texture = Texture::Builder().width(data.width).height(data.height).levels(std::uint8_t(levels.size())).sampler(Texture::Sampler::SAMPLER_2D).format(format).build(*engine);
        for (std::size_t i = 0; i < levels.size(); ++i) {
            const auto &level = levels[i];
            texture->setImage(*engine, i, 0, 0, level.width, level.height,
                Texture::PixelBufferDescriptor(level.blocks.data(), level.blocks.size(), given_format(data.format, srgb), std::uint32_t(level.blocks.size()), let_go, held));
        }
        // A room is read in one go, and Filament would hold all of it until the driver has taken it.
        constexpr std::size_t most_under_way = 32 << 20;
        if (blocks_under_way >= most_under_way) {
            engine->flushAndWait();
            blocks_under_way = 0;
        }
        return texture;
    }
    // A picture of the pack, read and uploaded when no other asset has it on the GPU yet.
    std::shared_ptr<PackedPicture> packed_picture(const std::shared_ptr<const assets::PackedTexture> &source, bool srgb) {
        auto &known = packed_pictures[{source->pack(), source->file(), srgb}];
        if (known) return known;
        known = std::make_shared<PackedPicture>();
        known->source = source;
        auto content = source->read();
        if (!content) {
            issues.push_back(source->file() + " cannot be read and is shown white: " + content.error().message);
        } else if (auto *blocks = std::get_if<assets::BlockTexture>(&content.value())) {
            if (blocks->use == assets::TextureUse::Normal) known->normal_in = blocks->format == assets::BlockFormat::Bc5 ? NormalIn::RedGreen : NormalIn::RedAlpha;
            const auto bytes = blocks->blocks.size();
            known->texture = upload(std::move(*blocks), source->file(), srgb);
            known->bytes = known->texture ? bytes : 0;
        } else {
            known->texture = upload(std::get<assets::TextureData>(content.value()), srgb);
            known->bytes = bytes_of(known->texture);
        }
        return known;
    }
    // What a use shows of an image out of a pack, or null when the image holds its pixels. Without anything for this use (a normal
    // map alone, asked for as a colour) it is white, kept by who asked so that it is told of once.
    std::shared_ptr<PackedPicture> packed_image(const assets::TextureData &data, assets::TextureUse use, bool srgb) {
        if (const auto source = assets::packed_for(data, use)) return packed_picture(source, srgb);
        const auto other = std::ranges::find_if(data.packed, [](const auto &place) { return place != nullptr; });
        if (other == data.packed.end()) return nullptr;
        issues.push_back((*other)->file() + " was packed as a normal map only and is shown white where it is used as another picture");
        return std::make_shared<PackedPicture>();
    }
    // Once nothing drawn has them and the assets that did are gone.
    void sweep_packed_pictures() {
        std::erase_if(packed_pictures, [&](const auto &entry) {
            if (entry.second.use_count() > 1) return false;
            destroy(entry.second->texture);
            return true;
        });
    }
    // Null when the GPU cannot take the image; the caller falls back to white, so the asset still draws.
    Texture *upload(const assets::TextureData &data, bool srgb) {
        if (too_large(data.width, data.height)) return nullptr;
        uint8_t levels = 1;
        for (auto size = std::max(data.width, data.height); size > 1; size /= 2) ++levels;
        auto *texture = Texture::Builder().width(data.width).height(data.height).levels(levels).sampler(Texture::Sampler::SAMPLER_2D)
            .format(srgb ? Texture::InternalFormat::SRGB8_A8 : Texture::InternalFormat::RGBA8)
            .usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE).build(*engine);
        texture->setImage(*engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(data.pixels.data(), data.pixels.size()), data.pixels.size(),
            Texture::Format::RGBA, Texture::Type::UBYTE, detail::release));
        texture->generateMipmaps(*engine);
        return texture;
    }
    GpuMesh upload(const assets::MeshData &data, uint32_t generation) {
        std::vector<Vertex> vertices; vertices.reserve(data.vertices.size());
        for (const auto &v : data.vertices) {
            const float3 n{v.normal[0], v.normal[1], v.normal[2]};
            float3 t{v.tangent[0], v.tangent[1], v.tangent[2]};
            t = t - n * dot(n, t);
            if (const float len = length(t); len > 1e-5f) t /= len;
            else t = normalize(cross(std::abs(n.y) > 0.5f ? float3{0,0,1} : float3{0,1,0}, n));
            vertices.push_back({{v.position[0], v.position[1], v.position[2]}, tangent_frame(t, n, v.tangent[3] < 0 ? -1.f : 1.f), {1,1,1,1}, {v.uv[0], v.uv[1]}});
        }
        GpuMesh result;
        result.generation = generation;
        const bool skinned = !data.skin.empty() && !data.skin.bindings.empty() && data.skin.bindings.size() <= assets::max_skin_bindings &&
                             data.skin.influences.size() == data.vertices.size();
        auto builder = VertexBuffer::Builder().vertexCount(static_cast<uint32_t>(vertices.size())).bufferCount(skinned ? 2 : 1)
            .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(Vertex, position), sizeof(Vertex))
            .attribute(VertexAttribute::TANGENTS, 0, VertexBuffer::AttributeType::FLOAT4, offsetof(Vertex, tangent), sizeof(Vertex))
            .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, offsetof(Vertex, color), sizeof(Vertex))
            .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(Vertex, uv), sizeof(Vertex));
        if (skinned)
            builder.attribute(VertexAttribute::BONE_INDICES, 1, VertexBuffer::AttributeType::USHORT4, offsetof(SkinVertex, bones), sizeof(SkinVertex))
                .attribute(VertexAttribute::BONE_WEIGHTS, 1, VertexBuffer::AttributeType::FLOAT4, offsetof(SkinVertex, weights), sizeof(SkinVertex));
        result.vertices = builder.build(*engine);
        // The levels of detail that are ever drawn follow the model in its index buffer; they draw its vertices.
        std::vector<double> errors;
        for (const auto &level : data.levels) errors.push_back(level.error);
        const auto thresholds = level_thresholds(errors);
        const auto used = levels_drawn(thresholds);
        std::size_t index_count = data.indices.size();
        for (const auto k : used) index_count += data.levels[k].indices.size();
        result.indices = IndexBuffer::Builder().indexCount(static_cast<uint32_t>(index_count)).bufferType(IndexBuffer::IndexType::UINT).build(*engine);
        result.count = static_cast<uint32_t>(data.indices.size());
        result.bytes = vertices.size() * (sizeof(Vertex) + (skinned ? sizeof(SkinVertex) : 0)) + index_count * sizeof(uint32_t);
        result.vertices->setBufferAt(*engine, 0, detail::upload(vertices.data(), vertices.size() * sizeof(Vertex)));
        if (used.empty()) result.indices->setBuffer(*engine, detail::upload(data.indices.data(), data.indices.size() * sizeof(uint32_t)));
        else {
            std::vector<uint32_t> indices; indices.reserve(index_count);
            indices.insert(indices.end(), data.indices.begin(), data.indices.end());
            for (const auto k : used) {
                const auto &level = data.levels[k];
                GpuMesh::Level ranges;
                for (const auto &part : level.parts) ranges.parts.push_back({static_cast<uint32_t>(indices.size()) + part.first_index, part.index_count});
                ranges.triangles = static_cast<uint32_t>(level.indices.size() / 3);
                result.levels.push_back(std::move(ranges));
                result.thresholds.push_back(thresholds[k]);
                indices.insert(indices.end(), level.indices.begin(), level.indices.end());
            }
            result.indices->setBuffer(*engine, detail::upload(indices.data(), indices.size() * sizeof(uint32_t)));
        }
        if (skinned) {
            std::vector<SkinVertex> skin; skin.reserve(data.vertices.size());
            for (const auto &influence : data.skin.influences) {
                const auto &b = influence.binding; const auto &w = influence.weight;
                skin.push_back({ushort4{b[0], b[1], b[2], b[3]}, float4{w[0], w[1], w[2], w[3]}});
            }
            result.vertices->setBufferAt(*engine, 1, detail::upload(skin.data(), skin.size() * sizeof(SkinVertex)));
            result.rig.joints = data.skin.joints;
            result.rig.bindings = data.skin.bindings;
            result.rest_palette = matrices(assets::skinning_palette(result.rig, assets::rest_pose(result.rig)));
        }
        result.bounds = box(data.bounds); // As it rests; a pose replaces it with the box of that pose.
        std::vector<Picture> pictures; // As the parts name them.
        for (const auto &image : data.images) {
            if (auto packed = packed_image(*image, image->srgb ? assets::TextureUse::Color : assets::TextureUse::Mask, image->srgb)) {
                result.packed.push_back(std::move(packed));
                pictures.push_back(*result.packed.back());
                continue;
            }
            result.images.push_back(upload(*image, image->srgb));
            result.image_bytes += bytes_of(result.images.back());
            pictures.push_back({result.images.back()});
        }
        const auto own_image = [&](int index) { return index >= 0 ? pictures.at(static_cast<std::size_t>(index)).texture : nullptr; };
        for (const auto &source : data.submeshes) {
            Part part{source.first_index, source.index_count, true, {}};
            const auto &m = source.material;
            part.own.base_color = {m.base_color[0], m.base_color[1], m.base_color[2], m.base_color[3]};
            part.own.roughness = m.roughness; part.own.metallic = m.metallic;
            part.own.emissive = {m.emissive[0], m.emissive[1], m.emissive[2]};
            part.own.normal_scale = m.normal_scale; part.own.occlusion_strength = m.occlusion_strength;
            part.own.alpha_cutoff = m.alpha_cutoff; part.own.double_sided = m.double_sided;
            part.own.alpha_mode = m.alpha_mode == assets::AlphaMode::Mask ? AlphaMode::Mask : m.alpha_mode == assets::AlphaMode::Blend ? AlphaMode::Blend : AlphaMode::Opaque;
            part.own.maps = {own_image(m.image), own_image(m.metallic_roughness_image), own_image(m.normal_image), own_image(m.occlusion_image), own_image(m.emissive_image)};
            if (m.normal_image >= 0) part.own.normal_in = pictures.at(static_cast<std::size_t>(m.normal_image)).normal_in;
            result.parts.push_back(part);
        }
        if (result.parts.empty()) { Part whole; whole.count = result.count; result.parts = {whole}; }
        first_level(result);
        return result;
    }
    // The GPU mesh of a handle, uploaded if this is its first use or a new revision. Null for a stale handle.
    const GpuMesh *geometry(MeshHandle handle, const ResourceRegistry &registry) {
        const auto it = meshes.find(handle.index);
        if (it != meshes.end() && it->second.generation == handle.generation) return &it->second;
        const auto data = registry.find(handle);
        if (!data) return nullptr;
        if (it != meshes.end()) { retired_meshes.push_back(std::move(it->second)); meshes.erase(it); }
        return &meshes.emplace(handle.index, upload(*data, handle.generation)).first->second;
    }
    // The image of a handle as a slot uses it: a colour is sRGB, all else numbers. Null for none, or for an image the registry
    // no longer holds.
    Picture image(TextureHandle handle, assets::TextureUse use, const ResourceRegistry &registry, std::set<uint32_t> &used) {
        if (!handle.index) return {};
        used.insert(handle.index);
        auto it = textures.find(handle.index);
        if (it != textures.end() && it->second.generation != handle.generation) {
            for (auto *texture : {it->second.srgb, it->second.linear}) if (texture) retired_textures.push_back(texture);
            textures.erase(it); it = textures.end();
        }
        if (it == textures.end()) it = textures.emplace(handle.index, GpuTexture{nullptr, nullptr, handle.generation, 0, {}}).first;
        if (const auto &packed = it->second.packed[std::size_t(use)]) return *packed;
        const bool srgb = use == assets::TextureUse::Color;
        auto *&variant = srgb ? it->second.srgb : it->second.linear;
        if (variant) return {variant};
        const auto data = registry.find(handle);
        if (!data) return {};
        if (auto packed = packed_image(*data, use, srgb)) return *(it->second.packed[std::size_t(use)] = std::move(packed));
        variant = upload(*data, srgb);
        it->second.bytes += bytes_of(variant);
        return {variant};
    }
    // What a part of an object looks like: part slot > object material > the part's own > the Surface.
    Parameters parameters(const RenderObject &object, const Part &part, std::uint32_t index, const ResourceRegistry &registry, std::set<uint32_t> &used) {
        MaterialHandle chosen = object.material;
        for (const auto &slot : object.parts) if (slot.part == index) chosen = slot.material;
        const auto tint = vec(object.surface.linear_color);
        const float2 object_uv{float(object.surface.uv_scale_u), float(object.surface.uv_scale_v)};
        Parameters p;
        if (const MaterialDesc *desc = chosen == builtin_lit ? nullptr : registry.find(chosen)) {
            p.base_color = {vec(desc->base_color) * tint, float(desc->alpha)};
            p.roughness = float(desc->roughness); p.metallic = float(desc->metallic);
            p.emissive = vec(desc->emissive);
            p.normal_scale = float(desc->normal_scale); p.occlusion_strength = float(desc->occlusion_strength);
            p.alpha_cutoff = float(desc->alpha_cutoff); p.alpha_mode = desc->alpha_mode; p.double_sided = desc->double_sided;
            p.uv_scale = float2{float(desc->uv_scale_u), float(desc->uv_scale_v)} * object_uv;
            p.maps[BaseColorSlot] = image(desc->base_color_map, assets::TextureUse::Color, registry, used).texture;
            p.maps[MetallicRoughnessSlot] = image(desc->metallic_roughness_map, assets::TextureUse::Mask, registry, used).texture;
            const Picture normal = image(desc->normal_map, assets::TextureUse::Normal, registry, used);
            p.maps[NormalSlot] = normal.texture;
            p.normal_in = normal.normal_in;
            p.maps[OcclusionSlot] = image(desc->occlusion_map, assets::TextureUse::Mask, registry, used).texture;
            p.maps[EmissiveSlot] = image(desc->emissive_map, assets::TextureUse::Color, registry, used).texture;
        } else if (part.own_material) {
            p = part.own;
            p.base_color = {p.base_color.rgb * tint, p.base_color.a};
            p.uv_scale = object_uv;
        } else {
            p.base_color = {tint, 1};
            p.roughness = float(object.surface.roughness); p.metallic = float(object.surface.metallic);
            p.double_sided = object.surface.double_sided;
            p.uv_scale = object_uv;
        }
        if (auto *override_image = image(object.surface.texture, assets::TextureUse::Color, registry, used).texture) p.maps[BaseColorSlot] = override_image;
        return p;
    }
    void apply(MaterialInstance &m, const Parameters &p, const Parameters *before) {
        if (!before || !(before->base_color == p.base_color)) m.setParameter("baseColor", p.base_color);
        if (!before || before->roughness != p.roughness) m.setParameter("roughness", p.roughness);
        if (!before || before->metallic != p.metallic) m.setParameter("metallic", p.metallic);
        if (!before || !(before->emissive == p.emissive)) m.setParameter("emissive", p.emissive);
        if (!before || before->normal_scale != p.normal_scale) m.setParameter("normalScale", p.normal_scale);
        if (!before || before->occlusion_strength != p.occlusion_strength) m.setParameter("occlusionStrength", p.occlusion_strength);
        if (!before || !(before->uv_scale == p.uv_scale)) m.setParameter("uvScale", p.uv_scale);
        // A slot without a map takes the fallback, which has all three. (`maps` says null for it.)
        const auto normal_in = [](const Parameters &of) { return int(of.maps[NormalSlot] ? of.normal_in : NormalIn::Rgb); };
        if (!before || normal_in(*before) != normal_in(p)) m.setParameter("normalIn", normal_in(p));
        if (!before || before->double_sided != p.double_sided) {
            m.setDoubleSided(p.double_sided);
            m.setCullingMode(p.double_sided ? MaterialInstance::CullingMode::NONE : MaterialInstance::CullingMode::BACK);
        }
        if (p.alpha_mode == AlphaMode::Mask && (!before || before->alpha_cutoff != p.alpha_cutoff)) m.setMaskThreshold(p.alpha_cutoff);
        TextureSampler sampler(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
        sampler.setAnisotropy(8);
        for (std::size_t i = 0; i < SlotCount; ++i)
            if (!before || before->maps[i] != p.maps[i]) m.setParameter(slot_names[i], p.maps[i] ? p.maps[i] : fallbacks[i], sampler);
    }
    void init(void *window, const std::filesystem::path &materials) {
        // The command stream's sizes, stated here rather than left to the build's defaults (Filament from resources is
        // built with these on Windows and Android alike): 2 MiB free at the start of each batch, three batches in the
        // ring. `stream` keeps each batch this renderer makes under half of the 2 MiB.
        Engine::Config config;
        config.minCommandBufferSizeMB = 2;
        config.commandBufferSizeMB = 6;
        config.perFrameCommandsSizeMB = 2;
        config.perRenderPassArenaSizeMB = 3;
#ifdef _WIN32
        engine = Engine::Builder().backend(Engine::Backend::OPENGL).platform(wgl.platform()).config(&config).build();
#else
        // Filament's own platform for the system: EGL and OpenGL ES on Android, the window an ANativeWindow.
        engine = Engine::Builder().backend(Engine::Backend::OPENGL).config(&config).build();
#endif
        if (!engine) throw std::runtime_error("Filament OpenGL engine creation failed");
        // Filament checks, on every MaterialInstance destroyed, that no renderable still uses it, by reading every
        // primitive of every renderable (a correctness check, on by default; it changes nothing it draws): a scene
        // of N objects whose renderables are all replaced (entering and leaving Play, opening a scene) destroyed
        // at least N instances against up to 2N renderables, which took 6 s at 20,000 objects and 108 s at 100,000
        // (LIMITS.md issue 5). This renderer only destroys an instance after it has given its renderable another
        // (setMaterialInstanceAt) or destroyed the renderable (`remove`), so Release builds turn the check off; Debug
        // builds keep it, to catch a mistake there (new objects destroy no instance, but removing N objects still costs
        // a Debug build N passes over the renderables).
#ifdef NDEBUG
        engine->setFeatureFlag("engine.debug.assert_material_instance_in_use", false);
#endif
        stream_budget = std::size_t(engine->getConfig().minCommandBufferSizeMB) * 1024 * 1024 / 2;
        swap = engine->createSwapChain(window, SwapChain::CONFIG_READABLE);
        renderer = engine->createRenderer(); scene = engine->createScene(); view = engine->createView();
        camera_entity = utils::EntityManager::get().create(); camera = engine->createCamera(camera_entity);
        set_exposure(*camera, 15);
        view->setScene(scene); view->setCamera(camera);
        view->setAntiAliasing(AntiAliasing::FXAA);
        view->setMultiSampleAntiAliasingOptions({.enabled = true, .sampleCount = 4});
        flat_sky = Skybox::Builder().color({0.055f, 0.07f, 0.095f, 1}).build(*engine); scene->setSkybox(flat_sky);
        pbr[size_t(AlphaMode::Opaque)] = detail::material(*engine, materials / "pbr_opaque.filamat");
        pbr[size_t(AlphaMode::Mask)] = detail::material(*engine, materials / "pbr_masked.filamat");
        pbr[size_t(AlphaMode::Blend)] = detail::material(*engine, materials / "pbr_transparent.filamat");
        grid_material = detail::material(*engine, materials / "grid.filamat");
        particle_materials[size_t(ParticleBlendMode::Additive)] = detail::material(*engine, materials / "particle_add.filamat");
        particle_materials[size_t(ParticleBlendMode::Alpha)] = detail::material(*engine, materials / "particle_transparent.filamat");
        crowd_material = detail::material(*engine, materials / "crowd.filamat");
        pbr_instanced[size_t(AlphaMode::Opaque)] = detail::material(*engine, materials / "pbr_instanced_opaque.filamat");
        pbr_instanced[size_t(AlphaMode::Mask)] = detail::material(*engine, materials / "pbr_instanced_masked.filamat");
        pbr_instanced[size_t(AlphaMode::Blend)] = detail::material(*engine, materials / "pbr_instanced_transparent.filamat");
        {
            // A soft round dot: alpha falls smoothly from the middle to nothing at the edge.
            constexpr uint32_t size = 64;
            std::vector<uint8_t> pixels(std::size_t(size) * size * 4);
            for (uint32_t y = 0; y < size; ++y) for (uint32_t x = 0; x < size; ++x) {
                const float dx = (float(x) + 0.5f) / size * 2 - 1, dy = (float(y) + 0.5f) / size * 2 - 1;
                const float d = std::min(std::sqrt(dx * dx + dy * dy), 1.f);
                const float a = (1 - d * d) * (1 - d * d);
                uint8_t *p = pixels.data() + (std::size_t(y) * size + x) * 4;
                p[0] = p[1] = p[2] = 255; p[3] = uint8_t(std::lround(a * 255));
            }
            assets::TextureData dot{size, size, assets::TextureFormat::Rgba8, true, std::move(pixels)};
            particle_dot = upload(dot, true);
        }
        meshes.emplace(builtin_cube.index, builtin(cube(*engine)));
        meshes.emplace(builtin_sphere.index, builtin(sphere(*engine)));
        meshes.emplace(builtin_plane.index, builtin(plane(*engine)));
        // Fallbacks a missing map reads as "no change": white, and a normal pointing straight out.
        const auto flat = [&](uint8_t r, uint8_t g, uint8_t b, Texture::InternalFormat format) {
            auto *texture = Texture::Builder().width(1).height(1).levels(1).sampler(Texture::Sampler::SAMPLER_2D).format(format).build(*engine);
            const uint8_t pixel[4]{r, g, b, 255};
            texture->setImage(*engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(pixel, 4), 4, Texture::Format::RGBA, Texture::Type::UBYTE, detail::release));
            return texture;
        };
        fallbacks = {flat(255, 255, 255, Texture::InternalFormat::SRGB8_A8), flat(255, 255, 255, Texture::InternalFormat::RGBA8), flat(128, 128, 255, Texture::InternalFormat::RGBA8),
                     flat(255, 255, 255, Texture::InternalFormat::RGBA8), flat(255, 255, 255, Texture::InternalFormat::SRGB8_A8)};
        std::vector<Vertex> vertices; std::vector<uint16_t> indices;
        for (int i = -20; i <= 20; ++i) {
            const float shade = i % 5 == 0 ? 0.26f : 0.13f;
            const float4 gray{shade, shade, shade, 1};
            const float4 xcolor = i == 0 ? float4{0.6f,0.12f,0.12f,1} : gray;
            const float4 zcolor = i == 0 ? float4{0.12f,0.3f,0.65f,1} : gray;
            vertices.push_back({{-20,0,float(i)}, {}, xcolor}); vertices.push_back({{20,0,float(i)}, {}, xcolor});
            vertices.push_back({{float(i),0,-20}, {}, zcolor}); vertices.push_back({{float(i),0,20}, {}, zcolor});
        }
        for (uint16_t i = 0; i < vertices.size(); ++i) indices.push_back(i);
        grid_mesh = mesh(*engine, vertices, indices, {{0,0,0},{20,0.01f,20}});
        grid = utils::EntityManager::get().create();
        RenderableManager::Builder(1).boundingBox(grid_mesh.bounds).culling(false)
            .geometry(0, RenderableManager::PrimitiveType::LINES, grid_mesh.vertices, grid_mesh.indices, 0, grid_mesh.count)
            .material(0, grid_material->getDefaultInstance()).castShadows(false).receiveShadows(false).build(*engine, grid);
        scene->addEntity(grid);
        // Editor lighting, used only while the frame has no scene lights.
        sun = utils::EntityManager::get().create(); fill = utils::EntityManager::get().create();
        LightManager::Builder(LightManager::Type::DIRECTIONAL).direction({-0.5f,-1,-0.4f}).intensity(100000).castShadows(true).build(*engine, sun);
        LightManager::Builder(LightManager::Type::DIRECTIONAL).direction({0.7f,-0.2f,0.8f}).color({0.55f,0.7f,1}).intensity(30000).castShadows(false).build(*engine, fill);
        scene->addEntity(sun); scene->addEntity(fill);
        init_preview();
        init_thumbnails();
        init_outline(materials);
        ui = std::make_unique<detail::ImGuiRenderer>(*engine, materials);
    }
    void init_outline(const std::filesystem::path &materials) {
        mask_material = detail::material(*engine, materials / "selection_mask.filamat");
        mask_instanced_material = detail::material(*engine, materials / "selection_mask_instanced.filamat");
        outline_material = detail::material(*engine, materials / "selection_outline.filamat");
        for (std::size_t i = 0; i < mask_instances.size(); ++i) {
            mask_instances[i] = mask_material->createInstance();
            mask_instances[i]->setParameter("value", i == 0 ? 0.5f : 1.0f);
        }
        mask_scene = engine->createScene(); mask_view = engine->createView();
        mask_view->setScene(mask_scene); mask_view->setCamera(camera);
        mask_view->setPostProcessingEnabled(false); mask_view->setShadowingEnabled(false);
        mask_sky = Skybox::Builder().color({0, 0, 0, 1}).build(*engine);
        mask_scene->setSkybox(mask_sky);
        outline_scene = engine->createScene(); outline_view = engine->createView();
        outline_view->setScene(outline_scene); outline_view->setCamera(camera);
        outline_view->setPostProcessingEnabled(false); outline_view->setShadowingEnabled(false);
        outline_view->setBlendMode(View::BlendMode::TRANSLUCENT);
        outline_instance = outline_material->createInstance();
        // Display values, as the image under them holds: the orange the bounding boxes were drawn in before.
        outline_instance->setParameter("primaryColor", float3{1.0f, 0.667f, 0.157f});
        outline_instance->setParameter("otherColor", float3{1.0f, 0.824f, 0.471f});
        set_outline_width(2);
        // One triangle that covers the whole view, in clip space.
        const std::vector<Vertex> corners{{{-1, -1, 0}, {}, {1, 1, 1, 1}, {0, 0}}, {{3, -1, 0}, {}, {1, 1, 1, 1}, {2, 0}}, {{-1, 3, 0}, {}, {1, 1, 1, 1}, {0, 2}}};
        outline_mesh = mesh(*engine, corners, {0, 1, 2}, {{0, 0, 0}, {1, 1, 1}});
        outline_object = utils::EntityManager::get().create();
        RenderableManager::Builder(1).boundingBox(outline_mesh.bounds).culling(false).castShadows(false).receiveShadows(false)
            .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, outline_mesh.vertices, outline_mesh.indices, 0, outline_mesh.count)
            .material(0, outline_instance).build(*engine, outline_object);
        outline_scene->addEntity(outline_object);
    }
    void set_outline_width(float pixels) {
        pixels = std::clamp(pixels, 1.f, 8.f);
        if (pixels == outline_width) return;
        outline_width = pixels;
        outline_instance->setParameter("width", pixels);
    }
    void remove_mask(const MaskObject &m) { mask_scene->remove(m.entity); remove(m.entity); }
    // Mask copies of the frame's outlined objects, kept like the objects themselves. Called before meshes replaced this
    // sync are freed, since the copies draw from the same buffers.
    void sync_masks(const FrameSnapshot &frame, const ResourceRegistry &registry) {
        auto &rm = engine->getRenderableManager();
        auto &tm = engine->getTransformManager();
        std::set<Key> live;
        for (const auto &object : frame.objects) {
            if (object.outline == Outline::None || object.instances) continue; // A set's mask batches are its own (sync_set).
            const GpuMesh *gpu = geometry(object.mesh, registry);
            if (!gpu) continue;
            const Key key{frame.stamp.scene, object.entity};
            live.insert(key);
            auto it = masks.find(key);
            if (it != masks.end() && it->second.mesh != object.mesh) { remove_mask(it->second); masks.erase(it); it = masks.end(); }
            auto *instance = mask_instances[object.outline == Outline::Primary ? 1 : 0];
            if (it == masks.end()) {
                MaskObject fresh{utils::EntityManager::get().create(), object.mesh, object.outline, {}, 0};
                RenderableManager::Builder builder(gpu->parts.size());
                builder.boundingBox(gpu->bounds).culling(false).castShadows(false).receiveShadows(false);
                if (gpu->skinned()) builder.skinning(gpu->rest_palette.size(), gpu->rest_palette.data());
                for (std::size_t i = 0; i < gpu->parts.size(); ++i)
                    builder.geometry(i, RenderableManager::PrimitiveType::TRIANGLES, gpu->vertices, gpu->indices, gpu->parts[i].first, gpu->parts[i].count)
                        .material(i, instance);
                builder.build(*engine, fresh.entity);
                mask_scene->addEntity(fresh.entity);
                it = masks.emplace(key, std::move(fresh)).first;
            }
            auto &mask = it->second;
            const auto renderable = rm.getInstance(mask.entity);
            if (mask.outline != object.outline) {
                for (std::size_t i = 0; i < gpu->parts.size(); ++i) rm.setMaterialInstanceAt(renderable, i, instance);
                mask.outline = object.outline;
            }
            // As the object is drawn, so that the outline lies around what is seen.
            if (const auto drawn = objects.find(key); drawn != objects.end() && drawn->second.level != mask.level) {
                mask.level = drawn->second.level;
                set_level(renderable, *gpu, mask.level);
            }
            tm.setTransform(tm.getInstance(mask.entity), matrix(object.world));
            if (gpu->skinned()) pose(mask.pose, *gpu, object.pose, renderable);
        }
        for (auto it = masks.begin(); it != masks.end();)
            if (!live.contains(it->first)) { remove_mask(it->second); it = masks.erase(it); } else ++it;
    }
    bool outlined() const {
        return !masks.empty() || std::ranges::any_of(sets, [](const auto &entry) {
            return entry.second.outline != Outline::None || (entry.second.marks && !entry.second.marks->selected.empty());
        });
    }
    // The viewport's views: the outline's mask first when anything is outlined, then the scene, then the outline over it.
    void draw_viewport() {
        const bool outlined = this->outlined();
        if (outlined) renderer->render(mask_view);
        renderer->render(view);
        if (outlined) renderer->render(outline_view);
    }
    void init_preview() {
        preview_scene = engine->createScene(); preview_view = engine->createView();
        preview_camera_entity = utils::EntityManager::get().create(); preview_camera = engine->createCamera(preview_camera_entity);
        preview_camera->setProjection(35, 1, 0.1, 10);
        preview_camera->lookAt({0, 0, 2.1f}, {0, 0, 0});
        preview_view->setScene(preview_scene); preview_view->setCamera(preview_camera);
        preview_view->setAntiAliasing(AntiAliasing::FXAA);
        preview_view->setMultiSampleAntiAliasingOptions({.enabled = true, .sampleCount = 4});
        preview_sky = Skybox::Builder().color({0.09f, 0.1f, 0.12f, 1}).build(*engine);
        preview_scene->setSkybox(preview_sky);
        preview_color = Texture::Builder().width(preview_size).height(preview_size).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
            .format(Texture::InternalFormat::RGBA8).usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE).build(*engine);
        preview_depth = Texture::Builder().width(preview_size).height(preview_size).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
            .format(Texture::InternalFormat::DEPTH24).usage(Texture::Usage::DEPTH_ATTACHMENT).build(*engine);
        preview_target = RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR, preview_color)
            .texture(RenderTarget::AttachmentPoint::DEPTH, preview_depth).build(*engine);
        preview_view->setRenderTarget(preview_target); preview_view->setViewport({0, 0, preview_size, preview_size});
        for (std::size_t i = 0; i < pbr.size(); ++i) { preview_instances[i] = pbr[i]->createInstance(); apply(*preview_instances[i], Parameters{}, nullptr); }
        const auto &ball = meshes.at(builtin_sphere.index);
        preview_object = utils::EntityManager::get().create();
        RenderableManager::Builder(1).boundingBox(ball.bounds).castShadows(false).receiveShadows(false)
            .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, ball.vertices, ball.indices, 0, ball.count)
            .material(0, preview_instances[0]).build(*engine, preview_object);
        auto &tm = engine->getTransformManager();
        tm.setTransform(tm.getInstance(preview_object), mat4f::scaling(float3(1.25f)));
        preview_scene->addEntity(preview_object);
        preview_light = utils::EntityManager::get().create();
        LightManager::Builder(LightManager::Type::DIRECTIONAL).direction({-0.5f,-0.7f,-0.6f}).intensity(70000).castShadows(false).build(*engine, preview_light);
        preview_scene->addEntity(preview_light);
    }
    void init_thumbnails() {
        thumbnail_scene = engine->createScene(); thumbnail_view = engine->createView();
        thumbnail_camera_entity = utils::EntityManager::get().create(); thumbnail_camera = engine->createCamera(thumbnail_camera_entity);
        thumbnail_view->setScene(thumbnail_scene); thumbnail_view->setCamera(thumbnail_camera);
        thumbnail_view->setAntiAliasing(AntiAliasing::FXAA);
        thumbnail_view->setViewport({0, 0, thumbnail_size, thumbnail_size});
        thumbnail_sky = Skybox::Builder().color({0.09f, 0.1f, 0.12f, 1}).build(*engine);
        thumbnail_scene->setSkybox(thumbnail_sky);
        thumbnail_depth = Texture::Builder().width(thumbnail_size).height(thumbnail_size).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
            .format(Texture::InternalFormat::DEPTH24).usage(Texture::Usage::DEPTH_ATTACHMENT).build(*engine);
        thumbnail_light = utils::EntityManager::get().create();
        LightManager::Builder(LightManager::Type::DIRECTIONAL).direction({-0.5f,-0.7f,-0.6f}).intensity(70000).castShadows(false).build(*engine, thumbnail_light);
        thumbnail_scene->addEntity(thumbnail_light);
    }
    void clear_thumbnail_object() {
        if (!thumbnail_object) return;
        thumbnail_scene->remove(thumbnail_object);
        remove(thumbnail_object);
        thumbnail_object = {};
        for (auto *instance : thumbnail_instances) engine->destroy(instance);
        thumbnail_instances.clear();
    }
    void retire(const ThumbnailImage &image) { retired_thumbnails.push_back(image); }
    void destroy_retired_thumbnails() {
        for (const auto &image : retired_thumbnails) {
            if (image.target) engine->destroy(image.target);
            if (image.color) engine->destroy(image.color);
        }
        retired_thumbnails.clear();
    }
    // Sets up the next thumbnail for this frame. True when there is one to draw.
    bool prepare_thumbnail(const ResourceRegistry &registry, std::set<uint32_t> &used) {
        while (!thumbnail_requests.empty()) {
            const auto request = thumbnail_requests.front();
            thumbnail_requests.erase(thumbnail_requests.begin());
            thumbnail_drawing = request;
            const GpuMesh *gpu = geometry(request.mesh, registry);
            if (!gpu) continue;
            thumbnail_object = utils::EntityManager::get().create();
            RenderableManager::Builder builder(gpu->parts.size());
            builder.boundingBox(gpu->bounds).castShadows(false).receiveShadows(false);
            if (gpu->skinned()) builder.skinning(gpu->rest_palette.size(), gpu->rest_palette.data());
            const RenderObject probe{0, request.mesh, request.material, {}, Surface{}, {}, {}};
            for (std::size_t i = 0; i < gpu->parts.size(); ++i) {
                const Parameters wanted = parameters(probe, gpu->parts[i], static_cast<std::uint32_t>(i), registry, used);
                auto *instance = pbr[size_t(wanted.alpha_mode)]->createInstance();
                apply(*instance, wanted, nullptr);
                thumbnail_instances.push_back(instance);
                builder.geometry(i, RenderableManager::PrimitiveType::TRIANGLES, gpu->vertices, gpu->indices, gpu->parts[i].first, gpu->parts[i].count).material(i, instance);
            }
            builder.build(*engine, thumbnail_object);
            thumbnail_scene->addEntity(thumbnail_object);
            // Frames the bounds from a three-quarter view.
            const float3 center = gpu->bounds.center, half = gpu->bounds.halfExtent;
            const float radius = std::max(length(half), 0.001f);
            const float distance = radius / std::sin(17.5f * 3.14159265f / 180) * 1.05f;
            const float3 eye = center + normalize(float3{0.6f, 0.45f, 1}) * distance;
            thumbnail_camera->setProjection(35, 1, std::max(distance - radius * 1.5f, distance * 0.01f), distance + radius * 1.5f);
            thumbnail_camera->lookAt(eye, center);
            ThumbnailImage image;
            image.flipped = true;
            image.color = Texture::Builder().width(thumbnail_size).height(thumbnail_size).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
                .format(Texture::InternalFormat::RGBA8).usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE).build(*engine);
            image.target = RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR, image.color)
                .texture(RenderTarget::AttachmentPoint::DEPTH, thumbnail_depth).build(*engine);
            thumbnail_view->setRenderTarget(image.target);
            if (const auto old = thumbnails.find(request.key); old != thumbnails.end()) retire(old->second);
            thumbnails[request.key] = image;
            return true;
        }
        return false;
    }
    void remove(utils::Entity e) { engine->destroy(e); utils::EntityManager::get().destroy(e); }
    void remove(const Object &o) { scene->remove(o.entity); remove(o.entity); for (const auto &part : o.parts) engine->destroy(part.instance); }
    void remove(const Light &l) { scene->remove(l.entity); remove(l.entity); }
    void destroy(const Mesh &m) { engine->destroy(m.vertices); engine->destroy(m.indices); }
    void destroy(const GpuMesh &m) {
        destroy(static_cast<const Mesh &>(m));
        for (auto *texture : m.images) if (texture) engine->destroy(texture);
    }
    void destroy(Texture *texture) { if (texture) engine->destroy(texture); }
    void destroy(const GpuTexture &gpu) { destroy(gpu.srgb); destroy(gpu.linear); }
    void destroy(const GpuParticles &gpu) {
        scene->remove(gpu.entity); remove(gpu.entity);
        if (gpu.instance) engine->destroy(gpu.instance);
        if (gpu.vertices) engine->destroy(gpu.vertices);
        if (gpu.indices) engine->destroy(gpu.indices);
    }
    void destroy_environment() {
        if (indirect) { scene->setIndirectLight(nullptr); preview_scene->setIndirectLight(nullptr); thumbnail_scene->setIndirectLight(nullptr); engine->destroy(indirect); indirect = nullptr; }
        if (image_sky) { scene->setSkybox(flat_sky); engine->destroy(image_sky); image_sky = nullptr; }
        destroy(sky_cubemap); destroy(reflections); destroy(irradiance);
        sky_cubemap = reflections = irradiance = nullptr;
    }
    ~Impl() {
        if (!engine) return;
        engine->flushAndWait();
        ui.reset();
        engine->destroy(view);
        destroy(timed_scene); destroy(timed_window);
        // Before the scene their masks are in.
        for (auto &[key, set] : sets) { (void)key; remove(set); }
        sets.clear();
        for (const auto &[key, mask] : masks) { (void)key; remove_mask(mask); }
        engine->destroy(mask_view); engine->destroy(outline_view);
        outline_scene->remove(outline_object); remove(outline_object); destroy(outline_mesh);
        for (auto *instance : mask_instances) engine->destroy(instance);
        engine->destroy(outline_instance);
        engine->destroy(mask_target); engine->destroy(mask_color); engine->destroy(mask_depth);
        engine->destroy(mask_scene); engine->destroy(outline_scene); engine->destroy(mask_sky);
        engine->destroy(mask_material); engine->destroy(mask_instanced_material); engine->destroy(outline_material);
        clear_thumbnail_object();
        for (const auto &[key, image] : thumbnails) { (void)key; retire(image); }
        destroy_retired_thumbnails();
        thumbnail_scene->remove(thumbnail_light); remove(thumbnail_light);
        engine->destroy(thumbnail_view); engine->destroy(thumbnail_depth); engine->destroy(thumbnail_sky);
        engine->destroyCameraComponent(thumbnail_camera_entity); utils::EntityManager::get().destroy(thumbnail_camera_entity);
        engine->destroy(preview_view); preview_scene->remove(preview_object); preview_scene->remove(preview_light);
        remove(preview_object); remove(preview_light);
        for (auto *instance : preview_instances) engine->destroy(instance);
        engine->destroy(preview_target); engine->destroy(preview_color); engine->destroy(preview_depth); engine->destroy(preview_sky);
        engine->destroyCameraComponent(preview_camera_entity); utils::EntityManager::get().destroy(preview_camera_entity);
        for (const auto &[key, object] : objects) { (void)key; remove(object); }
        // Crowds leave the scene with the objects, before the scene and the meshes they draw from go.
        for (auto &[key, crowd] : crowds) { (void)key; remove(crowd); }
        crowds.clear();
        destroy(slots);
        for (const auto &[index, gpu] : rested_meshes) { (void)index; destroy(gpu); }
        for (auto &[id, vat] : vat_textures) { (void)id; engine->destroy(vat.positions); engine->destroy(vat.normals); }
        for (const auto &[key, light] : lights) { (void)key; remove(light); }
        for (const auto &[key, gpu] : particles) { (void)key; destroy(gpu); }
        destroy_environment();
        ibl_context.reset();
        // After destroy_environment(), which takes the indirect light back from all three scenes.
        engine->destroy(thumbnail_scene);
        engine->destroy(preview_scene);
        engine->destroy(scene);
        remove(grid); remove(sun); remove(fill);
        engine->destroyCameraComponent(camera_entity); utils::EntityManager::get().destroy(camera_entity);
        engine->destroy(target); engine->destroy(color); engine->destroy(depth);
        for (const auto &[index, gpu] : meshes) { (void)index; destroy(gpu); }
        for (const auto &[index, gpu] : textures) { (void)index; destroy(gpu); }
        for (const auto &[key, picture] : packed_pictures) { (void)key; destroy(picture->texture); }
        destroy(grid_mesh);
        for (auto *texture : fallbacks) engine->destroy(texture);
        if (grading) engine->destroy(grading);
        for (auto *material : pbr) engine->destroy(material);
        for (auto *material : pbr_instanced) engine->destroy(material);
        destroy(particle_dot);
        for (auto *material : particle_materials) engine->destroy(material);
        engine->destroy(crowd_material);
        engine->destroy(grid_material); engine->destroy(flat_sky);
        engine->destroy(renderer); engine->destroy(swap);
        engine->flushAndWait(); Engine::destroy(&engine);
    }
    void remove(CrowdRecord &c) {
        scene->remove(c.entity);
        remove(c.entity);
        for (auto *instance : c.parts) engine->destroy(instance);
        engine->destroy(c.instances);
    }
    // A crowd: its renderable made for a capacity of instances (a power of two, so it is remade seldom), its vertex
    // animation's textures made once, and each frame its instances' places and frames.
    void sync_crowd(const FrameSnapshot &frame, const RenderObject &object, const GpuMesh &gpu, std::set<Key> &live, std::set<std::uint64_t> &used_animations) {
        const auto &crowd = *object.crowd;
        const auto &vat = *crowd.animation;
        const Key key{frame.stamp.scene, object.entity};
        live.insert(key);
        used_animations.insert(vat.id);
        auto baked = vat_textures.find(vat.id);
        if (baked == vat_textures.end()) {
            const uint32_t height = vat.rows_per_frame * vat.frames;
            VatTextures made;
            made.positions = Texture::Builder().width(vat.width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
                .format(Texture::InternalFormat::RGBA16F).build(*engine);
            made.positions->setImage(*engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(vat.positions.data(), vat.positions.size() * 2),
                vat.positions.size() * 2, Texture::Format::RGBA, Texture::Type::HALF, detail::release));
            made.normals = Texture::Builder().width(vat.width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
                .format(Texture::InternalFormat::RGBA8).build(*engine);
            made.normals->setImage(*engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(vat.normals.data(), vat.normals.size()),
                vat.normals.size(), Texture::Format::RGBA, Texture::Type::UBYTE, detail::release));
            baked = vat_textures.emplace(vat.id, made).first;
        }
        std::size_t capacity = 64;
        while (capacity < crowd.instances.size()) capacity *= 2;
        auto it = crowds.find(key);
        if (it != crowds.end() && (it->second.capacity < crowd.instances.size() || it->second.mesh != object.mesh || it->second.animation != vat.id)) {
            remove(it->second);
            crowds.erase(it);
            it = crowds.end();
        }
        const TextureSampler exact(TextureSampler::MinFilter::NEAREST, TextureSampler::MagFilter::NEAREST);
        if (it == crowds.end()) {
            CrowdRecord fresh;
            fresh.entity = utils::EntityManager::get().create();
            fresh.capacity = capacity;
            fresh.mesh = object.mesh;
            fresh.animation = vat.id;
            fresh.instances = Texture::Builder().width(256).height(uint32_t(capacity * 4 / 256)).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
                .format(Texture::InternalFormat::RGBA32F).build(*engine);
            RenderableManager::Builder builder(gpu.parts.size());
            // The crowd spreads over the level; its box is not worth keeping exact.
            builder.boundingBox({{-1e4f, -1e4f, -1e4f}, {1e4f, 1e4f, 1e4f}}).culling(false).castShadows(true).receiveShadows(true)
                .instances(capacity);
            for (std::size_t i = 0; i < gpu.parts.size(); ++i) {
                auto *instance = crowd_material->createInstance();
                const auto &own = gpu.parts[i].own;
                instance->setParameter("baseColor", float4{own.base_color[0], own.base_color[1], own.base_color[2], own.base_color[3]});
                instance->setParameter("roughness", own.roughness);
                instance->setParameter("metallic", own.metallic);
                instance->setParameter("uvScale", float2{1, 1});
                instance->setParameter("width", int32_t(vat.width));
                instance->setParameter("rowsPerFrame", int32_t(vat.rows_per_frame));
                TextureSampler smooth(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::REPEAT);
                instance->setParameter("baseColorMap", own.maps[0] ? own.maps[0] : fallbacks[0], smooth);
                instance->setParameter("positions", baked->second.positions, exact);
                instance->setParameter("normals", baked->second.normals, exact);
                instance->setParameter("instances", fresh.instances, exact);
                fresh.parts.push_back(instance);
                builder.geometry(i, RenderableManager::PrimitiveType::TRIANGLES, gpu.vertices, gpu.indices, gpu.parts[i].first, gpu.parts[i].count).material(i, instance);
            }
            builder.build(*engine, fresh.entity);
            scene->addEntity(fresh.entity);
            it = crowds.emplace(key, std::move(fresh)).first;
        }
        // Each instance: its matrix's three rows, then its frames; the rest of the capacity all zero, shrunk to nothing.
        auto &record = it->second;
        std::vector<float> data(record.capacity * 16, 0.0f);
        for (std::size_t i = 0; i < crowd.instances.size(); ++i) {
            const auto &c = crowd.instances[i];
            float *out = data.data() + i * 16;
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 4; ++col) out[row * 4 + col] = c.world[std::size_t(col * 4 + row)];
            out[12] = c.frame_a;
            out[13] = c.frame_b;
            out[14] = c.blend;
            out[15] = c.tint;
        }
        record.instances->setImage(*engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(data.data(), data.size() * sizeof(float)),
            data.size() * sizeof(float), Texture::Format::RGBA, Texture::Type::FLOAT, detail::release));
        ++crowds_drawn;
        crowd_instances_drawn += crowd.instances.size();
    }
    // The level of detail an entity is drawn in: by its mesh's box at rest, where it stands. One that casts a shadow from
    // behind the camera has one by its distance as well.
    std::uint8_t level_of(const GpuMesh &gpu, const WorldTransform &world, std::uint8_t current) const {
        if (gpu.thresholds.empty()) return 0;
        const auto &m = world.matrix;
        InstanceBox box;
        double scale = 0;
        for (std::size_t row = 0; row < 3; ++row) {
            box.center[row] = float(m[row] * gpu.bounds.center.x + m[4 + row] * gpu.bounds.center.y + m[8 + row] * gpu.bounds.center.z + m[12 + row]);
            box.half[row] = float(std::abs(m[row]) * gpu.bounds.halfExtent.x + std::abs(m[4 + row]) * gpu.bounds.halfExtent.y + std::abs(m[8 + row]) * gpu.bounds.halfExtent.z);
            scale = std::max(scale, std::hypot(m[row * 4], m[row * 4 + 1], m[row * 4 + 2]));
        }
        return choose_level(pixels_on_screen(level_eye, box, gpu.longest * scale), gpu.thresholds, current);
    }
    void set_level(RenderableManager::Instance renderable, const GpuMesh &gpu, std::size_t level) {
        auto &rm = engine->getRenderableManager();
        for (std::size_t i = 0; i < gpu.parts.size(); ++i)
            rm.setGeometryAt(renderable, i, RenderableManager::PrimitiveType::TRIANGLES, gpu.vertices, gpu.indices, gpu.range(level, i).first_index, gpu.range(level, i).index_count);
    }
    void sync_objects(const FrameSnapshot &frame, const ResourceRegistry &registry) {
        level_eye = level_view(frame.camera, viewport_height, level_bias);
        std::set<Key> live, live_crowds;
        std::set<uint32_t> used_meshes, used_textures;
        if (ui_shown.index) used_textures.insert(ui_shown.index);
        std::set<Key> live_sets;
        std::set<uint32_t> used_rested;
        std::set<std::uint64_t> used_animations;
        crowds_drawn = crowd_instances_drawn = 0;
        auto &rm = engine->getRenderableManager();
        for (const auto &object : frame.objects) {
            const GpuMesh *gpu = geometry(object.mesh, registry);
            if (!gpu && object.mesh.index < ResourceRegistry::first_index) throw std::runtime_error("Unknown built-in mesh handle");
            if (!gpu) continue;
            used_meshes.insert(object.mesh.index);
            if (object.instances) {
                live_sets.insert({frame.stamp.scene, object.entity});
                if (gpu->skinned()) { used_rested.insert(object.mesh.index); gpu = &rested(object.mesh, registry); }
                sync_set(frame, object, *gpu, registry, used_textures);
                continue;
            }
            if (object.crowd) {
                if (crowd_material) sync_crowd(frame, object, *gpu, live_crowds, used_animations);
                continue;
            }
            const Key key{frame.stamp.scene, object.entity}; live.insert(key);
            auto it = objects.find(key);
            if (it != objects.end() && it->second.mesh != object.mesh) { remove(it->second); objects.erase(it); it = objects.end(); }
            if (it == objects.end()) {
                // A new renderable: its build and material instances, and a skinned one's rest bones.
                stream(gpu->parts.size() * 512 + 1024 + (gpu->skinned() ? bone_stream_bytes(gpu->rest_palette.size()) : 0));
                Object fresh{utils::EntityManager::get().create(), {}, object.mesh, true, gpu->skinned(), {}, level_of(*gpu, object.world, no_level), 0, gpu->levels[0].triangles};
                fresh.triangles = gpu->levels[fresh.level].triangles;
                RenderableManager::Builder builder(gpu->parts.size());
                builder.boundingBox(gpu->bounds).castShadows(true).receiveShadows(true);
                if (gpu->skinned()) builder.skinning(gpu->rest_palette.size(), gpu->rest_palette.data());
                fresh.parts.resize(gpu->parts.size());
                for (std::size_t i = 0; i < gpu->parts.size(); ++i) {
                    // Built with the instance of the blend mode it draws with, written, so the first sync below has
                    // none to replace (a replaced instance is destroyed: N new objects were N destroys, see `init`).
                    const Parameters wanted = parameters(object, gpu->parts[i], static_cast<std::uint32_t>(i), registry, used_textures);
                    auto &part = fresh.parts[i];
                    part.instance = pbr[size_t(wanted.alpha_mode)]->createInstance();
                    apply(*part.instance, wanted, nullptr);
                    part.applied = wanted; part.written = true;
                    builder.geometry(i, RenderableManager::PrimitiveType::TRIANGLES, gpu->vertices, gpu->indices, gpu->range(fresh.level, i).first_index, gpu->range(fresh.level, i).index_count)
                        .material(i, fresh.parts[i].instance);
                }
                builder.build(*engine, fresh.entity);
                scene->addEntity(fresh.entity); it = objects.emplace(key, std::move(fresh)).first;
            }
            auto &record = it->second;
            const auto renderable = rm.getInstance(record.entity);
            bool shadows = false;
            for (std::size_t i = 0; i < gpu->parts.size(); ++i) {
                const Parameters wanted = parameters(object, gpu->parts[i], static_cast<std::uint32_t>(i), registry, used_textures);
                auto &part = record.parts[i];
                // Each blend mode is its own Filament material, so changing it means a new instance.
                if (!part.written || part.applied.alpha_mode != wanted.alpha_mode) {
                    auto *replacement = pbr[size_t(wanted.alpha_mode)]->createInstance();
                    rm.setMaterialInstanceAt(renderable, i, replacement);
                    engine->destroy(part.instance);
                    part.instance = replacement;
                    apply(*part.instance, wanted, nullptr);
                    part.applied = wanted; part.written = true;
                } else if (part.applied != wanted) {
                    apply(*part.instance, wanted, &part.applied);
                    part.applied = wanted;
                }
                shadows |= wanted.alpha_mode != AlphaMode::Blend; // Blended parts would cast solid shadows.
            }
            if (shadows != record.shadows) { rm.setCastShadows(renderable, shadows); record.shadows = shadows; }
            if (const auto level = level_of(*gpu, object.world, record.level); level != record.level) {
                set_level(renderable, *gpu, level);
                record.level = level;
                record.triangles = gpu->levels[level].triangles;
                ++level_switches;
            }
            auto &tm = engine->getTransformManager();
            tm.setTransform(tm.getInstance(record.entity), matrix(object.world));
            if (gpu->skinned()) pose(record.pose, *gpu, object.pose, renderable);
        }
        for (auto it = objects.begin(); it != objects.end();)
            if (!live.contains(it->first)) { remove(it->second); it = objects.erase(it); } else ++it;
        for (auto it = crowds.begin(); it != crowds.end();)
            if (!live_crowds.contains(it->first)) { remove(it->second); it = crowds.erase(it); } else ++it;
        for (auto it = sets.begin(); it != sets.end();)
            if (!live_sets.contains(it->first)) { remove(it->second); slots_moved = true; it = sets.erase(it); } else ++it;
        for (auto it = rested_meshes.begin(); it != rested_meshes.end();)
            if (!used_rested.contains(it->first)) { destroy(it->second); it = rested_meshes.erase(it); } else ++it;
        cull_sets(frame);
        for (auto it = vat_textures.begin(); it != vat_textures.end();)
            if (!used_animations.contains(it->first)) { engine->destroy(it->second.positions); engine->destroy(it->second.normals); it = vat_textures.erase(it); } else ++it;
        sync_masks(frame, registry);
        // No object draws these now.
        for (const auto &gpu : retired_meshes) destroy(gpu);
        retired_meshes.clear();
        for (auto *texture : retired_textures) destroy(texture);
        retired_textures.clear();
        if (preview_material.index) update_preview(registry, used_textures);
        sync_particles(frame, registry, used_textures);
        for (auto it = meshes.begin(); it != meshes.end();)
            if (it->first >= ResourceRegistry::first_index && !used_meshes.contains(it->first)) { destroy(it->second); it = meshes.erase(it); } else ++it;
        for (auto it = textures.begin(); it != textures.end();)
            if (!used_textures.contains(it->first)) { destroy(it->second); it = textures.erase(it); } else ++it;
        sweep_packed_pictures();
    }
    // A skinned mesh with its vertices where its rest pose puts them, and no bones: Filament skins a renderable, not an
    // instance of one.
    const GpuMesh &rested(MeshHandle handle, const ResourceRegistry &registry) {
        const auto it = rested_meshes.find(handle.index);
        if (it != rested_meshes.end() && it->second.generation == handle.generation) return it->second;
        const auto data = registry.find(handle);
        if (!data) return meshes.at(handle.index); // Only while the CPU copy is gone; as its file has the vertices.
        assets::MeshData still = *data;
        const auto palette = assets::skinning_palette(data->skin, assets::rest_pose(data->skin));
        for (std::size_t v = 0; v < still.vertices.size(); ++v) {
            auto &vertex = still.vertices[v];
            const auto &influence = data->skin.influences[v];
            mat4f blend(0.f);
            for (std::size_t k = 0; k < influence.binding.size(); ++k)
                if (influence.weight[k] > 0 && influence.binding[k] < palette.size()) blend += matrix(palette[influence.binding[k]]) * influence.weight[k];
            const auto turned = mat3f::getTransformForNormals(blend.upperLeft());
            const float3 n = normalize(turned * float3{vertex.normal[0], vertex.normal[1], vertex.normal[2]});
            const float3 t = turned * float3{vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]};
            vertex.position = assets::skinned_position(data->skin, palette, data->vertices[v], v);
            vertex.normal = {n.x, n.y, n.z};
            vertex.tangent = {t.x, t.y, t.z, vertex.tangent[3]};
        }
        still.skin = {};
        still.clips.clear();
        if (it != rested_meshes.end()) { retired_meshes.push_back(std::move(it->second)); rested_meshes.erase(it); }
        return rested_meshes.emplace(handle.index, upload(still, handle.generation)).first->second;
    }
    void remove(SetRecord &set) {
        for (auto &batch : set.batches) remove(batch);
        set.batches.clear();
        destroy(set.placed);
        set.placed = nullptr;
    }
    void remove(const SetBatch &batch) {
        if (batch.in_scene) (batch.pass == SetPass::Mask ? mask_scene : scene)->remove(batch.entity);
        remove(batch.entity);
        for (auto *instance : batch.parts) engine->destroy(instance);
    }
    // A mirrored tile's placements are stored mirrored back, and its renderable mirrors them again, so that Filament sees a
    // transform that turns the winding.
    static mat4 set_transform(const SetRecord &set, const InstanceTile &tile) {
        return tile.mirrored ? matrix(set.world) * mat4::scaling(double3{-1, 1, 1}) : matrix(set.world);
    }
    static Box set_box(const InstanceTile &tile) {
        const auto &b = tile.box;
        return {{tile.mirrored ? -b.center[0] : b.center[0], b.center[1], b.center[2]}, {std::max(b.half[0], 0.001f), std::max(b.half[1], 0.001f), std::max(b.half[2], 0.001f)}};
    }
    // The three rows of a placement's matrix, as instance_placement.glsl reads them.
    static void write_placement(const Transform &t, float *out) {
        const auto held = [](double v) { return float(std::clamp(v, -1e30, 1e30)); };
        const mat3 turn(quat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z));
        const double3 scale{t.scale.x, t.scale.y, t.scale.z}, at{t.position.x, t.position.y, t.position.z};
        for (std::size_t row = 0; row < 3; ++row) {
            const double back = row == 0 && mirrored(t) ? -1 : 1;
            for (std::size_t column = 0; column < 3; ++column) out[row * 4 + column] = held(back * turn[column][row] * scale[column]);
            out[row * 4 + 3] = held(back * at[row]);
        }
    }
    // Writes whole rows of a set's placements, `first` to `last`.
    void upload_placements(const SetRecord &set, std::size_t first, std::size_t last) {
        const std::size_t width = set.placed->getWidth(), rows = last - first + 1;
        std::vector<float> data(width * rows * 4, 0.f);
        const auto end = std::min((last + 1) * placements_a_row, set.placements.size());
        for (std::size_t i = first * placements_a_row; i < end; ++i)
            write_placement(set.placements[i], data.data() + (i / placements_a_row - first) * width * 4 + (i % placements_a_row) * 12);
        const std::size_t bytes = data.size() * sizeof(float);
        set.placed->setImage(*engine, 0, 0, uint32_t(first), uint32_t(width), uint32_t(rows),
            Texture::PixelBufferDescriptor(detail::copy_bytes(data.data(), bytes), bytes, Texture::Format::RGBA, Texture::Type::FLOAT, detail::release));
        ++set_uploads;
    }
    static const TextureSampler &exact_sampler() {
        static const TextureSampler exact(TextureSampler::MinFilter::NEAREST, TextureSampler::MagFilter::NEAREST);
        return exact;
    }
    // A set's part in one pass: the material's parameters, and for shadows only, nothing in the colour pass. Entities'
    // shadows are culled as their colour is, and a blended part casts one when another part of its model does.
    void apply_to_set(MaterialInstance &m, SetPass pass, const Parameters &p, const Parameters *before) {
        apply(m, p, before);
        if (pass != SetPass::Shadow) return;
        m.setCullingMode(MaterialInstance::CullingMode::FRONT_AND_BACK, p.double_sided ? MaterialInstance::CullingMode::NONE : MaterialInstance::CullingMode::BACK);
        m.setDepthWrite(true);
    }
    // An opaque part's shadow is its shape alone, the same from the blended material, which ambient occlusion's depth pass
    // skips. A cut-out part's needs the masked material's test of alpha, so that pass draws its casters a second time.
    Material *set_material(SetPass pass, AlphaMode mode) const {
        if (pass == SetPass::Mask) return mask_instanced_material;
        return pbr_instanced[size_t(pass == SetPass::Shadow && mode == AlphaMode::Opaque ? AlphaMode::Blend : mode)];
    }
    void enter(SetBatch &batch, bool in) {
        if (batch.in_scene == in) return;
        batch.in_scene = in;
        auto *where = batch.pass == SetPass::Mask ? mask_scene : scene;
        if (in) where->addEntity(batch.entity);
        else where->remove(batch.entity);
    }
    void add_batch(SetRecord &set, const GpuMesh &gpu, SetPass pass, std::size_t at, Outline outline, std::size_t level = 0, std::vector<std::uint32_t> only = {}) {
        const auto &tile = set.tiles.tiles[at];
        stream(gpu.parts.size() * 512 + 1024);
        SetBatch batch;
        batch.entity = utils::EntityManager::get().create();
        batch.pass = pass;
        batch.tile = at;
        batch.level = std::uint8_t(level);
        batch.count = only.empty() ? tile.count : std::uint32_t(only.size()); // As it is built, until its list is made.
        batch.only = std::move(only);
        RenderableManager::Builder builder(gpu.parts.size());
        builder.boundingBox(set_box(tile)).culling(pass != SetPass::Mask).castShadows(pass == SetPass::Shadow).receiveShadows(pass == SetPass::Camera).instances(batch.count);
        for (std::size_t i = 0; i < gpu.parts.size(); ++i) {
            auto *instance = set_material(pass, set.applied[i].alpha_mode)->createInstance();
            if (pass == SetPass::Mask) instance->setParameter("value", outline == Outline::Primary ? 1.0f : 0.5f);
            else apply_to_set(*instance, pass, set.applied[i], nullptr);
            instance->setParameter("placements", set.placed, exact_sampler());
            batch.parts.push_back(instance);
            builder.geometry(i, RenderableManager::PrimitiveType::TRIANGLES, gpu.vertices, gpu.indices, gpu.range(level, i).first_index, gpu.range(level, i).index_count).material(i, instance);
        }
        builder.build(*engine, batch.entity);
        auto &tm = engine->getTransformManager();
        tm.setTransform(tm.getInstance(batch.entity), set_transform(set, tile));
        // With levels cull_sets lets it in, once it has something to draw.
        if (set.levels == 1) enter(batch, true);
        set.batches.push_back(std::move(batch));
        slots_moved = true;
        set.stale = true;
    }
    // The masks of placements outlined by themselves: for each tile that has some and for the primary one, a batch a level
    // of detail, so that the outline lies around what is seen. They come after every other batch: cull_sets has then
    // chosen the levels.
    void add_marked(SetRecord &set, const GpuMesh &gpu) {
        if (!set.marks || set.outline != Outline::None) return; // The whole set's outline takes them in.
        std::map<std::pair<std::size_t, bool>, std::vector<std::uint32_t>> batches;
        for (const auto index : set.marks->selected) {
            if (!set.hidden.empty() && set.hidden[index]) continue;
            const auto place = set.tiles.place[index];
            const auto tile = std::ranges::find_if(set.tiles.tiles, [&](const InstanceTile &t) { return place >= t.first && place < t.first + t.count; });
            batches[{std::size_t(tile - set.tiles.tiles.begin()), index == set.marks->primary}].push_back(index);
        }
        for (const auto &[at, only] : batches)
            for (std::size_t level = 0; level < set.levels; ++level) add_batch(set, gpu, SetPass::Mask, at.first, at.second ? Outline::Primary : Outline::Selected, level, only);
    }
    static float longest_side(const Transform &t, const GpuMesh &gpu) {
        return float(std::min(std::max({std::abs(t.scale.x), std::abs(t.scale.y), std::abs(t.scale.z)}) * gpu.longest, 1e30));
    }
    // The levels, by index, that placements were last drawn in, for a list in which some came or went: each keeps the one it
    // had, or all of them would lose their hysteresis at once. The two lists are gone through side by side, passing over what
    // only the longer one has. Where placements moved in the same frame a level may go to a neighbour, which costs that one
    // no more than its hysteresis: choose_level allows no level beyond its threshold.
    static std::vector<std::uint8_t> levels_kept(const SetRecord &set, const InstanceList &now) {
        std::vector<std::uint8_t> out(now.size(), no_level);
        if (set.level.empty()) return out;
        std::vector<Transform> before;
        before.reserve(set.placements.size());
        set.placements.for_each([&](std::size_t, const Transform &t) { before.push_back(t); });
        std::size_t extra = now.size() - std::min(now.size(), before.size()), at = 0; // How many only `now` has.
        now.for_each([&](std::size_t i, const Transform &t) {
            while (at < before.size() && before.size() - at > now.size() - i && before[at] != t) ++at;
            if (at == before.size()) return;
            if (extra > 0 && before[at] != t) { --extra; return; }
            out[i] = set.level[set.tiles.place[at++]];
        });
        return out;
    }
    // Brings a set in line with the frame. One that has not changed costs a comparison of its parameters and its matrix.
    void sync_set(const FrameSnapshot &frame, const RenderObject &object, const GpuMesh &gpu, const ResourceRegistry &registry, std::set<uint32_t> &used_textures) {
        const auto &wanted = *object.instances;
        const Key key{frame.stamp.scene, object.entity};
        std::vector<Parameters> looks;
        bool casts = false, blended = false, other_modes = false;
        auto &set = sets[key];
        for (std::size_t i = 0; i < gpu.parts.size(); ++i) {
            looks.push_back(parameters(object, gpu.parts[i], std::uint32_t(i), registry, used_textures));
            casts |= looks[i].alpha_mode != AlphaMode::Blend;
            blended |= looks[i].alpha_mode == AlphaMode::Blend;
            other_modes |= i >= set.applied.size() || set.applied[i].alpha_mode != looks[i].alpha_mode;
        }
        casts = casts && wanted.cast_shadows;
        std::vector<std::uint32_t> changed;
        bool anew = !set.made || set.mesh != object.mesh || !wanted.placements.changes_since(set.placements, changed);
        // Placements that moved keep their tile, whose box grows to hold them; after many the set is cut again.
        if (!anew) {
            set.moved += changed.size();
            anew = set.moved > std::max<std::size_t>(min_tile_instances, wanted.placements.size() / 4);
            for (const auto i : changed) anew = anew || mirrored(wanted.placements[i]) != mirrored(set.placements[i]);
        }
        if (anew) {
            remove(set);
            slots_moved = true;
            const auto &b = gpu.bounds;
            const bool levelled = !gpu.thresholds.empty();
            const auto kept = levelled && set.made && set.mesh == object.mesh ? levels_kept(set, wanted.placements) : std::vector<std::uint8_t>{};
            set.mesh = object.mesh;
            set.placements = wanted.placements;
            set.mesh_center = {b.center.x, b.center.y, b.center.z};
            set.mesh_half = {b.halfExtent.x, b.halfExtent.y, b.halfExtent.z};
            set.tiles = tile_instances(set.placements, set.mesh_center, set.mesh_half);
            // Only for a mesh with levels: the rest need neither.
            set.longest.resize(levelled ? set.placements.size() : 0);
            set.level.assign(set.longest.size(), no_level);
            for (std::size_t place = 0; place < set.longest.size(); ++place) {
                const auto index = set.tiles.order[place];
                set.longest[place] = longest_side(set.placements[index], gpu);
                if (!kept.empty()) set.level[place] = kept[index];
            }
            set.moved = 0;
            set.made = true;
            if (const auto count = set.placements.size()) {
                const std::size_t rows = (count + placements_a_row - 1) / placements_a_row;
                set.placed = Texture::Builder().width(uint32_t(std::min(count, placements_a_row) * 3)).height(uint32_t(rows)).levels(1)
                    .sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA32F).build(*engine);
                upload_placements(set, 0, rows - 1);
            }
        } else if (!changed.empty()) {
            set.placements = wanted.placements;
            std::set<std::size_t> grown;
            for (std::size_t c = 0; c < changed.size();) {
                // Rows that follow each other in one write.
                const std::size_t first = changed[c] / placements_a_row;
                std::size_t last = first;
                for (; c < changed.size() && changed[c] / placements_a_row <= last + 1; ++c) {
                    last = changed[c] / placements_a_row;
                    const auto place = set.tiles.place[changed[c]];
                    const auto box = placed_box(set.placements[changed[c]], set.mesh_center, set.mesh_half);
                    set.tiles.boxes[place] = box;
                    if (!set.longest.empty()) set.longest[place] = longest_side(set.placements[changed[c]], gpu);
                    const auto tile = std::ranges::find_if(set.tiles.tiles, [&](const InstanceTile &t) { return place >= t.first && place < t.first + t.count; });
                    tile->box = box_around(tile->box, box);
                    grown.insert(std::size_t(tile - set.tiles.tiles.begin()));
                }
                upload_placements(set, first, last);
            }
            auto &rm = engine->getRenderableManager();
            for (const auto &batch : set.batches)
                if (grown.contains(batch.tile)) rm.setAxisAlignedBoundingBox(rm.getInstance(batch.entity), set_box(set.tiles.tiles[batch.tile]));
            set.stale = true;
        }
        // What the editor marks of single placements. Hidden ones are left out of the lists; outlined ones have their own masks.
        const bool marked = wanted.marks != set.marks && !(wanted.marks && set.marks && *wanted.marks == *set.marks);
        const bool other_hidden = anew || (marked && !std::ranges::equal(wanted.marks ? wanted.marks->hidden : std::vector<std::uint32_t>{},
                                                                         set.marks ? set.marks->hidden : std::vector<std::uint32_t>{}));
        set.marks = wanted.marks;
        if (other_hidden) {
            set.hidden.assign(set.marks && !set.marks->hidden.empty() ? set.placements.size() : 0, 0);
            if (!set.hidden.empty()) for (const auto index : set.marks->hidden) set.hidden[index] = 1;
            set.stale = true;
        }
        if (anew || other_modes || casts != set.shadows || (object.outline != Outline::None) != (set.outline != Outline::None)) {
            // Other batches than it has: a blend mode is a Filament material of its own, shadows and outlines renderables.
            for (const auto &batch : set.batches) remove(batch);
            set.batches.clear();
            set.applied = looks;
            set.shadows = casts;
            set.blended = blended;
            set.outline = object.outline;
            set.world = object.world;
            set.levels = set.blended ? 1 : gpu.levels.size();
            set.thresholds = gpu.thresholds;
            set.level_triangles.clear();
            for (const auto &level : gpu.levels) set.level_triangles.push_back(level.triangles);
            slots_moved = true;
            // cull_sets fills a tile's levels at the first of them, and the masks from the camera's lists before them.
            for (std::size_t tile = 0; tile < set.tiles.tiles.size(); ++tile) {
                for (std::size_t level = 0; level < set.levels; ++level) add_batch(set, gpu, SetPass::Camera, tile, Outline::None, level);
                for (std::size_t level = 0; set.shadows && level < set.levels; ++level) add_batch(set, gpu, SetPass::Shadow, tile, Outline::None, level);
                for (std::size_t level = 0; set.outline != Outline::None && level < set.levels; ++level) add_batch(set, gpu, SetPass::Mask, tile, set.outline, level);
            }
            add_marked(set, gpu);
            return;
        }
        for (std::size_t i = 0; i < looks.size(); ++i) {
            if (looks[i] == set.applied[i]) continue;
            for (const auto &batch : set.batches)
                if (batch.pass != SetPass::Mask) apply_to_set(*batch.parts[i], batch.pass, looks[i], &set.applied[i]);
            set.applied[i] = looks[i];
        }
        if (object.outline != set.outline) {
            set.outline = object.outline;
            for (const auto &batch : set.batches)
                if (batch.pass == SetPass::Mask) for (auto *part : batch.parts) part->setParameter("value", set.outline == Outline::Primary ? 1.0f : 0.5f);
        }
        if (marked) {
            // Only the masks are made again: the batches the set is drawn with stay.
            std::erase_if(set.batches, [&](const SetBatch &batch) {
                if (batch.only.empty()) return false;
                remove(batch);
                return true;
            });
            add_marked(set, gpu);
        }
        if (object.world.matrix != set.world.matrix) {
            set.world = object.world;
            auto &tm = engine->getTransformManager();
            for (const auto &batch : set.batches) tm.setTransform(tm.getInstance(batch.entity), set_transform(set, set.tiles.tiles[batch.tile]));
            set.stale = true;
        }
    }
    // What can cast a shadow into the frame, as Filament draws shadows: one volume a light that casts them.
    std::vector<CullVolume> shadow_volumes(const FrameSnapshot &frame) const {
        std::vector<CullVolume> volumes;
        const auto &e = frame.environment;
        if (e.shadow_quality == ShadowQuality::Off) return volumes;
        // A shadow map's soft edge and its bias reach a few of its texels beyond the caster: its widest texel is that of a
        // map over the whole shadow distance, 1024 texels wide at the lowest quality.
        const double margin = 0.25 + e.shadow_distance * 0.01;
        const auto view_volume = camera_volume(frame.camera);
        for (const auto &light : frame.lights) {
            if (!light.cast_shadows) continue;
            if (light.kind == LightKind::Directional) volumes.push_back(shadow_volume(frame.camera, light.direction, e.shadow_distance, margin));
            else if (std::ranges::all_of(view_volume.planes, [&](const auto &p) { return p[0] * light.position.x + p[1] * light.position.y + p[2] * light.position.z + p[3] >= -light.range; }))
                volumes.push_back(range_volume(light.position, light.range));
        }
        if (frame.lights.empty()) volumes.push_back(shadow_volume(frame.camera, {-0.5, -1, -0.4}, e.shadow_distance, margin)); // The editor's own sun.
        return volumes;
    }
    // Lists what each batch draws this frame. Nothing is worked out for a set that did not change while the view and the
    // lights are where they were, and nothing is uploaded where a list came out the same.
    void cull_sets(const FrameSnapshot &frame) {
        if (slots_moved) {
            slots_moved = false;
            std::size_t total = 0;
            for (auto &[key, set] : sets) {
                (void)key;
                std::array<std::size_t, assets::max_mesh_levels> mask_base{};
                for (auto &batch : set.batches) {
                    // A mask draws what the camera's batch of its tile and level draws, which comes before it.
                    // One of single placements has places of its own.
                    if (!batch.only.empty()) {
                        batch.base = std::uint32_t(total);
                        total += batch.only.size();
                    } else if (batch.pass == SetPass::Mask) batch.base = std::uint32_t(mask_base[batch.level]);
                    else {
                        if (batch.pass == SetPass::Camera) mask_base[batch.level] = total;
                        batch.base = std::uint32_t(total);
                        total += set.tiles.tiles[batch.tile].count;
                    }
                }
                set.stale = true;
            }
            std::size_t rows = slots ? slots->getHeight() : 1;
            while (rows * slots_a_row < total) rows *= 2;
            auto *before = slots;
            if (total && (!slots || rows != slots->getHeight()))
                slots = Texture::Builder().width(uint32_t(slots_a_row)).height(uint32_t(rows)).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
                    .format(Texture::InternalFormat::R32F).build(*engine);
            for (auto &[key, set] : sets) {
                (void)key;
                for (auto &batch : set.batches)
                    for (auto *part : batch.parts) { part->setParameter("base", int32_t(batch.base)); part->setParameter("slots", slots, exact_sampler()); }
            }
            if (before != slots) destroy(before);
            slot_values.assign(slots ? slots->getHeight() * slots_a_row : 0, -1.f); // No index: every list is written anew.
        }
        if (sets.empty()) return;
        std::vector<CullVolume> eye{camera_volume(frame.camera)}, shadow = shadow_volumes(frame);
        const bool looked = eye != set_camera_volume || shadow != set_shadow_volumes || level_eye != set_level_eye;
        set_level_eye = level_eye;
        set_camera_volume = std::move(eye);
        set_shadow_volumes = std::move(shadow);
        auto &rm = engine->getRenderableManager();
        std::size_t first_row = std::numeric_limits<std::size_t>::max(), last_row = 0;
        std::vector<std::uint32_t> visible;
        std::array<std::vector<std::uint32_t>, assets::max_mesh_levels> by_level;
        std::vector<CullVolume> here;
        for (auto &[key, set] : sets) {
            (void)key;
            if (!looked && !set.stale) continue;
            set.stale = false;
            const auto seen = in_space_of(set_camera_volume.front(), set.world);
            here.clear();
            for (const auto &volume : set_shadow_volumes) here.push_back(in_space_of(volume, set.world));
            std::array<std::uint32_t, assets::max_mesh_levels> drawn{};
            const auto from = in_space_of(level_eye, set.world);
            const auto draw = [&](SetBatch &batch, std::uint32_t count) {
                if (batch.count != count) rm.setInstanceCount(rm.getInstance(batch.entity), count);
                batch.count = count;
                if (set.levels > 1) enter(batch, count > 0);
            };
            const auto list = [&](const SetBatch &batch, std::uint32_t at, std::uint32_t index) {
                auto &slot = slot_values[batch.base + at];
                if (slot == float(index)) return;
                slot = float(index);
                const std::size_t row = (batch.base + at) / slots_a_row;
                first_row = std::min(first_row, row);
                last_row = std::max(last_row, row);
            };
            for (auto &batch : set.batches) {
                if (!batch.only.empty()) {
                    std::uint32_t count = 0;
                    for (const auto index : batch.only) {
                        const auto level = set.levels > 1 ? set.level[set.tiles.place[index]] : std::uint8_t(0);
                        if ((level == no_level ? 0 : level) == batch.level) list(batch, count++, index); // Never seen yet: any will do.
                    }
                    draw(batch, count);
                    continue;
                }
                if (batch.pass == SetPass::Mask) {
                    // The camera's batches of this tile were just listed.
                    draw(batch, drawn[batch.level]);
                    continue;
                }
                if (batch.level > 0) { // Sorted out with the tile's first level, just before.
                    const auto &places = by_level[batch.level];
                    for (std::uint32_t i = 0; i < places.size(); ++i) list(batch, i, set.tiles.order[places[i]]);
                    draw(batch, std::uint32_t(places.size()));
                    if (batch.pass == SetPass::Camera) drawn[batch.level] = batch.count;
                    continue;
                }
                visible.clear();
                const auto &tile = set.tiles.tiles[batch.tile];
                if (batch.pass == SetPass::Camera) cull_tile(set.tiles, tile, {&seen, 1}, visible);
                else cull_tile(set.tiles, tile, here, visible);
                if (!set.hidden.empty()) std::erase_if(visible, [&](std::uint32_t place) { return set.hidden[set.tiles.order[place]] != 0; });
                if (set.blended && batch.pass == SetPass::Camera) {
                    // Furthest from the near plane first, as Filament sorts blended entities.
                    const auto &near_plane = seen.planes[4];
                    const auto distance = [&](std::uint32_t place) {
                        const auto &c = set.tiles.boxes[place].center;
                        return near_plane[0] * double(c[0]) + near_plane[1] * double(c[1]) + near_plane[2] * double(c[2]);
                    };
                    std::ranges::stable_sort(visible, std::greater{}, distance);
                }
                if (set.levels > 1) {
                    for (auto &places : by_level) places.clear();
                    for (const auto place : visible) {
                        // Chosen again for the shadows, which gives the same: neither the size nor the thresholds changed.
                        const auto level = choose_level(pixels_on_screen(from, set.tiles.boxes[place], double(set.longest[place])), set.thresholds, set.level[place]);
                        if (set.level[place] != level && set.level[place] != no_level) ++level_switches;
                        set.level[place] = level;
                        by_level[level].push_back(place);
                    }
                    visible.swap(by_level[0]);
                }
                const auto count = std::uint32_t(visible.size());
                for (std::uint32_t i = 0; i < count; ++i) list(batch, i, set.tiles.order[visible[i]]);
                draw(batch, count);
                if (batch.pass == SetPass::Camera) drawn[0] = count;
            }
        }
        if (first_row > last_row) return;
        const std::size_t rows = last_row - first_row + 1, bytes = rows * slots_a_row * sizeof(float);
        slots->setImage(*engine, 0, 0, uint32_t(first_row), uint32_t(slots_a_row), uint32_t(rows),
            Texture::PixelBufferDescriptor(detail::copy_bytes(slot_values.data() + first_row * slots_a_row, bytes), bytes, Texture::Format::R, Texture::Type::FLOAT, detail::release));
        ++set_uploads;
    }
    // Sets a skinned renderable's bones and box from its pose when the pose changes; `applied` is what it was last set
    // from. A pose that does not fit the skeleton draws the rest pose, as a missing one does.
    void pose(Pose &applied, const GpuMesh &gpu, const Pose &wanted, RenderableManager::Instance renderable) {
        const Pose usable = wanted && wanted->size() == gpu.rig.joints.size() ? wanted : nullptr;
        if (applied == usable) return;
        auto &rm = engine->getRenderableManager();
        if (!usable) {
            stream(bone_stream_bytes(gpu.rest_palette.size()));
            rm.setBones(renderable, gpu.rest_palette.data(), gpu.rest_palette.size());
            rm.setAxisAlignedBoundingBox(renderable, gpu.bounds);
        } else {
            const auto palette = assets::skinning_palette(gpu.rig, *usable);
            const auto bones = matrices(palette);
            stream(bone_stream_bytes(bones.size()));
            rm.setBones(renderable, bones.data(), bones.size());
            rm.setAxisAlignedBoundingBox(renderable, box(assets::skinned_bounds(gpu.rig, palette)));
        }
        applied = usable;
    }
    // Builds each batch's quads on the CPU and hands them to its renderable. Alpha batches are sorted back to front.
    // Textures the batches use are added to `used`, so the texture sweep keeps them.
    void sync_particles(const FrameSnapshot &frame, const ResourceRegistry &registry, std::set<uint32_t> &used) {
        const auto &w = frame.camera.world.matrix;
        const float3 eye{float(w[12]), float(w[13]), float(w[14])};
        const float3 right = normalize(float3{float(w[0]), float(w[1]), float(w[2])});
        const float3 up = normalize(float3{float(w[4]), float(w[5]), float(w[6])});
        auto &rm = engine->getRenderableManager();
        std::set<std::uint64_t> live;
        particles_drawn = 0;
        std::vector<ParticleVertex> vertices;
        std::vector<uint32_t> order;
        for (const auto &batch : frame.particles) {
            if (batch.particles.empty()) continue;
            live.insert(batch.key);
            auto &gpu = particles[batch.key];
            const auto count = uint32_t(batch.particles.size());
            if (!gpu.entity) gpu.entity = utils::EntityManager::get().create();
            const bool grow = count > gpu.capacity;
            if (grow) {
                uint32_t capacity = std::max<uint32_t>(gpu.capacity * 2, 64);
                while (capacity < count) capacity *= 2;
                if (rm.hasComponent(gpu.entity)) { scene->remove(gpu.entity); rm.destroy(gpu.entity); }
                if (gpu.vertices) engine->destroy(gpu.vertices);
                if (gpu.indices) engine->destroy(gpu.indices);
                gpu.vertices = VertexBuffer::Builder().vertexCount(capacity * 4).bufferCount(1)
                    .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3, offsetof(ParticleVertex, position), sizeof(ParticleVertex))
                    .attribute(VertexAttribute::COLOR, 0, VertexBuffer::AttributeType::FLOAT4, offsetof(ParticleVertex, color), sizeof(ParticleVertex))
                    .attribute(VertexAttribute::UV0, 0, VertexBuffer::AttributeType::FLOAT2, offsetof(ParticleVertex, uv), sizeof(ParticleVertex)).build(*engine);
                std::vector<uint32_t> indices(std::size_t(capacity) * 6);
                for (uint32_t q = 0; q < capacity; ++q) {
                    const uint32_t corner[6]{0, 1, 2, 0, 2, 3};
                    for (int k = 0; k < 6; ++k) indices[std::size_t(q) * 6 + k] = q * 4 + corner[k];
                }
                gpu.indices = IndexBuffer::Builder().indexCount(uint32_t(indices.size())).bufferType(IndexBuffer::IndexType::UINT).build(*engine);
                gpu.indices->setBuffer(*engine, detail::upload(indices.data(), indices.size() * sizeof(uint32_t)));
                gpu.capacity = capacity;
            }
            if (!gpu.instance || gpu.blend != batch.blend) {
                // The renderable takes the new instance before the old one is destroyed (see `init`).
                auto *previous = gpu.instance;
                gpu.instance = particle_materials[size_t(batch.blend)]->createInstance();
                gpu.blend = batch.blend;
                gpu.image = nullptr;
                gpu.strength = -1;
                if (rm.hasComponent(gpu.entity)) rm.setMaterialInstanceAt(rm.getInstance(gpu.entity), 0, gpu.instance);
                if (previous) engine->destroy(previous);
            }
            Texture *image = this->image(batch.texture, assets::TextureUse::Color, registry, used).texture;
            if (!image) image = particle_dot;
            if (image != gpu.image) {
                gpu.instance->setParameter("image", image, TextureSampler(TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR, TextureSampler::MagFilter::LINEAR));
                gpu.image = image;
            }
            if (float(batch.strength) != gpu.strength) { gpu.strength = float(batch.strength); gpu.instance->setParameter("strength", gpu.strength); }
            // Back to front for alpha; additive light needs no order.
            order.resize(count);
            for (uint32_t i = 0; i < count; ++i) order[i] = i;
            if (batch.blend == ParticleBlendMode::Alpha) {
                std::vector<float> distance(count);
                for (uint32_t i = 0; i < count; ++i) {
                    const auto &p = batch.particles[i].position;
                    distance[i] = length(float3{p[0], p[1], p[2]} - eye);
                }
                std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return distance[a] > distance[b]; });
            }
            vertices.resize(std::size_t(count) * 4);
            float3 low{std::numeric_limits<float>::max()}, high{-std::numeric_limits<float>::max()};
            for (uint32_t i = 0; i < count; ++i) {
                const auto &p = batch.particles[order[i]];
                const float3 position{p.position[0], p.position[1], p.position[2]};
                const float3 velocity{p.velocity[0], p.velocity[1], p.velocity[2]};
                const float4 tint{p.color[0], p.color[1], p.color[2], p.color[3]};
                const float half = p.size * 0.5f;
                float3 corners[4];
                const float speed = length(velocity);
                if (batch.stretch > 0 && speed > 1e-4f) {
                    // A streak: from the particle back along its path, as wide as its size, turned to face the eye.
                    const float3 along = velocity / speed;
                    float3 side = cross(along, eye - position);
                    const float side_length = length(side);
                    side = side_length > 1e-6f ? side / side_length * half : right * half;
                    const float3 back = position - along * std::max(speed * float(batch.stretch), p.size);
                    corners[0] = back - side; corners[1] = position - side; corners[2] = position + side; corners[3] = back + side;
                } else {
                    const float c = std::cos(p.rotation), s = std::sin(p.rotation);
                    const float3 r = (right * c + up * s) * half, u = (up * c - right * s) * half;
                    corners[0] = position - r + u; corners[1] = position + r + u; corners[2] = position + r - u; corners[3] = position - r - u;
                }
                const float2 uv[4]{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                for (int k = 0; k < 4; ++k) {
                    vertices[std::size_t(i) * 4 + k] = {corners[k], tint, uv[k]};
                    low = min(low, corners[k]); high = max(high, corners[k]);
                }
            }
            gpu.vertices->setBufferAt(*engine, 0, detail::upload(vertices.data(), vertices.size() * sizeof(ParticleVertex)));
            Box bounds; bounds.set(low, high);
            bounds.halfExtent = max(bounds.halfExtent, float3(0.001f));
            if (!rm.hasComponent(gpu.entity)) {
                RenderableManager::Builder(1).boundingBox(bounds).castShadows(false).receiveShadows(false)
                    .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, gpu.vertices, gpu.indices, 0, count * 6)
                    .material(0, gpu.instance).build(*engine, gpu.entity);
                scene->addEntity(gpu.entity);
            } else {
                const auto renderable = rm.getInstance(gpu.entity);
                rm.setGeometryAt(renderable, 0, RenderableManager::PrimitiveType::TRIANGLES, gpu.vertices, gpu.indices, 0, count * 6);
                rm.setAxisAlignedBoundingBox(renderable, bounds);
            }
            particles_drawn += count;
        }
        for (auto it = particles.begin(); it != particles.end();)
            if (!live.contains(it->first)) { destroy(it->second); it = particles.erase(it); } else ++it;
    }
    // The preview sphere uses the chosen material; its textures count as used so the sweep above keeps them.
    void update_preview(const ResourceRegistry &registry, std::set<uint32_t> &used) {
        const RenderObject probe{0, builtin_sphere, preview_material, {}, Surface{}, {}, {}};
        const Parameters wanted = parameters(probe, Part{}, 0, registry, used);
        if (preview_applied && *preview_applied == wanted) return;
        auto *instance = preview_instances[size_t(wanted.alpha_mode)];
        apply(*instance, wanted, nullptr);
        if (preview_mode != wanted.alpha_mode) {
            auto &rm = engine->getRenderableManager();
            rm.setMaterialInstanceAt(rm.getInstance(preview_object), 0, instance);
            preview_mode = wanted.alpha_mode;
        }
        preview_applied = wanted;
    }
    // Lights past what Filament lights or shadows go dark or cast no shadow with nothing said by Filament: said here.
    void report_light_limits(const FrameSnapshot &frame) {
        if (frame.stamp.scene != light_limits_scene) { light_limits_scene = frame.stamp.scene; light_limits_said = 0; }
        const auto load = light_load(frame);
        const unsigned over = (load.in_view > max_lights_in_view ? 1u : 0u) | (load.shadow_maps > max_punctual_shadow_maps ? 2u : 0u) |
                              (load.shadowed_directional > 1 ? 4u : 0u);
        const unsigned fresh = over & ~light_limits_said;
        if (!fresh) return;
        light_limits_said |= fresh;
        LightLoad only;
        if (fresh & 1u) only.in_view = load.in_view;
        if (fresh & 2u) only.shadow_maps = load.shadow_maps;
        if (fresh & 4u) only.shadowed_directional = load.shadowed_directional;
        for (auto &problem : light_load_problems(only)) issues.push_back("Lights: " + std::move(problem));
    }
    void sync_lights(const FrameSnapshot &frame) {
        std::set<Key> live;
        auto &lm = engine->getLightManager();
        const auto &e = frame.environment;
        LightManager::ShadowOptions directional;
        directional.mapSize = e.shadow_quality == ShadowQuality::High ? 4096 : e.shadow_quality == ShadowQuality::Medium ? 2048 : 1024;
        directional.shadowCascades = e.shadow_quality == ShadowQuality::High ? 4 : e.shadow_quality == ShadowQuality::Medium ? 3 : 1;
        directional.shadowFar = float(e.shadow_distance);
        directional.stable = true; // A turning first-person camera would otherwise make shadow edges swim.
        directional.lispsm = false;
        LightManager::ShadowOptions punctual;
        punctual.mapSize = e.shadow_quality == ShadowQuality::High ? 1024 : 512;
        for (const auto &light : frame.lights) {
            const Key key{frame.stamp.scene, light.entity}; live.insert(key);
            auto it = lights.find(key);
            if (it != lights.end() && it->second.kind != light.kind) { remove(it->second); lights.erase(it); it = lights.end(); }
            if (it == lights.end()) {
                const Light created{utils::EntityManager::get().create(), light.kind, false};
                LightManager::Builder(light.kind == LightKind::Point ? LightManager::Type::POINT : light.kind == LightKind::Spot ? LightManager::Type::SPOT : LightManager::Type::DIRECTIONAL)
                    .castShadows(false).build(*engine, created.entity);
                scene->addEntity(created.entity); it = lights.emplace(key, created).first;
            }
            const auto instance = lm.getInstance(it->second.entity);
            lm.setColor(instance, LinearColor(vec(light.linear_color)));
            lm.setIntensity(instance, float(light.intensity));
            if (light.kind != LightKind::Point) lm.setDirection(instance, vec(light.direction));
            if (light.kind != LightKind::Directional) { lm.setPosition(instance, vec(light.position)); lm.setFalloff(instance, float(light.range)); }
            if (light.kind == LightKind::Spot) lm.setSpotLightCone(instance, float(light.inner_cone_radians), float(light.outer_cone_radians));
            if (light.cast_shadows != it->second.shadows) { lm.setShadowCaster(instance, light.cast_shadows); it->second.shadows = light.cast_shadows; }
            if (light.cast_shadows) lm.setShadowOptions(instance, light.kind == LightKind::Directional ? directional : punctual);
        }
        for (auto it = lights.begin(); it != lights.end();)
            if (!live.contains(it->first)) { remove(it->second); it = lights.erase(it); } else ++it;
        report_light_limits(frame);
        const bool wanted = frame.lights.empty();
        if (wanted != editor_lights) {
            if (wanted) { scene->addEntity(sun); scene->addEntity(fill); } else { scene->remove(sun); scene->remove(fill); }
            editor_lights = wanted;
        }
        if (wanted) {
            lm.setShadowOptions(lm.getInstance(sun), directional);
            // They exist to show the scene, so they follow its exposure: an indoor EV100 must not burn it out.
            const auto stops = float(std::pow(2.0, e.ev100 - 15));
            lm.setIntensity(lm.getInstance(sun), 100000 * stops);
            lm.setIntensity(lm.getInstance(fill), 30000 * stops);
        }
        if (frame.show_grid != grid_shown) {
            if (frame.show_grid) scene->addEntity(grid); else scene->remove(grid);
            grid_shown = frame.show_grid;
        }
        if (frame.grid_spacing != grid_spacing) {
            auto &transforms = engine->getTransformManager();
            if (!transforms.hasComponent(grid)) transforms.create(grid);
            const auto spacing = float(frame.grid_spacing);
            transforms.setTransform(transforms.getInstance(grid), filament::math::mat4f::scaling(filament::math::float3{spacing, 1.f, spacing}));
            grid_spacing = frame.grid_spacing;
        }
    }
    // Builds the cubemaps from an equirectangular image with Filament's GPU prefilter. Outside beginFrame/endFrame.
    void build_environment(const float *pixels, uint32_t width, uint32_t height, const RenderEnvironment &e) {
        uint8_t levels = 1;
        for (auto size = std::max(width, height); size > 1; size /= 2) ++levels;
        const std::size_t bytes = std::size_t(width) * height * 4 * sizeof(float);
        auto *equirect = Texture::Builder().width(width).height(height).levels(levels).sampler(Texture::Sampler::SAMPLER_2D)
            .format(Texture::InternalFormat::RGBA16F).usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE).build(*engine);
        equirect->setImage(*engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(pixels, bytes), bytes, Texture::Format::RGBA, Texture::Type::FLOAT, detail::release));
        equirect->generateMipmaps(*engine);
        if (!ibl_context) ibl_context = std::make_unique<IBLPrefilterContext>(*engine);
        IBLPrefilterContext::EquirectangularToCubemap to_cube(*ibl_context);
        constexpr uint32_t cube_size = 512;
        auto *cube = Texture::Builder().width(cube_size).height(cube_size).levels(10).sampler(Texture::Sampler::SAMPLER_CUBEMAP)
            .format(Texture::InternalFormat::R11F_G11F_B10F)
            .usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE | Texture::Usage::GEN_MIPMAPPABLE).build(*engine);
        to_cube(equirect, cube);
        engine->destroy(equirect);
        IBLPrefilterContext::SpecularFilter specular(*ibl_context);
        IBLPrefilterContext::IrradianceFilter diffuse(*ibl_context);
        reflections = specular(cube);
        irradiance = diffuse(cube);
        sky_cubemap = cube;
        indirect = IndirectLight::Builder().reflections(reflections).irradiance(irradiance).intensity(float(e.intensity)).build(*engine);
        image_sky = Skybox::Builder().environment(sky_cubemap).build(*engine);
        ++environment_builds;
    }
    void sync_environment(const FrameSnapshot &frame, const ResourceRegistry &registry) {
        const auto &e = frame.environment;
        if (applied_environment && *applied_environment == e) return;
        const auto rebuild_key = [](const RenderEnvironment &v) { return std::make_tuple(v.source, v.image.index, v.image.generation, v.sky_color.x, v.sky_color.y, v.sky_color.z, v.horizon_color.x, v.horizon_color.y, v.horizon_color.z, v.ground_color.x, v.ground_color.y, v.ground_color.z, v.rotation_radians); };
        if (!applied_environment || rebuild_key(*applied_environment) != rebuild_key(e)) {
            // The flush keeps a cubemap the last frame used alive until the GPU is done with it.
            engine->flushAndWait();
            destroy_environment();
            std::vector<float> pixels;
            uint32_t width = 0, height = 0;
            if (e.source == EnvironmentSource::Procedural) {
                width = 256; height = 128;
                pixels = procedural_sky(e, width, height);
            } else if (e.source == EnvironmentSource::Image) {
                if (const auto data = registry.find(e.image)) {
                    width = data->width; height = data->height;
                    pixels.resize(std::size_t(width) * height * 4);
                    for (std::size_t i = 0; i < std::size_t(width) * height; ++i) {
                        pixels[i * 4] = data->pixels[i * 3]; pixels[i * 4 + 1] = data->pixels[i * 3 + 1]; pixels[i * 4 + 2] = data->pixels[i * 3 + 2]; pixels[i * 4 + 3] = 1;
                    }
                }
            }
            if (width) {
                // Rotation shifts columns before the conversion: unlike the indirect light, a skybox cannot rotate.
                const double turns = e.rotation_radians / (2 * std::numbers::pi);
                const auto shift = uint32_t(std::llround((turns - std::floor(turns)) * width)) % width;
                if (shift) for (uint32_t y = 0; y < height; ++y) {
                    auto *row = pixels.data() + std::size_t(y) * width * 4;
                    std::rotate(row, row + std::size_t(width - shift) * 4, row + std::size_t(width) * 4);
                }
                build_environment(pixels.data(), width, height, e);
                scene->setIndirectLight(indirect);
                preview_scene->setIndirectLight(indirect);
                thumbnail_scene->setIndirectLight(indirect);
            }
        }
        if (indirect) indirect->setIntensity(float(e.intensity));
        scene->setSkybox(e.show_skybox && image_sky ? image_sky : flat_sky);
        set_exposure(*camera, e.ev100);
        set_exposure(*preview_camera, e.ev100);
        set_exposure(*thumbnail_camera, e.ev100);
        if (!applied_environment || applied_environment->tone_mapping != e.tone_mapping) {
            if (grading) engine->destroy(grading);
            std::unique_ptr<const ToneMapper> tone(new_tone_mapper(e.tone_mapping));
            grading = ColorGrading::Builder().toneMapper(tone.get()).build(*engine);
            view->setColorGrading(grading); preview_view->setColorGrading(grading);
        }
        view->setShadowingEnabled(e.shadow_quality != ShadowQuality::Off);
        view->setShadowType(ShadowType::PCF); // DPCF drew no shadow in --render-test on this driver, so every quality uses PCF.
        View::AmbientOcclusionOptions occlusion; occlusion.enabled = e.ambient_occlusion;
        view->setAmbientOcclusionOptions(occlusion);
        View::BloomOptions bloom; bloom.enabled = e.bloom; bloom.strength = 0.08f;
        view->setBloomOptions(bloom);
        applied_environment = e;
    }
    // ---- Loading in steps (Milestone 14, slice 6c) ----
    // How far prepare() is with the frame it was given: the sky and its light, then the objects one by one, then the shaders.
    struct Preparing {
        std::uint64_t scene = 0;
        std::size_t objects = 0, next = 0;
        bool lit = false;
        std::chrono::steady_clock::time_point asked_at{};
        std::shared_ptr<std::size_t> compiling = std::make_shared<std::size_t>(0); // Materials not ready yet.
    };
    std::optional<Preparing> preparing;
    bool ui_shown_once = false;
    std::map<const Material *, UserVariantFilterMask> compiled; // What was asked for already: a restart waits for nothing.
    // Asks for the shaders the frame's surfaces are drawn with, which Filament then compiles beside the frames; without this
    // the first picture waits for them all.
    void compile_for(const FrameSnapshot &frame, const ResourceRegistry &registry) {
        using Bit = UserVariantFilterBit;
        UserVariantFilterMask wanted = 0;
        bool skinned = false, plain = false, instanced = false;
        std::array<bool, 3> modes{};
        const auto uses = [&](MaterialHandle handle) {
            const auto *desc = handle == builtin_lit ? nullptr : registry.find(handle);
            modes[std::size_t(desc ? desc->alpha_mode : AlphaMode::Opaque)] = true;
        };
        for (const auto &object : frame.objects) {
            uses(object.material);
            for (const auto &slot : object.parts) uses(slot.material);
            if (object.instances) instanced = true;
            else if (!object.crowd) {
                const auto mesh = registry.find(object.mesh);
                (mesh && !mesh->skin.empty() ? skinned : plain) = true;
            }
        }
        for (const auto &light : frame.lights) wanted |= UserVariantFilterMask(light.kind == LightKind::Directional ? Bit::DIRECTIONAL_LIGHTING : Bit::DYNAMIC_LIGHTING);
        if (frame.environment.shadow_quality != ShadowQuality::Off && std::ranges::any_of(frame.lights, &RenderLight::cast_shadows)) wanted |= UserVariantFilterMask(Bit::SHADOW_RECEIVER);
        if (skinned) wanted |= UserVariantFilterMask(Bit::SKINNING);
        const auto ask = [&](Material *material) {
            if (!material) return;
            if (const auto known = compiled.find(material); known != compiled.end() && (known->second & wanted) == wanted) return;
            compiled[material] |= wanted;
            ++*preparing->compiling;
            material->compile(Material::CompilerPriorityQueue::HIGH, wanted, nullptr, [left = preparing->compiling](Material *) { --*left; });
        };
        for (std::size_t mode = 0; mode < modes.size(); ++mode) {
            if (!modes[mode]) continue;
            if (plain || skinned) ask(pbr[mode]);
            if (instanced) ask(pbr_instanced[mode]);
        }
        for (const auto &batch : frame.particles)
            if (!batch.particles.empty()) { ask(particle_materials[std::size_t(batch.blend)]); break; }
        engine->flush();
    }
    // The window's picture, or its UI without drawing the scene behind it again, into a target of its own.
    std::vector<std::uint8_t> read_ui(unsigned width, unsigned height, bool scene_too);
    double prepare(const FrameSnapshot &frame, const ResourceRegistry &registry, std::chrono::nanoseconds budget) {
        // Longest anyone waits for shaders: a driver that never says it is done must not hold the game back.
        constexpr auto longest_compile = std::chrono::seconds(20);
        // Assets go to the driver in lots, and the lot before the last is waited for: so what is under way is known, and a step
        // is no longer than it says, while this thread and the driver's still work side by side.
        constexpr std::size_t lot = 3;
        const auto from = std::chrono::steady_clock::now();
        const auto over = [&] { return std::chrono::steady_clock::now() - from >= budget; };
        if (!preparing || preparing->scene != frame.stamp.scene || preparing->objects != frame.objects.size()) {
            preparing.emplace();
            preparing->scene = frame.stamp.scene;
            preparing->objects = frame.objects.size();
        }
        auto &at = *preparing;
        const double parts = double(at.objects) + 20; // The sky and the shaders count as ten objects each.
        const auto reached = [&] { return (double(at.next) + (at.lit ? 10 : 0)) / parts; };
        std::set<uint32_t> used;
        if (!at.lit) {
            sync_environment(frame, registry);
            for (const auto &batch : frame.particles) (void)image(batch.texture, assets::TextureUse::Color, registry, used);
            compile_for(frame, registry); // First of all: they are made while the rest goes over.
            at.asked_at = std::chrono::steady_clock::now();
            engine->flushAndWait();
            at.lit = true;
            if (over()) return reached();
        }
        std::deque<Fence *> under_way;
        const auto wait = [&](std::size_t most) {
            for (; under_way.size() > most; under_way.pop_front()) Fence::waitAndDestroy(under_way.front());
        };
        std::size_t counted = meshes.size() + textures.size();
        while (at.next < frame.objects.size()) {
            const auto &object = frame.objects[at.next++];
            if (const GpuMesh *gpu = geometry(object.mesh, registry)) {
                if (object.instances && gpu->skinned()) gpu = &rested(object.mesh, registry);
                for (std::size_t i = 0; i < gpu->parts.size(); ++i) (void)parameters(object, gpu->parts[i], std::uint32_t(i), registry, used);
            }
            if (const std::size_t have = meshes.size() + textures.size(); have - counted >= lot) {
                counted = have;
                under_way.push_back(engine->createFence());
                engine->flush();
                wait(1);
                if (over()) {
                    wait(0);
                    return reached();
                }
            }
        }
        wait(0);
        if (*at.compiling && std::chrono::steady_clock::now() - at.asked_at < longest_compile) return reached();
        preparing.reset();
        return 1;
    }
};
DesktopRenderer::DesktopRenderer(void *window, const std::filesystem::path &materials) : impl_(std::make_unique<Impl>()) { impl_->init(window, materials); }
DesktopRenderer::~DesktopRenderer() = default;
#ifdef _WIN32
void DesktopRenderer::set_vsync(bool on) { impl_->wgl.set_swap_interval(on ? 1 : 0); }
#else
void DesktopRenderer::set_vsync(bool) {} // Android shows every frame at the display's refresh.
#endif
void DesktopRenderer::resize_viewport(unsigned width, unsigned height) {
    auto &p = *impl_; width = std::clamp(width, 1u, 4096u); height = std::clamp(height, 1u, 4096u);
    if (p.viewport_width == width && p.viewport_height == height) return;
    p.engine->flushAndWait();
    p.view->setRenderTarget(nullptr); p.mask_view->setRenderTarget(nullptr); p.outline_view->setRenderTarget(nullptr);
    p.engine->destroy(p.target); p.engine->destroy(p.color); p.engine->destroy(p.depth);
    p.engine->destroy(p.mask_target); p.engine->destroy(p.mask_color); p.engine->destroy(p.mask_depth);
    p.color = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::RGBA8).usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE | Texture::Usage::BLIT_SRC).build(*p.engine);
    p.depth = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::DEPTH24).usage(Texture::Usage::DEPTH_ATTACHMENT).build(*p.engine);
    p.target = RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR, p.color)
        .texture(RenderTarget::AttachmentPoint::DEPTH, p.depth).build(*p.engine);
    p.view->setRenderTarget(p.target); p.view->setViewport({0,0,width,height});
    // The outline's mask matches the viewport pixel for pixel, and the outline draws over the viewport's own image.
    p.mask_color = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::RGBA8).usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE).build(*p.engine);
    p.mask_depth = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::DEPTH24).usage(Texture::Usage::DEPTH_ATTACHMENT).build(*p.engine);
    p.mask_target = RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR, p.mask_color)
        .texture(RenderTarget::AttachmentPoint::DEPTH, p.mask_depth).build(*p.engine);
    p.mask_view->setRenderTarget(p.mask_target); p.mask_view->setViewport({0,0,width,height});
    p.outline_view->setRenderTarget(p.target); p.outline_view->setViewport({0,0,width,height});
    p.outline_instance->setParameter("mask", p.mask_color, TextureSampler(TextureSampler::MinFilter::NEAREST, TextureSampler::MagFilter::NEAREST));
    p.viewport_width = width; p.viewport_height = height;
}
void DesktopRenderer::set_level_bias(double bias) { impl_->level_bias = std::isfinite(bias) ? std::clamp(bias, 0.0, 64.0) : default_level_bias; }
void DesktopRenderer::set_outline_width(float pixels) { impl_->set_outline_width(pixels); }
void DesktopRenderer::set_outline_color(float r, float g, float b) {
    impl_->outline_instance->setParameter("primaryColor", float3{std::clamp(r, 0.f, 1.f), std::clamp(g, 0.f, 1.f), std::clamp(b, 0.f, 1.f)});
}
void DesktopRenderer::set_antialiasing(unsigned msaa_samples, bool fxaa) {
    auto &view = *impl_->view;
    const auto samples = uint8_t(msaa_samples >= 4 ? 4 : msaa_samples >= 2 ? 2 : 1);
    view.setMultiSampleAntiAliasingOptions({.enabled = samples > 1, .sampleCount = samples});
    view.setAntiAliasing(fxaa ? View::AntiAliasing::FXAA : View::AntiAliasing::NONE);
}
std::uint64_t DesktopRenderer::viewport_texture() const { return reinterpret_cast<std::uint64_t>(impl_->color); }
DesktopRenderer::UiPicture DesktopRenderer::ui_picture(TextureHandle handle, const ResourceRegistry &registry) {
    auto &p = *impl_;
    if (p.ui_shown != handle) p.ui->let_go_of_pictures(); // The next render() destroys the one before.
    p.ui_shown = handle;
    std::set<uint32_t> used;
    const auto *texture = p.image(handle, assets::TextureUse::Page, registry, used).texture;
    if (!texture) return {};
    return {reinterpret_cast<std::uint64_t>(texture), unsigned(texture->getWidth()), unsigned(texture->getHeight())};
}
void DesktopRenderer::set_material_preview(MaterialHandle handle) { impl_->preview_material = handle; }
std::uint64_t DesktopRenderer::preview_texture() const { return reinterpret_cast<std::uint64_t>(impl_->preview_color); }
void DesktopRenderer::request_thumbnail(std::uint64_t key, MeshHandle mesh, MaterialHandle material) {
    auto &requests = impl_->thumbnail_requests;
    std::erase_if(requests, [&](const Impl::ThumbnailRequest &request) { return request.key == key; });
    requests.push_back({key, mesh, material});
}
void DesktopRenderer::set_thumbnail_image(std::uint64_t key, const std::vector<std::uint8_t> &rgba, unsigned width, unsigned height) {
    auto &p = *impl_;
    if (!width || !height || rgba.size() != std::size_t(width) * height * 4) return;
    Impl::ThumbnailImage image;
    image.color = Texture::Builder().width(width).height(height).levels(1).sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA8).build(*p.engine);
    image.color->setImage(*p.engine, 0, Texture::PixelBufferDescriptor(detail::copy_bytes(rgba.data(), rgba.size()), rgba.size(), Texture::Format::RGBA, Texture::Type::UBYTE, detail::release));
    if (const auto old = p.thumbnails.find(key); old != p.thumbnails.end()) p.retire(old->second);
    p.thumbnails[key] = image;
}
DesktopRenderer::Thumbnail DesktopRenderer::thumbnail(std::uint64_t key) const {
    const auto found = impl_->thumbnails.find(key);
    if (found == impl_->thumbnails.end()) return {};
    return {reinterpret_cast<std::uint64_t>(found->second.color), found->second.flipped};
}
void DesktopRenderer::forget_thumbnail(std::uint64_t key) {
    auto &p = *impl_;
    std::erase_if(p.thumbnail_requests, [&](const Impl::ThumbnailRequest &request) { return request.key == key; });
    if (const auto old = p.thumbnails.find(key); old != p.thumbnails.end()) { p.retire(old->second); p.thumbnails.erase(old); }
}
RendererStats DesktopRenderer::stats() const {
    RendererStats s;
    const auto &p = *impl_;
    s.objects = p.objects.size(); s.lights = p.lights.size();
    for (const auto &[key, object] : p.objects) {
        (void)key; s.parts += object.parts.size(); s.material_instances += object.parts.size();
        s.skinned += object.skinned ? 1 : 0; s.posed += object.pose ? 1 : 0;
        s.object_triangles += object.triangles; s.object_triangles_full += object.full_triangles;
    }
    s.instance_sets = p.sets.size();
    for (const auto &[key, set] : p.sets) {
        (void)key;
        s.instances += set.placements.size();
        for (const auto &batch : set.batches) {
            s.material_instances += batch.parts.size();
            if (batch.pass == Impl::SetPass::Mask) continue; // In the outline's scene.
            s.parts += batch.parts.size();
            if (batch.in_scene) ++s.instance_renderables;
            if (batch.count) s.instance_draws += batch.parts.size();
            const auto triangles = std::uint64_t(batch.count) * set.level_triangles[batch.level], full = std::uint64_t(batch.count) * set.level_triangles[0];
            (batch.pass == Impl::SetPass::Camera ? s.instance_triangles : s.instance_shadow_triangles) += triangles;
            (batch.pass == Impl::SetPass::Camera ? s.instance_triangles_full : s.instance_shadow_triangles_full) += full;
            (batch.pass == Impl::SetPass::Camera ? s.instances_drawn : s.instances_casting) += batch.count;
        }
    }
    s.instance_uploads = p.set_uploads;
    s.level_switches = p.level_switches;
    s.renderables = p.scene->getRenderableCount();
    s.meshes = asset_mesh_count(); s.textures = p.textures.size();
    s.environment_builds = p.environment_builds;
    s.particle_batches = p.particles.size(); s.particles = p.particles_drawn;
    s.crowds = p.crowds_drawn; s.crowd_instances = p.crowd_instances_drawn;
    s.stream_flushes = p.last_stream_flushes;
    for (const auto &[index, gpu] : p.meshes) {
        (index >= ResourceRegistry::first_index ? s.mesh_bytes : s.other_bytes) += gpu.bytes;
        s.texture_bytes += gpu.image_bytes;
    }
    for (const auto &[index, gpu] : p.rested_meshes) {
        (void)index; s.mesh_bytes += gpu.bytes; s.texture_bytes += gpu.image_bytes;
    }
    for (const auto &[index, gpu] : p.textures) { (void)index; s.texture_bytes += gpu.bytes; }
    for (const auto &[key, picture] : p.packed_pictures) { (void)key; s.texture_bytes += picture->bytes; }
    for (const auto *texture : {p.color, p.depth, p.mask_color, p.mask_depth, p.preview_color, p.preview_depth, p.thumbnail_depth, p.timed_scene.color, p.timed_scene.depth,
                                p.timed_window.color, p.timed_window.depth}) s.target_bytes += bytes_of(texture);
    for (const auto *texture : {p.sky_cubemap, p.reflections, p.irradiance, p.slots, p.particle_dot}) s.other_bytes += bytes_of(texture);
    for (const auto *texture : p.fallbacks) s.other_bytes += bytes_of(texture);
    for (const auto &[key, image] : p.thumbnails) { (void)key; s.other_bytes += bytes_of(image.color); }
    for (const auto &[key, set] : p.sets) { (void)key; s.other_bytes += bytes_of(set.placed); }
    for (const auto &[key, crowd] : p.crowds) { (void)key; s.other_bytes += bytes_of(crowd.instances); }
    for (const auto &[id, vat] : p.vat_textures) { (void)id; s.other_bytes += bytes_of(vat.positions) + bytes_of(vat.normals); }
    for (const auto &[key, gpu] : p.particles) { (void)key; s.other_bytes += std::size_t(gpu.capacity) * (4 * sizeof(ParticleVertex) + 6 * sizeof(uint32_t)); }
    s.other_bytes += p.grid_mesh.bytes + p.outline_mesh.bytes + p.ui->bytes();
    for (const auto &info : p.renderer->getFrameInfoHistory(4))
        if (info.gpuFrameDuration > 0) { s.gpu_frame_ms = double(info.gpuFrameDuration) / 1e6; break; }
    return s;
}
std::vector<AssetBytes> DesktopRenderer::largest_assets(const ResourceRegistry &registry, std::size_t count) const {
    const auto &p = *impl_;
    std::map<uint32_t, std::size_t> models;
    for (const auto *held : {&p.meshes, &p.rested_meshes})
        for (const auto &[index, gpu] : *held) {
            if (index < ResourceRegistry::first_index) continue;
            models[index] += gpu.bytes + gpu.image_bytes + packed_bytes(gpu.packed);
        }
    std::vector<AssetBytes> all;
    for (const auto &[index, bytes] : models) all.push_back({registry.mesh_asset(index), assets::AssetType::Mesh, bytes});
    for (const auto &[index, gpu] : p.textures) all.push_back({registry.texture_asset(index), assets::AssetType::Texture, gpu.bytes + packed_bytes(gpu.packed)});
    std::ranges::sort(all, [](const AssetBytes &a, const AssetBytes &b) { return a.bytes != b.bytes ? a.bytes > b.bytes : a.id < b.id; });
    if (all.size() > count) all.resize(count);
    return all;
}
TextureFormats DesktopRenderer::texture_formats() const {
    using Format = Texture::InternalFormat;
    const auto takes = [&](std::initializer_list<Format> formats) {
        return std::ranges::all_of(formats, [&](Format format) { return Texture::isTextureFormatSupported(*impl_->engine, format); });
    };
    return {takes({Format::RGBA_ASTC_4x4, Format::SRGB8_ALPHA8_ASTC_4x4, Format::RGBA_ASTC_5x5, Format::SRGB8_ALPHA8_ASTC_5x5, Format::RGBA_ASTC_6x6, Format::SRGB8_ALPHA8_ASTC_6x6, Format::RGBA_ASTC_8x8,
                   Format::SRGB8_ALPHA8_ASTC_8x8}),
            takes({Format::ETC2_RGB8, Format::ETC2_SRGB8, Format::ETC2_EAC_RGBA8, Format::ETC2_EAC_SRGBA8, Format::EAC_RG11}),
            takes({Format::DXT1_RGB, Format::DXT1_SRGB, Format::DXT5_RGBA, Format::DXT5_SRGBA}), takes({Format::RED_GREEN_RGTC2}),
            takes({Format::RGBA_BPTC_UNORM, Format::SRGB_ALPHA_BPTC_UNORM})};
}
std::size_t DesktopRenderer::object_count() const { return impl_->objects.size(); }
std::size_t DesktopRenderer::light_count() const { return impl_->lights.size(); }
std::size_t DesktopRenderer::asset_mesh_count() const {
    return static_cast<std::size_t>(std::ranges::count_if(impl_->meshes, [](const auto &entry) { return entry.first >= ResourceRegistry::first_index; }));
}
std::size_t DesktopRenderer::asset_texture_count() const { return impl_->textures.size(); }
std::vector<std::string> DesktopRenderer::take_issues() { return std::exchange(impl_->issues, {}); }
bool DesktopRenderer::render(const FrameSnapshot &frame, const ResourceRegistry &registry, ImDrawData *data, unsigned width, unsigned height) {
    auto &p = *impl_;
    if (!width || !height || !p.target) return false;
    p.clear_thumbnail_object(); // Before the sweep in sync_objects, which would free what it draws.
    p.sync_environment(frame, registry);
    p.sync_objects(frame, registry);
    p.sync_lights(frame);
    std::set<uint32_t> thumbnail_textures;
    const bool draw_thumbnail = p.prepare_thumbnail(registry, thumbnail_textures);
    p.camera->setModelMatrix(matrix(frame.camera.world));
    p.camera->setCustomProjection(matrix(frame.camera.projection), frame.camera.lens.near_plane, frame.camera.lens.far_plane);
    p.ui->update(data, width, height);
    if (!p.renderer->beginFrame(p.swap)) {
        if (draw_thumbnail && p.thumbnail_drawing) p.thumbnail_requests.push_back(*p.thumbnail_drawing);
        return false;
    }
    if (draw_thumbnail) p.renderer->render(p.thumbnail_view);
    if (p.preview_material.index) p.renderer->render(p.preview_view);
    p.draw_viewport();
    p.renderer->render(p.ui->view());
    p.renderer->endFrame(); // Hands the frame's commands over.
    p.end_stream_frame();
    p.destroy_retired_thumbnails();
    return true;
}
double DesktopRenderer::prepare(const FrameSnapshot &frame, const ResourceRegistry &registry, std::chrono::nanoseconds budget) { return impl_->prepare(frame, registry, budget); }
bool DesktopRenderer::render_ui(ImDrawData *data, unsigned width, unsigned height) {
    auto &p = *impl_;
    if (!width || !height) return false;
    p.ui->update(data, width, height);
    if (!p.renderer->beginFrame(p.swap)) return false;
    p.renderer->render(p.ui->view());
    p.renderer->endFrame();
    p.end_stream_frame();
    // The first picture is waited for, so that whoever times it knows when it was there: the PC's driver takes about 190 ms
    // over the first SwapBuffers of a window (in 3 runs of 100 over a later one instead, docs/evidence/m14-loading/README.md).
    if (!std::exchange(p.ui_shown_once, true)) p.engine->flushAndWait();
    return true;
}
PictureBatch DesktopRenderer::time_pictures(const FrameSnapshot &frame, const ResourceRegistry &registry, ImDrawData *data, unsigned width, unsigned height, PicturePart part, unsigned count) {
    auto &p = *impl_;
    if (!width || !height || !p.target || !count) return {};
    p.clear_thumbnail_object();
    p.sync_environment(frame, registry);
    p.sync_objects(frame, registry);
    p.sync_lights(frame);
    p.camera->setModelMatrix(matrix(frame.camera.world));
    p.camera->setCustomProjection(matrix(frame.camera.projection), frame.camera.lens.near_plane, frame.camera.lens.far_plane);
    p.ui->update(data, width, height);
    std::vector<View *> views;
    if (part == PicturePart::Scene) {
        p.view->setRenderTarget(p.timed(p.timed_scene, p.viewport_width, p.viewport_height, Texture::InternalFormat::RGBA16F, true));
        p.view->setPostProcessingEnabled(false);
        views = {p.view};
    } else {
        const bool outlined = p.outlined();
        if (outlined) views.push_back(p.mask_view);
        views.push_back(p.view);
        if (outlined) views.push_back(p.outline_view);
        p.ui->view()->setRenderTarget(p.timed(p.timed_window, width, height, Texture::InternalFormat::RGBA8, false));
        views.push_back(p.ui->view());
    }
    std::deque<Fence *> under_way;
    p.engine->flushAndWait();
    const auto from = std::chrono::steady_clock::now();
    const double thread_from = detail::thread_seconds();
    for (unsigned i = 0; i < count; ++i) {
        for (auto *view : views) p.renderer->renderStandaloneView(view);
        under_way.push_back(p.engine->createFence());
        p.engine->flush();
        if (under_way.size() > 3) { Fence::waitAndDestroy(under_way.front()); under_way.pop_front(); }
    }
    p.engine->flushAndWait();
    const PictureBatch batch{std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(), detail::thread_seconds() - thread_from};
    for (auto *fence : under_way) p.engine->destroy(fence);
    p.view->setRenderTarget(p.target);
    p.view->setPostProcessingEnabled(true);
    p.ui->view()->setRenderTarget(nullptr);
    p.renderer->skipFrame(); // Lets Filament's caches age as a frame shown would.
    p.end_stream_frame();
    return batch;
}
void DesktopRenderer::end_timing() { impl_->destroy(impl_->timed_scene); impl_->destroy(impl_->timed_window); }
std::vector<std::uint8_t> DesktopRenderer::readback(unsigned width, unsigned height) {
    auto &p = *impl_;
    std::vector<uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
    std::atomic<bool> done = false;
    p.engine->flushAndWait();
    if (!p.renderer->beginFrame(p.swap)) throw std::runtime_error("Capture frame skipped");
    p.draw_viewport(); p.renderer->render(p.ui->view());
    p.renderer->readPixels(0, 0, width, height, Texture::PixelBufferDescriptor(pixels.data(), pixels.size(),
        Texture::Format::RGBA, Texture::Type::UBYTE, [](void *, std::size_t, void *user) { static_cast<std::atomic<bool> *>(user)->store(true); }, &done));
    p.renderer->endFrame(); p.engine->flushAndWait();
    if (!done) throw std::runtime_error("Readback callback did not complete");
    return pixels;
}
std::pair<unsigned, unsigned> DesktopRenderer::viewport_extent() const { return {impl_->viewport_width, impl_->viewport_height}; }
std::vector<std::uint8_t> DesktopRenderer::readback_viewport() {
    auto &p = *impl_;
    if (!p.target) return {};
    const unsigned width = p.viewport_width, height = p.viewport_height;
    std::vector<uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
    std::atomic<bool> done = false;
    p.engine->flushAndWait();
    if (!p.renderer->beginFrame(p.swap)) return {};
    // readPixels must come between beginFrame and endFrame; the viewport is drawn again into its target, then read.
    p.draw_viewport();
    p.renderer->readPixels(p.target, 0, 0, width, height, Texture::PixelBufferDescriptor(pixels.data(), pixels.size(),
        Texture::Format::RGBA, Texture::Type::UBYTE, [](void *, std::size_t, void *user) { static_cast<std::atomic<bool> *>(user)->store(true); }, &done));
    p.renderer->endFrame(); p.engine->flushAndWait();
    if (!done) return {};
    return pixels;
}
std::vector<std::uint8_t> DesktopRenderer::readback_with_ui(unsigned width, unsigned height) { return impl_->read_ui(width, height, true); }
std::vector<std::uint8_t> DesktopRenderer::readback_ui(unsigned width, unsigned height) { return impl_->read_ui(width, height, false); }
std::vector<std::uint8_t> DesktopRenderer::Impl::read_ui(unsigned width, unsigned height, bool scene_too) {
    auto &p = *this;
    if (!p.target || !width || !height) return {};
    std::vector<uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
    std::atomic<bool> done = false;
    p.engine->flushAndWait();
    if (!p.renderer->beginFrame(p.swap)) return {};
    auto *into = p.timed(p.timed_window, width, height, Texture::InternalFormat::RGBA8, false);
    p.ui->view()->setRenderTarget(into);
    if (scene_too) p.draw_viewport();
    p.renderer->render(p.ui->view());
    p.renderer->readPixels(into, 0, 0, width, height, Texture::PixelBufferDescriptor(pixels.data(), pixels.size(),
        Texture::Format::RGBA, Texture::Type::UBYTE, [](void *, std::size_t, void *user) { static_cast<std::atomic<bool> *>(user)->store(true); }, &done));
    p.renderer->endFrame(); p.engine->flushAndWait();
    p.ui->view()->setRenderTarget(nullptr);
    p.destroy(p.timed_window);
    if (!done) return {};
    return pixels;
}
void DesktopRenderer::capture(const std::filesystem::path &path, unsigned width, unsigned height) {
    const auto pixels = readback(width, height);
    std::ofstream file(path, std::ios::binary);
    file << "P6\n" << width << ' ' << height << "\n255\n";
    // Filament readPixels already returns rows from top to bottom, including
    // on OpenGL. Reversing them here would invert the exported image.
    for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
        file.write(reinterpret_cast<const char *>(pixels.data() + (static_cast<std::size_t>(y) * width + x) * 4), 3);
    if (!file) throw std::runtime_error("Cannot save capture");
}
} // namespace engine::renderer
