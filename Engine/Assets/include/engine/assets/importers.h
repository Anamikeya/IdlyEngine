#pragma once

// Bounded, strict, locale-independent importers. Pure functions over bytes: no filesystem access.

#include "engine/assets/asset_types.h"

#include <engine/core/Result.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace engine::assets {

// Virtual asset path rules (C-5): relative, '/'-separated, case preserved, '.' removed, '..' resolved
// but never above the root. Rejects absolute/drive/UNC paths, control and reserved characters,
// Windows reserved device names and segments ending in '.' or ' '. At most 1024 bytes.
Result<std::string> normalize_asset_path(std::string_view raw);

// Wavefront OBJ subset: v, vt, vn, f (v, v/vt, v//vn, v/vt/vn; negative indices; convex polygons are
// fan-triangulated). o, g, s, usemtl and mtllib are accepted and ignored. Any other statement is an error.
Result<MeshData> import_obj(std::string_view text, const ImportSettings& settings = {}, const ImportLimits& limits = {});

// Truecolor 24/32-bit (types 2 and 10, RLE) and 8-bit grayscale (type 3). No colour maps.
Result<TextureData> import_tga(std::span<const std::uint8_t> bytes, const ImportSettings& settings = {},
	const ImportLimits& limits = {});

// Binary PPM (P6) with maxval 255.
Result<TextureData> import_ppm(std::span<const std::uint8_t> bytes, const ImportSettings& settings = {},
	const ImportLimits& limits = {});

// False when this build was configured without the cgltf and stb_image sources; import_glb and import_image
// then return an error saying so.
[[nodiscard]] bool gltf_import_available() noexcept;

// Self-contained binary glTF 2.0. All primitives of the default scene become one mesh with node transforms
// baked in and one SubMesh per primitive. Factors, the five metallic-roughness maps, alpha mode and
// double-sidedness are kept. Ignored features (morph targets, secondary UV sets, texture transforms,
// non-triangle primitives, unused skins) and unusable secondary maps are listed in MeshData::warnings.
// External files, Draco and other required extensions are errors.
// Skins and animated nodes give the mesh a skeleton (MeshData::skin): skinned primitives keep their bind-space
// vertices, every other part is baked as it rests and follows the nearest joint above it. Each animation becomes
// an AnimationClip. More than 4 influences keep the strongest 4; a model needing more than max_skin_bindings bones
// is refused. ImportSettings::mesh_scale scales joint, key and inverse bind translations along with the vertices.
// `packed`: where a model finds the pictures that packing took out of it (block_texture.h, packed_image_uri), by their file in
// the pack. Without it such a model is an error, which says so.
using PackedImages = std::function<Result<std::shared_ptr<const TextureData>>(std::string_view file)>;
Result<MeshData> import_glb(std::span<const std::uint8_t> bytes, const ImportSettings& settings = {},
	const ImportLimits& limits = {}, const PackedImages& packed = {});

// PNG or JPEG, decoded to RGBA8.
Result<TextureData> import_image(std::span<const std::uint8_t> bytes, const ImportSettings& settings = {},
	const ImportLimits& limits = {});

// An image of any kind there is, told apart by its name: .ppm and .tga, anything else as import_image().
Result<TextureData> import_image_file(std::string_view name, std::span<const std::uint8_t> bytes, const ImportSettings& settings = {},
	const ImportLimits& limits = {});

// The size a PNG or JPEG says it has, without decoding it.
struct ImageSize {
	std::uint32_t width = 0, height = 0;
};
Result<ImageSize> image_size(std::span<const std::uint8_t> bytes);

// Radiance .hdr, equirectangular (width == 2 * height).
Result<EnvironmentData> import_hdr(std::span<const std::uint8_t> bytes, const ImportLimits& limits = {});

// Fills MeshVertex::tangent of the given index range from positions and UVs (Lengyel's method). Vertices without
// usable UVs get an arbitrary frame around the normal.
void compute_tangents(MeshData& mesh, std::uint32_t first_index, std::uint32_t index_count);

// Makes the levels of detail `settings` asks for (MeshData::levels), as import_glb and import_obj do last: all parts
// together, the model's open borders locked, to lod_ratio of the triangles of the level before, or as far as lod_error
// allows. No vertex of the model is further from a level than that; MeshLevel::error is how far one is. A part may have no
// triangles left in a level. A level that would keep more than worthwhile_level_share of the one before is left out, with
// those after it, so there may be fewer than asked for; none at all adds a warning. Vertices that differ only in their
// normals count as one, so faceted models can be simplified; where three or more texture coordinates or parts meet, a
// vertex stays. Skinned vertices are measured where the file binds them. Normals and texture coordinates are not weighed
// (meshoptimizer 0.18 cannot). The same mesh gives the same levels.
void make_mesh_levels(MeshData& mesh, const ImportSettings& settings);
inline constexpr double worthwhile_level_share = 0.8;
// False when this build was configured without Filament's meshoptimizer: no levels are made, and a warning says so.
[[nodiscard]] bool mesh_levels_available() noexcept;

// Material asset text, version 1: "ENGINE_MATERIAL 1", then one "key values" line for each of the fields below.
// Every key is optional and at most once; unknown keys and out-of-range values are errors.
//   base_color r g b a | metallic v | roughness v | emissive r g b | emissive_strength v | normal_scale v
//   occlusion_strength v | alpha_mode opaque|mask|blend | alpha_cutoff v | double_sided 0|1 | uv_scale u v
//   base_color_map, metallic_roughness_map, normal_map, occlusion_map, emissive_map: - | <16 hex digits> "<path>"
Result<MaterialData> parse_material(std::string_view text);
[[nodiscard]] std::string write_material(const MaterialData& material);
// The same range checks parse_material applies.
Result<void> validate_material(const MaterialData& material);

// Particle effects (.effect): a versioned key/value text file, like materials. Unknown or repeated keys are errors;
// missing keys keep their defaults.
Result<EffectData> parse_effect(std::string_view text);
[[nodiscard]] std::string write_effect(const EffectData& effect);
// The same range checks parse_effect applies.
Result<void> validate_effect(const EffectData& effect);

// Animation graphs (.animgraph), at most 64 KiB. '#' starts a comment outside quotes; blank lines are skipped.
//   ENGINE_ANIMGRAPH 1
//   param <name> float <initial> [from character.speed|character.vertical_speed|character.air_time]
//   param <name> bool <0|1> [from character.grounded]
//   param <name> trigger
//   blend <seconds>                     default crossfade, at most once (0.2 when absent)
//   start <state>                       at most once (the first state when absent)
//   state <name> clip "<clip>" [speed <s>] [loop 0|1]
//   state <name> blend1d <float param> [sync 0|1] [loop 0|1]
//   point <state> <value> "<clip>" [speed]
//   transition <from|any> <to> [blend <s>] [exit <s>|exit_ratio <0..1>] [when <cond> [and <cond>]...]
//     <cond>: <bool or trigger name> | <name> <|<=|>|>=|==|!= <number>
// Names are [A-Za-z_][A-Za-z0-9_]*, at most 64 bytes; `any`, `and` and `when` are reserved. Loop defaults to 1, sync
// to 0, speed to 1. Every error names its line. Checked: unique names, declared parameters, operators that suit the
// parameter (floats compare, bools are bare or == / != 0|1, triggers are bare), blend points in ascending order, every
// state reachable from the start, a transition needs a `when` or an exit, `exit_ratio` only from a single-clip state
// with loop 0, no transition from a state to itself, and the max_animgraph_* caps.
Result<AnimGraphData> parse_animgraph(std::string_view text);
// Canonical text: parse_animgraph(write_animgraph(g)) == g for every valid g. Comments are not kept.
[[nodiscard]] std::string write_animgraph(const AnimGraphData& graph);
// The checks parse_animgraph applies, naming states and transitions instead of lines.
Result<void> validate_animgraph(const AnimGraphData& graph);
// One transition's line as write_animgraph writes it, without the newline (Milestone 11: the Animation panel lists them).
[[nodiscard]] std::string write_animgraph_transition(const AnimGraphTransition& transition);
// The words the format uses: "float", "bool", "trigger"; "character.speed"... and "" for AnimParamSource::None.
[[nodiscard]] const char* to_string(AnimParamType type) noexcept;
[[nodiscard]] const char* to_string(AnimParamSource source) noexcept;

// Sidecar "<asset>.meta", version 1:
//   version = 1
//   id = 0123456789abcdef      (optional)
//   mesh.scale = 1             (optional)
//   texture.srgb = true        (optional)
//   lod.count = 1              (optional; levels of detail of a model, the model itself among them: 1 to 4)
//   lod.ratio = 0.5            (optional; above 0, below 1)
//   lod.error = 0.01           (optional; above 0, at most 1)
//   texture.compress = auto    (optional; auto, high, small or off: how packing compresses an image, or a model's images)
//   texture.compress_normals = high   (optional; the same for normal maps alone)
//   texture.max_size = 1024    (optional; 1 to 16384 texels: packing makes a longer side this long)
// '#' starts a comment line. Unknown keys and duplicate keys are errors.
struct MetaFile {
	std::optional<AssetId> id;
	ImportSettings settings;
	std::vector<ClipEvent> events; // One line each: event = <time> <name> "<clip>".
};

// Checks names, times and the count, and sorts by clip, time and name. Two events of one clip at one time with one
// name are refused.
Result<std::vector<ClipEvent>> normalize_clip_events(std::vector<ClipEvent> events);

Result<MetaFile> parse_meta(std::string_view text);
[[nodiscard]] std::string write_meta(const MetaFile& meta);

} // namespace engine::assets
