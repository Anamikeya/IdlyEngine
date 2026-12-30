// Compressed textures through the real renderer (Milestone 14, slice 6b): beside the same pictures uncompressed, normal maps
// above all; each on the GPU once, whoever shows it; there again after the renderer was made again; and what cannot be drawn is
// white and told of once. This PC's formats (BC): what a phone reads (ASTC) goes through the same code, and its way of holding a
// normal is drawn here from a BC3 texture that holds it so.
#include "engine/test/test.h"
#include "renderer_stage.h"

#include <engine/assets/block_texture.h>
#include <engine/assets/content_source.h>
#include <engine/assets/packed_texture.h>
#ifdef GAMEENGINE_TEST_HAS_PLAY_HUD
#include <engine/player/game_hud.h>
#endif
#ifdef GAMEENGINE_TEST_HAS_TEXTURE_ENCODERS
#include <engine/package/texture_cook.h>
#include <engine/remote/png.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace renderer_stage;
using assets::BlockFormat;
using assets::BlockTexture;
using assets::TextureData;
using assets::TextureUse;

namespace {

// A pack in memory that counts its reads.
class Pack final : public assets::ContentSource {
public:
	std::map<std::string, std::vector<std::uint8_t>, std::less<>> files;
	mutable int reads = 0;

	Result<std::vector<File>> list() const override { return std::vector<File>{}; }
	Result<std::vector<std::uint8_t>> read(std::string_view path, std::uint64_t) const override
	{
		++reads;
		const auto found = files.find(path);
		if (found == files.end()) return fail(ErrorCode::NotFound, "the pack has no " + std::string(path));
		return found->second;
	}
	const std::filesystem::path& folder() const override { return none_; }
	std::string where() const override { return "a pack in memory"; }

private:
	std::filesystem::path none_;
};

std::shared_ptr<const TextureData> packed(const std::shared_ptr<Pack>& pack, std::initializer_list<std::pair<TextureUse, std::string>> uses, bool srgb = true)
{
	auto data = std::make_shared<TextureData>();
	data->srgb = srgb;
	for (const auto& [use, file] : uses) data->packed[std::size_t(use)] = std::make_shared<const assets::PackedTexture>(pack, file);
	return data;
}
// A model's picture stands under every use.
std::shared_ptr<const TextureData> packed_in_model(const std::shared_ptr<Pack>& pack, const std::string& file, bool srgb)
{
	auto data = std::make_shared<TextureData>();
	data->srgb = srgb;
	data->packed.fill(std::make_shared<const assets::PackedTexture>(pack, file));
	return data;
}

// All of one colour, as BC1 or BC3 blocks hold it exactly: 5 bits of red and blue, 6 of green.
BlockTexture flat(std::uint32_t wide, std::uint32_t high, std::uint16_t colour, BlockFormat format = BlockFormat::Bc1)
{
	BlockTexture out;
	out.format = format;
	out.width = wide;
	out.height = high;
	auto left = assets::full_level_count(wide, high);
	for (auto w = wide, h = high; left > 0; --left, w = std::max(w / 2, 1u), h = std::max(h / 2, 1u))
		for (std::size_t bytes = 0; bytes < assets::level_bytes(format, w, h); bytes += assets::block_bytes(format)) {
			if (format == BlockFormat::Bc3) out.blocks.insert(out.blocks.end(), {255, 255, 0, 0, 0, 0, 0, 0});
			for (int i = 0; i < 2; ++i) out.blocks.insert(out.blocks.end(), {std::uint8_t(colour & 255), std::uint8_t(colour >> 8)});
			out.blocks.insert(out.blocks.end(), {0, 0, 0, 0});
		}
	return out;
}
std::shared_ptr<const TextureData> plain(std::uint32_t wide, std::uint32_t high, std::uint16_t colour)
{
	auto out = std::make_shared<TextureData>();
	out->width = wide;
	out->height = high;
	const unsigned r = colour >> 11, g = colour >> 5 & 63, b = colour & 31;
	for (std::uint32_t i = 0; i < wide * high; ++i)
		out->pixels.insert(out->pixels.end(), {std::uint8_t(r << 3 | r >> 2), std::uint8_t(g << 2 | g >> 4), std::uint8_t(b << 3 | b >> 2), 255});
	return out;
}
RenderObject at(EntityId entity, MeshHandle mesh, double x, double y, double z, double size = 1)
{
	return {entity, mesh, builtin_lit, to_world(glm::scale(glm::translate(glm::dmat4(1), glm::dvec3(x, y, z)), glm::dvec3(size))), {}, {}, {}};
}
// A triangle with a picture of its own.
std::shared_ptr<const assets::MeshData> model(std::shared_ptr<const TextureData> picture)
{
	auto out = std::make_shared<assets::MeshData>();
	out->vertices.resize(3);
	out->vertices[1].position = {1, 0, 0};
	out->vertices[2].position = {0, 1, 0};
	out->vertices[1].uv = {1, 0};
	out->vertices[2].uv = {0, 1};
	for (auto& v : out->vertices) v.normal = {0, 0, 1};
	out->indices = {0, 1, 2};
	out->bounds = {{0, 0, 0}, {1, 1, 0}};
	out->images.push_back(std::move(picture));
	assets::SubMesh whole;
	whole.index_count = 3;
	whole.material.image = 0;
	whole.material.double_sided = true;
	out->submeshes.push_back(whole);
	return out;
}
bool told(const std::vector<std::string>& issues, const std::string& what)
{
	return std::ranges::any_of(issues, [&](const std::string& line) { return line.find(what) != std::string::npos; });
}

} // namespace

ENGINE_TEST(compressed_textures_of_every_shape_are_drawn_whole)
{
	// 64 cubes, a picture each: from 1x1 up, sides that no block divides, long strips. A driver that got a level's size or bytes wrong
	// would leave a cube black or stop.
	constexpr std::array<std::uint32_t, 8> sides{1, 2, 3, 4, 5, 7, 13, 64};
	Pixels drawn[2];
	for (const bool compressed : {false, true}) {
		Stage stage;
		const auto pack = std::make_shared<Pack>();
		std::size_t bytes = 0;
		for (std::size_t i = 0; i < 64; ++i) {
			const auto wide = sides[i % 8], high = sides[i / 8];
			const auto colour = std::uint16_t(0x8410 + i * 2654435761u % 0x7BEF);
			const auto file = "Textures/" + std::to_string(i) + ".btex";
			const auto blocks = flat(wide, high, colour, i % 3 ? BlockFormat::Bc1 : BlockFormat::Bc3);
			pack->files[file] = assets::write_block_texture(blocks);
			bytes += blocks.blocks.size();
			auto cube = at(10 + i, builtin_cube, double(i % 8) * 2.2 - 7.7, 0.5, double(i / 8) * 1.8 - 7, 1.3);
			cube.surface.texture = stage.registry.texture(stage.asset(), 1, compressed ? packed(pack, {{TextureUse::Color, file}}) : plain(wide, high, colour));
			stage.frame.objects.push_back(cube);
		}
		drawn[compressed] = stage.picture();
		keep(compressed ? "shapes_compressed" : "shapes_plain", drawn[compressed]);
		if (compressed) ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, bytes);
		ENGINE_CHECK(stage.renderer.take_issues().empty());
	}
	const auto found = compare(drawn[0], drawn[1]);
	printf("%s\n", text(found).c_str());
	ENGINE_CHECK(same(found));
}

ENGINE_TEST(a_packed_picture_is_on_the_gpu_once_and_back_with_a_new_renderer)
{
	Stage stage;
	const auto pack = std::make_shared<Pack>();
	const auto blocks = flat(64, 32, 0xD2A5);
	pack->files["Textures/wood.btex"] = assets::write_block_texture(blocks);
	const auto one = blocks.blocks.size();
	stage.draw();
	const auto empty = stage.picture();
	// Ten models with a picture each, which is the same file, and a material that names it as a file of the project.
	for (int i = 0; i < 10; ++i)
		stage.frame.objects.push_back(at(10 + i, stage.registry.mesh(stage.asset(), 1, model(packed_in_model(pack, "Textures/wood.btex", true))), i * 1.5 - 7.5, 0.2, 2, 1.4));
	MaterialDesc desc;
	const auto wood = stage.asset();
	desc.base_color_map = stage.registry.texture(wood, 1, packed(pack, {{TextureUse::Color, "Textures/wood.btex"}}));
	stage.frame.objects.push_back(at(30, builtin_cube, 0, 1, -3, 2));
	stage.frame.objects.back().material = stage.registry.material(stage.asset(), desc);
	const auto before = stage.picture();
	ENGINE_CHECK(compare(empty, before).pixels > 2000);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, one);
	ENGINE_CHECK_EQ(pack->reads, 1); // Read once for all, and never again while it is drawn.
	assets::HeldBytes held;
	stage.registry.count_held(held);
	ENGINE_CHECK_EQ(held.textures, std::size_t{0});
	// Each asset is asked what it takes: the ten models and the file say one picture each.
	const auto largest = stage.renderer.largest_assets(stage.registry, 20);
	ENGINE_REQUIRE(largest.size() == 11);
	ENGINE_CHECK(largest.back().id == wood && largest.back().bytes == one);

	// As colour and as numbers it is two textures. The emissive one is the colour's.
	desc.emissive_map = desc.occlusion_map = desc.base_color_map;
	stage.frame.objects.back().material = stage.registry.material(stage.asset(), desc);
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, 2 * one);
	desc.emissive_map = desc.occlusion_map = {};
	stage.frame.objects.back().material = stage.registry.material(stage.asset(), desc);
	stage.draw(2);

	// Android's Home, and back: everything is read from the pack again.
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, 2 * one); // The other colour space stays while the image is drawn at all.
	const auto reads = pack->reads;
	const auto last = stage.picture();
	stage.make_renderer_again();
	const auto after = stage.picture();
	keep("home_before", last);
	keep("home_after", after);
	ENGINE_CHECK(same(compare(last, after)));
	ENGINE_CHECK_EQ(pack->reads, reads + 1);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, one);

	// It goes with the last that shows it.
	stage.frame.objects.resize(2); // The ground and one model.
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, one);
	stage.frame.objects.resize(1);
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, std::size_t{0});
	ENGINE_CHECK(stage.renderer.take_issues().empty());
}

ENGINE_TEST(a_picture_that_cannot_be_drawn_is_white_and_told_of_once)
{
	Stage stage;
	const auto pack = std::make_shared<Pack>();
	pack->files["Textures/short.btex"] = assets::write_block_texture(flat(16, 16, 0xF800));
	pack->files["Textures/short.btex"].pop_back();
	const auto show = [&](EntityId entity, double x, const char* file) {
		auto cube = at(entity, builtin_cube, x, 1, 2, 2);
		cube.surface.texture = stage.registry.texture(stage.asset(), 1, packed(pack, {{TextureUse::Color, file}}));
		stage.frame.objects.push_back(cube);
	};
	show(10, -3, "Textures/short.btex");
	show(11, 0, "Textures/gone.btex");
	const auto drawn = stage.picture();
	const auto issues = stage.renderer.take_issues();
	ENGINE_CHECK_EQ(issues.size(), std::size_t{2});
	ENGINE_CHECK(told(issues, "Textures/short.btex cannot be read and is shown white: not a compressed texture"));
	ENGINE_CHECK(told(issues, "Textures/gone.btex cannot be read and is shown white: the pack has no"));
	const auto reads = pack->reads;
	stage.draw(5);
	ENGINE_CHECK(stage.renderer.take_issues().empty());
	ENGINE_CHECK_EQ(pack->reads, reads);
	for (auto& object : stage.frame.objects) object.surface.texture = {};
	ENGINE_CHECK(same(compare(drawn, stage.picture())));

	// Blocks that say nothing sensible are some picture to the card, never a fault: all of these bytes were made up.
	auto noise = flat(61, 35, 0);
	for (std::size_t i = 0; i < noise.blocks.size(); ++i) noise.blocks[i] = std::uint8_t(i * 73 + i / 7 * 31);
	pack->files["Textures/noise.btex"] = assets::write_block_texture(noise);
	show(12, 3, "Textures/noise.btex");
	ENGINE_CHECK(compare(drawn, stage.picture()).pixels > 500);
	ENGINE_CHECK(stage.renderer.take_issues().empty());

	// A phone's texture on a card without ASTC. Which formats there are depends on the card, so it is asked.
	const bool astc = stage.renderer.texture_formats().astc;
	printf("This card %s ASTC\n", astc ? "reads" : "does not read");
	auto phones = flat(16, 16, 0);
	phones.format = BlockFormat::Astc6x6;
	phones.blocks.assign(16 * (9 + 4 + 1 + 1 + 1), 0);
	pack->files["Textures/phones.btex"] = assets::write_block_texture(phones);
	show(13, 5, "Textures/phones.btex");
	stage.draw(2);
	const auto refused = stage.renderer.take_issues();
	ENGINE_CHECK_EQ(refused.size(), std::size_t(astc ? 0 : 1));
	if (!astc) ENGINE_CHECK(told(refused, "Textures/phones.btex is compressed as astc6x6, which this graphics chip cannot read, and is shown white"));
}

ENGINE_TEST(a_normal_map_alone_used_as_another_picture_is_white_and_told_of_once)
{
	Stage stage;
	const auto pack = std::make_shared<Pack>();
	auto dents = flat(16, 16, 0x8410);
	dents.format = BlockFormat::Bc5; // Two blocks of one number each, where BC1 has 8 bytes.
	dents.use = TextureUse::Normal;
	dents.blocks.resize(2 * dents.blocks.size(), 0);
	pack->files["Textures/dents.btex"] = assets::write_block_texture(dents);
	const auto only_normal = packed(pack, {{TextureUse::Normal, "Textures/dents.btex"}});

	stage.frame.objects.push_back(at(10, builtin_cube, -2, 1, 2, 2)); // As an object's own texture, a colour.
	stage.frame.objects.push_back(at(11, builtin_cube, 2, 1, 2, 2));  // As a mask.
	MaterialDesc desc;
	stage.frame.objects.back().material = stage.registry.material(stage.asset(), desc);
	stage.frame.objects.push_back(at(12, stage.registry.mesh(stage.asset(), 1, model(plain(1, 1, 0xFFFF))), -1, 0.5, 5, 2)); // In a model.
	const auto white = stage.picture();
	stage.frame.objects[1].surface.texture = stage.registry.texture(stage.asset(), 1, only_normal);
	desc.metallic_roughness_map = stage.registry.texture(stage.asset(), 1, only_normal);
	stage.frame.objects[2].material = stage.registry.material(stage.asset(), desc);
	stage.frame.objects[3].mesh = stage.registry.mesh(stage.asset(), 1, model(only_normal));
	const auto drawn = stage.picture();
	ENGINE_CHECK(same(compare(white, drawn)));
	const auto issues = stage.renderer.take_issues();
	ENGINE_CHECK_EQ(issues.size(), std::size_t{3}); // One for each that asked.
	ENGINE_CHECK(told(issues, "Textures/dents.btex was packed as a normal map only and is shown white"));
	stage.draw(5);
	ENGINE_CHECK(stage.renderer.take_issues().empty());
	ENGINE_CHECK_EQ(pack->reads, 0);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, std::size_t{0});

	// As the normal map it is, it is drawn beside them.
	desc.metallic_roughness_map = {};
	desc.normal_map = stage.registry.texture(stage.asset(), 1, only_normal);
	stage.frame.objects[2].material = stage.registry.material(stage.asset(), desc);
	stage.draw(2);
	ENGINE_CHECK_EQ(pack->reads, 1);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, dents.blocks.size());
	ENGINE_CHECK(stage.renderer.take_issues().empty());
}

// Milestone 14, slice 6c: a frame put on the GPU in steps, with a loading screen drawn between them, is there when it is drawn.
ENGINE_TEST(a_frame_prepared_in_steps_uploads_nothing_when_it_is_drawn)
{
	const auto fill = [](Stage& stage) {
		for (int i = 0; i < 24; ++i) {
			const auto mesh = stage.registry.mesh(stage.asset(), 1, model(plain(64, 64, std::uint16_t(0x1234 * (i + 1)))));
			stage.frame.objects.push_back(at(EntityId(10 + i), mesh, i % 8 * 1.5 - 6, 0.5, i / 8 * 2.0 - 2));
		}
		for (int i = 0; i < 6; ++i) { // A picture and a material of its own, not in the model.
			auto cube = at(EntityId(50 + i), builtin_cube, i * 2.0 - 5, 0.5, 5);
			const auto picture = stage.registry.texture(stage.asset(), 1, plain(64, 64, std::uint16_t(0x2345 * (i + 1))));
			if (i % 2) cube.surface.texture = picture;
			else {
				MaterialDesc desc;
				desc.base_color_map = picture;
				cube.material = stage.registry.material(stage.asset(), desc);
			}
			stage.frame.objects.push_back(cube);
		}
	};
	const auto screen = [](Stage& stage) {
		ImGui::GetIO().DisplaySize = {float(width), float(height)};
		ImGui::NewFrame();
		ImGui::GetForegroundDrawList()->AddRectFilled({0, 0}, ImGui::GetIO().DisplaySize, IM_COL32(200, 30, 90, 255));
		ImGui::Render();
		return stage.renderer.render_ui(ImGui::GetDrawData(), width, height);
	};
	Pixels at_once;
	{
		Stage stage;
		fill(stage);
		at_once = stage.picture();
	}
	Stage stage;
	fill(stage);
	int steps = 0, shown = 0;
	double reached = 0;
	for (; reached < 1 && steps < 5000; ++steps) {
		const double now = stage.renderer.prepare(stage.frame, stage.registry, std::chrono::nanoseconds(1));
		ENGINE_CHECK(now >= reached && now <= 1);
		reached = now;
		shown += screen(stage);
		if (reached < 1) Sleep(1);
	}
	ENGINE_CHECK(reached == 1);
	ENGINE_CHECK(steps > 8); // The sky, and then three pictures or meshes at a time.
	ENGINE_CHECK(shown > 0);
	const auto before = stage.renderer.stats();
	ENGINE_CHECK(before.texture_bytes >= 30u * 64 * 64 * 4);
	const auto drawn = stage.picture();
	const auto after = stage.renderer.stats();
	ENGINE_CHECK_EQ(before.texture_bytes, after.texture_bytes);
	ENGINE_CHECK_EQ(before.mesh_bytes, after.mesh_bytes);
	const auto found = compare(at_once, drawn);
	if (!same(found)) engine::test::report_failure(__FILE__, __LINE__, text(found));
	// Again, all of it there: one call.
	ENGINE_CHECK(stage.renderer.prepare(stage.frame, stage.registry, std::chrono::seconds(1)) == 1);
	// The UI alone, without the scene that was drawn before it showing anywhere.
	ENGINE_CHECK(screen(stage));
	Pixels alone;
	for (int tries = 0; alone.empty() && tries < 100; ++tries) alone = stage.renderer.readback_ui(width, height);
	ENGINE_REQUIRE(alone.size() == std::size_t(width) * height * 4);
	const auto middle = (std::size_t(height / 2) * width + width / 2) * 4;
	ENGINE_CHECK(std::abs(int(alone[middle]) - 200) < 4 && std::abs(int(alone[middle + 1]) - 30) < 4 && std::abs(int(alone[middle + 2]) - 90) < 4);
	ENGINE_CHECK(stage.renderer.take_issues().empty());
}

#ifdef GAMEENGINE_TEST_HAS_PLAY_HUD
// The loading screen as each host draws it. With GAMEENGINE_TEST_LOADING_PICTURES naming a folder its pictures are kept, at a
// PC's size and at the phone's.
ENGINE_TEST(the_loading_screen_is_drawn_at_a_pcs_size_and_a_phones)
{
	std::string folder(1024, '\0');
	const auto length = GetEnvironmentVariableA("GAMEENGINE_TEST_LOADING_PICTURES", folder.data(), DWORD(folder.size()));
	folder.resize(length < folder.size() ? length : 0);
	Stage stage;
	ImGui::GetIO().Fonts->AddFontDefaultVector(); // As the hosts have it.
	struct Size {
		unsigned wide, high;
		float unit;
	};
	for (const auto& [wide, high, unit] : {Size{1920, 1080, 1.2f}, Size{1640, 720, 2.0f}}) {
		std::size_t before = 0;
		for (const double fraction : {0.0, 0.4, 1.0}) {
			Pixels pixels;
			for (int tries = 0; pixels.empty() && tries < 100; ++tries) {
				ImGui::GetIO().DisplaySize = {float(wide), float(high)};
				ImGui::NewFrame();
				player::hud_loading(ImGui::GetForegroundDrawList(), {0, 0}, ImGui::GetIO().DisplaySize, unit, "Full Room", fraction);
				ImGui::Render();
				if (stage.renderer.render_ui(ImGui::GetDrawData(), wide, high)) pixels = stage.renderer.readback_ui(wide, high);
			}
			ENGINE_REQUIRE(pixels.size() == std::size_t(wide) * high * 4);
			std::size_t bar = 0, letters = 0;
			for (std::size_t p = 0; p < pixels.size(); p += 4) {
				bar += pixels[p] > 240 && pixels[p + 1] > 190 && pixels[p + 1] < 220 && pixels[p + 2] < 110;
				letters += pixels[p] > 200 && pixels[p + 1] > 200 && pixels[p + 2] > 200;
			}
			ENGINE_CHECK(bar > before && letters > 200);
			before = bar;
			ENGINE_CHECK(pixels[0] < 40 && pixels[1] < 40 && pixels[2] < 40);
			if (!folder.empty()) {
				std::ofstream out(std::filesystem::path(folder) / ("loading_" + std::to_string(wide) + "x" + std::to_string(high) + "_" + std::to_string(int(fraction * 100)) + ".ppm"), std::ios::binary);
				out << "P6\n" << wide << ' ' << high << "\n255\n";
				for (std::size_t p = 0; p < pixels.size(); p += 4) out.write(reinterpret_cast<const char*>(pixels.data() + p), 3);
			}
		}
	}
}

ENGINE_TEST(why_a_game_cannot_start_is_on_the_screen)
{
	// What both Android hosts draw when there is no game: the message over an empty scene, first thing on a new renderer.
	Stage stage;
	stage.make_renderer_again();
	const ResourceRegistry nothing;
	const auto screen = [&](const char* problem) {
		stage.renderer.resize_viewport(16, 16);
		for (int drawn = 0, tries = 0; drawn < 3 && tries < 500; ++tries) {
			ImGui::GetIO().DisplaySize = {float(width), float(height)};
			ImGui::NewFrame();
			player::hud_problem(ImGui::GetForegroundDrawList(), {0, 0}, ImGui::GetIO().DisplaySize, 0.9f, problem);
			ImGui::Render();
			if (stage.renderer.render({}, nothing, ImGui::GetDrawData(), width, height)) ++drawn;
			else Sleep(2);
		}
		Pixels pixels;
		for (int tries = 0; pixels.empty() && tries < 100; ++tries) pixels = stage.renderer.readback_with_ui(width, height);
		return pixels;
	};
	const auto title = screen("");
	const auto whole = screen("This game was packaged for PCs: its textures are compressed as BC, which this graphics chip cannot draw. "
		"Package it again with --textures astc for a phone, or with --textures none.");
	keep("problem", whole);
	ENGINE_REQUIRE(title.size() == std::size_t(width) * height * 4 && whole.size() == title.size());
	// Lit pixels in a band of lines, and how close they come to the sides.
	const auto lit = [&](const Pixels& of, unsigned from, unsigned to) {
		std::size_t count = 0;
		for (unsigned y = from; y < to; ++y)
			for (unsigned x = 0; x < width; ++x)
				if (of[(std::size_t(y) * width + x) * 4] > 120) {
					++count;
					ENGINE_CHECK(x >= width / 20 && x < width - width / 20);
				}
		return count;
	};
	const unsigned title_ends = height / 2 - 20;
	ENGINE_CHECK(lit(title, 0, title_ends) > 200);
	ENGINE_CHECK_EQ(lit(title, title_ends, height), std::size_t{0});
	ENGINE_CHECK(lit(whole, title_ends, height / 2) > 200); // Its first line, and more below it: not one line made small.
	ENGINE_CHECK(lit(whole, height / 2, height) > 200);
	ENGINE_CHECK(whole[0] < 40 && whole[1] < 40 && whole[2] < 40);
	ENGINE_CHECK(stage.renderer.take_issues().empty());
}
#endif

#ifdef GAMEENGINE_TEST_HAS_TEXTURE_ENCODERS

namespace {

TextureData painted(std::uint32_t wide, std::uint32_t high, const auto& texel)
{
	TextureData out;
	out.width = wide;
	out.height = high;
	for (std::uint32_t y = 0; y < high; ++y)
		for (std::uint32_t x = 0; x < wide; ++x)
			for (const double v : std::array<double, 4>(texel(double(x), double(y)))) out.pixels.push_back(std::uint8_t(std::lround(std::clamp(v, 0.0, 1.0) * 255)));
	return out;
}
TextureData grain(std::uint32_t wide, std::uint32_t high)
{
	return painted(wide, high, [](double x, double y) {
		const double g = 0.7 + 0.2 * std::sin(y * 0.31 + 0.8 * std::sin(x * 0.05)) + 0.1 * std::sin(x * 0.4 + y * 0.9);
		return std::array{0.8 * g, 0.55 * g, 0.33 * g, 1.0};
	});
}
std::array<double, 2> bump(double x, double y) { return {0.55 * std::sin(x * 0.21 + 0.6 * std::sin(y * 0.13)), 0.5 * std::cos(y * 0.17 + x * 0.05)}; }
TextureData bumps(std::uint32_t wide, std::uint32_t high)
{
	return painted(wide, high, [](double x, double y) {
		const auto [nx, ny] = bump(x, y);
		return std::array{nx * 0.5 + 0.5, ny * 0.5 + 0.5, std::sqrt(1 - nx * nx - ny * ny) * 0.5 + 0.5, 1.0};
	});
}
std::vector<std::uint8_t> encoded(const TextureData& picture, TextureUse use)
{
	const auto made = package::encode_texture(picture, use, package::TextureTarget::Bc, assets::TextureCompress::Auto, 0);
	ENGINE_REQUIRE(static_cast<bool>(made));
	return assets::write_block_texture(made.value());
}
double mean(const Pixels& a, const Pixels& b)
{
	double sum = 0;
	for (std::size_t p = 0; p < a.size(); ++p)
		if (p % 4 != 3) sum += std::abs(int(a[p]) - int(b[p]));
	return sum / double(a.size() / 4 * 3);
}
// A wall that fills the picture, a little from the side, with the sun low on it.
void face_a_wall(Stage& stage, const MaterialDesc& desc)
{
	stage.frame.objects.resize(1);
	auto wall = at(10, builtin_cube, 0, 0, 0, 1);
	wall.world = to_world(glm::scale(glm::dmat4(1), glm::dvec3(8, 8, 0.2)));
	wall.material = stage.registry.material(stage.asset(), desc);
	stage.frame.objects.push_back(wall);
	stage.frame.camera = looking({1.5, 1.2, 3}, {0.2, 0.8, 0});
	stage.frame.lights[0].direction = {-0.75, -0.35, -0.56};
}

} // namespace

ENGINE_TEST(compressed_pictures_look_like_the_originals_in_every_slot)
{
	Stage stage;
	const auto pack = std::make_shared<Pack>();
	const auto uncompressed = [&](const TextureData& picture) { return stage.registry.texture(stage.asset(), 1, std::make_shared<const TextureData>(picture)); };
	const auto compressed = [&](std::initializer_list<std::pair<TextureUse, std::vector<std::uint8_t>>> uses) {
		auto data = std::make_shared<TextureData>();
		for (const auto& [use, bytes] : uses) {
			const auto file = "Textures/" + std::to_string(pack->files.size()) + ".btex";
			pack->files[file] = bytes;
			data->packed[std::size_t(use)] = std::make_shared<const assets::PackedTexture>(pack, file);
		}
		return stage.registry.texture(stage.asset(), 1, data);
	};
	// `original` beside `packed`, and beside a wall without: `most` is how far the first two may be apart on average, of 255. One
	// wall drawn twice is 0.46 from itself, as the renderer dithers each frame its own way.
	const auto compare_walls = [&](const std::string& name, MaterialDesc original, MaterialDesc packed_too, MaterialDesc without, double most) {
		face_a_wall(stage, original);
		const auto a = stage.picture();
		face_a_wall(stage, packed_too);
		const auto b = stage.picture();
		face_a_wall(stage, without);
		const auto c = stage.picture();
		keep("wall_" + name + "_original", a);
		keep("wall_" + name + "_compressed", b);
		const double off = mean(a, b), seen = mean(a, c);
		const auto said = name + ": " + std::to_string(off) + " of 255 from the original on average, which is " + std::to_string(seen) + " from a wall without it";
		printf("%s\n", said.c_str());
		if (off > most || seen < 5 * off) engine::test::report_failure(__FILE__, __LINE__, said);
	};

	const MaterialDesc bare;
	const auto wood = grain(250, 130); // No multiple of a block.
	const auto dents = bumps(250, 130);
	MaterialDesc a, b;
	a.base_color_map = uncompressed(wood);
	b.base_color_map = compressed({{TextureUse::Color, encoded(wood, TextureUse::Color)}});
	compare_walls("colour", a, b, bare, 2);

	// A normal map alone on a plain wall, so that nothing hides a wrong one: BC5, and as a phone's ASTC has it.
	a = b = {};
	a.normal_map = uncompressed(dents);
	b.normal_map = compressed({{TextureUse::Normal, encoded(dents, TextureUse::Normal)}});
	compare_walls("normal", a, b, bare, 1.2);
	const auto as_astc = painted(250, 130, [](double x, double y) {
		const auto [nx, ny] = bump(x, y);
		return std::array{nx * 0.5 + 0.5, nx * 0.5 + 0.5, nx * 0.5 + 0.5, ny * 0.5 + 0.5};
	});
	auto held = package::encode_texture(as_astc, TextureUse::Color, package::TextureTarget::Bc, assets::TextureCompress::Auto, 0);
	ENGINE_REQUIRE(static_cast<bool>(held) && held.value().format == BlockFormat::Bc3);
	held.value().use = TextureUse::Normal;
	b.normal_map = compressed({{TextureUse::Normal, assets::write_block_texture(held.value())}});
	compare_walls("normal_as_a_phone_has_it", a, b, bare, 1.2);
	a.normal_scale = b.normal_scale = 0.4;
	compare_walls("normal_scaled", a, b, bare, 1.2);

	// The numbers of a mask: rough and smooth, metal and not, dark in the corners.
	const auto worn = painted(250, 130, [](double x, double y) {
		return std::array{0.6 + 0.4 * std::sin(x * 0.05), 0.5 + 0.4 * std::sin(x * 0.07 + y * 0.04), std::sin(x * 0.03 + y * 0.06) > 0 ? 1.0 : 0.0, 1.0};
	});
	a = b = {};
	a.roughness = b.roughness = a.metallic = b.metallic = 1;
	a.metallic_roughness_map = a.occlusion_map = uncompressed(worn);
	b.metallic_roughness_map = b.occlusion_map = compressed({{TextureUse::Mask, encoded(worn, TextureUse::Mask)}});
	compare_walls("mask", a, b, bare, 1.2);

	// Alpha: leaves cut out of the wall, and glass.
	const auto leaves = painted(250, 130, [](double x, double y) {
		return std::array{0.2, 0.6, 0.15, 0.5 + 0.8 * std::sin(x * 0.11) * std::cos(y * 0.09)};
	});
	for (const auto mode : {AlphaMode::Mask, AlphaMode::Blend}) {
		a = b = {};
		a.alpha_mode = b.alpha_mode = mode;
		a.base_color_map = uncompressed(leaves);
		b.base_color_map = compressed({{TextureUse::Color, encoded(leaves, TextureUse::Color)}});
		compare_walls(mode == AlphaMode::Mask ? "cut_out" : "glass", a, b, bare, 2);
	}

	// One image as the colour and as the normal of a wall is two textures, each read its own way.
	a = b = {};
	a.base_color_map = a.normal_map = uncompressed(dents);
	b.base_color_map = b.normal_map = compressed({{TextureUse::Color, encoded(dents, TextureUse::Color)}, {TextureUse::Normal, encoded(dents, TextureUse::Normal)}});
	compare_walls("colour_and_normal", a, b, bare, 2);

	// A normal map that packing did not foresee is taken from the image itself, whose third number is there.
	const auto png = remote::encode_png(dents.pixels, dents.width, dents.height);
	ENGINE_REQUIRE(static_cast<bool>(png));
	pack->files["Textures/own.png"] = png.value();
	a = b = {};
	a.normal_map = uncompressed(dents);
	b.normal_map = stage.registry.texture(stage.asset(), 1, packed(pack, {{TextureUse::Page, "Textures/own.png"}}));
	compare_walls("the_picture_itself", a, b, bare, 0.6);
	ENGINE_CHECK(stage.renderer.take_issues().empty());

	// The page on the screen is the picture itself too.
	const auto page = stage.renderer.ui_picture(b.normal_map, stage.registry);
	ENGINE_CHECK(page.texture != 0 && page.width == 250 && page.height == 130);
	(void)stage.renderer.ui_picture({}, stage.registry);
	stage.draw(2);
}

#endif
