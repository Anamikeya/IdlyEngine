#pragma once
// Compressed textures as a pack holds them (Milestone 14, slice 6a): ready blocks with every mip, made when a game is
// packed (Engine/Package, texture_cook.h) for one kind of graphics chip. Here are only the files: nothing here encodes or
// decodes a block, so a player that links this links no encoder.
//
// Two kinds of file, both in a pack only:
//   Textures/<key>.btex   one picture for one use. Little-endian:
//       "IDLYTEX1", u32 use, u32 format, u32 width, u32 height, u32 levels, then the levels' blocks, the largest first, down
//       to 1x1, with nothing between them. The numbers of `use` and `format` are those of the enums below.
//   a texture set         in place of an image of the project whose uses are compressed, under the image's own path and id:
//       text, "ENGINE_TEXTURE_SET 1", then a line "<use> <file of the pack>" for each use the game makes of the image.
//
// How a normal is held: x and y only; the shader makes z = sqrt(1 - x*x - y*y). ASTC has x in red, green and blue and y in
// alpha; BC5 has x in red and y in green. BC3 would have them as ASTC: packing never makes one, but a test draws it, so that a PC
// shows how a phone's normals are read.
#include <engine/core/Result.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::assets {

// What a picture is used as, which follows the material's slot.
enum class TextureUse : std::uint8_t {
	Color,  // Base colour and emissive: sRGB, and alpha.
	Normal,
	Mask,   // Occlusion, roughness and metallic: red, green and blue as the numbers they are; no alpha.
	Page,   // A page that is read (an object file's `page`): never compressed, a set names the picture's own file.
};
inline constexpr std::size_t texture_uses = 4;
[[nodiscard]] const char* to_string(TextureUse use) noexcept; // As a set's lines name them.

enum class BlockFormat : std::uint8_t {
	Astc4x4,
	Astc5x5,
	Astc6x6,
	Astc8x8,
	Bc1, // Without alpha.
	Bc3, // Colour with alpha (or a normal, in a test).
	Bc5, // Normals only.
};
inline constexpr std::size_t block_formats = 7;
[[nodiscard]] const char* to_string(BlockFormat format) noexcept;
[[nodiscard]] bool is_astc(BlockFormat format) noexcept;
[[nodiscard]] std::uint32_t block_side(BlockFormat format) noexcept;  // Texels.
[[nodiscard]] std::size_t block_bytes(BlockFormat format) noexcept;
[[nodiscard]] std::size_t level_bytes(BlockFormat format, std::uint32_t width, std::uint32_t height) noexcept;
// Mips down to 1x1, the picture itself among them; each side is half the one before, rounded down, at least 1.
[[nodiscard]] std::uint32_t full_level_count(std::uint32_t width, std::uint32_t height) noexcept;

struct BlockTexture {
	TextureUse use = TextureUse::Color;
	BlockFormat format = BlockFormat::Astc6x6;
	std::uint32_t width = 0, height = 0;
	std::vector<std::uint8_t> blocks; // All levels, the largest first.

	struct Level {
		std::uint32_t width = 0, height = 0;
		std::span<const std::uint8_t> blocks;
	};
	// Views into `blocks`. Empty when that is not as long as the size and the format say.
	[[nodiscard]] std::vector<Level> levels() const;

	friend bool operator==(const BlockTexture&, const BlockTexture&) = default;
};

inline constexpr std::uint32_t max_block_texture_side = 16384;
[[nodiscard]] std::vector<std::uint8_t> write_block_texture(const BlockTexture& texture);
// Refuses what is not exactly one: a wrong mark, use, format or size, too few or too many bytes. What a block says is not
// looked at: every 16 bytes are some ASTC block to a graphics chip.
Result<BlockTexture> parse_block_texture(std::span<const std::uint8_t> bytes);

struct TextureSet {
	std::array<std::string, texture_uses> files; // By use; empty for a use the game does not make.

	friend bool operator==(const TextureSet&, const TextureSet&) = default;
};
[[nodiscard]] bool is_texture_set(std::span<const std::uint8_t> bytes) noexcept; // By its first line.
[[nodiscard]] std::string write_texture_set(const TextureSet& set);
Result<TextureSet> parse_texture_set(std::string_view text);

// How a packed model names a picture that was taken out of it: this, then the picture's file in the pack.
inline constexpr std::string_view packed_image_uri = "engine-texture:";

} // namespace engine::assets
