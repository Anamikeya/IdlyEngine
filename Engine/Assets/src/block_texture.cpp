#include "engine/assets/block_texture.h"
#include "engine/assets/importers.h"

#include <algorithm>

namespace engine::assets {
namespace {

constexpr std::string_view texture_mark = "IDLYTEX1";
constexpr std::string_view set_mark = "ENGINE_TEXTURE_SET 1";
constexpr std::size_t header_bytes = 8 + 5 * 4;

struct Shape {
	const char* name;
	std::uint32_t side;
	std::size_t bytes;
};
constexpr std::array<Shape, block_formats> shapes{{{"astc4x4", 4, 16}, {"astc5x5", 5, 16}, {"astc6x6", 6, 16}, {"astc8x8", 8, 16},
	{"bc1", 4, 8}, {"bc3", 4, 16}, {"bc5", 4, 16}}};
constexpr std::array<const char*, texture_uses> use_names{"color", "normal", "mask", "page"};

const Shape& shape(BlockFormat format) noexcept { return shapes[static_cast<std::size_t>(format)]; }

bool fits(TextureUse use, BlockFormat format) noexcept
{
	if (use == TextureUse::Page || (use == TextureUse::Mask && format == BlockFormat::Bc3)) {
		return false;
	}
	return is_astc(format) || format == BlockFormat::Bc3 || (use == TextureUse::Normal) == (format == BlockFormat::Bc5);
}

std::size_t all_bytes(BlockFormat format, std::uint32_t width, std::uint32_t height) noexcept
{
	std::size_t sum = 0;
	for (std::uint32_t left = full_level_count(width, height); left > 0; --left) {
		sum += level_bytes(format, width, height);
		width = std::max(width / 2, 1u);
		height = std::max(height / 2, 1u);
	}
	return sum;
}

} // namespace

const char* to_string(TextureUse use) noexcept { return use_names[static_cast<std::size_t>(use)]; }
const char* to_string(BlockFormat format) noexcept { return shape(format).name; }
bool is_astc(BlockFormat format) noexcept { return format <= BlockFormat::Astc8x8; }
std::uint32_t block_side(BlockFormat format) noexcept { return shape(format).side; }
std::size_t block_bytes(BlockFormat format) noexcept { return shape(format).bytes; }

std::size_t level_bytes(BlockFormat format, std::uint32_t width, std::uint32_t height) noexcept
{
	const std::uint32_t side = block_side(format);
	return std::size_t{(width + side - 1) / side} * std::size_t{(height + side - 1) / side} * block_bytes(format);
}

std::uint32_t full_level_count(std::uint32_t width, std::uint32_t height) noexcept
{
	std::uint32_t count = 1;
	for (std::uint32_t side = std::max(width, height); side > 1; side /= 2) {
		++count;
	}
	return count;
}

std::vector<BlockTexture::Level> BlockTexture::levels() const
{
	std::vector<Level> out;
	if (width == 0 || height == 0 || blocks.size() != all_bytes(format, width, height)) {
		return out;
	}
	std::size_t at = 0;
	std::uint32_t w = width, h = height;
	for (std::uint32_t left = full_level_count(width, height); left > 0; --left) {
		const std::size_t size = level_bytes(format, w, h);
		out.push_back({w, h, std::span<const std::uint8_t>(blocks).subspan(at, size)});
		at += size;
		w = std::max(w / 2, 1u);
		h = std::max(h / 2, 1u);
	}
	return out;
}

std::vector<std::uint8_t> write_block_texture(const BlockTexture& texture)
{
	std::vector<std::uint8_t> out(texture_mark.begin(), texture_mark.end());
	out.reserve(header_bytes + texture.blocks.size());
	for (const std::uint32_t value : {static_cast<std::uint32_t>(texture.use), static_cast<std::uint32_t>(texture.format), texture.width, texture.height,
			 full_level_count(texture.width, texture.height)}) {
		for (int shift = 0; shift < 32; shift += 8) {
			out.push_back(static_cast<std::uint8_t>(value >> shift));
		}
	}
	out.insert(out.end(), texture.blocks.begin(), texture.blocks.end());
	return out;
}

Result<BlockTexture> parse_block_texture(std::span<const std::uint8_t> bytes)
{
	const auto bad = [](const std::string& why) { return fail(ErrorCode::ParseError, "not a compressed texture: " + why); };
	if (bytes.size() < header_bytes || !std::equal(texture_mark.begin(), texture_mark.end(), bytes.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; })) {
		return bad("it does not begin as one");
	}
	const auto number = [&](std::size_t index) {
		std::uint32_t value = 0;
		for (std::size_t i = 0; i < 4; ++i) {
			value |= std::uint32_t{bytes[8 + index * 4 + i]} << (8 * i);
		}
		return value;
	};
	const std::uint32_t use = number(0), format = number(1), width = number(2), height = number(3), levels = number(4);
	if (use >= texture_uses || format >= block_formats || !fits(static_cast<TextureUse>(use), static_cast<BlockFormat>(format))) {
		return bad("its use and its format do not go together (" + std::to_string(use) + ", " + std::to_string(format) + ")");
	}
	if (width == 0 || height == 0 || width > max_block_texture_side || height > max_block_texture_side) {
		return bad("it is " + std::to_string(width) + "x" + std::to_string(height) + "; a side is 1 to " + std::to_string(max_block_texture_side));
	}
	BlockTexture out;
	out.use = static_cast<TextureUse>(use);
	out.format = static_cast<BlockFormat>(format);
	out.width = width;
	out.height = height;
	const std::size_t wanted = header_bytes + all_bytes(out.format, width, height);
	if (levels != full_level_count(width, height) || bytes.size() != wanted) {
		return bad("it has " + std::to_string(bytes.size()) + " bytes and " + std::to_string(levels) + " levels, not " + std::to_string(wanted) + " and " +
			std::to_string(full_level_count(width, height)));
	}
	out.blocks.assign(bytes.begin() + static_cast<std::ptrdiff_t>(header_bytes), bytes.end());
	return out;
}

bool is_texture_set(std::span<const std::uint8_t> bytes) noexcept
{
	return bytes.size() > set_mark.size() && bytes[set_mark.size()] == '\n' &&
		std::equal(set_mark.begin(), set_mark.end(), bytes.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
}

std::string write_texture_set(const TextureSet& set)
{
	std::string out = std::string(set_mark) + '\n';
	for (std::size_t i = 0; i < texture_uses; ++i) {
		if (!set.files[i].empty()) {
			out += std::string(use_names[i]) + ' ' + set.files[i] + '\n';
		}
	}
	return out;
}

Result<TextureSet> parse_texture_set(std::string_view text)
{
	TextureSet set;
	bool first = true;
	for (std::size_t number = 1; !text.empty(); ++number) {
		const std::size_t end = text.find('\n');
		if (end == std::string_view::npos) {
			return fail(ErrorCode::ParseError, "a texture set's last line does not end");
		}
		const std::string_view line = text.substr(0, end);
		text.remove_prefix(end + 1);
		if (first) {
			if (line != set_mark) {
				return fail(ErrorCode::ParseError, "a texture set begins with " + std::string(set_mark));
			}
			first = false;
			continue;
		}
		const std::size_t space = line.find(' ');
		const auto use = std::find(use_names.begin(), use_names.end(), line.substr(0, space));
		const std::string file(space == std::string_view::npos ? std::string_view{} : line.substr(space + 1));
		const auto path = normalize_asset_path(file);
		if (use == use_names.end() || !path || path.value() != file || !set.files[static_cast<std::size_t>(use - use_names.begin())].empty()) {
			return fail(ErrorCode::ParseError, "line " + std::to_string(number) + " of a texture set is not a use, given once, and a file of the pack");
		}
		set.files[static_cast<std::size_t>(use - use_names.begin())] = file;
	}
	if (set == TextureSet{}) {
		return fail(ErrorCode::ParseError, "a texture set without a picture");
	}
	return set;
}

} // namespace engine::assets
