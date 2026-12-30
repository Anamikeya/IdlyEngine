// The pictures of a game packed with compressed textures, as its asset database gives them (Milestone 14, slice 6b): named, not
// read, until somebody draws them.
#include "engine/test/test.h"

#include <engine/assets/asset_database.h>
#include <engine/assets/block_texture.h>
#include <engine/assets/content_pack.h>
#include <engine/assets/importers.h>
#include <engine/assets/packed_texture.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace engine;
using namespace engine::assets;
namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes bytes_of(std::string_view text) { return {text.begin(), text.end()}; }

fs::path fresh_folder(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-packed-texture-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}

BlockTexture four_by_four(TextureUse use, BlockFormat format)
{
	BlockTexture out;
	out.use = use;
	out.format = format;
	out.width = out.height = 4;
	out.blocks.assign(3 * block_bytes(format), 0x35); // 4x4, 2x2 and 1x1.
	return out;
}

// Two pixels, red and blue.
Bytes red_and_blue() { return bytes_of(std::string_view("P6\n2 1\n255\n\xFF\0\0\0\0\xFF", 17)); }

void append(Bytes& out, std::uint32_t value)
{
	for (int shift = 0; shift < 32; shift += 8) {
		out.push_back(static_cast<std::uint8_t>(value >> shift));
	}
}

// A triangle whose colour and occlusion are one picture of the pack, and its normal another.
Bytes model_without_pictures()
{
	std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],)"
		R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}},"normalTexture":{"index":1}}],"textures":[{"source":0},{"source":1}],)"
		R"("images":[{"uri":"engine-texture:Textures/c.btex"},{"uri":"engine-texture:Textures/n.btex"}],)"
		R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[0,0,0]}],"bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36}]})";
	while (json.size() % 4) {
		json += ' ';
	}
	Bytes out{'g', 'l', 'T', 'F', 2, 0, 0, 0};
	append(out, static_cast<std::uint32_t>(28 + json.size() + 36));
	append(out, static_cast<std::uint32_t>(json.size()));
	append(out, 0x4E4F534A);
	out.insert(out.end(), json.begin(), json.end());
	append(out, 36);
	append(out, 0x004E4942);
	out.insert(out.end(), 36, 0);
	return out;
}

std::vector<PackFile> game()
{
	return {{"Assets/wood.png", bytes_of("ENGINE_TEXTURE_SET 1\ncolor Textures/c.btex\nnormal Textures/n.btex\npage Textures/own.ppm\n")},
		{"Assets/chair.glb", model_without_pictures()},
		{"Textures/c.btex", write_block_texture(four_by_four(TextureUse::Color, BlockFormat::Bc1))},
		{"Textures/n.btex", write_block_texture(four_by_four(TextureUse::Normal, BlockFormat::Bc5))},
		{"Textures/own.ppm", red_and_blue()}};
}

AssetDatabase database(std::shared_ptr<const ContentSource> assets)
{
	auto db = AssetDatabase::open(std::move(assets));
	ENGINE_REQUIRE(static_cast<bool>(db));
	ENGINE_REQUIRE(static_cast<bool>(db.value().scan()));
	return std::move(db.value());
}

} // namespace

ENGINE_TEST(a_packed_picture_is_named_and_takes_no_main_memory)
{
	const auto folder = fresh_folder("named");
	ENGINE_REQUIRE(static_cast<bool>(write_pack(folder / "game.pak", game())));
	const auto pack = ContentPack::open(folder / "game.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	auto db = database(sub_content(pack.value(), "Assets"));
	const auto wood = db.find(std::string_view("wood.png")), chair = db.find(std::string_view("chair.glb"));
	ENGINE_REQUIRE(wood.has_value() && chair.has_value());
	const auto texture = db.load_texture(wood->id);
	const auto mesh = db.load_mesh(chair->id);
	ENGINE_REQUIRE(static_cast<bool>(texture) && static_cast<bool>(mesh));

	const auto& set = *texture.value().data;
	const auto file = [&](const TextureData& of, TextureUse use) {
		const auto found = packed_for(of, use);
		return found ? found->file() : std::string("none");
	};
	ENGINE_CHECK_EQ(file(set, TextureUse::Color), std::string("Textures/c.btex"));
	ENGINE_CHECK_EQ(file(set, TextureUse::Normal), std::string("Textures/n.btex"));
	ENGINE_CHECK_EQ(file(set, TextureUse::Page), std::string("Textures/own.ppm"));
	ENGINE_CHECK_EQ(file(set, TextureUse::Mask), std::string("Textures/own.ppm")); // Not foreseen: the picture itself is nearest.
	const auto& images = mesh.value().data->images;
	ENGINE_REQUIRE(images.size() == 2);
	const auto& part = mesh.value().data->submeshes.at(0).material;
	ENGINE_CHECK(images.at(std::size_t(part.image))->srgb && !images.at(std::size_t(part.normal_image))->srgb);
	ENGINE_CHECK_EQ(file(*images.at(std::size_t(part.image)), TextureUse::Color), std::string("Textures/c.btex"));
	ENGINE_CHECK_EQ(file(*images.at(std::size_t(part.normal_image)), TextureUse::Mask), std::string("Textures/n.btex"));
	HeldBytes held;
	held.add(texture.value().data);
	held.add(mesh.value().data);
	ENGINE_CHECK_EQ(held.textures, std::size_t{0});

	// Read as often as it is asked for: a renderer made again asks a second time.
	for (int again = 0; again < 2; ++again) {
		const auto colour = packed_for(set, TextureUse::Color)->read();
		ENGINE_REQUIRE(static_cast<bool>(colour));
		const auto* blocks = std::get_if<BlockTexture>(&colour.value());
		ENGINE_CHECK(blocks && *blocks == four_by_four(TextureUse::Color, BlockFormat::Bc1));
		const auto own = packed_for(set, TextureUse::Page)->read();
		ENGINE_REQUIRE(static_cast<bool>(own));
		const auto* pixels = std::get_if<TextureData>(&own.value());
		ENGINE_CHECK(pixels && pixels->width == 2 && pixels->pixels == (Bytes{255, 0, 0, 255, 0, 0, 255, 255}));
	}
	fs::remove_all(folder);
}

ENGINE_TEST(a_use_that_packing_did_not_foresee_gets_the_nearest_picture)
{
	const auto place = [](const char* name) { return std::make_shared<const PackedTexture>(nullptr, name); };
	TextureData texture;
	ENGINE_CHECK(packed_for(texture, TextureUse::Color) == nullptr);
	texture.packed[std::size_t(TextureUse::Normal)] = place("n");
	ENGINE_CHECK(packed_for(texture, TextureUse::Color) == nullptr); // Two of its three numbers are not there.
	ENGINE_CHECK_EQ(packed_for(texture, TextureUse::Normal)->file(), std::string("n"));
	texture.packed[std::size_t(TextureUse::Mask)] = place("m");
	ENGINE_CHECK_EQ(packed_for(texture, TextureUse::Color)->file(), std::string("m"));
	texture.packed[std::size_t(TextureUse::Color)] = place("c");
	ENGINE_CHECK_EQ(packed_for(texture, TextureUse::Page)->file(), std::string("c"));
	ENGINE_CHECK_EQ(packed_for(texture, TextureUse::Mask)->file(), std::string("m"));
}

ENGINE_TEST(packed_pictures_without_their_pack_or_with_a_damaged_one_say_so)
{
	const auto folder = fresh_folder("without");
	// The assets of a pack copied into a folder: nothing beside them holds the pictures.
	const auto files = game();
	for (const auto& f : files) {
		const auto to = folder / "copied" / f.path;
		fs::create_directories(to.parent_path());
		const auto& bytes = std::get<Bytes>(f.content);
		std::ofstream(to, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}
	const auto copied = folder_content(folder / "copied" / "Assets");
	ENGINE_REQUIRE(static_cast<bool>(copied));
	auto alone = database(copied.value());
	const auto wood = alone.load_texture(alone.find(std::string_view("wood.png"))->id);
	const auto chair = alone.load_mesh(alone.find(std::string_view("chair.glb"))->id);
	ENGINE_REQUIRE(!wood && !chair);
	ENGINE_CHECK(wood.error().message.find("can only be read from that pack") != std::string::npos);
	ENGINE_CHECK(chair.error().message.find("can only be read from that pack") != std::string::npos);

	// One changed byte in a texture: the game opens and only that picture cannot be read.
	ENGINE_REQUIRE(static_cast<bool>(write_pack(folder / "game.pak", files)));
	std::ifstream in(folder / "game.pak", std::ios::binary);
	std::string whole{std::istreambuf_iterator<char>(in), {}};
	in.close();
	const auto at = whole.find("IDLYTEX1");
	ENGINE_REQUIRE(at != std::string::npos);
	whole[at + 40] = static_cast<char>(whole[at + 40] ^ 1); // In its first block.
	std::ofstream(folder / "game.pak", std::ios::binary | std::ios::trunc).write(whole.data(), static_cast<std::streamsize>(whole.size()));
	const auto pack = ContentPack::open(folder / "game.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	auto db = database(sub_content(pack.value(), "Assets"));
	const auto texture = db.load_texture(db.find(std::string_view("wood.png"))->id);
	ENGINE_REQUIRE(static_cast<bool>(texture));
	const auto damaged = packed_for(*texture.value().data, TextureUse::Color)->read();
	ENGINE_REQUIRE(!damaged);
	ENGINE_CHECK(damaged.error().message.find("hash") != std::string::npos);
	ENGINE_CHECK(static_cast<bool>(packed_for(*texture.value().data, TextureUse::Normal)->read()));
	// And a file the pack does not have.
	ENGINE_CHECK(!PackedTexture(pack.value(), "Textures/none.btex").read());
	fs::remove_all(folder);
}
