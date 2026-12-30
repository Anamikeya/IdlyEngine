// Compressed textures as files (Milestone 14, slice 6a; assets/block_texture.h), the .meta keys that say how strongly, and a
// model whose pictures lie in the pack. What makes them is tested in Tests/Package/texture_cook_tests.cpp.
#include "engine/test/test.h"

#include <engine/assets/block_texture.h>
#include <engine/assets/importers.h>

#include <string>
#include <vector>

using namespace engine::assets;

namespace {

BlockTexture blank(TextureUse use, BlockFormat format, std::uint32_t width, std::uint32_t height)
{
	BlockTexture out;
	out.use = use;
	out.format = format;
	out.width = width;
	out.height = height;
	std::size_t size = 0;
	for (std::uint32_t w = width, h = height, left = full_level_count(width, height); left > 0; --left) {
		size += level_bytes(format, w, h);
		w = w > 1 ? w / 2 : 1;
		h = h > 1 ? h / 2 : 1;
	}
	for (std::size_t i = 0; i < size; ++i) {
		out.blocks.push_back(static_cast<std::uint8_t>(i * 7));
	}
	return out;
}

} // namespace

ENGINE_TEST(a_compressed_texture_file_holds_every_level)
{
	ENGINE_CHECK_EQ(full_level_count(1, 1), 1u);
	ENGINE_CHECK_EQ(full_level_count(1024, 3), 11u);
	ENGINE_CHECK_EQ(full_level_count(1023, 3), 10u);
	ENGINE_CHECK_EQ(level_bytes(BlockFormat::Astc6x6, 13, 6), std::size_t{48});
	ENGINE_CHECK_EQ(level_bytes(BlockFormat::Astc5x5, 1, 1), std::size_t{16});
	ENGINE_CHECK_EQ(level_bytes(BlockFormat::Bc1, 5, 4), std::size_t{16});
	const auto texture = blank(TextureUse::Color, BlockFormat::Astc6x6, 13, 6);
	const auto levels = texture.levels(); // 13x6, 6x3, 3x1, 1x1.
	ENGINE_REQUIRE(levels.size() == 4);
	ENGINE_CHECK(levels[0].blocks.size() == 48 && levels[1].blocks.size() == 16 && levels[2].width == 3 && levels[2].height == 1 && levels[3].width == 1);
	ENGINE_CHECK_EQ(levels[1].blocks.data() - texture.blocks.data(), std::ptrdiff_t{48});
	for (const auto& [use, format] : {std::pair{TextureUse::Color, BlockFormat::Bc1}, {TextureUse::Color, BlockFormat::Bc3}, {TextureUse::Normal, BlockFormat::Bc5},
			 {TextureUse::Mask, BlockFormat::Bc1}, {TextureUse::Normal, BlockFormat::Astc4x4}, {TextureUse::Mask, BlockFormat::Astc8x8}}) {
		const auto one = blank(use, format, 17, 40);
		const auto back = parse_block_texture(write_block_texture(one));
		ENGINE_REQUIRE(static_cast<bool>(back));
		ENGINE_CHECK(back.value() == one);
	}
}

ENGINE_TEST(a_damaged_compressed_texture_is_refused)
{
	const auto good = write_block_texture(blank(TextureUse::Normal, BlockFormat::Bc5, 9, 5));
	for (std::size_t length = 0; length < good.size(); ++length) {
		ENGINE_CHECK(!parse_block_texture(std::span(good).first(length)));
	}
	auto longer = good;
	longer.push_back(0);
	ENGINE_CHECK(!parse_block_texture(longer));
	// Any byte of what says its shape; a size that would need another number of blocks, or none.
	for (std::size_t at = 0; at < 28; ++at) {
		for (const std::uint8_t with : {std::uint8_t{0x7F}, std::uint8_t{0xFF}}) {
			auto changed = good;
			changed[at] = with;
			const auto refused = parse_block_texture(changed);
			ENGINE_CHECK(!refused);
			if (!refused) {
				ENGINE_CHECK(refused.error().message.find("not a compressed texture") == 0);
			}
		}
	}
	// Formats that do not go with the use: BC5 holds two numbers, BC3 is only for a colour, a page is never compressed.
	ENGINE_CHECK(!parse_block_texture(write_block_texture(blank(TextureUse::Color, BlockFormat::Bc5, 8, 8))));
	ENGINE_CHECK(!parse_block_texture(write_block_texture(blank(TextureUse::Normal, BlockFormat::Bc1, 8, 8))));
	ENGINE_CHECK(!parse_block_texture(write_block_texture(blank(TextureUse::Mask, BlockFormat::Bc3, 8, 8))));
	ENGINE_CHECK(!parse_block_texture(write_block_texture(blank(TextureUse::Page, BlockFormat::Astc4x4, 8, 8))));
}

ENGINE_TEST(a_texture_set_names_a_file_for_each_use)
{
	TextureSet set;
	set.files[static_cast<std::size_t>(TextureUse::Color)] = "Textures/a.btex";
	set.files[static_cast<std::size_t>(TextureUse::Page)] = "Textures/b.png";
	const auto text = write_texture_set(set);
	ENGINE_CHECK_EQ(text, std::string("ENGINE_TEXTURE_SET 1\ncolor Textures/a.btex\npage Textures/b.png\n"));
	ENGINE_CHECK(is_texture_set(std::vector<std::uint8_t>(text.begin(), text.end())));
	ENGINE_CHECK(!is_texture_set(std::vector<std::uint8_t>{0x89, 'P', 'N', 'G'}));
	const auto back = parse_texture_set(text);
	ENGINE_REQUIRE(static_cast<bool>(back));
	ENGINE_CHECK(back.value() == set);
	const std::string head = "ENGINE_TEXTURE_SET 1\n";
	for (const std::string& bad : {std::string{}, head, head + "color Textures/a.btex", head + "colour Textures/a.btex\n", head + "color\n", head + "color ../a.btex\n",
			 head + "color a\ncolor b\n", std::string("ENGINE_TEXTURE_SET 2\ncolor a\n")}) {
		ENGINE_CHECK(!parse_texture_set(bad));
	}
}

ENGINE_TEST(meta_says_how_strongly_a_texture_is_compressed)
{
	const auto meta = parse_meta("version = 1\ntexture.compress = small\ntexture.compress_normals = high\ntexture.max_size = 1024\n");
	ENGINE_REQUIRE(static_cast<bool>(meta));
	const auto settings = meta.value().settings;
	ENGINE_CHECK(settings.texture_compress == TextureCompress::Small);
	ENGINE_CHECK(settings.texture_compress_normals == TextureCompress::High);
	ENGINE_CHECK_EQ(settings.texture_max_size, 1024u);
	const auto again = parse_meta(write_meta(meta.value()));
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value().settings == settings);
	ENGINE_CHECK(write_meta(MetaFile{}).find("compress") == std::string::npos);
	ENGINE_CHECK(write_meta(MetaFile{}).find("max_size") == std::string::npos);
	// `auto` for normals is something to say: it differs from the rest.
	const auto automatic = parse_meta("version = 1\ntexture.compress = off\ntexture.compress_normals = auto\n");
	ENGINE_REQUIRE(static_cast<bool>(automatic));
	ENGINE_CHECK(write_meta(automatic.value()).find("texture.compress_normals = auto\n") != std::string::npos);
	for (const std::string bad : {"texture.compress = best", "texture.compress =", "texture.compress = high\ntexture.compress = high", "texture.compress_normals = 4x4",
			 "texture.compress_normals = off\ntexture.compress_normals = off", "texture.max_size = 0", "texture.max_size = 16385", "texture.max_size = 10.5",
			 "texture.max_size = 64\ntexture.max_size = 64"}) {
		const auto refused = parse_meta("version = 1\n" + bad + "\n");
		ENGINE_CHECK(!refused);
	}
}

ENGINE_TEST(image_size_reads_only_the_header)
{
	// A PNG's first 33 bytes: its mark and its header, 300 by 7.
	const std::vector<std::uint8_t> header{0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 1, 44, 0, 0, 0, 7, 8, 6, 0, 0, 0, 0, 0, 0, 0};
	const auto size = image_size(header);
	ENGINE_REQUIRE(static_cast<bool>(size));
	ENGINE_CHECK(size.value().width == 300 && size.value().height == 7);
	ENGINE_CHECK(!image_size(std::span(header).first(20)));
	ENGINE_CHECK(!image_size({}));
}
