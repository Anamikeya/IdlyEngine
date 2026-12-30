// Compressing a game's textures as it is packed (Milestone 14, slice 6a; package/texture_cook.h): the mips, every block size
// decoded again, pictures taken out of models, the cache, and whole projects cooked.
#include "engine/test/test.h"
#include "block_decode.h"
#include "../../Engine/Package/src/texture_codec.h"

#include <engine/assets/asset_database.h>
#include <engine/assets/content_pack.h>
#include <engine/assets/importers.h>
#include <engine/assets/packed_texture.h>
#include <engine/package/cook.h>
#include <engine/package/texture_cook.h>
#include <engine/remote/png.h>
#include <engine/scene/Scene.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::package;
using assets::BlockFormat;
using assets::TextureCompress;
using assets::TextureData;
using assets::TextureUse;
namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<std::uint8_t>;

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

fs::path fresh_folder(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-textures-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}

void write_file(const fs::path& file, const Bytes& bytes)
{
	fs::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}
void write_file(const fs::path& file, const std::string& text) { write_file(file, Bytes(text.begin(), text.end())); }

Bytes read_file(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Planks with grain: smooth across, busy along, never the same twice. `seed` makes others.
TextureData wood(std::uint32_t width, std::uint32_t height, unsigned seed = 0)
{
	TextureData out;
	out.width = width;
	out.height = height;
	for (std::uint32_t y = 0; y < height; ++y) {
		for (std::uint32_t x = 0; x < width; ++x) {
			const double u = x * 0.05 + seed, v = y * 0.31 + seed * 2.7;
			const double grain = 0.5 + 0.25 * std::sin(v + 0.8 * std::sin(u)) + 0.15 * std::sin(3.1 * v + 1.7 * std::sin(0.4 * u)) + 0.05 * std::sin(x * 0.9 + y * 1.3);
			for (const double c : {200.0, 140.0, 84.0}) {
				out.pixels.push_back(std::uint8_t(std::clamp(c * (0.55 + 0.6 * grain), 0.0, 255.0)));
			}
			out.pixels.push_back(255);
		}
	}
	return out;
}

// Bumps, as a normal map has them.
TextureData bumps(std::uint32_t width, std::uint32_t height)
{
	auto out = wood(width, height);
	for (std::uint32_t y = 0; y < height; ++y) {
		for (std::uint32_t x = 0; x < width; ++x) {
			const double nx = 0.45 * std::sin(x * 0.21 + 0.6 * std::sin(y * 0.13)), ny = 0.4 * std::cos(y * 0.17 + x * 0.05), nz = std::sqrt(1 - nx * nx - ny * ny);
			auto* p = &out.pixels[(std::size_t{y} * width + x) * 4];
			p[0] = std::uint8_t(std::lround((nx * 0.5 + 0.5) * 255));
			p[1] = std::uint8_t(std::lround((ny * 0.5 + 0.5) * 255));
			p[2] = std::uint8_t(std::lround((nz * 0.5 + 0.5) * 255));
		}
	}
	return out;
}

TextureData picture(std::uint32_t width, std::uint32_t height, Bytes pixels)
{
	TextureData out;
	out.width = width;
	out.height = height;
	out.pixels = std::move(pixels);
	return out;
}

Bytes png(const TextureData& t)
{
	auto made = remote::encode_png(t.pixels, t.width, t.height);
	ENGINE_REQUIRE(static_cast<bool>(made));
	return made.value();
}

// ---- Models ----

void append(Bytes& out, std::uint32_t value)
{
	for (int shift = 0; shift < 32; shift += 8) {
		out.push_back(std::uint8_t(value >> shift));
	}
}

Bytes glb_of(std::string json, Bytes bin)
{
	while (json.size() % 4) {
		json += ' ';
	}
	while (bin.size() % 4) {
		bin.push_back(0);
	}
	Bytes out{'g', 'l', 'T', 'F', 2, 0, 0, 0};
	append(out, std::uint32_t(28 + json.size() + bin.size()));
	append(out, std::uint32_t(json.size()));
	append(out, 0x4E4F534A);
	out.insert(out.end(), json.begin(), json.end());
	append(out, std::uint32_t(bin.size()));
	append(out, 0x004E4942);
	out.insert(out.end(), bin.begin(), bin.end());
	return out;
}

// A triangle whose corner is at `x`, its pictures lying before, between and after its numbers in the buffer. `material` and
// `textures` are glTF's text; picture i is image i, in PNG.
Bytes model(float x, const std::vector<Bytes>& pictures, const std::string& material, const std::string& textures, const std::string& more = {})
{
	Bytes bin;
	std::string views, images;
	const auto view = [&](const Bytes& bytes) {
		while (bin.size() % 4) {
			bin.push_back(0xEE);
		}
		views += (views.empty() ? "" : ",") + std::string("{\"buffer\":0,\"byteOffset\":") + std::to_string(bin.size()) + ",\"byteLength\":" + std::to_string(bytes.size()) + "}";
		bin.insert(bin.end(), bytes.begin(), bytes.end());
	};
	const auto floats = [](std::initializer_list<float> values) {
		Bytes out;
		for (const float v : values) {
			append(out, std::bit_cast<std::uint32_t>(v));
		}
		return out;
	};
	const auto picture_view = [&](std::size_t i) {
		images += (images.empty() ? "" : ",") + std::string("{\"name\":\"picture ") + std::to_string(i) + "\",\"mimeType\":\"image/png\",\"bufferView\":" + std::to_string(i ? i + 2 : 0) + "}";
		view(pictures[i]);
	};
	// Views: 0 the first picture (or nothing), 1 positions, 2 texture coordinates, 3... the other pictures.
	if (pictures.empty()) {
		view({0});
	} else {
		picture_view(0);
	}
	view(floats({x, 0, 0, 1, 0, 0, 0, 1.25f, 0}));
	view(floats({0, 0, 1, 0, 0, 1}));
	for (std::size_t i = 1; i < pictures.size(); ++i) {
		picture_view(i);
	}
	const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"translation":[0.1,1e-7,3]}],)"
		R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":0}]}],"materials":[{)" +
		material + "}],\"textures\":[" + textures + "],\"images\":[" + images + "],\"accessors\":[{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[" +
		(x < 0 ? std::to_string(x) : std::string("0")) + R"(,0,0],"max":[1,1.25,0]},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"}],"bufferViews":[)" + views +
		"]," + more + "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}]}";
	return glb_of(json, bin);
}
const std::string wooden = R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0}})";

[[maybe_unused]] std::vector<std::string> names_of(const std::vector<assets::PackEntry>& entries, const std::string& start)
{
	std::vector<std::string> out;
	for (const auto& e : entries) {
		if (e.path.starts_with(start)) {
			out.push_back(e.path);
		}
	}
	return out;
}

[[maybe_unused]] TextureJob job_of(const TextureData& t, TextureUse use = TextureUse::Color, TextureTarget target = TextureTarget::Bc)
{
	TextureJob job;
	job.bytes = png(t);
	job.size = job.bytes.size();
	job.hash = assets::sha256(job.bytes);
	job.use = use;
	job.target = target;
	job.key = texture_key(job.hash, use, target, job.compress, 0);
	job.file = "Textures/" + job.key + ".btex";
	job.named = "a test's picture";
	return job;
}
Bytes content(const assets::PackFile& f)
{
	if (const auto* bytes = std::get_if<Bytes>(&f.content)) {
		return *bytes;
	}
	return read_file(std::get<fs::path>(f.content));
}

// A project with one scene: an entity for each mesh and each material named, by path.
struct Project {
	fs::path folder;
	runtime::ProjectSettings settings;
	std::vector<std::string> meshes, materials;

	explicit Project(const std::string& name) : folder(fresh_folder(name))
	{
		fs::create_directories(folder / "Assets");
		settings.name = "Textures";
		settings.start_scene = "room.scene";
		settings.compress_textures = true;
	}
	~Project()
	{
		std::error_code ignored;
		fs::remove_all(folder, ignored);
	}
	void asset(const std::string& path, const Bytes& bytes, const std::string& meta = {}) const
	{
		write_file(folder / "Assets" / path, bytes);
		if (!meta.empty()) {
			write_file(folder / "Assets" / (path + ".meta"), "version = 1\n" + meta);
		}
	}
	void write_scene_file() const
	{
		auto db = assets::AssetDatabase::open(folder / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		const auto ref = [&](const std::string& path) {
			const auto meta = db.value().find(std::string_view(path));
			ENGINE_REQUIRE(meta.has_value());
			return AssetRef{meta->id.value, meta->path};
		};
		SceneSnapshot scene;
		const auto add = [&](const std::string& name) -> MeshComponent& {
			EntityRecord e;
			e.id = scene.next_id++;
			e.name = name;
			e.components.mesh = MeshComponent{};
			scene.entities.push_back(e);
			return *scene.entities.back().components.mesh;
		};
		for (const auto& m : meshes) {
			add(m).mesh_asset = ref(m);
		}
		for (const auto& m : materials) {
			add(m).material = ref(m);
		}
		std::ofstream out(folder / "room.scene", std::ios::binary | std::ios::trunc);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene)));
	}
	CookPlan plan(TextureTarget target) const { return plan_cook(folder, settings, {target}); }
	std::vector<assets::PackEntry> pack(const CookPlan& p, const std::string& name, TextureReport* report = nullptr) const
	{
		for (const auto& problem : p.problems) {
			std::fprintf(stderr, "%s\n", problem.text().c_str());
		}
		auto written = write_cooked_pack(p, folder / name, {}, report);
		if (!written) {
			std::fprintf(stderr, "%s\n", written.error().message.c_str());
		}
		ENGINE_REQUIRE(static_cast<bool>(written));
		return written.value();
	}
};

} // namespace

// ---- Mips and formats --------------------------------------------------------------------------------------------------

ENGINE_TEST(texture_mips_are_averaged_as_light_as_arrows_and_as_numbers)
{
	// Half black and half white is as bright as sRGB 188, not 128.
	const auto checks = picture(2, 1, {0, 0, 0, 255, 255, 255, 255, 0});
	const auto light = texture_levels(checks, TextureUse::Color, 0);
	ENGINE_REQUIRE(light.size() == 2);
	ENGINE_CHECK((light[1].pixels == Bytes{188, 188, 188, 128}));
	const auto numbers = texture_levels(checks, TextureUse::Mask, 0);
	ENGINE_CHECK((numbers[1].pixels == Bytes{128, 128, 128, 128}));
	// Two arrows leaning left and right give one that stands up, and is one long.
	const auto leaning = picture(2, 1, {218, 128, 218, 255, 37, 128, 218, 255});
	const auto up = texture_levels(leaning, TextureUse::Normal, 0);
	ENGINE_CHECK((up[1].pixels == Bytes{128, 128, 255, 255}));
	// An odd side: each of the two covers one texel and half of the middle one.
	const auto odd = texture_levels(picture(5, 1, {30, 0, 0, 255, 30, 0, 0, 255, 90, 0, 0, 255, 150, 0, 0, 255, 150, 0, 0, 255}), TextureUse::Mask, 0);
	ENGINE_REQUIRE(odd.size() == 3);
	ENGINE_CHECK_EQ(int(odd[1].pixels[0]), 42);
	ENGINE_CHECK_EQ(int(odd[1].pixels[4]), 138);
	// Every grey byte comes back from light as itself.
	for (int v = 0; v < 256; ++v) {
		const auto b = std::uint8_t(v);
		const auto same = texture_levels(picture(2, 1, {b, b, b, 255, b, b, b, 255}), TextureUse::Color, 0);
		ENGINE_CHECK_EQ(int(same[1].pixels[0]), v);
	}
	// Made smaller to a longest side, its shape kept, never below one texel, and never made larger.
	const auto fitted = texture_levels(wood(300, 100), TextureUse::Color, 64);
	ENGINE_CHECK_EQ(fitted.front().width, 64u);
	ENGINE_CHECK_EQ(fitted.front().height, 21u);
	const auto thin = texture_levels(wood(64, 1), TextureUse::Color, 4);
	ENGINE_CHECK_EQ(thin.front().height, 1u);
	const auto kept = texture_levels(wood(20, 10), TextureUse::Color, 64);
	ENGINE_CHECK_EQ(kept.front().width, 20u);
}

#ifdef GAMEENGINE_TEST_HAS_TEXTURE_ENCODERS

ENGINE_TEST(textures_of_every_size_are_compressed_whole)
{
	const auto check = [](std::uint32_t width, std::uint32_t height, TextureUse use, TextureTarget target, TextureCompress compress) {
		const auto from = use == TextureUse::Normal ? bumps(width, height) : wood(width, height);
		const auto made = encode_texture(from, use, target, compress, 0);
		ENGINE_REQUIRE(static_cast<bool>(made));
		const auto levels = made.value().levels();
		ENGINE_CHECK_EQ(levels.size(), std::size_t{assets::full_level_count(width, height)});
		ENGINE_CHECK_EQ(levels.back().width, 1u);
		ENGINE_CHECK_EQ(levels.back().height, 1u);
		const auto back = assets::parse_block_texture(assets::write_block_texture(made.value()));
		ENGINE_REQUIRE(static_cast<bool>(back));
		ENGINE_CHECK(back.value() == made.value());
		const auto originals = texture_levels(from, use, 0);
		for (std::size_t i = 0; i < levels.size(); ++i) {
			const auto d = block_decode::compare(originals[i], block_decode::decode(made.value(), i), use);
			if (d.error > 16) {
				std::fprintf(stderr, "%ux%u level %zu as %s: %.2f\n", width, height, i, assets::to_string(made.value().format), d.error);
			}
			ENGINE_CHECK(d.error <= 16);
		}
	};
	// One block more or less of each side, and sides that no block divides.
	for (std::uint32_t side = 1; side <= 13; ++side) {
		for (const std::uint32_t other : {1u, side, 14 - side}) {
			check(side, other, TextureUse::Color, TextureTarget::Bc, TextureCompress::Auto);
			check(side, other, TextureUse::Normal, TextureTarget::Bc, TextureCompress::Auto);
			check(side, other, TextureUse::Color, TextureTarget::Astc, TextureCompress::Auto);
		}
		check(side, 14 - side, TextureUse::Mask, TextureTarget::Astc, TextureCompress::Auto);
		check(side, 14 - side, TextureUse::Normal, TextureTarget::Astc, TextureCompress::Auto);
		check(side, 14 - side, TextureUse::Color, TextureTarget::Astc, TextureCompress::High);
		check(side, 14 - side, TextureUse::Color, TextureTarget::Astc, TextureCompress::Small);
	}
	ENGINE_CHECK(!encode_texture(TextureData{}, TextureUse::Color, TextureTarget::Bc, TextureCompress::Auto, 0));
	ENGINE_CHECK(!encode_texture(wood(4, 4), TextureUse::Color, TextureTarget::None, TextureCompress::Auto, 0));
}

ENGINE_TEST(each_block_size_decoded_again_is_near_its_original)
{
	struct Case {
		TextureUse use;
		TextureTarget target;
		TextureCompress compress;
		BlockFormat format;
		double most; // The mean error, in steps of 255.
	};
	const auto run = [](const std::vector<Case>& cases, const TextureData& from) {
		double before = 0;
		for (const auto& c : cases) {
			const auto made = encode_texture(from, c.use, c.target, c.compress, 0);
			ENGINE_REQUIRE(static_cast<bool>(made));
			ENGINE_CHECK(made.value().format == c.format);
			const auto d = block_decode::compare(from, block_decode::decode(made.value()), c.use);
			std::printf("%-6s %-7s mean error %.3f of 255, %.2f dB, %.3f degrees\n", assets::to_string(c.use), assets::to_string(c.format), d.error, d.psnr, d.degrees);
			ENGINE_CHECK(d.error < c.most);
			if (assets::is_astc(c.format)) {
				ENGINE_CHECK(d.error > before); // The cases go from small blocks to large ones.
				before = d.error;
			}
		}
	};
	const auto astc = TextureTarget::Astc, bc = TextureTarget::Bc;
	const auto High = TextureCompress::High, Auto = TextureCompress::Auto, Small = TextureCompress::Small;
	run({{TextureUse::Color, astc, High, BlockFormat::Astc4x4, 3}, {TextureUse::Color, astc, Auto, BlockFormat::Astc6x6, 5},
			{TextureUse::Color, astc, Small, BlockFormat::Astc8x8, 8}, {TextureUse::Color, bc, Auto, BlockFormat::Bc1, 5}, {TextureUse::Color, bc, High, BlockFormat::Bc1, 5}},
		wood(256, 256));
	run({{TextureUse::Normal, astc, High, BlockFormat::Astc4x4, 2}, {TextureUse::Normal, astc, Auto, BlockFormat::Astc5x5, 3}, {TextureUse::Normal, astc, Small, BlockFormat::Astc8x8, 5},
			{TextureUse::Normal, bc, Auto, BlockFormat::Bc5, 2}},
		bumps(256, 256));
	run({{TextureUse::Mask, astc, High, BlockFormat::Astc4x4, 3}, {TextureUse::Mask, astc, Auto, BlockFormat::Astc6x6, 5}, {TextureUse::Mask, astc, Small, BlockFormat::Astc8x8, 8},
			{TextureUse::Mask, bc, Auto, BlockFormat::Bc1, 5}},
		wood(256, 256, 3));
}

ENGINE_TEST(a_colour_keeps_its_alpha_and_a_mask_has_none)
{
	auto leaf = wood(64, 64);
	for (std::size_t i = 0; i < leaf.pixels.size(); i += 4) {
		leaf.pixels[i + 3] = std::uint8_t((i / 4) % 64 * 4);
	}
	for (const auto target : {TextureTarget::Astc, TextureTarget::Bc}) {
		const auto made = encode_texture(leaf, TextureUse::Color, target, TextureCompress::Auto, 0);
		ENGINE_REQUIRE(static_cast<bool>(made));
		ENGINE_CHECK(target == TextureTarget::Astc || made.value().format == BlockFormat::Bc3);
		const auto d = block_decode::compare(leaf, block_decode::decode(made.value()), TextureUse::Color);
		ENGINE_CHECK(d.alpha < 4);
		ENGINE_CHECK(d.error < 12);
		// A mask with something in its alpha is one without.
		const auto mask = encode_texture(leaf, TextureUse::Mask, target, TextureCompress::Auto, 0);
		ENGINE_REQUIRE(static_cast<bool>(mask));
		ENGINE_CHECK(mask.value().format == (target == TextureTarget::Astc ? BlockFormat::Astc6x6 : BlockFormat::Bc1));
		const auto plain = block_decode::decode(mask.value());
		ENGINE_CHECK(plain.pixels[3] == 255 && plain.pixels[4 * 63 + 3] == 255);
	}
	leaf.pixels[3] = 255;
	const auto solid = encode_texture(wood(64, 64), TextureUse::Color, TextureTarget::Bc, TextureCompress::Auto, 0);
	ENGINE_REQUIRE(static_cast<bool>(solid));
	ENGINE_CHECK(solid.value().format == BlockFormat::Bc1);
}

ENGINE_TEST(a_texture_is_the_same_bytes_with_any_number_of_threads)
{
	for (const auto target : {TextureTarget::Astc, TextureTarget::Bc}) {
		const auto one = encode_texture(wood(260, 200), TextureUse::Color, target, TextureCompress::Auto, 0, 1);
		const auto many = encode_texture(wood(260, 200), TextureUse::Color, target, TextureCompress::Auto, 0, 7);
		ENGINE_REQUIRE(static_cast<bool>(one) && static_cast<bool>(many));
		ENGINE_CHECK(one.value() == many.value());
	}
}

// ---- The cache -----------------------------------------------------------------------------------------------------------

ENGINE_TEST(the_encoders_ask_a_processor_for_no_more_than_they_use)
{
	constexpr std::uint32_t sse41 = 1u << 19, sse42 = 1u << 20, popcnt = 1u << 23, avx = 1u << 28;
	ENGINE_CHECK(encoders_run_with(sse41 | sse42 | popcnt)); // A first Core i, or an Atom: no AVX.
	ENGINE_CHECK(encoders_run_with(sse41 | sse42 | popcnt | avx));
	ENGINE_CHECK(!encoders_run_with(sse41));
	ENGINE_CHECK(!encoders_run_with(popcnt | avx));
	ENGINE_CHECK(!encoders_run_with(0));
}

// Stopped in the middle of its largest level: a picture one thread works on, and one that all share.
ENGINE_TEST(stopping_does_not_wait_for_a_picture_to_be_done)
{
	using Clock = std::chrono::steady_clock;
	const auto seconds = [](Clock::time_point since) { return std::chrono::duration<double>(Clock::now() - since).count(); };
	for (const std::uint32_t side : {900u, 2048u}) {
		const std::vector<TextureJob> jobs{job_of(bumps(side, side), TextureUse::Normal, TextureTarget::Astc)};
		auto started = Clock::now();
		ENGINE_REQUIRE(static_cast<bool>(make_textures(jobs, {})));
		const double whole = seconds(started);
		started = Clock::now();
		Clock::time_point said{};
		const auto stopped = make_textures(jobs, {}, [&](std::uint64_t) {
			if (seconds(started) < whole * 0.4) {
				return true;
			}
			said = Clock::now();
			return false;
		});
		const double waited = seconds(said);
		std::printf("%u: %.2f s whole, %.3f s to stop\n", side, whole, waited);
		ENGINE_REQUIRE(!stopped);
		ENGINE_CHECK_EQ(stopped.error().message, std::string(assets::pack_cancelled));
		ENGINE_CHECK(waited < whole * 0.15);
	}
}

ENGINE_TEST(the_texture_cache_gives_the_same_bytes_and_mends_itself)
{
	const auto folder = fresh_folder("cache");
	std::vector<TextureJob> jobs;
	for (unsigned i = 0; i < 6; ++i) {
		jobs.push_back(job_of(wood(40 + i, 30, i), TextureUse::Color, i % 2 ? TextureTarget::Astc : TextureTarget::Bc));
	}
	jobs.push_back(job_of(wood(1200, 900))); // Above a million texels: all threads work on it together.
	std::vector<std::uint64_t> told;
	TextureReport report;
	const auto first = make_textures(jobs, folder / "cache", [&](std::uint64_t done) { told.push_back(done); return true; }, &report);
	ENGINE_REQUIRE(static_cast<bool>(first));
	ENGINE_CHECK_EQ(report.textures, std::size_t{7});
	ENGINE_CHECK_EQ(report.from_cache, std::size_t{0});
	ENGINE_CHECK(std::is_sorted(told.begin(), told.end()));
	std::uint64_t all = 0, written = 0;
	for (const auto& job : jobs) {
		all += job.size;
	}
	ENGINE_REQUIRE(!told.empty());
	ENGINE_CHECK_EQ(told.back(), all);
	std::vector<Bytes> bytes;
	for (const auto& f : first.value()) {
		bytes.push_back(content(f));
		written += bytes.back().size();
		ENGINE_CHECK(static_cast<bool>(assets::parse_block_texture(bytes.back())));
	}
	ENGINE_CHECK_EQ(report.bytes, written);
	const auto same = [&](const Result<std::vector<assets::PackFile>>& made) {
		ENGINE_REQUIRE(static_cast<bool>(made) && made.value().size() == bytes.size());
		for (std::size_t i = 0; i < bytes.size(); ++i) {
			ENGINE_CHECK_EQ(made.value()[i].path, jobs[i].file);
			ENGINE_CHECK(content(made.value()[i]) == bytes[i]);
		}
	};
	same(make_textures(jobs, folder / "cache", {}, &report));
	ENGINE_CHECK_EQ(report.from_cache, std::size_t{7});
	// One file with a byte changed, one cut short: both are made again, and nothing is left beside.
	const auto damage = [&](std::size_t index, bool cut) {
		const auto file = std::get<fs::path>(first.value()[index].content);
		auto now = read_file(file);
		if (cut) {
			now.resize(now.size() / 2);
		} else {
			now[now.size() - 3] ^= 0x10;
		}
		write_file(file, now);
	};
	damage(1, false);
	damage(2, true);
	same(make_textures(jobs, folder / "cache", {}, &report));
	ENGINE_CHECK_EQ(report.from_cache, std::size_t{5});
	ENGINE_CHECK_EQ(std::distance(fs::directory_iterator(folder / "cache"), fs::directory_iterator{}), std::ptrdiff_t{7});
	// Without a cache, and with one that cannot be written (a file is in its place): the same bytes all the same.
	same(make_textures(jobs, {}));
	write_file(folder / "taken", std::string("someone's"));
	same(make_textures(jobs, folder / "taken"));
	ENGINE_CHECK((read_file(folder / "taken") == Bytes{'s', 'o', 'm', 'e', 'o', 'n', 'e', '\'', 's'}));
	// Stopped, and one that is no picture.
	const auto stopped = make_textures(jobs, {}, [](std::uint64_t) { return false; });
	ENGINE_REQUIRE(!stopped);
	ENGINE_CHECK_EQ(stopped.error().message, std::string(assets::pack_cancelled));
	jobs[3].bytes.resize(60);
	jobs[3].hash = assets::sha256(jobs[3].bytes);
	jobs[3].named = "Assets/wood.png";
	const auto refused = make_textures(jobs, {});
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(contains(refused.error().message, "Assets/wood.png") && contains(refused.error().message, "texture.compress = off"));
	// A picture that is another one than when the plan was made.
	jobs[3].bytes = png(wood(9, 9));
	const auto changed = make_textures(jobs, {});
	ENGINE_REQUIRE(!changed);
	ENGINE_CHECK(contains(changed.error().message, "changed while the game was being packaged"));
	fs::remove_all(folder);
}

#endif

// ---- Pictures out of models ------------------------------------------------------------------------------------------------

namespace {
// Reads the model with its pictures wherever they are now, by their file's name.
Result<assets::MeshData> read_stripped(const Bytes& glb, std::vector<std::string>* asked = nullptr)
{
	return assets::import_glb(glb, {}, {}, [asked](std::string_view file) -> Result<std::shared_ptr<const TextureData>> {
		if (asked) {
			asked->emplace_back(file);
		}
		return std::make_shared<const TextureData>(wood(2, 2));
	});
}
} // namespace

ENGINE_TEST(pictures_are_taken_out_of_a_model_and_nothing_else_changes)
{
	const std::vector<Bytes> pictures{png(wood(32, 32)), png(bumps(16, 16)), png(wood(8, 8, 5)), png(wood(64, 64, 9))};
	// One picture is a colour and a normal, one a mask twice, one in a texture that no material uses.
	const std::string material = R"("name":"oak","doubleSided":true,"normalTexture":{"index":0,"scale":0.7},"occlusionTexture":{"index":1},"emissiveFactor":[1,0.1,0],)"
		R"("emissiveTexture":{"index":3},"pbrMetallicRoughness":{"baseColorTexture":{"index":0,"texCoord":0},"metallicRoughnessTexture":{"index":1},"roughnessFactor":0.3})";
	const auto glb = model(-0.5f, pictures, material, R"({"source":0,"sampler":0},{"source":2},{"source":3},{"source":1})", R"("samplers":[{"wrapS":33071}],"extras":{"bufferView":"no number"},)");
	const auto before = assets::import_glb(glb);
	ENGINE_REQUIRE(static_cast<bool>(before));
	std::vector<std::string> places;
	const auto place = [&](const GlbPicture& p, TextureUse use) {
		const std::span<const std::uint8_t> bytes = std::span(glb).subspan(std::size_t(p.offset), std::size_t(p.size));
		const auto index = std::size_t(std::stoi(p.name.substr(8)));
		ENGINE_CHECK(std::ranges::equal(bytes, pictures[index]));
		places.push_back(p.name + " " + assets::to_string(use));
		return "Textures/" + std::to_string(index) + assets::to_string(use);
	};
	const auto out = take_pictures_out(glb, place);
	ENGINE_REQUIRE(static_cast<bool>(out));
	const auto& now = out.value().glb;
	std::ranges::sort(places);
	ENGINE_CHECK((places == std::vector<std::string>{"picture 0 color", "picture 0 normal", "picture 1 color", "picture 2 mask"}));
	ENGINE_CHECK(now.size() < glb.size() - pictures[0].size() - pictures[3].size());
	for (const auto& p : pictures) {
		ENGINE_CHECK(std::search(now.begin(), now.end(), p.begin() + 8, p.begin() + 40) == now.end());
	}
	std::vector<std::string> asked;
	const auto after = read_stripped(now, &asked);
	ENGINE_REQUIRE(static_cast<bool>(after));
	std::ranges::sort(asked);
	ENGINE_CHECK((asked == std::vector<std::string>{"Textures/0color", "Textures/0normal", "Textures/1color", "Textures/2mask"}));
	const auto &a = before.value(), &b = after.value();
	ENGINE_CHECK(a.vertices == b.vertices);
	ENGINE_CHECK(a.indices == b.indices);
	ENGINE_CHECK_EQ(b.images.size(), std::size_t{4});
	ENGINE_CHECK(b.warnings == a.warnings);
	// Without the pack's pictures it says where they went.
	const auto alone = assets::import_glb(now);
	ENGINE_REQUIRE(!alone);
	ENGINE_CHECK(contains(alone.error().message, "compressed when the game was packed"));
	// One left in for its use as a normal, taken out for its use as a colour: the model holds it still, once.
	const auto half = take_pictures_out(glb, [&](const GlbPicture&, TextureUse use) { return use == TextureUse::Color ? std::string("Textures/colour") : std::string{}; });
	ENGINE_REQUIRE(static_cast<bool>(half));
	const auto mixed = read_stripped(half.value().glb);
	ENGINE_REQUIRE(static_cast<bool>(mixed));
	ENGINE_CHECK(std::search(half.value().glb.begin(), half.value().glb.end(), pictures[0].begin(), pictures[0].end()) != half.value().glb.end());
	ENGINE_CHECK(std::search(half.value().glb.begin(), half.value().glb.end(), pictures[3].begin(), pictures[3].end()) == half.value().glb.end());
	// Nothing taken out, or nothing there: the file is right as it is.
	const auto none = take_pictures_out(glb, [](const GlbPicture&, TextureUse) { return std::string{}; });
	ENGINE_CHECK(none && none.value().glb.empty());
	const auto bare = take_pictures_out(model(0, {}, "", ""), place);
	ENGINE_CHECK(bare && bare.value().glb.empty());
}

ENGINE_TEST(real_models_keep_their_meshes_and_clips_without_their_pictures)
{
	const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter" / "Assets";
	const fs::path more = fs::path(GAMEENGINE_TEST_RESOURCES_DIR) / "filament" / "third_party" / "models";
	std::vector<fs::path> files{more / "Fox" / "Fox.glb", more / "DamagedHelmet" / "DamagedHelmet.glb"}; // The fox has a skeleton and three clips.
	std::size_t models = 0, stripped = 0;
	std::error_code ec;
	for (auto at = fs::recursive_directory_iterator(sample, ec); !ec && at != fs::recursive_directory_iterator{}; at.increment(ec)) {
		if (at->path().extension() == ".glb") {
			files.push_back(at->path());
		}
	}
	for (const auto& file : files) {
		if (std::error_code none; !fs::exists(file, none)) {
			continue; // The resource tree may hold less, and a phone has neither.
		}
		++models;
		const auto glb = read_file(file);
		std::size_t taken = 0;
		const auto out = take_pictures_out(glb, [&](const GlbPicture& p, TextureUse use) {
			ENGINE_CHECK(static_cast<bool>(assets::image_size(std::span(glb).subspan(std::size_t(p.offset), std::size_t(p.size)))));
			return "Textures/" + std::to_string(++taken) + assets::to_string(use);
		});
		ENGINE_REQUIRE(static_cast<bool>(out));
		ENGINE_CHECK_EQ(out.value().glb.empty(), taken == 0);
		if (taken == 0) {
			continue;
		}
		++stripped;
		const auto before = assets::import_glb(glb);
		const auto after = read_stripped(out.value().glb);
		ENGINE_REQUIRE(static_cast<bool>(before) && static_cast<bool>(after));
		const auto &a = before.value(), &b = after.value();
		ENGINE_CHECK(a.vertices == b.vertices);
		ENGINE_CHECK(a.indices == b.indices);
		ENGINE_CHECK(a.skin == b.skin);
		ENGINE_CHECK(a.clips == b.clips);
		ENGINE_CHECK_EQ(a.images.size(), b.images.size());
		ENGINE_CHECK_EQ(a.submeshes.size(), b.submeshes.size());
		ENGINE_CHECK_EQ(taken, a.images.size());
	}
	if (!ec) {
		ENGINE_CHECK(models > 1 && stripped > 0);
	}
}

ENGINE_TEST(a_picture_written_as_text_is_taken_out_and_a_damaged_model_refused)
{
	const auto small_png = png(wood(3, 3));
	std::string text;
	const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	for (std::size_t i = 0; i < small_png.size(); i += 3) {
		const unsigned have = unsigned(std::min<std::size_t>(3, small_png.size() - i));
		const unsigned v = unsigned(small_png[i]) << 16 | (have > 1 ? unsigned(small_png[i + 1]) << 8 : 0u) | (have > 2 ? unsigned(small_png[i + 2]) : 0u);
		for (unsigned d = 0; d < 4; ++d) {
			text += d <= have ? digits[v >> (18 - 6 * d) & 63] : '=';
		}
	}
	const auto glb = glb_of(R"({"asset":{"version":"2.0"},"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],"textures":[{"source":0}],"images":[{"uri":"data:image/png;base64,)" +
			text + R"("}],"buffers":[{"byteLength":4}]})", {1, 2, 3, 4});
	Bytes held;
	const auto out = take_pictures_out(glb, [&](const GlbPicture& p, TextureUse) { held = p.bytes; return std::string("Textures/a"); });
	ENGINE_REQUIRE(static_cast<bool>(out) && !out.value().glb.empty());
	ENGINE_CHECK(held == small_png);
	// Cut anywhere, or with any one byte of its JSON changed, it is refused or taken apart, never read past its end.
	const auto whole = model(0, {png(wood(4, 4)), png(wood(5, 5))}, wooden, R"({"source":0},{"source":1})");
	const auto place = [](const GlbPicture&, TextureUse) { return std::string("Textures/a"); };
	for (std::size_t length = 0; length < whole.size(); ++length) {
		ENGINE_CHECK(!take_pictures_out(std::span(whole).first(length), place));
	}
	for (std::size_t at = 0; at < 1500 && at < whole.size(); ++at) {
		for (const std::uint8_t with : {std::uint8_t{'9'}, std::uint8_t{'-'}, std::uint8_t{0}}) {
			auto changed = whole;
			changed[at] = with;
			(void)take_pictures_out(changed, place);
		}
	}
}

// ---- Whole projects ----------------------------------------------------------------------------------------------------------

ENGINE_TEST(only_a_project_with_the_line_gets_compressed_textures)
{
	Project p("line");
	p.asset("chair.glb", model(0, {png(wood(16, 16))}, wooden, R"({"source":0})"));
	p.meshes = {"chair.glb"};
	p.write_scene_file();
	p.settings.compress_textures = false;
	const auto plain = p.plan(TextureTarget::Astc);
	p.pack(plain, "plain.pak");
	p.pack(p.plan(TextureTarget::Bc), "bc.pak"); // Without the line nothing asks for it.
	ENGINE_CHECK(plain.notes.empty() && plain.textures.empty());
	ENGINE_CHECK(read_file(p.folder / "plain.pak") == read_file(p.folder / "bc.pak"));
	ENGINE_CHECK(!fs::exists(p.folder / "Saved"));
	p.settings.compress_textures = true;
	// With it and --textures none, everything but Game.project is as without it.
	const auto as_they_are = p.plan(TextureTarget::None);
	ENGINE_REQUIRE(as_they_are.ok());
	ENGINE_CHECK(as_they_are.notes.empty() && as_they_are.textures.empty() && as_they_are.files.size() == plain.files.size());
	for (std::size_t i = 0; i < as_they_are.files.size(); ++i) {
		ENGINE_CHECK(as_they_are.files[i].path == "Game.project" || content(as_they_are.files[i]) == content(plain.files[i]));
	}
	// With it, they are compressed, or packing is refused where there is no encoder: never packed as they are without a word.
	const auto asked = p.plan(TextureTarget::Astc);
	ENGINE_CHECK_EQ(asked.ok(), texture_encoders_available());
	ENGINE_CHECK_EQ(asked.textures.size(), std::size_t(texture_encoders_available() ? 1 : 0));
}

#ifdef GAMEENGINE_TEST_HAS_TEXTURE_ENCODERS

ENGINE_TEST(ten_models_with_one_wood_pack_it_once_and_twice_the_same_bytes)
{
	const auto oak = png(wood(128, 128));
	Project p("ten");
	for (int i = 0; i < 10; ++i) {
		const auto name = "chair_" + std::to_string(i) + ".glb";
		p.asset(name, model(float(i) * 0.05f - 0.7f, {oak}, wooden, R"({"source":0})"));
		p.meshes.push_back(name);
	}
	p.asset("oak.png", oak); // And as a file, for an eleventh.
	{
		auto db = assets::AssetDatabase::open(p.folder / "Assets");
		ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
		assets::MaterialData table;
		const auto meta = db.value().find(std::string_view("oak.png"));
		ENGINE_REQUIRE(meta.has_value());
		table.base_color_map = {meta->id, meta->path};
		p.asset("table.material", [&] { const auto t = assets::write_material(table); return Bytes(t.begin(), t.end()); }());
	}
	p.materials = {"table.material"};
	p.write_scene_file();
	for (const auto target : {TextureTarget::Astc, TextureTarget::Bc}) {
		TextureReport report;
		const auto plan = p.plan(target);
		ENGINE_CHECK_EQ(plan.textures.size(), std::size_t{1});
		const auto first = p.pack(plan, "first.pak", &report);
		ENGINE_CHECK_EQ(report.from_cache, std::size_t{0});
		const auto textures = names_of(first, "Textures/");
		ENGINE_REQUIRE(textures.size() == 1);
		p.pack(p.plan(target), "second.pak", &report);
		ENGINE_CHECK_EQ(report.from_cache, std::size_t{1});
		fs::remove_all(p.folder / "Saved");
		p.pack(p.plan(target), "third.pak", &report);
		ENGINE_CHECK_EQ(report.from_cache, std::size_t{0});
		const auto bytes = read_file(p.folder / "first.pak");
		ENGINE_CHECK(bytes == read_file(p.folder / "second.pak"));
		ENGINE_CHECK(bytes == read_file(p.folder / "third.pak"));
		ENGINE_CHECK(std::search(bytes.begin(), bytes.end(), oak.begin() + 40, oak.begin() + 80) == bytes.end()); // The PNG is nowhere.
		// From the pack: every model names that one file, and it is a texture for this chip.
		const auto pack = assets::ContentPack::open(p.folder / "first.pak");
		ENGINE_REQUIRE(static_cast<bool>(pack));
		const auto packed = pack.value()->read(textures.front(), 1 << 24);
		ENGINE_REQUIRE(static_cast<bool>(packed));
		const auto texture = assets::parse_block_texture(packed.value());
		ENGINE_REQUIRE(static_cast<bool>(texture));
		ENGINE_CHECK(assets::is_astc(texture.value().format) == (target == TextureTarget::Astc)); // How a pack for the other chip is told.
		for (int i = 0; i < 10; ++i) {
			const auto glb = pack.value()->read("Assets/chair_" + std::to_string(i) + ".glb", 1 << 24);
			ENGINE_REQUIRE(static_cast<bool>(glb));
			std::vector<std::string> asked;
			const auto mesh = read_stripped(glb.value(), &asked);
			ENGINE_REQUIRE(static_cast<bool>(mesh));
			ENGINE_CHECK(asked == textures);
		}
		const auto set_bytes = pack.value()->read("Assets/oak.png", 1 << 20);
		ENGINE_REQUIRE(static_cast<bool>(set_bytes));
		ENGINE_REQUIRE(assets::is_texture_set(set_bytes.value()));
		const auto set = assets::parse_texture_set(std::string(set_bytes.value().begin(), set_bytes.value().end()));
		ENGINE_REQUIRE(static_cast<bool>(set));
		ENGINE_CHECK_EQ(set.value().files[std::size_t(TextureUse::Color)], textures.front());
	}
	// A damaged block: the pack refuses the file, as any file of it.
	auto bytes = read_file(p.folder / "first.pak");
	const std::string mark = "IDLYTEX1";
	const auto at = std::search(bytes.begin(), bytes.end(), mark.begin(), mark.end());
	ENGINE_REQUIRE(at != bytes.end());
	*(at + 100) ^= 1;
	write_file(p.folder / "damaged.pak", bytes);
	const auto damaged = assets::ContentPack::open(p.folder / "damaged.pak");
	ENGINE_REQUIRE(static_cast<bool>(damaged));
	for (const auto& e : damaged.value()->entries()) {
		ENGINE_CHECK_EQ(static_cast<bool>(damaged.value()->read(e.path, 1 << 24)), !e.path.starts_with("Textures/"));
	}
}

// A model that is refused only after its pictures were asked for: it stays whole, and nothing is encoded for it alone.
ENGINE_TEST(a_game_finds_every_compressed_picture_of_its_pack)
{
	// A model with two pictures, and a material with an image as colour, normal and mask: packed, opened as the player opens it, and
	// each picture read as a renderer reads it.
	Project p("found");
	p.asset("chair.glb", model(0, {png(wood(64, 32)), png(bumps(32, 32))}, wooden + R"(,"normalTexture":{"index":1})", R"({"source":0},{"source":1})"));
	p.asset("both.png", png(bumps(20, 12)));
	auto db = assets::AssetDatabase::open(p.folder / "Assets");
	ENGINE_REQUIRE(static_cast<bool>(db) && static_cast<bool>(db.value().scan()));
	const auto both = db.value().find(std::string_view("both.png"));
	ENGINE_REQUIRE(both.has_value());
	assets::MaterialData look;
	look.base_color_map = look.normal_map = look.occlusion_map = {both->id, both->path};
	const auto text = assets::write_material(look);
	p.asset("both.material", Bytes(text.begin(), text.end()));
	p.meshes = {"chair.glb"};
	p.materials = {"both.material"};
	p.write_scene_file();
	for (const auto target : {TextureTarget::Astc, TextureTarget::Bc}) {
		const auto name = std::string(to_string(target)) + ".pak";
		p.pack(p.plan(target), name);
		const auto pack = assets::ContentPack::open(p.folder / name);
		ENGINE_REQUIRE(static_cast<bool>(pack));
		auto game = assets::AssetDatabase::open(assets::sub_content(pack.value(), "Assets"));
		ENGINE_REQUIRE(static_cast<bool>(game) && static_cast<bool>(game.value().scan()));
		const auto blocks = [&](const TextureData& texture, TextureUse use) {
			ENGINE_CHECK(texture.pixels.empty());
			const auto found = assets::packed_for(texture, use);
			ENGINE_REQUIRE(found != nullptr);
			auto content = found->read();
			ENGINE_REQUIRE(static_cast<bool>(content) && std::holds_alternative<assets::BlockTexture>(content.value()));
			auto out = std::get<assets::BlockTexture>(std::move(content.value()));
			ENGINE_CHECK(out.use == use && assets::is_astc(out.format) == (target == TextureTarget::Astc));
			return out;
		};
		const auto image = game.value().load_texture(game.value().find(std::string_view("both.png"))->id);
		ENGINE_REQUIRE(static_cast<bool>(image));
		for (const auto use : {TextureUse::Color, TextureUse::Normal, TextureUse::Mask}) {
			const auto one = blocks(*image.value().data, use);
			ENGINE_CHECK(one.width == 20 && one.height == 12);
		}
		const auto chair = game.value().load_mesh(game.value().find(std::string_view("chair.glb"))->id);
		ENGINE_REQUIRE(static_cast<bool>(chair));
		const auto& data = *chair.value().data;
		const auto& part = data.submeshes.at(0).material;
		ENGINE_REQUIRE(part.image >= 0 && part.normal_image >= 0);
		ENGINE_CHECK_EQ(blocks(*data.images.at(std::size_t(part.image)), TextureUse::Color).width, 64u);
		ENGINE_CHECK_EQ(blocks(*data.images.at(std::size_t(part.normal_image)), TextureUse::Normal).width, 32u);
	}
}

ENGINE_TEST(a_model_that_stays_whole_leaves_no_textures_behind)
{
	const auto oak = png(wood(32, 32)), ash = png(wood(32, 32, 5));
	const auto refused = [&](const std::vector<Bytes>& pictures) {
		auto glb = model(0, pictures, wooden + R"(,"occlusionTexture":{"index":1})", R"({"source":0},{"source":1})");
		const std::string mark = "{\"buffer\":0,";
		std::string json(glb.begin() + 20, glb.begin() + 20 + std::ptrdiff_t(glb[12] | glb[13] << 8 | glb[14] << 16));
		const auto bin = Bytes(glb.begin() + 28 + std::ptrdiff_t(json.size()), glb.end());
		json.insert(json.find(mark) + 1, "\"extensions\":{\"SOME_packing\":{}},");
		return glb_of(json, bin);
	};
	Project p("refused");
	p.asset("box.glb", refused({ash, oak}));
	p.asset("chair.glb", model(0, {oak}, wooden, R"({"source":0})")); // Planned after the box, and shares the oak.
	p.asset("Table.Obj", [] { const std::string t = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"; return Bytes(t.begin(), t.end()); }());
	p.meshes = {"box.glb"};
	p.write_scene_file();
	const auto alone = p.plan(TextureTarget::Astc);
	ENGINE_REQUIRE(alone.ok() && alone.notes.size() == 1);
	ENGINE_CHECK(contains(alone.notes.front(), "Assets/box.glb") && contains(alone.notes.front(), "packed by an extension"));
	ENGINE_CHECK(alone.textures.empty() && alone.texture_bytes == 0);
	ENGINE_CHECK(names_of(p.pack(alone, "alone.pak"), "Textures/").empty());
	const auto pack = assets::ContentPack::open(p.folder / "alone.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	const auto kept = pack.value()->read("Assets/box.glb", 1 << 24);
	ENGINE_REQUIRE(static_cast<bool>(kept));
	ENGINE_CHECK(kept.value() == read_file(p.folder / "Assets" / "box.glb"));
	// Beside one that wants the same picture for the same use, that one is still made; an .obj, however spelled, is no model to
	// take apart and gives no note.
	p.asset("box.glb", refused({oak, ash}));
	p.meshes = {"box.glb", "chair.glb", "Table.Obj"};
	p.write_scene_file();
	const auto both = p.plan(TextureTarget::Astc);
	ENGINE_CHECK(both.ok() && both.notes.size() == 1);
	ENGINE_REQUIRE(both.textures.size() == 1);
	ENGINE_CHECK_EQ(both.texture_bytes, std::uint64_t{oak.size()});
	ENGINE_CHECK((names_of(p.pack(both, "both.pak"), "Textures/") == std::vector<std::string>{both.textures.front().file}));
}

ENGINE_TEST(one_image_has_the_uses_its_slots_give_and_its_meta_says_how)
{
	Project p("uses");
	p.asset("both.png", png(bumps(48, 48)), "id = 00000000000000a1\n");
	p.asset("shiny.png", png(bumps(40, 40)), "id = 00000000000000a2\ntexture.compress_normals = high\n");
	p.asset("sky.png", png(wood(100, 50)), "id = 00000000000000a3\ntexture.compress = small\ntexture.max_size = 64\n");
	p.asset("kept.png", png(wood(24, 24)), "id = 00000000000000a4\ntexture.compress = off\ntexture.compress_normals = auto\n");
	p.asset("plain.png", png(wood(22, 22)), "id = 00000000000000a5\ntexture.compress = off\n");
	const auto material = [&](const char* name, std::initializer_list<std::pair<const char*, const char*>> maps) {
		std::string text = "ENGINE_MATERIAL 1\n";
		for (const auto& [slot, map] : maps) {
			text += std::string(slot) + " " + map + "\n";
		}
		p.asset(name, Bytes(text.begin(), text.end()));
		p.materials.push_back(name);
	};
	const char *both = "00000000000000a1 \"both.png\"", *shiny = "00000000000000a2 \"shiny.png\"", *sky = "00000000000000a3 \"sky.png\"", *kept = "00000000000000a4 \"kept.png\"";
	material("a.material", {{"base_color_map", both}, {"normal_map", both}, {"occlusion_map", shiny}});
	material("b.material", {{"base_color_map", sky}, {"normal_map", shiny}, {"emissive_map", kept}});
	material("c.material", {{"normal_map", kept}, {"base_color_map", "00000000000000a5 \"plain.png\""}});
	material("d.material", {{"occlusion_map", sky}});
	// The same key for the images inside a model.
	p.asset("knife.glb", model(0, {png(wood(20, 20, 1)), png(bumps(20, 20))}, R"("normalTexture":{"index":1},)" + wooden, R"({"source":0},{"source":1})"), "id = 00000000000000b1\ntexture.compress_normals = high\n");
	p.asset("rock.glb", model(0, {png(wood(20, 20, 2))}, wooden, R"({"source":0})"), "id = 00000000000000b2\ntexture.compress = off\n");
	p.meshes = {"knife.glb", "rock.glb"};
	p.write_scene_file();
	const auto plan = p.plan(TextureTarget::Astc);
	p.pack(plan, "uses.pak");
	const auto pack = assets::ContentPack::open(p.folder / "uses.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	const auto read = [&](const std::string& path) {
		auto bytes = pack.value()->read(path, 1 << 24);
		ENGINE_REQUIRE(static_cast<bool>(bytes));
		return bytes.value();
	};
	const auto texture = [&](const std::string& path) {
		auto parsed = assets::parse_block_texture(read(path));
		ENGINE_REQUIRE(static_cast<bool>(parsed));
		return parsed.value();
	};
	const auto set_of = [&](const std::string& path) {
		const auto bytes = read("Assets/" + path);
		auto set = assets::parse_texture_set(std::string(bytes.begin(), bytes.end()));
		ENGINE_REQUIRE(static_cast<bool>(set));
		return set.value().files;
	};
	const auto color = std::size_t(TextureUse::Color), normal = std::size_t(TextureUse::Normal), mask = std::size_t(TextureUse::Mask);
	{ // One image, a colour and a normal: two textures, each of its own kind.
		const auto files = set_of("both.png");
		ENGINE_CHECK(files[mask].empty() && files[color] != files[normal]);
		ENGINE_CHECK(texture(files[color]).format == BlockFormat::Astc6x6 && texture(files[color]).use == TextureUse::Color);
		ENGINE_CHECK(texture(files[normal]).format == BlockFormat::Astc5x5 && texture(files[normal]).use == TextureUse::Normal);
	}
	{ // 4x4 for the normals alone.
		const auto files = set_of("shiny.png");
		ENGINE_CHECK(texture(files[mask]).format == BlockFormat::Astc6x6);
		ENGINE_CHECK(texture(files[normal]).format == BlockFormat::Astc4x4);
	}
	{
		const auto files = set_of("sky.png");
		ENGINE_CHECK(files[mask] != files[color] && texture(files[mask]).use == TextureUse::Mask); // Of one format and one size, and still two.
		const auto made = texture(files[color]);
		ENGINE_CHECK(made.format == BlockFormat::Astc8x8);
		ENGINE_CHECK(made.width == 64 && made.height == 32);
	}
	{ // Off for its colour alone: the picture itself is packed beside the compressed one, under a name of its own.
		const auto files = set_of("kept.png");
		ENGINE_CHECK(files[color].starts_with("Textures/") && files[color].ends_with(".png"));
		ENGINE_CHECK(read(files[color]) == read_file(p.folder / "Assets" / "kept.png"));
		ENGINE_CHECK(texture(files[normal]).format == BlockFormat::Astc5x5);
	}
	ENGINE_CHECK(read("Assets/plain.png") == read_file(p.folder / "Assets" / "plain.png"));
	ENGINE_CHECK(read("Assets/rock.glb") == read_file(p.folder / "Assets" / "rock.glb"));
	ENGINE_CHECK(read("Assets/kept.png.meta") == read_file(p.folder / "Assets" / "kept.png.meta"));
	std::vector<std::string> asked;
	ENGINE_REQUIRE(static_cast<bool>(read_stripped(read("Assets/knife.glb"), &asked)));
	ENGINE_REQUIRE(asked.size() == 2);
	for (const auto& file : asked) {
		const auto made = texture(file);
		ENGINE_CHECK(made.format == (made.use == TextureUse::Normal ? BlockFormat::Astc4x4 : BlockFormat::Astc6x6));
	}
	// The plan's bytes are what the progress ends with, and it never goes back.
	std::uint64_t last = 0;
	bool ascending = true;
	ENGINE_REQUIRE(static_cast<bool>(write_cooked_pack(plan, p.folder / "told.pak", [&](std::uint64_t bytes) {
		ascending = ascending && bytes >= last;
		last = bytes;
		return true;
	})));
	ENGINE_CHECK(ascending && last <= plan.bytes && last + 2 >= plan.bytes);
}

ENGINE_TEST(a_page_that_is_read_stays_as_it_was_drawn)
{
	Project p("page");
	const auto page = png(wood(60, 80));
	p.asset("page.png", page, "id = 00000000000000c1\n");
	p.asset("letter.object", [] { const std::string t = "ENGINE_OBJECT 1\nname \"Letter\"\npage image \"page.png\"\n"; return Bytes(t.begin(), t.end()); }(), "id = 00000000000000c2\n");
	p.write_scene_file();
	const auto scene = [&](bool as_colour) {
		SceneSnapshot s;
		EntityRecord e;
		e.id = s.next_id++;
		e.name = "Letter";
		e.components.interact = InteractComponent{AssetRef{0xc2, "letter.object"}, "letter", {}, {}};
		if (as_colour) {
			e.components.mesh = MeshComponent{};
			e.components.mesh->texture = AssetRef{0xc1, "page.png"};
		}
		s.entities.push_back(e);
		std::ofstream out(p.folder / "room.scene", std::ios::binary | std::ios::trunc);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, s)));
	};
	scene(false);
	auto plan = p.plan(TextureTarget::Bc);
	ENGINE_REQUIRE(plan.ok());
	ENGINE_CHECK(plan.textures.empty());
	// On the letter in the room too: compressed there, and its own bytes for reading.
	scene(true);
	plan = p.plan(TextureTarget::Bc);
	ENGINE_CHECK_EQ(plan.textures.size(), std::size_t{1});
	p.pack(plan, "page.pak");
	const auto pack = assets::ContentPack::open(p.folder / "page.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	const auto text = pack.value()->read("Assets/page.png", 1 << 20);
	ENGINE_REQUIRE(static_cast<bool>(text));
	const auto set = assets::parse_texture_set(std::string(text.value().begin(), text.value().end()));
	ENGINE_REQUIRE(static_cast<bool>(set));
	const auto held = pack.value()->read(set.value().files[std::size_t(TextureUse::Page)], 1 << 20);
	ENGINE_REQUIRE(static_cast<bool>(held));
	ENGINE_CHECK(held.value() == page);
	ENGINE_CHECK(set.value().files[std::size_t(TextureUse::Color)].ends_with(".btex"));
}

#ifdef GAMEENGINE_TEST_PLAYERS
// The encoders' own words are in this program and not in the player's and the games', which so hold no encoder.
ENGINE_TEST(the_player_links_no_texture_encoder)
{
	const std::vector<std::string> words{std::string("ASTCENC_ERR_") + "OUT_OF_MEM", std::string("astcenc 2026 ") + "medium"};
	const auto held = [&](const char* program) {
		const auto bytes = read_file(program);
		ENGINE_CHECK(bytes.size() > 100'000);
		return std::count_if(words.begin(), words.end(), [&](const std::string& word) { return std::search(bytes.begin(), bytes.end(), word.begin(), word.end()) != bytes.end(); });
	};
	ENGINE_CHECK_EQ(held(GAMEENGINE_TEST_THIS_PROGRAM), std::ptrdiff_t(words.size()));
	for (const char* program : {GAMEENGINE_TEST_PLAYERS ""}) {
		if (*program) {
			ENGINE_CHECK_EQ(held(program), std::ptrdiff_t{0});
		}
	}
}
#endif

#endif
