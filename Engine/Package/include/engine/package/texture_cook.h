#pragma once
// Compressing a game's textures when it is packed (Milestone 14, slice 6a), asked for by the line `textures compressed` in
// Game.project. The files it makes: assets/block_texture.h. The encoders (Arm's astcenc at medium, stb_dxt) are linked by
// this library alone, which the editor has and no player.
//
//                               a phone (Astc)                     a PC (Bc)
//   colour, emissive            6x6                                BC1; BC3 where a texel is not opaque
//   normal                      5x5                                BC5
//   occlusion, roughness, metal 6x6                                BC1
//   .meta: high / small         4x4 / 8x8                          the same as auto: there is no such choice
//
// The use follows the material's slot, so an image used as a colour and as a normal is made twice. Mips: a colour is
// averaged as light, a normal as an arrow made one long again, a mask as the numbers it is. The same picture with the same
// settings is made and packed once, whether it is a file or lies inside any number of models.
//
// Finished pictures are kept in <project>/Saved/TextureCache, named by the picture, what was asked for and the encoder,
// and by their own bytes, so a damaged one is made anew. The folder can be deleted at any time.
#include <engine/assets/asset_types.h>
#include <engine/assets/block_texture.h>
#include <engine/assets/content_pack.h>
#include <engine/core/Result.hpp>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::package {

// Whose graphics chip a pack's textures are for.
enum class TextureTarget : std::uint8_t { None, Astc, Bc };
const char *to_string(TextureTarget target); // "none", "astc", "bc": the words of --textures.
std::optional<TextureTarget> texture_target(std::string_view word);

inline constexpr std::string_view packed_textures_folder = "Textures"; // In the pack, beside Assets.
inline constexpr std::string_view texture_cache_folder = "Saved/TextureCache"; // In the project.

// Whether this build has the encoders (a Windows build with Filament's folder in its resources) and this processor can run
// them (SSE4.1 and POPCNT, about 2008).
bool texture_encoders_available();

// One picture to make for one use.
struct TextureJob {
    std::string file;  // In the pack: Textures/<key>.btex.
    std::string key;   // 32 hex digits: the picture's bytes, what is asked for, and the encoder.
    std::string named; // For messages: "Assets/textures/wood.png", "Assets/chair.glb, image 'wood'".
    // The PNG, JPEG, TGA or PPM: a whole file, a part of one, or bytes.
    std::filesystem::path source;
    std::uint64_t offset = 0, size = 0;
    std::vector<std::uint8_t> bytes; // Used when `source` is empty.
    assets::Sha256 hash{};           // Of the picture as it was when planned.
    assets::TextureUse use = assets::TextureUse::Color;
    TextureTarget target = TextureTarget::Astc;
    assets::TextureCompress compress = assets::TextureCompress::Auto;
    std::uint32_t max_size = 0;
};
// The format a use gets. Colour for a PC: BC1, which encoding makes BC3 for a picture with a texel that is not opaque.
assets::BlockFormat block_format(TextureTarget target, assets::TextureUse use, assets::TextureCompress compress);

// A picture made smaller where it is larger than `max_size` (0: never), with its mips, encoded: one thread, or as many as
// given. Deterministic, whatever the number of threads and the processor.
Result<assets::BlockTexture> encode_texture(const assets::TextureData &picture, assets::TextureUse use, TextureTarget target,
                                            assets::TextureCompress compress, std::uint32_t max_size, unsigned threads = 1);
// What is encoded: the picture and its mips, RGBA8.
std::vector<assets::TextureData> texture_levels(const assets::TextureData &picture, assets::TextureUse use, std::uint32_t max_size);

struct TextureReport {
    std::size_t textures = 0, from_cache = 0; // Pictures packed, and those of them that were there already.
    std::uint64_t bytes = 0;                  // Of their files.
};
// A job's key.
std::string texture_key(const assets::Sha256 &picture, assets::TextureUse use, TextureTarget target, assets::TextureCompress compress, std::uint32_t max_size);
// Makes every job's file, or finds it in the cache, with all the processor's threads at less than normal priority.
// `progress` is called on this thread with the bytes of the pictures done so far (their `size`); false stops it with
// pack_cancelled, in the middle of a picture too. A cache that cannot be written is done without. A picture that cannot be read is an error naming it.
Result<std::vector<assets::PackFile>> make_textures(const std::vector<TextureJob> &jobs, const std::filesystem::path &cache,
                                                    const assets::PackProgress &progress = {}, TextureReport *report = nullptr);

// A model without its pictures. Its meshes, materials and clips stay as they are.
struct GlbPicture {
    std::string name;                // The image's name, or its number.
    std::uint64_t offset = 0, size = 0; // In the model's file.
    std::vector<std::uint8_t> bytes; // For one written into the JSON as text, else empty.
};
struct StrippedGlb {
    std::vector<std::uint8_t> glb; // Empty when nothing was taken out: the file is right as it is.
};
// `place` is asked once for each picture and use, and answers with the file in the pack that the model then names; empty
// leaves that picture in the model for that use. In a model that anything is taken out of, pictures no slot the engine draws uses are
// dropped. An error when the model cannot be taken apart safely, which says why; `place` may
// have been asked by then, and what it promised is not needed.
Result<StrippedGlb> take_pictures_out(std::span<const std::uint8_t> glb, const std::function<std::string(const GlbPicture &, assets::TextureUse)> &place);

} // namespace engine::package
