#pragma once

// CPU-side asset model (contract C-5 in docs/integration/m2-contracts.md).
// No GPU object, renderer handle or material model lives here: the renderer maps (AssetId, revision)
// to its own MeshHandle/MaterialHandle and uploads from these structures.

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace engine::assets {

// Stable 64-bit identifier. From the asset's .meta sidecar when present (survives renames),
// otherwise derived from the normalized virtual path. Zero is the null id.
struct AssetId {
	std::uint64_t value = 0;

	[[nodiscard]] bool is_null() const noexcept { return value == 0; }
	friend auto operator<=>(const AssetId&, const AssetId&) = default;
};

// 16 lowercase hex digits.
[[nodiscard]] std::string to_string(AssetId id);
// Accepts exactly 16 hex digits (either case) encoding a nonzero value.
[[nodiscard]] std::optional<AssetId> parse_asset_id(std::string_view text) noexcept;
// FNV-1a 64 of the normalized path bytes. Never returns the null id.
[[nodiscard]] AssetId asset_id_from_path(std::string_view normalized_path) noexcept;

enum class AssetType : std::uint8_t {
	Unknown,
	Mesh,    // .glb, .obj
	Texture, // .png, .jpg, .jpeg, .tga, .ppm
	Material, // .material: text, see parse_material
	Environment, // .hdr: equirectangular radiance
	Effect, // .effect: text, see parse_effect
	Script, // .lua: text that Engine/Scripting runs; the database only catalogues it
	AnimGraph, // .animgraph: text, see parse_animgraph
	Object,    // .object: text, what a kind of thing or a character is, see object_file.h
};

[[nodiscard]] const char* to_string(AssetType type) noexcept;
// By file extension, case-insensitive.
[[nodiscard]] AssetType asset_type_for(std::string_view path) noexcept;

// The most levels of detail a model may have, the model itself among them.
inline constexpr std::uint32_t max_mesh_levels = 4;

// How strongly a texture is compressed when a game is packed (Milestone 14, slice 6a); docs/PLAYER.md has the sizes.
enum class TextureCompress : std::uint8_t {
	Auto,  // What suits its use.
	High,  // Nearer to the original, and larger.
	Small, // Smaller, and further from it.
	Off,   // Packed as it is.
};
[[nodiscard]] const char* to_string(TextureCompress compress) noexcept;

struct ImportSettings {
	// Uniform factor applied to OBJ positions (e.g. 0.01 for centimetre exports). Finite and > 0.
	float mesh_scale = 1.0f;
	// Texture colour data is sRGB-encoded. Set false for data textures (normal maps, masks).
	bool texture_srgb = true;
	// Levels of detail of a model (Milestone 12, slice 3; make_mesh_levels). 1 level is the model alone, the default.
	std::uint32_t lod_count = 1; // 1 to max_mesh_levels, the model itself among them.
	float lod_ratio = 0.5f;      // The share of the level before's triangles each aims for; above 0, below 1.
	float lod_error = 0.01f;     // The most a level may stray from the model, as a share of its longest side; above 0, at most 1.
	// Only for packing a game whose Game.project says `textures compressed`: an image's own, or for all images inside a model.
	TextureCompress texture_compress = TextureCompress::Auto;
	std::optional<TextureCompress> texture_compress_normals; // For normal maps alone; without it, as texture_compress.
	std::uint32_t texture_max_size = 0; // The longest side, in texels, that a larger one is made smaller to; 0: as it is.

	friend bool operator==(const ImportSettings&, const ImportSettings&) = default;
};

struct ImportLimits {
	std::uint64_t max_source_bytes = 64ull * 1024 * 1024;
	std::size_t max_vertices = std::size_t{1} << 22;
	std::size_t max_indices = std::size_t{1} << 24;
	std::uint32_t max_texture_dimension = 16384;
	std::size_t max_animation_keys = std::size_t{1} << 22; // All clips of a model together, after resampling.
};

// A named moment of a clip, such as a footstep. glTF has no events, so they live in the model's .meta (Milestone 5, D5).
struct ClipEvent {
	std::string clip; // The clip's name: 1 to 256 bytes, no control characters.
	float time = 0;   // Seconds from the clip's start; finite, within [0, max_clip_event_time].
	std::string name; // 1 to 32 of [a-z0-9_].

	friend bool operator==(const ClipEvent&, const ClipEvent&) = default;
};
inline constexpr std::size_t max_clip_events = 1024;
inline constexpr float max_clip_event_time = 3600;

struct AssetMetadata {
	AssetId id;
	// Normalized virtual path relative to the database root, '/'-separated.
	std::string path;
	AssetType type = AssetType::Unknown;
	// True when the id came from a .meta sidecar rather than the path.
	bool has_meta = false;
	ImportSettings settings;
	std::uint64_t source_bytes = 0;
	// From the .meta: events of a model's clips, sorted by clip, time and name. Changing them re-imports nothing.
	std::vector<ClipEvent> events;
};

// Interleaved vertex. Right-handed, metres; UV origin top-left (v' = 1 - v_obj) to match texture rows.
struct MeshVertex {
	std::array<float, 3> position{};
	std::array<float, 3> normal{};
	std::array<float, 2> uv{};
	// xyz points along +u. w is the handedness: cross(normal, xyz) * w is the bitangent, which points at the top of
	// the image (glTF's convention), so a normal map's +Y leans towards the image's first row.
	std::array<float, 4> tangent{1.0f, 0.0f, 0.0f, 1.0f};

	friend bool operator==(const MeshVertex&, const MeshVertex&) = default;
};

struct Bounds {
	std::array<float, 3> min{};
	std::array<float, 3> max{};

	friend bool operator==(const Bounds&, const Bounds&) = default;
};

enum class AlphaMode : std::uint8_t {
	Opaque,
	Mask,  // Fragments below the cutoff are discarded.
	Blend, // Alpha blended; does not cast shadows.
};

// Metallic-roughness material of one part of a model. Colors are linear, as glTF stores them.
struct MeshMaterial {
	std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
	float roughness = 1.0f;
	float metallic = 1.0f;
	std::array<float, 3> emissive{0.0f, 0.0f, 0.0f}; // Emissive factor times KHR_materials_emissive_strength.
	float normal_scale = 1.0f;
	float occlusion_strength = 1.0f;
	AlphaMode alpha_mode = AlphaMode::Opaque;
	float alpha_cutoff = 0.5f;
	bool double_sided = false;
	// Indices into MeshData::images, or -1. Base color and emissive images are sRGB, the others linear.
	int image = -1; // Base color.
	int metallic_roughness_image = -1;
	int normal_image = -1;
	int occlusion_image = -1;
	int emissive_image = -1;
};

// A run of the index list drawn with one material.
struct SubMesh {
	std::uint32_t first_index = 0;
	std::uint32_t index_count = 0;
	MeshMaterial material;
};

struct IndexRange {
	std::uint32_t first_index = 0;
	std::uint32_t index_count = 0;

	friend bool operator==(const IndexRange&, const IndexRange&) = default;
};

// A coarser version of a model for drawing it small: other triangles over the model's own vertices. Only what draws
// reads it; collision, picking and everything else use the model.
struct MeshLevel {
	std::vector<std::uint32_t> indices; // Into MeshData::vertices.
	std::vector<IndexRange> parts;      // Of `indices`: one for each of MeshData::submeshes, or one when it has none.
	// How far it strays from the model, as a share of the longest side of its vertices' box: the furthest a vertex of the
	// model is from the level's surface, measured (a millionth when it is less).
	float error = 0;

	friend bool operator==(const MeshLevel&, const MeshLevel&) = default;
};

struct TextureData;

// Column-major 4x4, as glTF and the renderer store them.
using Matrix4 = std::array<float, 16>;
inline constexpr Matrix4 identity_matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// A joint of a model's skeleton: a node of the source file. The rest transform is relative to the parent joint.
struct Joint {
	std::string name;                          // Unique within the skeleton.
	int parent = -1;                           // An earlier joint, or -1 for a root.
	std::array<float, 3> translation{};
	std::array<float, 4> rotation{0, 0, 0, 1}; // Unit quaternion x, y, z, w.
	std::array<float, 3> scale{1, 1, 1};

	friend bool operator==(const Joint&, const Joint&) = default;
};

// One bone of the palette a skinned mesh is drawn with: the joint it follows, and the inverse of that joint's
// model-space transform when the vertices were bound. Joint -1 is the model itself: vertices that follow no joint.
// Its skinning matrix is joint_model[joint] * inverse_bind.
struct SkinBinding {
	int joint = -1;
	Matrix4 inverse_bind = identity_matrix;
	Bounds bounds; // Of the vertices it moves, as stored: a conservative box for any pose.

	friend bool operator==(const SkinBinding&, const SkinBinding&) = default;
};

// Up to 4 bindings per vertex. Weights are positive and sum to 1, strongest first; unused slots have weight 0.
struct VertexInfluence {
	std::array<std::uint16_t, 4> binding{};
	std::array<float, 4> weight{1, 0, 0, 0};

	friend bool operator==(const VertexInfluence&, const VertexInfluence&) = default;
};

// Filament draws at most this many bones per renderable.
inline constexpr std::size_t max_skin_bindings = 256;
inline constexpr std::size_t max_skeleton_joints = 1024;

// The skeleton of a model and how its vertices follow it. Empty for a model without skins or animations.
// Skinned vertices keep the bind-space positions of the file; unskinned parts are baked as they rest and follow the
// nearest joint above them rigidly. Linear blend skinning: position = sum of weight * skinning matrix * vertex.
struct MeshSkin {
	std::vector<Joint> joints;               // Parents before children.
	std::vector<SkinBinding> bindings;       // At most max_skin_bindings.
	std::vector<VertexInfluence> influences; // One per vertex of MeshData::vertices.

	[[nodiscard]] bool empty() const noexcept { return joints.empty(); }
	friend bool operator==(const MeshSkin&, const MeshSkin&) = default;
};

struct Vec3Key {
	float time = 0;
	std::array<float, 3> value{};
	friend bool operator==(const Vec3Key&, const Vec3Key&) = default;
};
struct RotationKey {
	float time = 0;
	std::array<float, 4> value{0, 0, 0, 1}; // Unit quaternion x, y, z, w.
	friend bool operator==(const RotationKey&, const RotationKey&) = default;
};
// Keys of one joint, linearly interpolated, times ascending. A channel without keys holds the joint's rest value.
struct JointTrack {
	std::vector<Vec3Key> translation;
	std::vector<RotationKey> rotation;
	std::vector<Vec3Key> scale;
	friend bool operator==(const JointTrack&, const JointTrack&) = default;
};
// An animation of the skeleton. STEP keys become pairs of keys a moment apart; CUBICSPLINE is sampled at 30 Hz.
struct AnimationClip {
	std::string name;              // Unique within the model.
	float duration = 0;            // Seconds: the last key's time. 0 for a single pose.
	std::vector<JointTrack> tracks; // One per joint of the skeleton.
	// The tracks were freed once an animation had been built from them (AssetDatabase::release_clip_keys).
	bool keys_released = false;
	friend bool operator==(const AnimationClip&, const AnimationClip&) = default;
};

// Triangle list, counter-clockwise front faces, 32-bit indices.
struct MeshData {
	std::vector<MeshVertex> vertices;
	std::vector<std::uint32_t> indices;
	Bounds bounds; // As the model rests: skinned vertices are placed by the skeleton's rest pose.
	// GLB models: the parts and their embedded images. Empty for sources without materials (OBJ).
	std::vector<SubMesh> submeshes;
	std::vector<std::shared_ptr<const TextureData>> images;
	// Levels of detail after the model itself, ever coarser, each with an error no smaller than the one before. Empty
	// unless ImportSettings::lod_count asks for them.
	std::vector<MeshLevel> levels;
	// GLB models with skins or animated nodes.
	MeshSkin skin;
	std::vector<AnimationClip> clips;
	// Features of the source that were ignored, for the host to show when the asset is imported.
	std::vector<std::string> warnings;
	// The source had no normals for some corners; area-weighted normals were generated for the mesh.
	bool generated_normals = false;
	// The source had no texture coordinates for some corners; those corners use (0, 0).
	bool missing_uvs = false;
};

enum class TextureFormat : std::uint8_t {
	Rgba8,
};

class PackedTexture; // packed_texture.h

// Rows top to bottom, 4 bytes per pixel, no padding.
struct TextureData {
	std::uint32_t width = 0;
	std::uint32_t height = 0;
	TextureFormat format = TextureFormat::Rgba8;
	bool srgb = true;
	std::vector<std::uint8_t> pixels;
	// An image of a game packed with compressed textures (Milestone 14, slice 6b): where each use of it lies in the pack, by
	// TextureUse, null for a use the game does not make. There are no pixels then and no size. A model's picture has one use,
	// and its file stands under all four.
	std::array<std::shared_ptr<const PackedTexture>, 4> packed;
};

// Equirectangular radiance, width == 2 * height, rows top to bottom, 3 linear floats per pixel.
struct EnvironmentData {
	std::uint32_t width = 0;
	std::uint32_t height = 0;
	std::vector<float> pixels;
};

// The main memory decoded assets take (Milestone 14, slice 0): their pixels, vertices, indices, levels, skins and keys.
[[nodiscard]] std::size_t byte_size(const TextureData& texture) noexcept;
[[nodiscard]] std::size_t byte_size(const EnvironmentData& environment) noexcept;
// Without the images inside it, which are data of their own.
[[nodiscard]] std::size_t byte_size(const MeshData& mesh) noexcept;

// Adds up what several caches hold. Data that more than one of them holds, or that two models share, counts once.
class HeldBytes {
public:
	void add(const std::shared_ptr<const TextureData>& texture);
	void add(const std::shared_ptr<const EnvironmentData>& environment);
	void add(const std::shared_ptr<const MeshData>& mesh); // With its images.

	std::size_t textures = 0; // Models' images too.
	std::size_t meshes = 0;
	std::size_t environments = 0;
	[[nodiscard]] std::size_t total() const noexcept { return textures + meshes + environments; }

private:
	std::set<const void*> seen_;
};

// A texture a material names: stable id, and the path for when the id is gone. Both empty, or both set.
struct MaterialTexture {
	AssetId id;
	std::string path;

	[[nodiscard]] bool empty() const noexcept { return id.is_null(); }
	friend bool operator==(const MaterialTexture&, const MaterialTexture&) = default;
};

// A reusable material asset (.material). Colors are sRGB in [0, 1] as picked in the editor; hosts convert them.
struct MaterialData {
	std::array<double, 4> base_color{1.0, 1.0, 1.0, 1.0}; // Alpha is linear.
	double metallic = 0.0;
	double roughness = 0.65;
	std::array<double, 3> emissive{0.0, 0.0, 0.0};
	double emissive_strength = 1.0; // Multiplies emissive; above 1 it blooms.
	double normal_scale = 1.0;
	double occlusion_strength = 1.0;
	AlphaMode alpha_mode = AlphaMode::Opaque;
	double alpha_cutoff = 0.5;
	bool double_sided = false;
	std::array<double, 2> uv_scale{1.0, 1.0};
	MaterialTexture base_color_map;
	MaterialTexture metallic_roughness_map;
	MaterialTexture normal_map;
	MaterialTexture occlusion_map;
	MaterialTexture emissive_map;

	friend bool operator==(const MaterialData&, const MaterialData&) = default;
};

enum class ParticleBlend : std::uint8_t {
	Additive, // Adds light: sparks, flashes, glows. Needs no sorting.
	Alpha,    // Covers what is behind: smoke, dust. Sorted back to front within an emitter.
};

// A key of a curve over a particle's life; time is 0 at birth and 1 at death.
struct ParticleSizeKey {
	double time = 0.0;
	double size = 0.1; // Quad width in metres.
	friend bool operator==(const ParticleSizeKey&, const ParticleSizeKey&) = default;
};
struct ParticleColorKey {
	double time = 0.0;
	std::array<double, 4> color{1.0, 1.0, 1.0, 1.0}; // sRGB in [0, 1]; alpha is linear.
	friend bool operator==(const ParticleColorKey&, const ParticleColorKey&) = default;
};
inline constexpr std::size_t max_effect_keys = 8;
inline constexpr std::uint32_t max_effect_particles = 20000;

// A particle effect asset (.effect): how one emitter spawns, moves and draws its particles. Visual only.
// Directions are around the emitter's +Y axis, or the direction a one-shot effect is fired along.
struct EffectData {
	double duration = 1.0;                   // Seconds of one cycle; > 0.
	double rate = 30.0;                      // Particles per second while a cycle runs; >= 0.
	std::uint32_t burst = 0;                 // Particles at the start of each cycle.
	std::array<double, 2> lifetime{0.6, 1.0}; // Seconds, min and max; 0 < min <= max.
	std::array<double, 2> speed{1.0, 2.0};    // Metres per second, min and max; 0 <= min <= max.
	double cone_degrees = 20.0;              // Half angle of the spread; [0, 180]. 180 is every direction.
	double spawn_radius = 0.0;               // Particles start within a sphere this big; >= 0.
	std::array<double, 3> acceleration{0.0, -9.81, 0.0}; // World space, m/s^2. Gravity by default.
	double drag = 0.0;                       // Fraction of velocity lost per second, as 1/s; >= 0.
	std::array<double, 2> spin_degrees{0.0, 0.0}; // Degrees per second, min and max.
	double stretch = 0.0;                    // 0: square quads facing the camera. Above 0: stretched along the velocity, speed times this many seconds long.
	std::vector<ParticleSizeKey> size{{0.0, 0.1}, {1.0, 0.1}};
	std::vector<ParticleColorKey> color{{0.0, {1.0, 1.0, 1.0, 1.0}}, {1.0, {1.0, 1.0, 1.0, 0.0}}};
	double emissive_strength = 1.0;          // Multiplies the color; above 1 it blooms. >= 0.
	ParticleBlend blend = ParticleBlend::Additive;
	MaterialTexture texture;                 // Empty: a soft round dot.
	bool collide_floor = false;              // Particles bounce on a horizontal plane.
	double floor_height = 0.0;               // World Y of that plane.
	double bounce = 0.3;                     // Fraction of speed kept by a bounce; [0, 1].
	bool world_space = true;                 // Particles stay where they were born when the emitter moves. Off: they move with it.
	std::uint32_t max_particles = 500;       // Alive at once; 1..max_effect_particles.

	friend bool operator==(const EffectData&, const EffectData&) = default;
};

// ---- Animation graphs (.animgraph, Milestone 11) -------------------------------------------------
// States, transitions and 1D blend spaces that pick a character's clips from named parameters. Clips are named, not
// referenced: they are checked when an animator binds the graph to a model. See parse_animgraph for the text.

inline constexpr std::size_t max_animgraph_states = 64;
inline constexpr std::size_t max_animgraph_transitions = 256;
inline constexpr std::size_t max_animgraph_params = 32;
inline constexpr std::size_t max_animgraph_points = 8;     // Of one blend space.
inline constexpr std::size_t max_animgraph_conditions = 8; // Of one transition.
inline constexpr std::size_t max_animgraph_name = 64;      // Bytes of a state or parameter name.

enum class AnimParamType : std::uint8_t {
	Float,
	Bool,
	Trigger, // Set by a script; stays set until a transition uses it or the next graph evaluation ends.
};

// What feeds a parameter each tick; None: only scripts and tools set it.
enum class AnimParamSource : std::uint8_t {
	None,
	CharacterSpeed,         // float: horizontal speed, m/s
	CharacterVerticalSpeed, // float: m/s, up positive
	CharacterGrounded,      // bool
	CharacterAirTime,       // float: seconds since last grounded
};

struct AnimGraphParam {
	std::string name;
	AnimParamType type = AnimParamType::Float;
	double initial = 0.0; // Float: any finite value. Bool: 0 or 1. Trigger: 0.
	AnimParamSource source = AnimParamSource::None;

	friend bool operator==(const AnimGraphParam&, const AnimGraphParam&) = default;
};

enum class AnimStateKind : std::uint8_t {
	Clip,    // One clip.
	Blend1D, // Points along a float parameter, weighted piecewise linearly between the two neighbours.
};

struct AnimBlendPoint {
	double value = 0.0;  // Of the state's parameter; strictly ascending within a state.
	std::string clip;
	double speed = 1.0;  // Playback speed; (0, 100].

	friend bool operator==(const AnimBlendPoint&, const AnimBlendPoint&) = default;
};

struct AnimGraphState {
	std::string name;
	AnimStateKind kind = AnimStateKind::Clip;
	std::string clip;   // Clip states.
	double speed = 1.0; // Clip states: playback speed; (0, 100].
	bool loop = true;
	std::string param;  // Blend spaces: a float parameter.
	bool sync = false;  // Blend spaces: every point sampled at one normalized phase.
	std::vector<AnimBlendPoint> points; // Blend spaces: 1 to max_animgraph_points.

	friend bool operator==(const AnimGraphState&, const AnimGraphState&) = default;
};

enum class AnimCompare : std::uint8_t {
	Set,          // A bare bool or trigger name: it is true.
	Less,
	LessEqual,
	Greater,
	GreaterEqual,
	Equal,
	NotEqual,
};

struct AnimCondition {
	std::string param;
	AnimCompare compare = AnimCompare::Set;
	double value = 0.0; // Unused for Set.

	friend bool operator==(const AnimCondition&, const AnimCondition&) = default;
};

enum class AnimExit : std::uint8_t {
	None,
	Seconds, // After this long in the state.
	Ratio,   // After this fraction of the clip; single-clip states with loop 0 only.
};

struct AnimGraphTransition {
	std::string from; // A state, or empty for "any".
	std::string to;
	std::optional<double> blend; // Crossfade, s; none: the graph's default.
	AnimExit exit = AnimExit::None;
	double exit_value = 0.0;
	std::vector<AnimCondition> conditions; // All must hold ("and").

	[[nodiscard]] bool from_any() const noexcept { return from.empty(); }
	friend bool operator==(const AnimGraphTransition&, const AnimGraphTransition&) = default;
};

struct AnimGraphData {
	std::vector<AnimGraphParam> params;
	double blend = 0.2; // Default crossfade, s; [0, 10].
	std::string start;  // A state.
	std::vector<AnimGraphState> states;
	std::vector<AnimGraphTransition> transitions; // In file order: `any` ones are checked first, then the state's own.

	friend bool operator==(const AnimGraphData&, const AnimGraphData&) = default;
};

} // namespace engine::assets
