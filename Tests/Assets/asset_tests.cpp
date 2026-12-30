// Asset pipeline tests against the committed fixtures in Tests/Assets (real files, real filesystem).
// Cases that mutate files work on a copy under the test working directory.

#include "engine/assets/asset_database.h"
#include "engine/assets/importers.h"
#include "engine/test/test.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace engine::assets;
using engine::ErrorCode;
namespace fs = std::filesystem;

namespace {

const fs::path fixtures = fs::path(GAMEENGINE_TEST_ASSETS_DIR);
const fs::path editor_root = fixtures / "editor";
const fs::path invalid_root = fixtures / "invalid";

std::vector<std::uint8_t> read_bytes(const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	ENGINE_REQUIRE(static_cast<bool>(in));
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string read_text(const fs::path& path)
{
	const auto bytes = read_bytes(path);
	return {bytes.begin(), bytes.end()};
}

void write_text(const fs::path& path, std::string_view text)
{
	fs::create_directories(path.parent_path());
	std::ofstream out(path, std::ios::binary);
	out << text;
}

// Fresh per-case scratch directory under the CTest working directory.
fs::path scratch(const char* name)
{
	const fs::path dir = fs::current_path() / "asset_tests_tmp" / name;
	fs::remove_all(dir);
	fs::create_directories(dir);
	return dir;
}

AssetDatabase open_scanned(const fs::path& root)
{
	auto db = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(db));
	ENGINE_REQUIRE(static_cast<bool>(db.value().scan()));
	return std::move(db.value());
}

std::array<std::uint8_t, 4> pixel(const TextureData& t, std::uint32_t x, std::uint32_t y)
{
	const std::size_t i = (static_cast<std::size_t>(y) * t.width + x) * 4;
	return {t.pixels[i], t.pixels[i + 1], t.pixels[i + 2], t.pixels[i + 3]};
}

using Rgba = std::array<std::uint8_t, 4>;
constexpr Rgba white{255, 255, 255, 255};

const char* const triangle_obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";

// ---- In-memory PNG and GLB builders ------------------------------------------------------------

void append_be32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
	for (int shift = 24; shift >= 0; shift -= 8) {
		out.push_back(static_cast<std::uint8_t>(value >> shift));
	}
}

void append_le32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
	for (int shift = 0; shift < 32; shift += 8) {
		out.push_back(static_cast<std::uint8_t>(value >> shift));
	}
}

void png_chunk(std::vector<std::uint8_t>& out, std::string_view type, const std::vector<std::uint8_t>& data)
{
	append_be32(out, static_cast<std::uint32_t>(data.size()));
	const std::size_t start = out.size();
	out.insert(out.end(), type.begin(), type.end());
	out.insert(out.end(), data.begin(), data.end());
	std::uint32_t crc = 0xFFFFFFFFu;
	for (std::size_t i = start; i < out.size(); ++i) {
		crc ^= out[i];
		for (int bit = 0; bit < 8; ++bit) {
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
		}
	}
	append_be32(out, ~crc);
}

// RGBA8 PNG with an uncompressed (stored) deflate stream. Rows are given top to bottom.
std::vector<std::uint8_t> make_png(std::uint32_t width, std::uint32_t height, const std::vector<Rgba>& pixels)
{
	std::vector<std::uint8_t> raw;
	for (std::uint32_t y = 0; y < height; ++y) {
		raw.push_back(0); // Filter: none.
		for (std::uint32_t x = 0; x < width; ++x) {
			const Rgba& p = pixels[static_cast<std::size_t>(y) * width + x];
			raw.insert(raw.end(), p.begin(), p.end());
		}
	}
	std::vector<std::uint8_t> zlib{0x78, 0x01, 0x01};
	const auto size = static_cast<std::uint16_t>(raw.size());
	zlib.push_back(static_cast<std::uint8_t>(size));
	zlib.push_back(static_cast<std::uint8_t>(size >> 8));
	zlib.push_back(static_cast<std::uint8_t>(~size));
	zlib.push_back(static_cast<std::uint8_t>(~size >> 8));
	zlib.insert(zlib.end(), raw.begin(), raw.end());
	std::uint32_t a = 1, b = 0;
	for (const std::uint8_t byte : raw) {
		a = (a + byte) % 65521;
		b = (b + a) % 65521;
	}
	append_be32(zlib, (b << 16) | a);

	std::vector<std::uint8_t> png{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
	std::vector<std::uint8_t> header;
	append_be32(header, width);
	append_be32(header, height);
	header.insert(header.end(), {8, 6, 0, 0, 0}); // 8-bit RGBA.
	png_chunk(png, "IHDR", header);
	png_chunk(png, "IDAT", zlib);
	png_chunk(png, "IEND", {});
	return png;
}

std::vector<std::uint8_t> make_glb(std::string json, std::vector<std::uint8_t> bin)
{
	while (json.size() % 4 != 0) {
		json.push_back(' ');
	}
	while (bin.size() % 4 != 0) {
		bin.push_back(0);
	}
	std::vector<std::uint8_t> glb{'g', 'l', 'T', 'F'};
	append_le32(glb, 2);
	append_le32(glb, static_cast<std::uint32_t>(12 + 8 + json.size() + (bin.empty() ? 0 : 8 + bin.size())));
	append_le32(glb, static_cast<std::uint32_t>(json.size()));
	append_le32(glb, 0x4E4F534A);
	glb.insert(glb.end(), json.begin(), json.end());
	if (!bin.empty()) {
		append_le32(glb, static_cast<std::uint32_t>(bin.size()));
		append_le32(glb, 0x004E4942);
		glb.insert(glb.end(), bin.begin(), bin.end());
	}
	return glb;
}

void append_floats(std::vector<std::uint8_t>& out, std::initializer_list<float> values)
{
	for (const float value : values) {
		std::uint32_t bits = 0;
		std::memcpy(&bits, &value, sizeof(bits));
		append_le32(out, bits);
	}
}

// Fields of the one-triangle test model that the cases vary.
struct GlbSpec {
	std::string node = R"("translation":[1,0,0])";
	std::string primitive = R"("attributes":{"POSITION":0},"indices":1,"material":0)";
	std::string material = R"("pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,0.125,1],"roughnessFactor":0.4,"metallicFactor":0.2})";
	std::string buffer = R"("byteLength":44)";
	std::string extra;
	std::uint16_t last_index = 2;
};

// Triangle (0,0,0) (1,0,0) (0,1,0), counter-clockwise seen from +Z: 36 bytes of positions, then 3 u16 indices.
std::vector<std::uint8_t> triangle_glb(const GlbSpec& spec = {})
{
	std::vector<std::uint8_t> bin;
	append_floats(bin, {0, 0, 0, 1, 0, 0, 0, 1, 0});
	for (const std::uint16_t index : {std::uint16_t{0}, std::uint16_t{1}, spec.last_index}) {
		bin.push_back(static_cast<std::uint8_t>(index));
		bin.push_back(static_cast<std::uint8_t>(index >> 8));
	}
	return make_glb(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,)" + spec.node +
			R"(}],"meshes":[{"primitives":[{)" + spec.primitive + R"(}]}],"materials":[{)" + spec.material +
			R"(}],"buffers":[{)" + spec.buffer +
			R"(}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],)"
			R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
			R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}])" + spec.extra + "}",
		bin);
}

std::string base64(const std::vector<std::uint8_t>& bytes)
{
	static constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	for (std::size_t i = 0; i < bytes.size(); i += 3) {
		const std::size_t left = bytes.size() - i;
		const std::uint32_t n = (std::uint32_t{bytes[i]} << 16) | (left > 1 ? std::uint32_t{bytes[i + 1]} << 8 : 0u) | (left > 2 ? std::uint32_t{bytes[i + 2]} : 0u);
		out.push_back(digits[(n >> 18) & 63]);
		out.push_back(digits[(n >> 12) & 63]);
		out.push_back(left > 1 ? digits[(n >> 6) & 63] : '=');
		out.push_back(left > 2 ? digits[n & 63] : '=');
	}
	return out;
}

void check_glb_error(const std::vector<std::uint8_t>& bytes, std::string_view text, const ImportLimits& limits = {})
{
	const auto result = import_glb(bytes, {}, limits);
	ENGINE_CHECK(!result);
	if (!result) {
		ENGINE_CHECK(result.error().message.find(text) != std::string::npos);
	}
}

bool has_warning(const MeshData& mesh, std::string_view text)
{
	return std::any_of(mesh.warnings.begin(), mesh.warnings.end(),
		[&](const std::string& w) { return w.find(text) != std::string::npos; });
}

const fs::path models = fs::path(GAMEENGINE_TEST_RESOURCES_DIR) / "filament";

} // namespace

// ---- Paths and identifiers ---------------------------------------------------------------------

ENGINE_TEST(asset_paths_normalize)
{
	const auto ok = [](std::string_view raw, std::string_view expected) {
		auto r = normalize_asset_path(raw);
		ENGINE_REQUIRE(static_cast<bool>(r));
		ENGINE_CHECK_EQ(r.value(), std::string(expected));
	};
	ok("meshes/cube.obj", "meshes/cube.obj");
	ok("meshes\\cube.obj", "meshes/cube.obj");
	ok("./meshes//cube.obj", "meshes/cube.obj");
	ok("meshes/old/../cube.obj", "meshes/cube.obj");
	ok("Meshes/Cube.OBJ", "Meshes/Cube.OBJ"); // Case preserved.
	ok("textures/con_table.tga", "textures/con_table.tga");
}

ENGINE_TEST(asset_paths_reject_escapes_and_reserved_names)
{
	for (const std::string_view bad : {"", "/etc/passwd", "\\\\server\\share\\a.obj", "C:/a.obj", "c:a.obj", "../a.obj",
			 "meshes/../../a.obj", ".", "a\x01.obj", "a?.obj", "a|b.obj", "CON", "textures/nul.tga",
			 "textures/com1.tga", "trailing./a.obj", "space /a.obj"}) {
		const auto r = normalize_asset_path(bad);
		ENGINE_CHECK(!r);
		if (!r) {
			ENGINE_CHECK(r.error().code == ErrorCode::InvalidArgument);
		}
	}
	ENGINE_CHECK(!normalize_asset_path(std::string(1025, 'a')));
}

ENGINE_TEST(asset_ids_are_stable_and_round_trip)
{
	// FNV-1a 64 of "meshes/cube.obj"; changing the hash would silently re-identify every asset.
	ENGINE_CHECK_EQ(to_string(asset_id_from_path("meshes/cube.obj")), std::string("e8c36ec6d5803027"));
	ENGINE_CHECK(asset_id_from_path("a.obj") != asset_id_from_path("A.obj"));
	const AssetId id{0x6a1f0c3e9b2d4a01ull};
	ENGINE_CHECK_EQ(to_string(id), std::string("6a1f0c3e9b2d4a01"));
	ENGINE_CHECK(parse_asset_id("6A1F0C3E9B2D4A01") == id);
	ENGINE_CHECK(!parse_asset_id("0000000000000000"));
	ENGINE_CHECK(!parse_asset_id("6a1f0c3e9b2d4a0"));
	ENGINE_CHECK(!parse_asset_id("6a1f0c3e9b2d4a0g"));
}

ENGINE_TEST(asset_types_follow_extensions)
{
	ENGINE_CHECK(asset_type_for("a/b.OBJ") == AssetType::Mesh);
	ENGINE_CHECK(asset_type_for("b.tga") == AssetType::Texture);
	ENGINE_CHECK(asset_type_for("b.ppm") == AssetType::Texture);
	ENGINE_CHECK(asset_type_for("c/d.GLB") == AssetType::Mesh);
	ENGINE_CHECK(asset_type_for("b.png") == AssetType::Texture);
	ENGINE_CHECK(asset_type_for("b.JPG") == AssetType::Texture);
	ENGINE_CHECK(asset_type_for("b.jpeg") == AssetType::Texture);
	ENGINE_CHECK(asset_type_for("b.bmp") == AssetType::Unknown);
	ENGINE_CHECK(asset_type_for("b.gltf") == AssetType::Unknown);
	ENGINE_CHECK(asset_type_for("dir.obj/file") == AssetType::Unknown);
	ENGINE_CHECK(asset_type_for("Scripts/Gate.LUA") == AssetType::Script);
	ENGINE_CHECK_EQ(std::string(to_string(AssetType::Script)), std::string("script"));
}

// ---- OBJ ---------------------------------------------------------------------------------------

ENGINE_TEST(obj_cube_imports_with_consistent_winding)
{
	auto mesh = import_obj(read_text(editor_root / "meshes/cube.obj"));
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	const MeshData& m = mesh.value();
	ENGINE_CHECK_EQ(m.vertices.size(), std::size_t{24});
	ENGINE_CHECK_EQ(m.indices.size(), std::size_t{36});
	ENGINE_CHECK(!m.generated_normals);
	ENGINE_CHECK(!m.missing_uvs);
	for (std::size_t k = 0; k < 3; ++k) {
		ENGINE_CHECK_EQ(m.bounds.min[k], -0.5f);
		ENGINE_CHECK_EQ(m.bounds.max[k], 0.5f);
	}
	// Counter-clockwise front faces: each triangle's geometric normal agrees with its vertex normals.
	for (std::size_t i = 0; i < m.indices.size(); i += 3) {
		const auto& a = m.vertices[m.indices[i]];
		const auto& b = m.vertices[m.indices[i + 1]];
		const auto& c = m.vertices[m.indices[i + 2]];
		const std::array<float, 3> e1{b.position[0] - a.position[0], b.position[1] - a.position[1], b.position[2] - a.position[2]};
		const std::array<float, 3> e2{c.position[0] - a.position[0], c.position[1] - a.position[1], c.position[2] - a.position[2]};
		const std::array<float, 3> n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
		ENGINE_CHECK(n[0] * a.normal[0] + n[1] * a.normal[1] + n[2] * a.normal[2] > 0.0f);
	}
	// vt (0, 0) is the bottom-left in OBJ; output UVs are top-left origin.
	const auto first = std::find_if(m.vertices.begin(), m.vertices.end(),
		[](const MeshVertex& v) { return v.position == std::array<float, 3>{-0.5f, -0.5f, 0.5f} && v.normal[2] == 1.0f; });
	ENGINE_REQUIRE(first != m.vertices.end());
	ENGINE_CHECK(first->uv == (std::array<float, 2>{0.0f, 1.0f}));
}

ENGINE_TEST(obj_without_normals_generates_them)
{
	auto mesh = import_obj(read_text(editor_root / "meshes/triangle.obj"));
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	ENGINE_CHECK(mesh.value().generated_normals);
	ENGINE_CHECK(mesh.value().missing_uvs);
	ENGINE_CHECK_EQ(mesh.value().vertices.size(), std::size_t{3});
	for (const MeshVertex& v : mesh.value().vertices) {
		ENGINE_CHECK(v.normal == (std::array<float, 3>{0.0f, 0.0f, 1.0f}));
	}
}

ENGINE_TEST(obj_fan_triangulates_and_scales)
{
	ImportSettings settings;
	settings.mesh_scale = 0.01f;
	auto mesh = import_obj("v 0 0 0\nv 100 0 0\nv 100 100 0\nv 50 150 0\nv 0 100 0\nf 1 2 3 4 5\n", settings);
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	ENGINE_CHECK(mesh.value().indices == (std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3, 0, 3, 4}));
	ENGINE_CHECK_NEAR(mesh.value().bounds.max[1], 1.5, 1e-6);
}

ENGINE_TEST(obj_rejects_invalid_content_with_line_numbers)
{
	const auto error = [](std::string_view text) {
		auto r = import_obj(text);
		ENGINE_REQUIRE(!r);
		return r.error();
	};
	const auto bad_index = error(read_text(invalid_root / "bad_index.obj"));
	ENGINE_CHECK(bad_index.code == ErrorCode::ParseError);
	ENGINE_CHECK(bad_index.message.find("line 4") != std::string::npos);
	const auto unsupported = error(read_text(invalid_root / "unsupported.obj"));
	ENGINE_CHECK(unsupported.message.find("line 4") != std::string::npos);
	ENGINE_CHECK(unsupported.message.find("cstype") != std::string::npos);

	ENGINE_CHECK(error("v 0 0\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("v 0 0 nan\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("v 0 0 1e999\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 0\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1/ 2 3\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1/1 2 3\n").code == ErrorCode::ParseError); // No vt defined.
	ENGINE_CHECK(error("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1//1/1 2 3\n").code == ErrorCode::ParseError);
	ENGINE_CHECK(error("# only a comment\nv 0 0 0\n").message.find("no faces") != std::string::npos);

	ImportLimits tiny;
	tiny.max_vertices = 2;
	ENGINE_CHECK(import_obj(triangle_obj, {}, tiny).error().code == ErrorCode::InvalidArgument);
	tiny = {};
	tiny.max_source_bytes = 4;
	ENGINE_CHECK(import_obj(triangle_obj, {}, tiny).error().code == ErrorCode::InvalidArgument);
	ImportSettings bad_scale;
	bad_scale.mesh_scale = 0.0f;
	ENGINE_CHECK(import_obj(triangle_obj, bad_scale).error().code == ErrorCode::InvalidArgument);
}

ENGINE_TEST(obj_accepts_crlf_comments_and_ignored_statements)
{
	auto mesh = import_obj("mtllib a.mtl\r\no tri\r\ng group\r\nusemtl red\r\ns 1\r\nv 0 0 0 # origin\r\nv 1 0 0\r\nv 0 1 0\r\nf 1 2 3\r\n");
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	ENGINE_CHECK_EQ(mesh.value().indices.size(), std::size_t{3});
}

// ---- Textures ----------------------------------------------------------------------------------

ENGINE_TEST(tga_uncompressed_bottom_left_is_flipped_to_top_left)
{
	auto tex = import_tga(read_bytes(editor_root / "textures/checker.tga"));
	ENGINE_REQUIRE(static_cast<bool>(tex));
	const TextureData& t = tex.value();
	ENGINE_CHECK_EQ(t.width, 8u);
	ENGINE_CHECK_EQ(t.height, 8u);
	ENGINE_CHECK_EQ(t.pixels.size(), std::size_t{8 * 8 * 4});
	ENGINE_CHECK(t.srgb);
	// 2x2 cells: top-left cell white, its right and lower neighbours red with alpha 128.
	ENGINE_CHECK(pixel(t, 0, 0) == white);
	ENGINE_CHECK(pixel(t, 2, 0) == (Rgba{255, 0, 0, 128}));
	ENGINE_CHECK(pixel(t, 0, 2) == (Rgba{255, 0, 0, 128}));
	ENGINE_CHECK(pixel(t, 7, 7) == white);
}

ENGINE_TEST(tga_rle_top_left_decodes)
{
	auto tex = import_tga(read_bytes(editor_root / "textures/checker_rle.tga"));
	ENGINE_REQUIRE(static_cast<bool>(tex));
	const TextureData& t = tex.value();
	ENGINE_CHECK(pixel(t, 0, 0) == white);
	ENGINE_CHECK(pixel(t, 3, 3) == white);
	ENGINE_CHECK(pixel(t, 4, 0) == (Rgba{255, 0, 0, 255}));
	ENGINE_CHECK(pixel(t, 0, 4) == (Rgba{255, 0, 0, 255}));
	ENGINE_CHECK(pixel(t, 4, 4) == white);
}

ENGINE_TEST(tga_grayscale_expands_to_rgba)
{
	// Type 3, 2x1, 8 bpp, top-left origin.
	const std::vector<std::uint8_t> bytes{0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 8, 0x20, 10, 200};
	auto tex = import_tga(bytes);
	ENGINE_REQUIRE(static_cast<bool>(tex));
	ENGINE_CHECK(pixel(tex.value(), 0, 0) == (Rgba{10, 10, 10, 255}));
	ENGINE_CHECK(pixel(tex.value(), 1, 0) == (Rgba{200, 200, 200, 255}));
}

ENGINE_TEST(tga_rejects_malformed_files)
{
	ENGINE_CHECK(import_tga(read_bytes(invalid_root / "truncated.tga")).error().code == ErrorCode::ParseError);
	ENGINE_CHECK(!import_tga(std::vector<std::uint8_t>(10, 0)));
	std::vector<std::uint8_t> header{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 24, 0x20};
	auto mapped = header;
	mapped[1] = 1;
	ENGINE_CHECK(!import_tga(mapped));
	auto paletted = header;
	paletted[2] = 1;
	ENGINE_CHECK(!import_tga(paletted));
	auto deep = header;
	deep[16] = 16;
	ENGINE_CHECK(!import_tga(deep));
	auto mirrored = header;
	mirrored[17] = 0x30;
	ENGINE_CHECK(!import_tga(mirrored));
	auto empty = header;
	empty[12] = 0;
	ENGINE_CHECK(!import_tga(empty));
	// RLE run of 3 pixels in a 1x1 image.
	auto overrun = header;
	overrun[2] = 10;
	overrun.insert(overrun.end(), {0x82, 1, 2, 3});
	ENGINE_CHECK(import_tga(overrun).error().message.find("overruns") != std::string::npos);
	ImportLimits small;
	small.max_texture_dimension = 4;
	ENGINE_CHECK(import_tga(read_bytes(editor_root / "textures/checker.tga"), {}, small).error().code == ErrorCode::InvalidArgument);
}

ENGINE_TEST(ppm_decodes_and_rejects_bad_headers)
{
	ImportSettings linear;
	linear.texture_srgb = false;
	auto tex = import_ppm(read_bytes(editor_root / "textures/gradient.ppm"), linear);
	ENGINE_REQUIRE(static_cast<bool>(tex));
	const TextureData& t = tex.value();
	ENGINE_CHECK_EQ(t.width, 4u);
	ENGINE_CHECK_EQ(t.height, 2u);
	ENGINE_CHECK(!t.srgb);
	ENGINE_CHECK(pixel(t, 0, 0) == (Rgba{0, 0, 64, 255}));
	ENGINE_CHECK(pixel(t, 3, 0) == (Rgba{255, 0, 64, 255}));
	ENGINE_CHECK(pixel(t, 0, 1) == (Rgba{0, 255, 64, 255}));

	ENGINE_CHECK(!import_ppm(read_bytes(invalid_root / "bad_maxval.ppm")));
	const auto bytes = [](std::string_view s) { return std::vector<std::uint8_t>(s.begin(), s.end()); };
	ENGINE_CHECK(!import_ppm(bytes("P3\n1 1\n255\n0 0 0\n")));
	ENGINE_CHECK(!import_ppm(bytes("P6\n1 1\n255\n\x01\x02")));
	ENGINE_CHECK(!import_ppm(bytes("P6\n1 1\n255\n\x01\x02\x03\x04")));
	ENGINE_CHECK(!import_ppm(bytes("P6\n1 x\n255\n\x01\x02\x03")));
	ENGINE_CHECK(static_cast<bool>(import_ppm(bytes("P6 # c\n1 1 255\n\x01\x02\x03"))));
}

// ---- Metadata ----------------------------------------------------------------------------------

ENGINE_TEST(meta_files_parse_strictly_and_round_trip)
{
	auto meta = parse_meta("# c\nversion = 1\nid = 6a1f0c3e9b2d4a01\nmesh.scale = 0.01\ntexture.srgb = false\n");
	ENGINE_REQUIRE(static_cast<bool>(meta));
	ENGINE_CHECK(meta.value().id == AssetId{0x6a1f0c3e9b2d4a01ull});
	ENGINE_CHECK_EQ(meta.value().settings.mesh_scale, 0.01f);
	ENGINE_CHECK(!meta.value().settings.texture_srgb);

	auto again = parse_meta(write_meta(meta.value()));
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value().id == meta.value().id);
	ENGINE_CHECK(again.value().settings == meta.value().settings);

	for (const std::string_view bad : {"", "id = 6a1f0c3e9b2d4a01\n", "version = 2\n", "version = 1\nversion = 1\n",
			 "version = 1\ncolour = red\n", "version = 1\nid = 0000000000000000\n", "version = 1\nmesh.scale = -1\n",
			 "version = 1\ntexture.srgb = yes\n", "version 1\n"}) {
		ENGINE_CHECK(!parse_meta(bad));
	}
}

// ---- Database ----------------------------------------------------------------------------------

ENGINE_TEST(database_catalogues_editor_test_assets)
{
	AssetDatabase db = open_scanned(editor_root);
	ENGINE_CHECK(db.issues().empty());
	const auto all = db.assets();
	ENGINE_REQUIRE(all.size() == 5);
	ENGINE_CHECK_EQ(all[0].path, std::string("meshes/cube.obj"));
	ENGINE_CHECK_EQ(all[4].path, std::string("textures/gradient.ppm"));

	const auto cube = db.find("meshes/cube.obj");
	ENGINE_REQUIRE(cube.has_value());
	ENGINE_CHECK(cube->id == AssetId{0x6a1f0c3e9b2d4a01ull}); // From the sidecar.
	ENGINE_CHECK(cube->has_meta);
	ENGINE_CHECK(cube->type == AssetType::Mesh);
	const auto triangle = db.find("meshes\\triangle.obj");
	ENGINE_REQUIRE(triangle.has_value());
	ENGINE_CHECK(triangle->id == asset_id_from_path("meshes/triangle.obj")); // Path-derived.
	ENGINE_CHECK(!triangle->has_meta);
	ENGINE_CHECK(!db.find("./textures/gradient.ppm")->settings.texture_srgb);
	ENGINE_CHECK(db.find(AssetId{0x3c9d2e7f10a45b02ull})->path == "textures/checker.tga");
	ENGINE_CHECK(!db.find("../editor/meshes/cube.obj").has_value());
	ENGINE_CHECK(db.validate_all().empty());
}

ENGINE_TEST(database_caches_reloads_and_unloads)
{
	AssetDatabase db = open_scanned(editor_root);
	const AssetId cube{0x6a1f0c3e9b2d4a01ull};
	ENGINE_CHECK(db.state(cube) == AssetState::Unloaded);

	auto first = db.load_mesh(cube);
	ENGINE_REQUIRE(static_cast<bool>(first));
	ENGINE_CHECK(db.state(cube) == AssetState::Loaded);
	ENGINE_CHECK_EQ(first.value().revision, 1u);
	auto second = db.load_mesh(cube);
	ENGINE_REQUIRE(static_cast<bool>(second));
	ENGINE_CHECK(first.value().data == second.value().data); // Cached, not re-imported.
	ENGINE_CHECK_EQ(db.cached_count(), std::size_t{1});

	// Referenced from outside: not freed.
	ENGINE_CHECK_EQ(db.unload_unused(), std::size_t{0});
	ENGINE_REQUIRE(static_cast<bool>(db.reload(cube)));
	auto reloaded = db.load_mesh(cube);
	ENGINE_REQUIRE(static_cast<bool>(reloaded));
	ENGINE_CHECK_EQ(reloaded.value().revision, 2u);
	ENGINE_CHECK(reloaded.value().data != first.value().data);
	ENGINE_CHECK_EQ(first.value().data->vertices.size(), std::size_t{24}); // Old data stays valid for its holders.

	first = engine::fail(ErrorCode::Internal, "released");
	second = engine::fail(ErrorCode::Internal, "released");
	reloaded = engine::fail(ErrorCode::Internal, "released");
	ENGINE_CHECK_EQ(db.unload_unused(), std::size_t{1});
	ENGINE_CHECK_EQ(db.cached_count(), std::size_t{0});
	ENGINE_CHECK(db.state(cube) == AssetState::Unloaded);

	auto texture = db.load_texture(AssetId{0x3c9d2e7f10a45b02ull});
	ENGINE_REQUIRE(static_cast<bool>(texture));
	ENGINE_CHECK_EQ(texture.value().data->width, 8u);
}

ENGINE_TEST(database_reports_type_mismatch_and_unknown_ids)
{
	AssetDatabase db = open_scanned(editor_root);
	ENGINE_CHECK(db.load_texture(AssetId{0x6a1f0c3e9b2d4a01ull}).error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK(db.load_mesh(AssetId{0x1234ull}).error().code == ErrorCode::NotFound);
	ENGINE_CHECK(db.state(AssetId{0x1234ull}) == AssetState::Unknown);
	ENGINE_CHECK(db.reload(AssetId{0x1234ull}).error().code == ErrorCode::NotFound);
	ENGINE_CHECK(AssetDatabase::open(editor_root / "meshes/cube.obj").error().code == ErrorCode::NotFound);
	ENGINE_CHECK(AssetDatabase::open(fixtures / "does-not-exist").error().code == ErrorCode::NotFound);
}

ENGINE_TEST(database_detects_missing_assets)
{
	const fs::path root = scratch("missing");
	fs::copy(editor_root, root, fs::copy_options::recursive);
	AssetDatabase db = open_scanned(root);
	const AssetId cube{0x6a1f0c3e9b2d4a01ull};
	ENGINE_CHECK(db.find_missing().empty());

	fs::rename(root / "meshes/cube.obj", root / "cube.obj.bak");
	ENGINE_CHECK(db.find_missing() == std::vector<AssetId>{cube});
	ENGINE_CHECK(db.state(cube) == AssetState::Missing);
	const auto load = db.load_mesh(cube);
	ENGINE_REQUIRE(!load);
	ENGINE_CHECK(load.error().code == ErrorCode::NotFound);
	ENGINE_CHECK(load.error().message.find("meshes/cube.obj") != std::string::npos);

	fs::rename(root / "cube.obj.bak", root / "meshes/cube.obj");
	ENGINE_CHECK(db.find_missing().empty());
	ENGINE_CHECK(db.state(cube) == AssetState::Unloaded);
	ENGINE_CHECK(static_cast<bool>(db.load_mesh(cube)));
}

ENGINE_TEST(database_failed_import_recovers_after_fix)
{
	const fs::path root = scratch("failed");
	write_text(root / "broken.obj", "v 0 0 0\nf 1 2 3\n");
	AssetDatabase db = open_scanned(root);
	const AssetId id = db.find("broken.obj")->id;
	ENGINE_CHECK(db.load_mesh(id).error().code == ErrorCode::ParseError);
	ENGINE_CHECK(db.state(id) == AssetState::Failed);
	const auto failures = db.validate_all();
	ENGINE_REQUIRE(failures.size() == 1);
	ENGINE_CHECK_EQ(failures[0].path, std::string("broken.obj"));

	write_text(root / "broken.obj", triangle_obj);
	ENGINE_CHECK(static_cast<bool>(db.load_mesh(id)));
	ENGINE_CHECK(db.state(id) == AssetState::Loaded);
}

ENGINE_TEST(database_scan_reports_catalogue_problems)
{
	const fs::path root = scratch("issues");
	write_text(root / "a.obj", triangle_obj);
	write_text(root / "a.obj.meta", "version = 1\nid = 00000000000000aa\n");
	write_text(root / "b.obj", triangle_obj);
	write_text(root / "b.obj.meta", "version = 1\nid = 00000000000000aa\n"); // Same id as a.obj.
	write_text(root / "c.obj", triangle_obj);
	write_text(root / "c.obj.meta", "version = 1\nbogus = 1\n");
	write_text(root / "orphan.tga.meta", "version = 1\n");
	write_text(root / "picture.bmp", "not supported");
	write_text(root / "good/d.obj", triangle_obj);

	AssetDatabase db = open_scanned(root);
	const auto all = db.assets();
	ENGINE_REQUIRE(all.size() == 1);
	ENGINE_CHECK_EQ(all[0].path, std::string("good/d.obj"));

	const auto issues = db.issues();
	const auto has = [&](std::string_view path, std::string_view text) {
		return std::any_of(issues.begin(), issues.end(), [&](const AssetIssue& i) {
			return i.path == path && i.message.find(text) != std::string::npos;
		});
	};
	ENGINE_CHECK(has("a.obj", "more than one asset"));
	ENGINE_CHECK(has("b.obj", "more than one asset"));
	ENGINE_CHECK(has("c.obj.meta", "unknown key"));
	ENGINE_CHECK(has("orphan.tga.meta", "no matching asset"));
	ENGINE_CHECK(has("picture.bmp", "unsupported format"));
	ENGINE_CHECK_EQ(issues.size(), std::size_t{5});

	// Fixing the collision on disk and rescanning brings both assets back.
	write_text(root / "b.obj.meta", "version = 1\nid = 00000000000000bb\n");
	fs::remove(root / "c.obj.meta");
	ENGINE_REQUIRE(static_cast<bool>(db.scan()));
	ENGINE_CHECK_EQ(db.assets().size(), std::size_t{4});
	ENGINE_CHECK_EQ(db.issues().size(), std::size_t{2});
}

ENGINE_TEST(database_rescan_keeps_cache_for_unchanged_assets)
{
	const fs::path root = scratch("rescan");
	write_text(root / "keep.obj", triangle_obj);
	write_text(root / "settings.obj", triangle_obj);
	AssetDatabase db = open_scanned(root);
	const AssetId keep = db.find("keep.obj")->id;
	const AssetId settings = db.find("settings.obj")->id;
	auto kept = db.load_mesh(keep);
	ENGINE_REQUIRE(static_cast<bool>(db.load_mesh(settings)));

	write_text(root / "settings.obj.meta", "version = 1\nmesh.scale = 2\n");
	ENGINE_REQUIRE(static_cast<bool>(db.scan()));
	ENGINE_CHECK(db.state(keep) == AssetState::Loaded);
	ENGINE_CHECK(db.load_mesh(keep).value().data == kept.value().data);
	// Import settings changed: cached data is discarded and re-imported with the new scale.
	ENGINE_CHECK(db.state(settings) == AssetState::Unloaded);
	ENGINE_CHECK_EQ(db.load_mesh(settings).value().data->bounds.max[0], 2.0f);
}

ENGINE_TEST(database_detects_case_only_collisions_where_possible)
{
	const fs::path root = scratch("case");
	write_text(root / "Rock.obj", triangle_obj);
	// On case-insensitive filesystems (default Windows/macOS) the second name aliases the first,
	// so the collision cannot exist on disk and the scan must see a single asset.
	write_text(root / "rock.obj", triangle_obj);
	std::size_t files = 0;
	for (const auto& entry : fs::directory_iterator(root)) {
		(void)entry;
		++files;
	}
	AssetDatabase db = open_scanned(root);
	if (files == 1) {
		ENGINE_CHECK_EQ(db.assets().size(), std::size_t{1});
		ENGINE_CHECK(db.issues().empty());
	} else {
		ENGINE_CHECK(db.assets().empty());
		ENGINE_CHECK_EQ(db.issues().size(), std::size_t{2});
	}
}

// ---- GLB ---------------------------------------------------------------------------------------

ENGINE_TEST(glb_imports_geometry_material_and_transform)
{
	if (!gltf_import_available()) {
		ENGINE_CHECK(!import_glb(triangle_glb()));
		return;
	}
	const auto result = import_glb(triangle_glb());
	ENGINE_REQUIRE(static_cast<bool>(result));
	const MeshData& mesh = result.value();
	ENGINE_REQUIRE(mesh.vertices.size() == 3);
	ENGINE_CHECK_EQ(mesh.indices.size(), std::size_t{3});
	ENGINE_CHECK_EQ(mesh.vertices[1].position[0], 2.0f); // The node's translation is baked in.
	ENGINE_CHECK_EQ(mesh.bounds.min[0], 1.0f);
	ENGINE_CHECK_EQ(mesh.bounds.max[0], 2.0f);
	ENGINE_CHECK_EQ(mesh.bounds.max[1], 1.0f);
	ENGINE_CHECK(mesh.generated_normals);
	ENGINE_CHECK(mesh.missing_uvs);
	ENGINE_CHECK_EQ(mesh.vertices[0].normal[2], 1.0f); // Counter-clockwise from +Z.
	ENGINE_REQUIRE(mesh.submeshes.size() == 1);
	ENGINE_CHECK_EQ(mesh.submeshes[0].index_count, 3u);
	const MeshMaterial& material = mesh.submeshes[0].material;
	ENGINE_CHECK_EQ(material.base_color[0], 0.5f);
	ENGINE_CHECK_EQ(material.base_color[2], 0.125f);
	ENGINE_CHECK_EQ(material.roughness, 0.4f);
	ENGINE_CHECK_EQ(material.metallic, 0.2f);
	ENGINE_CHECK_EQ(material.image, -1);
	ENGINE_CHECK(mesh.warnings.empty());

	ImportSettings scaled;
	scaled.mesh_scale = 2.0f;
	ENGINE_CHECK_EQ(import_glb(triangle_glb(), scaled).value().bounds.max[0], 4.0f);
}

ENGINE_TEST(glb_mirroring_node_keeps_front_faces)
{
	if (!gltf_import_available()) {
		return;
	}
	GlbSpec spec;
	spec.node = R"("scale":[-1,1,1])";
	const auto result = import_glb(triangle_glb(spec));
	ENGINE_REQUIRE(static_cast<bool>(result));
	const MeshData& mesh = result.value();
	ENGINE_CHECK_EQ(mesh.vertices[1].position[0], -1.0f);
	ENGINE_CHECK_EQ(mesh.indices[1], 2u); // Winding swapped back to counter-clockwise from +Z.
	ENGINE_CHECK_EQ(mesh.indices[2], 1u);
	ENGINE_CHECK_EQ(mesh.vertices[0].normal[2], 1.0f);
}

ENGINE_TEST(glb_embedded_images_are_decoded_top_row_first)
{
	if (!gltf_import_available()) {
		return;
	}
	const Rgba red{255, 0, 0, 255}, blue{0, 0, 255, 255};
	const std::vector<std::uint8_t> png = make_png(1, 2, {red, blue});

	// Stored as a data URI.
	GlbSpec spec;
	spec.material = R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0}})";
	spec.extra = R"(,"textures":[{"source":0}],"images":[{"mimeType":"image/png","uri":"data:image/png;base64,)" + base64(png) + R"("}])";
	const auto inlined = import_glb(triangle_glb(spec));
	ENGINE_REQUIRE(static_cast<bool>(inlined));
	ENGINE_REQUIRE(inlined.value().images.size() == 1);
	ENGINE_CHECK_EQ(inlined.value().submeshes[0].material.image, 0);
	const TextureData& image = *inlined.value().images[0];
	ENGINE_CHECK_EQ(image.width, 1u);
	ENGINE_CHECK_EQ(image.height, 2u);
	ENGINE_CHECK(image.srgb);
	ENGINE_CHECK(pixel(image, 0, 0) == red);
	ENGINE_CHECK(pixel(image, 0, 1) == blue);

	// Stored in the binary chunk.
	std::vector<std::uint8_t> bin;
	append_floats(bin, {0, 0, 0, 1, 0, 0, 0, 1, 0});
	bin.insert(bin.end(), {0, 0, 1, 0, 2, 0, 0, 0});
	const std::size_t offset = bin.size();
	bin.insert(bin.end(), png.begin(), png.end());
	const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
		R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
		R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],)"
		R"("textures":[{"source":0}],"images":[{"mimeType":"image/png","bufferView":2}],)"
		R"("buffers":[{"byteLength":)" + std::to_string(bin.size()) + R"(}],)"
		R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6},)"
		R"({"buffer":0,"byteOffset":)" + std::to_string(offset) + R"(,"byteLength":)" + std::to_string(png.size()) + R"(}],)"
		R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
		R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
	const auto chunk = import_glb(make_glb(json, bin));
	ENGINE_REQUIRE(static_cast<bool>(chunk));
	ENGINE_REQUIRE(chunk.value().images.size() == 1);
	ENGINE_CHECK(pixel(*chunk.value().images[0], 0, 1) == blue);

	// A corrupt embedded image fails the import instead of rendering untextured.
	GlbSpec corrupt = spec;
	corrupt.extra = R"(,"textures":[{"source":0}],"images":[{"mimeType":"image/png","uri":"data:image/png;base64,AAAAAAAA"}])";
	check_glb_error(triangle_glb(corrupt), "image failed to load");
}

ENGINE_TEST(glb_reports_ignored_features)
{
	if (!gltf_import_available()) {
		return;
	}
	GlbSpec spec;
	spec.extra = R"(,"animations":[{"channels":[],"samplers":[]}],"skins":[{"joints":[0]}],"cameras":[{"type":"perspective","perspective":{"yfov":1,"znear":1}}])";
	spec.material = R"("alphaMode":"BLEND")";
	const auto result = import_glb(triangle_glb(spec));
	ENGINE_REQUIRE(static_cast<bool>(result));
	// Since Milestone 5 skins and animations are read; this skin skins nothing and the animation moves nothing.
	ENGINE_CHECK(has_warning(result.value(), "skins that no mesh"));
	ENGINE_CHECK(has_warning(result.value(), "animations that move nothing"));
	ENGINE_CHECK(result.value().skin.empty());
	ENGINE_CHECK(result.value().clips.empty());
	ENGINE_CHECK(has_warning(result.value(), "cameras"));
	ENGINE_CHECK(result.value().submeshes[0].material.alpha_mode == AlphaMode::Blend); // Kept since Milestone 4, no longer a warning.
}

ENGINE_TEST(glb_keeps_alpha_sides_and_factors)
{
	if (!gltf_import_available()) {
		return;
	}
	GlbSpec spec;
	spec.material = R"("alphaMode":"MASK","alphaCutoff":0.25,"doubleSided":true,"emissiveFactor":[0.5,0.25,1])";
	const auto result = import_glb(triangle_glb(spec));
	ENGINE_REQUIRE(static_cast<bool>(result));
	const MeshMaterial& m = result.value().submeshes[0].material;
	ENGINE_CHECK(m.alpha_mode == AlphaMode::Mask);
	ENGINE_CHECK_EQ(m.alpha_cutoff, 0.25f);
	ENGINE_CHECK(m.double_sided);
	ENGINE_CHECK_EQ(m.emissive[0], 0.5f);
	ENGINE_CHECK_EQ(m.emissive[2], 1.0f);
	ENGINE_CHECK_EQ(m.normal_image, -1);
}

ENGINE_TEST(glb_maps_use_the_color_space_of_their_slot)
{
	if (!gltf_import_available()) {
		return;
	}
	// One image in a color slot and a data slot: decoded twice, once for each color space.
	const auto png = make_png(1, 1, {Rgba{255, 255, 255, 255}});
	GlbSpec spec;
	spec.material = R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}},"normalTexture":{"index":0,"scale":0.5},"occlusionTexture":{"index":0,"strength":0.25},"emissiveTexture":{"index":0})";
	spec.extra = ",\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"data:image/png;base64," + base64(png) + "\"}]";
	const auto result = import_glb(triangle_glb(spec));
	ENGINE_REQUIRE(static_cast<bool>(result));
	const MeshData& mesh = result.value();
	const MeshMaterial& m = mesh.submeshes[0].material;
	ENGINE_CHECK_EQ(mesh.images.size(), std::size_t{2});
	ENGINE_CHECK(m.image >= 0 && mesh.images[static_cast<std::size_t>(m.image)]->srgb);
	ENGINE_CHECK(m.emissive_image == m.image);
	ENGINE_CHECK(m.normal_image >= 0 && !mesh.images[static_cast<std::size_t>(m.normal_image)]->srgb);
	ENGINE_CHECK(m.metallic_roughness_image == m.normal_image && m.occlusion_image == m.normal_image);
	ENGINE_CHECK_EQ(m.normal_scale, 0.5f);
	ENGINE_CHECK_EQ(m.occlusion_strength, 0.25f);
	ENGINE_CHECK(mesh.warnings.empty());
}

ENGINE_TEST(glb_survives_a_broken_secondary_map)
{
	if (!gltf_import_available()) {
		return;
	}
	GlbSpec spec;
	spec.material = R"("normalTexture":{"index":0})";
	spec.extra = R"(,"textures":[{"source":0}],"images":[{"uri":"data:image/png;base64,AAAA"}])";
	const auto result = import_glb(triangle_glb(spec));
	ENGINE_REQUIRE(static_cast<bool>(result)); // The model still draws; only the map is lost.
	ENGINE_CHECK_EQ(result.value().submeshes[0].material.normal_image, -1);
	ENGINE_CHECK(has_warning(result.value(), "normal map skipped"));
}

// ---- Tangents ----------------------------------------------------------------------------------

ENGINE_TEST(tangents_follow_u_and_the_bitangent_points_at_the_image_top)
{
	// A quad in XY facing +Z, with +U along +X and +V (towards the image's last row) along -Y.
	MeshData mesh;
	for (const auto& [p, uv] : std::vector<std::pair<std::array<float, 3>, std::array<float, 2>>>{
			 {{0, 1, 0}, {0, 0}}, {{1, 1, 0}, {1, 0}}, {{1, 0, 0}, {1, 1}}, {{0, 0, 0}, {0, 1}}}) {
		MeshVertex v;
		v.position = p;
		v.uv = uv;
		v.normal = {0, 0, 1};
		mesh.vertices.push_back(v);
	}
	mesh.indices = {0, 3, 2, 0, 2, 1};
	compute_tangents(mesh, 0, 6);
	for (const MeshVertex& v : mesh.vertices) {
		ENGINE_CHECK_NEAR(v.tangent[0], 1.0f, 1e-5f);
		ENGINE_CHECK_NEAR(v.tangent[1], 0.0f, 1e-5f);
		// bitangent = cross(n, t) * w; cross(+Z, +X) = +Y, and +Y is the image's top here.
		ENGINE_CHECK_EQ(v.tangent[3], 1.0f);
	}
	// Mirror the texture's vertical direction: the handedness flips.
	for (MeshVertex& v : mesh.vertices) {
		v.uv[1] = 1 - v.uv[1];
	}
	compute_tangents(mesh, 0, 6);
	ENGINE_CHECK_EQ(mesh.vertices[0].tangent[3], -1.0f);
}

ENGINE_TEST(tangents_without_usable_uvs_are_still_a_valid_frame)
{
	MeshData mesh;
	for (const auto& p : std::vector<std::array<float, 3>>{{0, 0, 0}, {1, 0, 0}, {0, 0, -1}}) {
		MeshVertex v;
		v.position = p;
		v.normal = {0, 1, 0};
		mesh.vertices.push_back(v);
	}
	mesh.indices = {0, 1, 2};
	compute_tangents(mesh, 0, 3);
	const auto& t = mesh.vertices[0].tangent;
	ENGINE_CHECK_NEAR(t[0] * t[0] + t[1] * t[1] + t[2] * t[2], 1.0f, 1e-5f);
	ENGINE_CHECK_NEAR(t[1], 0.0f, 1e-5f); // Perpendicular to the normal.
}

ENGINE_TEST(obj_import_fills_tangents)
{
	const auto mesh = import_obj("v 0 0 0\nv 1 0 0\nv 1 1 0\nvt 0 1\nvt 1 1\nvt 1 0\nf 1/1 2/2 3/3\n");
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	ENGINE_CHECK_NEAR(mesh.value().vertices[0].tangent[0], 1.0f, 1e-5f);
}

// ---- Material assets ---------------------------------------------------------------------------

ENGINE_TEST(material_text_round_trips_exactly)
{
	MaterialData m;
	m.base_color = {0.1, 0.2, 0.30000000000000004, 0.5};
	m.metallic = 0.25;
	m.roughness = 0.75;
	m.emissive = {1, 0.5, 0};
	m.emissive_strength = 12.5;
	m.normal_scale = 0.5;
	m.occlusion_strength = 0.125;
	m.alpha_mode = AlphaMode::Mask;
	m.alpha_cutoff = 0.25;
	m.double_sided = true;
	m.uv_scale = {4, 2};
	m.base_color_map = {AssetId{1}, "textures/a b.png"};
	m.normal_map = {AssetId{0xffff}, "textures/quote\"d.png"};
	const std::string text = write_material(m);
	const auto parsed = parse_material(text);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	ENGINE_CHECK(parsed.value() == m);
	ENGINE_CHECK_EQ(write_material(parsed.value()), text);
	// Every key is optional.
	const auto plain = parse_material("ENGINE_MATERIAL 1\n");
	ENGINE_REQUIRE(static_cast<bool>(plain));
	ENGINE_CHECK(plain.value() == MaterialData{});
}

ENGINE_TEST(material_parser_rejects_malformed_text)
{
	for (const char* text : {"", "ENGINE_MATERIAL 2\n", "MATERIAL 1\n", "ENGINE_MATERIAL 1\nnope 1\n", "ENGINE_MATERIAL 1\nmetallic\n",
			 "ENGINE_MATERIAL 1\nmetallic 2\n", "ENGINE_MATERIAL 1\nmetallic -1\n", "ENGINE_MATERIAL 1\nmetallic nan\n", "ENGINE_MATERIAL 1\nmetallic 1 1\n",
			 "ENGINE_MATERIAL 1\nroughness 0.5\nroughness 0.5\n", "ENGINE_MATERIAL 1\nbase_color 1 1 1\n", "ENGINE_MATERIAL 1\nbase_color 1 1 1 2\n",
			 "ENGINE_MATERIAL 1\nalpha_mode glass\n", "ENGINE_MATERIAL 1\ndouble_sided 2\n", "ENGINE_MATERIAL 1\nuv_scale 0 1\n",
			 "ENGINE_MATERIAL 1\nemissive_strength -1\n", "ENGINE_MATERIAL 1\nnormal_map zz \"a\"\n", "ENGINE_MATERIAL 1\nnormal_map 0000000000000001\n",
			 "ENGINE_MATERIAL 1\nnormal_map 0000000000000001 \"open\n"}) {
		ENGINE_CHECK(!parse_material(text));
	}
}

ENGINE_TEST(material_assets_are_created_saved_and_reloaded)
{
	const fs::path root = scratch("materials");
	auto opened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(opened));
	AssetDatabase& db = opened.value();
	ENGINE_CHECK(!db.create_material("not_material.png", {}));
	MaterialData invalid;
	invalid.metallic = 5;
	ENGINE_CHECK(!db.create_material("materials/bad.material", invalid));
	ENGINE_CHECK(db.assets().empty());

	MaterialData m;
	m.roughness = 0.25;
	const auto id = db.create_material("materials/rust.material", m);
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK(fs::exists(root / "materials/rust.material") && fs::exists(root / "materials/rust.material.meta"));
	const auto second = db.create_material("materials/rust.material", m);
	ENGINE_REQUIRE(static_cast<bool>(second));
	ENGINE_CHECK(second.value() != id.value());
	const auto second_meta = db.find(second.value());
	ENGINE_CHECK_EQ(second_meta->path, std::string("materials/rust_1.material")); // A free name.
	const auto loaded = db.load_material(id.value());
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	ENGINE_CHECK_EQ(loaded.value().data->roughness, 0.25);
	const auto revision = loaded.value().revision;

	// Saving replaces the file, and the cache sees it without another read.
	m.roughness = 0.5;
	ENGINE_REQUIRE(static_cast<bool>(db.save_material(id.value(), m)));
	const auto saved = db.load_material(id.value());
	ENGINE_CHECK_EQ(saved.value().data->roughness, 0.5);
	ENGINE_CHECK(saved.value().revision > revision);
	ENGINE_CHECK(!db.save_material(id.value(), invalid));
	ENGINE_CHECK_EQ(db.load_material(id.value()).value().data->roughness, 0.5);
	ENGINE_CHECK(!db.save_material(AssetId{123}, m));

	// A new database, from the file: same ID, same value.
	auto reopened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(reopened));
	ENGINE_REQUIRE(static_cast<bool>(reopened.value().scan()));
	const auto from_disk = reopened.value().load_material(id.value());
	ENGINE_REQUIRE(static_cast<bool>(from_disk));
	ENGINE_CHECK(*from_disk.value().data == m);
	ENGINE_CHECK(reopened.value().find(id.value())->type == AssetType::Material);

	// A corrupt file fails its load, not the catalogue.
	{
		std::ofstream out(root / "materials/rust_1.material", std::ios::binary);
		out << "garbage";
	}
	ENGINE_REQUIRE(static_cast<bool>(reopened.value().scan()));
	ENGINE_CHECK(!reopened.value().load_material(second.value()));
	ENGINE_CHECK(reopened.value().state(second.value()) == AssetState::Failed);
	ENGINE_CHECK_EQ(reopened.value().validate_all().size(), std::size_t{1});
}

// ---- Environment images ------------------------------------------------------------------------

ENGINE_TEST(hdr_images_decode_and_must_be_equirectangular)
{
	if (!gltf_import_available()) {
		return;
	}
	const auto hdr = [](int width, int height) {
		std::string text = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " + std::to_string(height) + " +X " + std::to_string(width) + "\n";
		for (int i = 0; i < width * height; ++i) {
			text += "@ "; // 1.0, 0.5, 0.25 at exponent 1.
		}
		return std::vector<std::uint8_t>(text.begin(), text.end());
	};
	const auto good = import_hdr(hdr(4, 2));
	ENGINE_REQUIRE(static_cast<bool>(good));
	ENGINE_CHECK_EQ(good.value().width, 4u);
	ENGINE_CHECK_EQ(good.value().height, 2u);
	ENGINE_REQUIRE(good.value().pixels.size() == 24);
	ENGINE_CHECK(good.value().pixels[0] > good.value().pixels[1] && good.value().pixels[1] > good.value().pixels[2]);
	ENGINE_CHECK(!import_hdr(hdr(3, 2)));
	const std::string text = "not an hdr";
	ENGINE_CHECK(!import_hdr(std::vector<std::uint8_t>(text.begin(), text.end())));
}

// ---- Background import -------------------------------------------------------------------------

ENGINE_TEST(prepared_imports_land_in_the_cache_and_fail_cleanly)
{
	const fs::path root = scratch("prepare");
	const fs::path outside = scratch("prepare_source");
	fs::copy_file(editor_root / "meshes/cube.obj", outside / "cube.obj");
	{
		std::ofstream out(outside / "broken.obj", std::ios::binary);
		out << "v 0 0 0\nf 1 2 3\n";
	}
	auto opened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(opened));
	AssetDatabase& db = opened.value();

	// Decoding touches nothing: no database, no folder.
	const auto prepared = prepare_import(outside / "cube.obj");
	ENGINE_REQUIRE(static_cast<bool>(prepared));
	ENGINE_CHECK(prepared.value().mesh != nullptr);
	ENGINE_CHECK(!fs::exists(root / "cube.obj"));

	const auto id = db.commit_import(prepared.value());
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK(fs::exists(root / "cube.obj") && fs::exists(root / "cube.obj.meta"));
	ENGINE_CHECK(db.state(id.value()) == AssetState::Loaded);
	// No second decode: the cache holds what the worker made.
	ENGINE_CHECK(db.load_mesh(id.value()).value().data == prepared.value().mesh);

	const auto broken = prepare_import(outside / "broken.obj");
	ENGINE_CHECK(!broken);
	ENGINE_CHECK(broken.error().message.find("broken.obj") != std::string::npos);
	ENGINE_CHECK(!prepare_import(outside / "absent.obj"));
	ENGINE_CHECK(!prepare_import(fixtures / "tools/generate_textures.py"));
}

ENGINE_TEST(glb_rejects_invalid_and_unsupported_files)
{
	if (!gltf_import_available()) {
		return;
	}
	check_glb_error({}, "Invalid GLB");
	const std::string text = "solid not a glb";
	check_glb_error(std::vector<std::uint8_t>(text.begin(), text.end()), "Invalid GLB");
	auto truncated = triangle_glb();
	truncated.resize(truncated.size() - 20);
	check_glb_error(truncated, "Invalid GLB");

	GlbSpec bad_index;
	bad_index.last_index = 7;
	check_glb_error(triangle_glb(bad_index), "");

	GlbSpec no_position;
	no_position.primitive = R"("attributes":{"NORMAL":0},"indices":1)";
	check_glb_error(triangle_glb(no_position), "POSITION");

	GlbSpec external;
	external.buffer = R"("byteLength":44,"uri":"../../secret.bin")";
	check_glb_error(triangle_glb(external), "external file");

	GlbSpec required;
	required.extra = R"(,"extensionsUsed":["KHR_draco_mesh_compression"],"extensionsRequired":["KHR_draco_mesh_compression"])";
	check_glb_error(triangle_glb(required), "KHR_draco_mesh_compression");

	GlbSpec external_image;
	external_image.material = R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0}})";
	external_image.extra = R"(,"textures":[{"source":0}],"images":[{"uri":"../../photo.png"}])";
	check_glb_error(triangle_glb(external_image), "external file");

	GlbSpec lines;
	lines.primitive = R"("attributes":{"POSITION":0},"indices":1,"mode":1)";
	check_glb_error(triangle_glb(lines), "no triangles");

	ImportLimits small;
	small.max_vertices = 2;
	check_glb_error(triangle_glb(), "limit", small);
	small = {};
	small.max_source_bytes = 16;
	check_glb_error(triangle_glb(), "size limit", small);
}

// Real files shipped with Filament, when the dependency tree is present.
ENGINE_TEST(glb_real_models)
{
	if (!gltf_import_available()) {
		return;
	}
	const fs::path box = models / "third_party/cgltf/fuzz/data/Box.glb";
	if (fs::exists(box)) {
		const auto mesh = import_glb(read_bytes(box));
		ENGINE_REQUIRE(static_cast<bool>(mesh));
		ENGINE_CHECK_EQ(mesh.value().vertices.size(), std::size_t{24});
		ENGINE_CHECK_EQ(mesh.value().indices.size(), std::size_t{36});
		ENGINE_CHECK_EQ(mesh.value().bounds.max[0], 0.5f);
	}
	const fs::path helmet = models / "third_party/models/DamagedHelmet/DamagedHelmet.glb";
	if (fs::exists(helmet)) {
		const auto mesh = import_glb(read_bytes(helmet));
		ENGINE_REQUIRE(static_cast<bool>(mesh));
		ENGINE_CHECK_EQ(mesh.value().submeshes.size(), std::size_t{1});
		const MeshMaterial& m = mesh.value().submeshes[0].material;
		ENGINE_REQUIRE(m.image >= 0 && m.metallic_roughness_image >= 0 && m.normal_image >= 0 && m.occlusion_image >= 0 && m.emissive_image >= 0);
		ENGINE_CHECK_EQ(mesh.value().images[static_cast<std::size_t>(m.image)]->width, 2048u);
		ENGINE_CHECK(mesh.value().images[static_cast<std::size_t>(m.image)]->srgb);
		ENGINE_CHECK(mesh.value().images[static_cast<std::size_t>(m.emissive_image)]->srgb);
		ENGINE_CHECK(!mesh.value().images[static_cast<std::size_t>(m.normal_image)]->srgb);
		ENGINE_CHECK(!mesh.value().images[static_cast<std::size_t>(m.metallic_roughness_image)]->srgb);
		ENGINE_CHECK(!mesh.value().missing_uvs);
		ENGINE_CHECK(!mesh.value().generated_normals);
		ENGINE_CHECK(mesh.value().warnings.empty());
		// The sample's other all-maps model, when present, is checked the same way by the editor's render test.
	}
	const fs::path fox = models / "third_party/models/Fox/Fox.glb";
	if (fs::exists(fox)) {
		const auto mesh = import_glb(read_bytes(fox));
		ENGINE_REQUIRE(static_cast<bool>(mesh));
		// Its skeleton and clips are checked in skin_tests.cpp.
		ENGINE_CHECK(!mesh.value().skin.empty());
		ENGINE_CHECK_EQ(mesh.value().clips.size(), std::size_t{3});
	}
	const fs::path webp = models / "third_party/models/DamagedHelmet/DamagedHelmetWebp.glb";
	if (fs::exists(webp)) {
		check_glb_error(read_bytes(webp), "webp");
	}
	// Its only defect is in a morph target, which is not read: the base shape imports and the loss is reported.
	const fs::path bad_target = models / "libs/gltfio/test/data/invalid_accessor_type.glb";
	if (fs::exists(bad_target)) {
		const auto mesh = import_glb(read_bytes(bad_target));
		ENGINE_REQUIRE(static_cast<bool>(mesh));
		ENGINE_CHECK(has_warning(mesh.value(), "morph targets"));
	}
}

// The sample's freely licensed model: every map it has arrives.
ENGINE_TEST(glb_sample_model_keeps_all_its_maps)
{
	if (!gltf_import_available()) {
		return;
	}
	const fs::path bottle = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter/Assets/models/WaterBottle.glb";
	const auto mesh = import_glb(read_bytes(bottle));
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	const MeshMaterial& m = mesh.value().submeshes.at(0).material;
	ENGINE_CHECK(m.image >= 0 && m.metallic_roughness_image >= 0 && m.normal_image >= 0 && m.occlusion_image >= 0 && m.emissive_image >= 0);
	ENGINE_CHECK(!mesh.value().missing_uvs);
	ENGINE_CHECK(mesh.value().warnings.empty());
	// Its file provides tangents; they are unit length and perpendicular to the normals.
	const MeshVertex& v = mesh.value().vertices.at(0);
	ENGINE_CHECK_NEAR(v.tangent[0] * v.tangent[0] + v.tangent[1] * v.tangent[1] + v.tangent[2] * v.tangent[2], 1.0f, 1e-3f);
	ENGINE_CHECK_NEAR(v.tangent[0] * v.normal[0] + v.tangent[1] * v.normal[1] + v.tangent[2] * v.normal[2], 0.0f, 1e-2f);
	ENGINE_CHECK(v.tangent[3] == 1.0f || v.tangent[3] == -1.0f);
}

// ---- PNG and JPEG ------------------------------------------------------------------------------

ENGINE_TEST(png_decodes_rgba_top_row_first)
{
	if (!gltf_import_available()) {
		ENGINE_CHECK(!import_image(make_png(1, 1, {white})));
		return;
	}
	const Rgba red{255, 0, 0, 255}, translucent{1, 2, 3, 4};
	ImportSettings linear;
	linear.texture_srgb = false;
	const auto result = import_image(make_png(2, 1, {red, translucent}), linear);
	ENGINE_REQUIRE(static_cast<bool>(result));
	ENGINE_CHECK_EQ(result.value().width, 2u);
	ENGINE_CHECK_EQ(result.value().height, 1u);
	ENGINE_CHECK(!result.value().srgb);
	ENGINE_CHECK(pixel(result.value(), 0, 0) == red);
	ENGINE_CHECK(pixel(result.value(), 1, 0) == translucent);
}

ENGINE_TEST(jpeg_decodes)
{
	if (!gltf_import_available()) {
		return;
	}
	const auto result = import_image(read_bytes(fixtures / "images/two_tone.jpg"));
	ENGINE_REQUIRE(static_cast<bool>(result));
	const TextureData& image = result.value();
	ENGINE_CHECK_EQ(image.width, 16u);
	ENGINE_CHECK_EQ(image.height, 16u);
	const Rgba top = pixel(image, 8, 2), bottom = pixel(image, 8, 13);
	ENGINE_CHECK(top[0] > 200 && top[2] < 60);    // Red.
	ENGINE_CHECK(bottom[2] > 200 && bottom[0] < 60); // Blue.
	ENGINE_CHECK_EQ(int{top[3]}, 255);
}

ENGINE_TEST(images_reject_corrupt_and_oversized_data)
{
	if (!gltf_import_available()) {
		return;
	}
	ENGINE_CHECK(!import_image({}));
	const std::string text = "plain text";
	ENGINE_CHECK(!import_image(std::vector<std::uint8_t>(text.begin(), text.end())));
	auto truncated = make_png(4, 4, std::vector<Rgba>(16, white));
	truncated.resize(30);
	ENGINE_CHECK(!import_image(truncated));
	ImportLimits small;
	small.max_texture_dimension = 2;
	const auto too_big = import_image(make_png(3, 1, {white, white, white}), {}, small);
	ENGINE_REQUIRE(!too_big);
	ENGINE_CHECK(too_big.error().message.find("dimension") != std::string::npos);
}

// ---- Importing files into a database -----------------------------------------------------------

ENGINE_TEST(import_file_copies_writes_a_stable_id_and_never_overwrites)
{
	const fs::path root = scratch("import_root");
	const fs::path outside = scratch("import_outside");
	write_text(outside / "tri.obj", triangle_obj);
	write_text(root / "other.obj", triangle_obj);
	AssetDatabase db = open_scanned(root);

	const auto first = db.import_file(outside / "tri.obj");
	ENGINE_REQUIRE(static_cast<bool>(first));
	ENGINE_CHECK(fs::exists(root / "tri.obj"));
	ENGINE_CHECK(fs::exists(root / "tri.obj.meta"));
	ENGINE_CHECK(db.state(first.value()) == AssetState::Loaded);
	ENGINE_CHECK(db.find(first.value())->path == "tri.obj");

	// The same name again gets a new file and a new id; the existing asset is untouched.
	const auto second = db.import_file(outside / "tri.obj");
	ENGINE_REQUIRE(static_cast<bool>(second));
	ENGINE_CHECK(second.value() != first.value());
	ENGINE_CHECK(db.find(second.value())->path == "tri_1.obj");
	ENGINE_CHECK(db.find(first.value()).has_value());

	// A file already under the root is not copied.
	const auto inside_root = db.import_file(root / "other.obj");
	ENGINE_REQUIRE(static_cast<bool>(inside_root));
	ENGINE_CHECK_EQ(db.assets().size(), std::size_t{3});

	// Ids survive a reopen: they come from the sidecar.
	AssetDatabase reopened = open_scanned(root);
	ENGINE_CHECK(reopened.find(first.value())->path == "tri.obj");
	ENGINE_CHECK(static_cast<bool>(reopened.load_mesh(second.value())));
}

// Scripts are catalogued and copied as they are; the scripting runtime reads and checks them (Milestone 6).
ENGINE_TEST(scripts_are_catalogued_and_imported_as_text)
{
	const fs::path root = scratch("script_root");
	const fs::path outside = scratch("script_outside");
	const std::string gate = "local Gate = {}\nreturn Gate\n";
	write_text(root / "Scripts" / "Gate.lua", gate);
	write_text(outside / "Door.lua", "this is not even Lua");
	AssetDatabase db = open_scanned(root);
	const auto found = db.find(std::string_view("Scripts/Gate.lua"));
	ENGINE_REQUIRE(found.has_value());
	ENGINE_CHECK(found->type == AssetType::Script);
	ENGINE_CHECK(db.validate_all().empty()); // Not compiled here: a broken script is the runtime's to report.

	const auto door = db.import_file(outside / "Door.lua");
	ENGINE_REQUIRE(static_cast<bool>(door));
	ENGINE_CHECK(fs::exists(root / "Door.lua"));
	ENGINE_CHECK(fs::exists(root / "Door.lua.meta"));
	ENGINE_CHECK(db.find(door.value())->type == AssetType::Script);
	ENGINE_CHECK_EQ(db.assets().size(), std::size_t{2});
	std::ifstream in(root / "Scripts" / "Gate.lua", std::ios::binary);
	const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	ENGINE_CHECK_EQ(text, gate);
}

ENGINE_TEST(import_file_reports_errors_and_leaves_nothing_behind)
{
	const fs::path root = scratch("import_bad_root");
	const fs::path outside = scratch("import_bad_outside");
	AssetDatabase db = open_scanned(root);
	const auto files_in_root = [&] { return std::distance(fs::directory_iterator(root), fs::directory_iterator()); };

	ENGINE_CHECK(db.import_file(outside / "absent.obj").error().code == ErrorCode::NotFound);

	write_text(outside / "photo.bmp", "bm");
	const auto bmp = db.import_file(outside / "photo.bmp");
	ENGINE_REQUIRE(!bmp);
	ENGINE_CHECK(bmp.error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK(bmp.error().message.find("unsupported file type '.bmp'") != std::string::npos);
	ENGINE_CHECK(bmp.error().message.find(".glb") != std::string::npos);

	write_text(outside / "model.gltf", "{}");
	const auto gltf = db.import_file(outside / "model.gltf");
	ENGINE_REQUIRE(!gltf);
	ENGINE_CHECK(gltf.error().message.find("self-contained .glb") != std::string::npos);

	write_text(outside / "broken.obj", "v 0 0 0\nf 1 2 3\n");
	const auto broken = db.import_file(outside / "broken.obj");
	ENGINE_REQUIRE(!broken);
	ENGINE_CHECK(broken.error().message.find("broken.obj") != std::string::npos);

	ENGINE_CHECK_EQ(files_in_root(), std::ptrdiff_t{0});
	ENGINE_CHECK(db.assets().empty());
	ENGINE_CHECK(db.issues().empty());
}

ENGINE_TEST(import_file_handles_glb_and_png_through_the_database)
{
	if (!gltf_import_available()) {
		return;
	}
	const fs::path root = scratch("import_glb_root");
	const fs::path outside = scratch("import_glb_outside");
	const auto write_bytes = [](const fs::path& path, const std::vector<std::uint8_t>& bytes) {
		write_text(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
	};
	write_bytes(outside / "tri.glb", triangle_glb());
	write_bytes(outside / "two.png", make_png(1, 2, {white, white}));
	write_text(outside / "fake.glb", "not a model");
	AssetDatabase db = open_scanned(root);

	const auto mesh = db.import_file(outside / "tri.glb");
	ENGINE_REQUIRE(static_cast<bool>(mesh));
	const auto loaded = db.load_mesh(mesh.value());
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	ENGINE_CHECK_EQ(loaded.value().data->submeshes.size(), std::size_t{1});

	const auto texture = db.import_file(outside / "two.png");
	ENGINE_REQUIRE(static_cast<bool>(texture));
	ENGINE_CHECK_EQ(db.load_texture(texture.value()).value().data->height, 2u);

	const auto fake = db.import_file(outside / "fake.glb");
	ENGINE_REQUIRE(!fake);
	ENGINE_CHECK(!fs::exists(root / "fake.glb"));
	ENGINE_CHECK(!fs::exists(root / "fake.glb.meta"));
}

// ---- Particle effects (.effect) -------------------------------------------------------------------

ENGINE_TEST(effect_text_round_trips_exactly)
{
	EffectData e;
	e.duration = 0.25;
	e.rate = 0;
	e.burst = 40;
	e.lifetime = {0.1, 0.30000000000000004};
	e.speed = {4, 12};
	e.cone_degrees = 180;
	e.spawn_radius = 0.05;
	e.acceleration = {0, -4.5, 1};
	e.drag = 2;
	e.spin_degrees = {-90, 90};
	e.stretch = 0.04;
	e.size = {{0, 0.02}, {0.5, 0.05}, {1, 0}};
	e.color = {{0, {1, 0.8, 0.4, 1}}, {1, {1, 0.2, 0, 0}}};
	e.emissive_strength = 8;
	e.blend = ParticleBlend::Alpha;
	e.texture = {AssetId{7}, "textures/smoke \"puff\".png"};
	e.collide_floor = true;
	e.floor_height = -0.5;
	e.bounce = 0.25;
	e.world_space = false;
	e.max_particles = 20000;
	const std::string text = write_effect(e);
	const auto parsed = parse_effect(text);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	ENGINE_CHECK(parsed.value() == e);
	ENGINE_CHECK_EQ(write_effect(parsed.value()), text);
	// Every key is optional.
	const auto plain = parse_effect("ENGINE_EFFECT 1\n");
	ENGINE_REQUIRE(static_cast<bool>(plain));
	ENGINE_CHECK(plain.value() == EffectData{});
	ENGINE_CHECK(asset_type_for("fx/Spark.EFFECT") == AssetType::Effect);
	ENGINE_CHECK_EQ(std::string(to_string(AssetType::Effect)), std::string("effect"));
}

ENGINE_TEST(the_documented_effect_example_is_what_the_writer_emits)
{
	std::ifstream doc(std::string(GAMEENGINE_TEST_ASSETS_DIR) + "/../../docs/architecture/006-scene-format.md");
	ENGINE_REQUIRE(static_cast<bool>(doc));
	std::string line, example;
	bool inside = false;
	while (std::getline(doc, line)) {
		if (line == "ENGINE_EFFECT 1") {
			inside = true;
		}
		if (inside) {
			if (line == "```") {
				break;
			}
			example += line + "\n";
		}
	}
	ENGINE_CHECK_EQ(example, write_effect(EffectData{}));
}

ENGINE_TEST(effect_parser_rejects_malformed_text)
{
	for (const char* text : {"", "ENGINE_EFFECT 2\n", "ENGINE_MATERIAL 1\n", "ENGINE_EFFECT 1\nnope 1\n", "ENGINE_EFFECT 1\nduration 0\n",
			 "ENGINE_EFFECT 1\nduration 1\nduration 1\n", "ENGINE_EFFECT 1\nrate -1\n", "ENGINE_EFFECT 1\nburst 1.5\n", "ENGINE_EFFECT 1\nburst 20001\n",
			 "ENGINE_EFFECT 1\nlifetime 0 1\n", "ENGINE_EFFECT 1\nlifetime 2 1\n", "ENGINE_EFFECT 1\nspeed 3 2\n", "ENGINE_EFFECT 1\nspeed 1\n",
			 "ENGINE_EFFECT 1\ncone 181\n", "ENGINE_EFFECT 1\nacceleration 0 nan 0\n", "ENGINE_EFFECT 1\ndrag -1\n", "ENGINE_EFFECT 1\nspin 10 -10\n",
			 "ENGINE_EFFECT 1\nsize\n", "ENGINE_EFFECT 1\nsize 0 1 0 2\n", "ENGINE_EFFECT 1\nsize 0 1 1.5 2\n", "ENGINE_EFFECT 1\nsize 0 1 1\n",
			 "ENGINE_EFFECT 1\nsize 0 1 0.1 1 0.2 1 0.3 1 0.4 1 0.5 1 0.6 1 0.7 1 0.8 1\n", "ENGINE_EFFECT 1\ncolor 0 1 1 1\n",
			 "ENGINE_EFFECT 1\ncolor 0 1 1 2 1\n", "ENGINE_EFFECT 1\nblend glow\n", "ENGINE_EFFECT 1\ntexture 0000000000000001\n",
			 "ENGINE_EFFECT 1\ntexture zz \"a\"\n", "ENGINE_EFFECT 1\ncollide_floor 2\n", "ENGINE_EFFECT 1\nbounce 1.5\n",
			 "ENGINE_EFFECT 1\nmax_particles 0\n", "ENGINE_EFFECT 1\nmax_particles 20001\n", "ENGINE_EFFECT 1\nemissive_strength -1\n"}) {
		ENGINE_CHECK(!parse_effect(text));
	}
}

ENGINE_TEST(effect_assets_are_created_saved_and_reloaded)
{
	const fs::path root = scratch("effects");
	auto opened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(opened));
	AssetDatabase& db = opened.value();
	ENGINE_CHECK(!db.create_effect("effects/wrong.material", {}));
	EffectData invalid;
	invalid.max_particles = 0;
	ENGINE_CHECK(!db.create_effect("effects/bad.effect", invalid));
	ENGINE_CHECK(db.assets().empty());

	EffectData e;
	e.rate = 12;
	const auto id = db.create_effect("effects/dust.effect", e);
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK(fs::exists(root / "effects/dust.effect") && fs::exists(root / "effects/dust.effect.meta"));
	ENGINE_CHECK(db.find(id.value())->type == AssetType::Effect);
	const auto loaded = db.load_effect(id.value());
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	ENGINE_CHECK_EQ(loaded.value().data->rate, 12.0);
	const auto revision = loaded.value().revision;
	ENGINE_CHECK(!db.load_material(id.value())); // The wrong type.

	e.rate = 48;
	ENGINE_REQUIRE(static_cast<bool>(db.save_effect(id.value(), e)));
	const auto saved = db.load_effect(id.value());
	ENGINE_CHECK_EQ(saved.value().data->rate, 48.0);
	ENGINE_CHECK(saved.value().revision > revision);
	ENGINE_CHECK(!db.save_effect(id.value(), invalid));
	ENGINE_CHECK(!db.save_effect(AssetId{123}, e));

	auto reopened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(reopened));
	ENGINE_REQUIRE(static_cast<bool>(reopened.value().scan()));
	const auto from_disk = reopened.value().load_effect(id.value());
	ENGINE_REQUIRE(static_cast<bool>(from_disk));
	ENGINE_CHECK(*from_disk.value().data == e);
	ENGINE_CHECK(reopened.value().validate_all().empty());

	// A corrupt file fails its load and validation, not the catalogue; dropping it frees the cache.
	{
		std::ofstream corrupt(root / "effects/dust.effect", std::ios::binary | std::ios::trunc);
		corrupt << "ENGINE_EFFECT 1\nrate many\n";
	}
	auto third = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(third) && static_cast<bool>(third.value().scan()));
	ENGINE_CHECK(third.value().find(id.value()).has_value());
	ENGINE_CHECK(!third.value().load_effect(id.value()));
	ENGINE_CHECK_EQ(third.value().validate_all().size(), std::size_t{1});
}

ENGINE_TEST(an_effect_file_is_prepared_and_imported_like_any_asset)
{
	const fs::path root = scratch("effect_import");
	const fs::path outside = scratch("effect_import_source");
	EffectData e;
	e.burst = 9;
	{
		std::ofstream file(outside / "sparks.effect", std::ios::binary);
		file << write_effect(e);
	}
	const auto prepared = prepare_import(outside / "sparks.effect");
	ENGINE_REQUIRE(static_cast<bool>(prepared));
	ENGINE_REQUIRE(prepared.value().effect != nullptr);
	ENGINE_CHECK_EQ(prepared.value().effect->burst, 9u);
	auto opened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(opened));
	const auto id = opened.value().commit_import(prepared.value());
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK_EQ(opened.value().load_effect(id.value()).value().data->burst, 9u);
}

// ---- Animation graphs (.animgraph, Milestone 11) -------------------------------------------------

namespace {

// The plan's example graph (MILESTONE_11_PLAN.md 2.1), with its comments.
const char* const example_animgraph = R"(ENGINE_ANIMGRAPH 1
param speed float 0 from character.speed            # horizontal m/s, fed each tick
param vertical_speed float 0 from character.vertical_speed
param grounded bool 1 from character.grounded
param air_time float 0 from character.air_time      # s since last grounded
param roll trigger                                   # set by Lua, used up by the transition that takes it
blend 0.2                                            # default crossfade, s
start idle

state idle clip "Idle_Loop" loop 1
state locomotion blend1d speed sync 1 loop 1         # a 1D blend space on a float parameter
point locomotion 0.3 "Walk_Loop" 1.4                 # <state> <param value> "<clip>" [playback speed]
point locomotion 3.5 "Jog_Fwd_Loop"
point locomotion 6.5 "Sprint_Loop"
state jump_start clip "Jump_Start" loop 0
state jump_loop  clip "Jump_Loop"  loop 1
state land       clip "Jump_Land"  loop 0
state roll       clip "Roll"       loop 0

# transition <from|any> <to> [blend s] [exit <s>|exit_ratio <0..1>] [when <cond> [and <cond>]...]
transition any roll blend 0.1 when roll and grounded
transition roll locomotion exit 1.1
transition idle locomotion when speed > 0.3
transition locomotion idle when speed <= 0.3
transition idle jump_loop when grounded == 0 and air_time >= 0.15
transition jump_loop land when grounded
transition land locomotion exit 0.35
transition idle jump_start when vertical_speed > 1
transition jump_start jump_loop exit_ratio 0.9
)";

// The message of a graph that does not parse; empty when it parses.
std::string animgraph_error(std::string_view text)
{
	const auto parsed = parse_animgraph(text);
	return parsed ? std::string() : parsed.error().message;
}

bool mentions(const std::string& message, std::string_view part)
{
	return message.find(part) != std::string::npos;
}

// A small valid graph to break one line of: line 2 onwards.
std::string small_graph(std::string_view extra)
{
	return std::string("ENGINE_ANIMGRAPH 1\nparam speed float 0\nparam on bool 0\nparam go trigger\nstart a\nstate a clip \"A\"\n"
		"state b clip \"B\" loop 0\ntransition a b when go\ntransition b a exit 1\n") + std::string(extra);
}

} // namespace

ENGINE_TEST(animgraph_text_is_read_with_its_comments)
{
	const auto parsed = parse_animgraph(example_animgraph);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	const AnimGraphData& g = parsed.value();
	ENGINE_CHECK_EQ(g.params.size(), std::size_t{5});
	ENGINE_CHECK(g.params[0] == (AnimGraphParam{"speed", AnimParamType::Float, 0.0, AnimParamSource::CharacterSpeed}));
	ENGINE_CHECK(g.params[2] == (AnimGraphParam{"grounded", AnimParamType::Bool, 1.0, AnimParamSource::CharacterGrounded}));
	ENGINE_CHECK(g.params[3].source == AnimParamSource::CharacterAirTime);
	ENGINE_CHECK(g.params[4] == (AnimGraphParam{"roll", AnimParamType::Trigger, 0.0, AnimParamSource::None}));
	ENGINE_CHECK_EQ(g.blend, 0.2);
	ENGINE_CHECK_EQ(g.start, std::string("idle"));
	ENGINE_REQUIRE(g.states.size() == 6);
	ENGINE_CHECK(g.states[0].kind == AnimStateKind::Clip && g.states[0].clip == "Idle_Loop" && g.states[0].loop);
	const AnimGraphState& locomotion = g.states[1];
	ENGINE_CHECK(locomotion.kind == AnimStateKind::Blend1D && locomotion.param == "speed" && locomotion.sync && locomotion.loop);
	ENGINE_REQUIRE(locomotion.points.size() == 3);
	ENGINE_CHECK(locomotion.points[0] == (AnimBlendPoint{0.3, "Walk_Loop", 1.4}));
	ENGINE_CHECK(locomotion.points[2] == (AnimBlendPoint{6.5, "Sprint_Loop", 1.0}));
	ENGINE_CHECK(!g.states[2].loop && g.states[2].clip == "Jump_Start");
	ENGINE_REQUIRE(g.transitions.size() == 9);
	const AnimGraphTransition& roll = g.transitions[0];
	ENGINE_CHECK(roll.from_any() && roll.to == "roll" && roll.blend == std::optional<double>(0.1) && roll.exit == AnimExit::None);
	ENGINE_CHECK((roll.conditions == std::vector<AnimCondition>{{"roll", AnimCompare::Set, 0.0}, {"grounded", AnimCompare::Set, 0.0}}));
	ENGINE_CHECK(g.transitions[1].exit == AnimExit::Seconds && g.transitions[1].exit_value == 1.1 && !g.transitions[1].blend);
	ENGINE_CHECK((g.transitions[3].conditions == std::vector<AnimCondition>{{"speed", AnimCompare::LessEqual, 0.3}}));
	ENGINE_CHECK((g.transitions[4].conditions ==
		std::vector<AnimCondition>{{"grounded", AnimCompare::Equal, 0.0}, {"air_time", AnimCompare::GreaterEqual, 0.15}}));
	ENGINE_CHECK(g.transitions[8].exit == AnimExit::Ratio && g.transitions[8].exit_value == 0.9);
	ENGINE_CHECK(asset_type_for("Animation/Character.ANIMGRAPH") == AssetType::AnimGraph);
	ENGINE_CHECK_EQ(std::string(to_string(AssetType::AnimGraph)), std::string("animgraph"));
	// CRLF line endings, a '#' inside a clip name and an escaped quote read as they should; start defaults to the first state.
	const auto crlf = parse_animgraph("ENGINE_ANIMGRAPH 1\r\n# only a comment\r\nstate only clip \"Clip #1 \\\"a\\\"\" speed 0.5\r\n");
	ENGINE_REQUIRE(static_cast<bool>(crlf));
	ENGINE_CHECK_EQ(crlf.value().start, std::string("only"));
	ENGINE_CHECK_EQ(crlf.value().states[0].clip, std::string("Clip #1 \"a\""));
	ENGINE_CHECK_EQ(crlf.value().states[0].speed, 0.5);
}

ENGINE_TEST(animgraph_text_round_trips_exactly)
{
	const auto parsed = parse_animgraph(example_animgraph);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	const std::string text = write_animgraph(parsed.value());
	const auto again = parse_animgraph(text);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value() == parsed.value());
	ENGINE_CHECK_EQ(write_animgraph(again.value()), text);
	ENGINE_CHECK(static_cast<bool>(validate_animgraph(parsed.value())));
	// The canonical form: points after their state, speeds only when not 1, every flag written.
	ENGINE_CHECK(mentions(text, "state locomotion blend1d speed sync 1 loop 1\npoint locomotion 0.3 \"Walk_Loop\" 1.4\npoint locomotion 3.5 \"Jog_Fwd_Loop\"\n"));
	ENGINE_CHECK(mentions(text, "transition any roll blend 0.1 when roll and grounded\n"));
	ENGINE_CHECK(mentions(text, "transition idle jump_loop when grounded == 0 and air_time >= 0.15\n"));

	// A graph built in code, with every kind of field.
	AnimGraphData g;
	g.params = {{"lean", AnimParamType::Float, -0.25, AnimParamSource::None}, {"armed", AnimParamType::Bool, 0.0, AnimParamSource::None},
		{"hit", AnimParamType::Trigger, 0.0, AnimParamSource::None}, {"fall", AnimParamType::Float, 0.0, AnimParamSource::CharacterVerticalSpeed}};
	g.blend = 0.30000000000000004;
	g.start = "stand";
	AnimGraphState stand;
	stand.name = "stand";
	stand.clip = "Stand \"idle\" \\ 1";
	stand.speed = 0.75;
	AnimGraphState lean;
	lean.name = "Lean_2";
	lean.kind = AnimStateKind::Blend1D;
	lean.param = "lean";
	lean.loop = false;
	lean.points = {{-1.0, "Left", 2.0}, {0.0, "Middle", 1.0}, {1e-7, "Right", 1.0}};
	g.states = {stand, lean};
	AnimGraphTransition to_lean{"stand", "Lean_2", 0.0, AnimExit::None, 0.0, {{"lean", AnimCompare::NotEqual, 0.0}, {"armed", AnimCompare::NotEqual, 1.0}}};
	AnimGraphTransition back{"Lean_2", "stand", std::nullopt, AnimExit::Seconds, 0.5, {{"fall", AnimCompare::Less, -3.0}}};
	AnimGraphTransition flinch{"", "stand", std::nullopt, AnimExit::None, 0.0, {{"hit", AnimCompare::Set, 0.0}}};
	g.transitions = {to_lean, back, flinch};
	ENGINE_REQUIRE(static_cast<bool>(validate_animgraph(g)));
	const std::string written = write_animgraph(g);
	const auto read = parse_animgraph(written);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == g);
	ENGINE_CHECK_EQ(write_animgraph(read.value()), written);
}

ENGINE_TEST(animgraph_errors_name_their_line)
{
	struct Case {
		std::string text;
		std::string line;
		std::string says;
	};
	const std::vector<Case> cases{
		{"", "line 1", "missing the header"},
		{"\n# only a comment\n", "line 2", "missing the header"},
		{"ENGINE_ANIMGRAPH 1\nparam x float 0\n# no state follows\n", "line 3", "the graph has no state"},
		{"ENGINE_ANIMGRAPH 2\n", "line 1", "header"},
		{"\n# a comment\nENGINE_EFFECT 1\n", "line 3", "header"},
		{small_graph("nonsense 1\n"), "line 10", "unknown statement 'nonsense'"},
		{small_graph("state c clip \"C\n"), "line 10", "unterminated string"},
		{small_graph("param speed float 1\n"), "line 10", "declared twice"},
		{small_graph("state a clip \"A2\"\n"), "line 10", "declared twice"},
		{small_graph("param 9lives float 0\n"), "line 10", "not a parameter name"},
		{small_graph("param any bool 0\n"), "line 10", "not a parameter name"},
		{small_graph("param s float fast\n"), "line 10", "expected 'param <name> float"},
		{small_graph("param s float 0 from character.mood\n"), "line 10", "unknown source 'character.mood'"},
		{small_graph("param s float 0 from character.grounded\n"), "line 10", "feeds a bool parameter"},
		{small_graph("param s bool 0 from character.speed\n"), "line 10", "feeds a float parameter"},
		{small_graph("param s bool 2\n"), "line 10", "starts at 0 or 1"},
		{small_graph("param s trigger 1\n"), "line 10", "expected 'from <source>'"},
		{small_graph("blend 0.1\nblend 0.2\n"), "line 11", "blend is given twice"},
		{small_graph("blend 11\n"), "line 10", "within [0, 10]"},
		{small_graph("start b\n"), "line 10", "start is given twice"},
		{"ENGINE_ANIMGRAPH 1\nstart nowhere\nstate a clip \"A\"\n", "line 2", "'nowhere' is not a state"},
		{small_graph("state c clip \"C\" loop 2\ntransition a c when on\n"), "line 10", "bad or repeated value for loop"},
		{small_graph("state c clip \"C\" sync 1\ntransition a c when on\n"), "line 10", "misplaced option 'sync'"},
		{small_graph("state c clip \"C\" speed 0\ntransition a c when on\n"), "line 10", "speed within (0, 100]"},
		{small_graph("state c clip C\n"), "line 10", "expected 'state <name> clip"},
		{small_graph("state c blend2d speed\n"), "line 10", "expected 'state <name> clip ...'"},
		{small_graph("state c blend1d speed\ntransition a c when on\n"), "line 10", "has no points"},
		{small_graph("state c blend1d nothing\npoint c 1 \"C\"\ntransition a c when on\n"), "line 10", "unknown parameter 'nothing'"},
		{small_graph("state c blend1d on\npoint c 1 \"C\"\ntransition a c when on\n"), "line 10", "needs a float parameter"},
		{small_graph("state c blend1d speed\npoint c 1 \"C\"\npoint c 1 \"D\"\ntransition a c when on\n"), "line 12", "ascending order"},
		{small_graph("state c blend1d speed\npoint c 2 \"C\"\npoint c 1 \"D\"\ntransition a c when on\n"), "line 12", "ascending order"},
		{small_graph("point nowhere 1 \"C\"\n"), "line 10", "unknown state 'nowhere'"},
		{small_graph("point a 1 \"C\"\n"), "line 10", "not a blend1d state"},
		{small_graph("point a 1 C\n"), "line 10", "expected 'point <state>"},
		{small_graph("state c clip \"C\"\n"), "line 10", "cannot be reached"},
		{small_graph("state c clip \"C\"\nstate d clip \"D\"\ntransition c d when on\n"), "line 10", "cannot be reached"},
		{small_graph("transition a nowhere when on\n"), "line 10", "unknown state 'nowhere'"},
		{small_graph("transition nowhere a when on\n"), "line 10", "unknown state 'nowhere'"},
		{small_graph("transition a a when on\n"), "line 10", "to itself"},
		{small_graph("transition a b\n"), "line 10", "needs a when, an exit or an exit_ratio"},
		{small_graph("transition any b blend 0.1\n"), "line 10", "needs a when, an exit or an exit_ratio"},
		{small_graph("transition a b when\n"), "line 10", "expected a condition"},
		{small_graph("transition a b when on and\n"), "line 10", "expected a condition"},
		{small_graph("transition a b when on or go\n"), "line 10", "expected 'and'"},
		{small_graph("transition a b when speed>1\n"), "line 10", "unknown parameter 'speed>1'"},
		{small_graph("transition a b when mood\n"), "line 10", "unknown parameter 'mood'"},
		{small_graph("transition a b when speed\n"), "line 10", "needs a comparison"},
		{small_graph("transition a b when speed > fast\n"), "line 10", "expected a number"},
		{small_graph("transition a b when on > 0\n"), "line 10", "bare or with == or !="},
		{small_graph("transition a b when on == 2\n"), "line 10", "compared with 0 or 1"},
		{small_graph("transition a b when go == 1\n"), "line 10", "used bare"},
		{small_graph("transition a b blend 1 blend 2 when on\n"), "line 10", "one 'blend"},
		{small_graph("transition a b blend 12 when on\n"), "line 10", "within [0, 10]"},
		{small_graph("transition a b exit 0\n"), "line 10", "exit must be within (0, 3600]"},
		{small_graph("transition a b exit 1 exit_ratio 0.5\n"), "line 10", "one exit or exit_ratio"},
		{small_graph("transition b a exit_ratio 1.5\n"), "line 10", "exit_ratio must be within (0, 1]"},
		{small_graph("transition a b exit_ratio 0.5\n"), "line 10", "loops"},
		{small_graph("transition any b exit_ratio 0.5\n"), "line 10", "not any"},
		{small_graph("state c blend1d speed loop 0\npoint c 1 \"C\"\ntransition a c when on\ntransition c a exit_ratio 0.5\n"), "line 13",
			"is a blend space"},
		{small_graph("transition a b sometimes\n"), "line 10", "unknown option 'sometimes'"},
	};
	for (const Case& c : cases) {
		const std::string message = animgraph_error(c.text);
		ENGINE_CHECK(!message.empty());
		if (message.empty()) {
			continue;
		}
		const bool right = mentions(message, c.line) && mentions(message, c.says);
		if (!right) {
			std::printf("  wanted '%s' and '%s' in: %s\n", c.line.c_str(), c.says.c_str(), message.c_str());
		}
		ENGINE_CHECK(right);
	}
	ENGINE_CHECK(animgraph_error(small_graph("")).empty());
	ENGINE_CHECK(parse_animgraph("ENGINE_ANIMGRAPH 1\nstate a clip \"\"\n").error().code == ErrorCode::ParseError);
	// Too large.
	const auto large = parse_animgraph(small_graph(std::string(64 * 1024, '#')));
	ENGINE_REQUIRE(!large);
	ENGINE_CHECK(mentions(large.error().message, "line 10: the file is larger than 64 KiB"));
}

ENGINE_TEST(animgraph_caps_are_refused_on_the_line_past_them)
{
	const auto with_lines = [](std::size_t count, auto&& line) {
		std::string text = "ENGINE_ANIMGRAPH 1\nparam x float 0\nstate s0 clip \"S\"\n";
		for (std::size_t i = 0; i < count; ++i) {
			text += line(i);
		}
		return text;
	};
	// 32 parameters (x and 31 more) are allowed, the 33rd is not.
	const auto param = [](std::size_t i) { return "param p" + std::to_string(i) + " float 0\n"; };
	ENGINE_CHECK(animgraph_error(with_lines(31, param)).empty());
	ENGINE_CHECK(mentions(animgraph_error(with_lines(32, param)), "line 35: at most 32 parameters"));
	// 64 states, each reached from s0.
	const auto state = [](std::size_t i) {
		const std::string name = "s" + std::to_string(i + 1);
		return "state " + name + " clip \"S\"\ntransition s0 " + name + " when x > " + std::to_string(i) + "\n";
	};
	ENGINE_CHECK(animgraph_error(with_lines(63, state)).empty());
	ENGINE_CHECK(mentions(animgraph_error(with_lines(64, state)), "line 130: at most 64 states"));
	// 256 transitions.
	const auto transition = [](std::size_t i) {
		return i == 0 ? std::string("state s1 clip \"S\"\n") : "transition s0 s1 when x > " + std::to_string(i) + "\n";
	};
	ENGINE_CHECK(animgraph_error(with_lines(257, transition)).empty());
	ENGINE_CHECK(mentions(animgraph_error(with_lines(258, transition)), "line 261: at most 256 transitions"));
	// 8 points a blend space.
	const auto point = [](std::size_t i) {
		return i == 0 ? std::string("state b blend1d x\ntransition s0 b when x > 1\n") : "point b " + std::to_string(i) + " \"P\"\n";
	};
	ENGINE_CHECK(animgraph_error(with_lines(9, point)).empty());
	ENGINE_CHECK(mentions(animgraph_error(with_lines(10, point)), "line 14: blend space 'b' has more than 8 points"));
	// 8 conditions a transition.
	const auto conditions = [](std::size_t n) {
		std::string text = "ENGINE_ANIMGRAPH 1\nparam x float 0\nstate a clip \"A\"\nstate b clip \"B\"\ntransition a b when x > 0";
		for (std::size_t i = 1; i < n; ++i) {
			text += " and x > " + std::to_string(i);
		}
		return text + "\n";
	};
	ENGINE_CHECK(animgraph_error(conditions(8)).empty());
	ENGINE_CHECK(mentions(animgraph_error(conditions(9)), "line 5: at most 8 conditions"));
	// Names longer than 64 bytes.
	ENGINE_CHECK(animgraph_error("ENGINE_ANIMGRAPH 1\nstate " + std::string(64, 'a') + " clip \"A\"\n").empty());
	ENGINE_CHECK(mentions(animgraph_error("ENGINE_ANIMGRAPH 1\nstate " + std::string(65, 'a') + " clip \"A\"\n"), "line 2: '"));
	ENGINE_CHECK(mentions(animgraph_error("ENGINE_ANIMGRAPH 1\nstate " + std::string(65, 'a') + " clip \"A\"\n"), "is not a state name"));
}

ENGINE_TEST(animgraph_checks_name_states_and_transitions_when_built_in_code)
{
	AnimGraphData g;
	ENGINE_CHECK(mentions(validate_animgraph(g).error().message, "no state"));
	AnimGraphState a;
	a.name = "a";
	a.clip = "A";
	AnimGraphState b = a;
	b.name = "b";
	b.loop = false;
	g.states = {a, b};
	g.start = "a";
	const std::string unreached = validate_animgraph(g).error().message;
	ENGINE_CHECK(mentions(unreached, "Invalid animation graph: state 'b' cannot be reached"));
	ENGINE_CHECK(!mentions(unreached, "state 'b': state 'b'")); // The name once, not twice.
	// A source out of range is called unknown, whatever the parameter's type.
	g.params.push_back({"flag", AnimParamType::Bool, 0.0, static_cast<AnimParamSource>(99)});
	ENGINE_CHECK(mentions(validate_animgraph(g).error().message, "parameter 'flag' has an unknown source"));
	g.params.clear();
	g.transitions.push_back({"a", "b", std::nullopt, AnimExit::None, 0.0, {}});
	const auto none = validate_animgraph(g);
	ENGINE_CHECK(none.error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK(mentions(none.error().message, "transition 1 (a -> b): a transition needs a when"));
	g.transitions[0].exit = AnimExit::Ratio;
	g.transitions[0].exit_value = 0.5;
	ENGINE_CHECK(mentions(validate_animgraph(g).error().message, "exit_ratio is for a single-clip state with loop 0; 'a' loops"));
	g.transitions[0] = {"b", "a", std::nullopt, AnimExit::Ratio, 0.5, {}};
	g.transitions.push_back({"", "b", 0.1, AnimExit::Seconds, 2.0, {}});
	ENGINE_CHECK(static_cast<bool>(validate_animgraph(g)));
	// Fields that the text could not carry are refused, so every valid graph round-trips.
	g.states[0].sync = true;
	ENGINE_CHECK(!validate_animgraph(g));
	g.states[0].sync = false;
	g.transitions[1].exit = AnimExit::None;
	ENGINE_CHECK(!validate_animgraph(g)); // An exit value with no exit.
	g.transitions[1].exit_value = 0.0;
	g.transitions[1].conditions = {{"nothing", AnimCompare::Set, 0.0}};
	ENGINE_CHECK(mentions(validate_animgraph(g).error().message, "transition 2 (any -> b): unknown parameter 'nothing'"));
}

ENGINE_TEST(animgraph_assets_are_listed_prepared_created_and_reloaded)
{
	const fs::path root = scratch("animgraphs");
	write_text(root / "Animation/Character.animgraph", example_animgraph);
	write_text(root / "Animation/Broken.animgraph", "ENGINE_ANIMGRAPH 1\nstate a clip \"A\"\nstate b clip \"B\"\n");
	AssetDatabase db = open_scanned(root);
	ENGINE_CHECK(db.issues().empty());
	const auto found = db.find("Animation/Character.animgraph");
	ENGINE_REQUIRE(found.has_value());
	ENGINE_CHECK(found->type == AssetType::AnimGraph);
	ENGINE_CHECK(found->id == asset_id_from_path("Animation/Character.animgraph")); // No .meta: the id comes from the path.
	const auto loaded = db.load_animgraph(found->id);
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	ENGINE_CHECK_EQ(loaded.value().data->states.size(), std::size_t{6});
	ENGINE_CHECK(db.state(found->id) == AssetState::Loaded);
	ENGINE_CHECK(!db.load_effect(found->id)); // The wrong type.
	// A broken graph stays catalogued; its load and validation fail with the line.
	const auto broken = db.find("Animation/Broken.animgraph");
	ENGINE_REQUIRE(broken.has_value());
	const auto failed = db.load_animgraph(broken->id);
	ENGINE_REQUIRE(!failed);
	ENGINE_CHECK(mentions(failed.error().message, "Animation/Broken.animgraph"));
	ENGINE_CHECK(mentions(failed.error().message, "line 3"));
	ENGINE_CHECK(db.state(broken->id) == AssetState::Failed);
	const auto failures = db.validate_all();
	ENGINE_REQUIRE(failures.size() == 1);
	ENGINE_CHECK_EQ(failures[0].path, std::string("Animation/Broken.animgraph"));

	// Created and saved as data, written canonically.
	ENGINE_CHECK(!db.create_animgraph("Animation/wrong.effect", *loaded.value().data));
	ENGINE_CHECK(!db.create_animgraph("Animation/empty.animgraph", AnimGraphData{}));
	const auto id = db.create_animgraph("Animation/Copy.animgraph", *loaded.value().data);
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK(fs::exists(root / "Animation/Copy.animgraph") && fs::exists(root / "Animation/Copy.animgraph.meta"));
	ENGINE_CHECK_EQ(read_text(root / "Animation/Copy.animgraph"), write_animgraph(*loaded.value().data));
	const auto copy = db.load_animgraph(id.value());
	ENGINE_REQUIRE(static_cast<bool>(copy));
	const auto revision = copy.value().revision;
	AnimGraphData changed = *copy.value().data;
	changed.blend = 0.5;
	ENGINE_REQUIRE(static_cast<bool>(db.save_animgraph(id.value(), changed)));
	const auto saved = db.load_animgraph(id.value());
	ENGINE_CHECK_EQ(saved.value().data->blend, 0.5);
	ENGINE_CHECK(saved.value().revision > revision);
	ENGINE_CHECK(!db.save_animgraph(id.value(), AnimGraphData{}));
	ENGINE_CHECK(!db.save_animgraph(AssetId{123}, changed));
	ENGINE_CHECK(!db.save_effect(id.value(), EffectData{}));
	auto reopened = open_scanned(root);
	const auto from_disk = reopened.load_animgraph(id.value());
	ENGINE_REQUIRE(static_cast<bool>(from_disk));
	ENGINE_CHECK(*from_disk.value().data == changed);

	// prepare_import decodes a graph away from the database; commit_import keeps it.
	const fs::path outside = scratch("animgraph_import_source");
	write_text(outside / "Walk.animgraph", example_animgraph);
	const auto prepared = prepare_import(outside / "Walk.animgraph");
	ENGINE_REQUIRE(static_cast<bool>(prepared));
	ENGINE_CHECK(prepared.value().type == AssetType::AnimGraph);
	ENGINE_REQUIRE(prepared.value().animgraph != nullptr);
	ENGINE_CHECK_EQ(prepared.value().animgraph->start, std::string("idle"));
	const auto committed = db.commit_import(prepared.value());
	ENGINE_REQUIRE(static_cast<bool>(committed));
	ENGINE_CHECK(db.state(committed.value()) == AssetState::Loaded);
	ENGINE_CHECK(db.load_animgraph(committed.value()).value().data == prepared.value().animgraph);
	write_text(outside / "Bad.animgraph", "ENGINE_ANIMGRAPH 1\nstate a clip \"A\"\ntransition a a exit 1\n");
	const auto bad = prepare_import(outside / "Bad.animgraph");
	ENGINE_REQUIRE(!bad);
	ENGINE_CHECK(mentions(bad.error().message, "Bad.animgraph") && mentions(bad.error().message, "line 3"));
	ENGINE_CHECK(!db.import_file(outside / "Bad.animgraph"));
	ENGINE_CHECK(!db.find("Bad.animgraph").has_value()); // Nothing left behind.
}

// Milestone 11 slice 4: a graph typed in the editor's text editor or sent through MCP is checked, then saved as it was
// typed (comments kept); one that does not read is not written and its error names the line.
ENGINE_TEST(animgraph_text_is_created_and_saved_as_typed_after_it_is_checked)
{
	const fs::path root = scratch("animgraph_text");
	AssetDatabase db = open_scanned(root);
	const std::string typed = "ENGINE_ANIMGRAPH 1\n# Typed by hand: this comment stays.\nstate idle clip \"Idle\"   # and this one\n";
	ENGINE_CHECK(!db.create_animgraph_text("Animation/Hero.lua", typed));
	const auto broken = db.create_animgraph_text("Animation/Broken.animgraph", "ENGINE_ANIMGRAPH 1\nstate a clip \"A\"\nstate b clip \"B\"\n");
	ENGINE_REQUIRE(!broken);
	ENGINE_CHECK(mentions(broken.error().message, "line 3"));
	ENGINE_CHECK(!fs::exists(root / "Animation/Broken.animgraph"));
	const auto id = db.create_animgraph_text("Animation/Hero.animgraph", typed);
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK_EQ(read_text(root / "Animation/Hero.animgraph"), typed);
	const auto first = db.load_animgraph(id.value());
	ENGINE_REQUIRE(static_cast<bool>(first));
	ENGINE_CHECK_EQ(first.value().data->states.front().clip, std::string("Idle"));

	const std::string walked = typed + "state walk clip \"Walk\"\ntransition idle walk exit 1 # out after a second\n";
	ENGINE_REQUIRE(static_cast<bool>(db.save_animgraph_text(id.value(), walked)));
	ENGINE_CHECK_EQ(read_text(root / "Animation/Hero.animgraph"), walked);
	const auto second = db.load_animgraph(id.value());
	ENGINE_REQUIRE(static_cast<bool>(second));
	ENGINE_CHECK(second.value().revision > first.value().revision);
	ENGINE_CHECK_EQ(second.value().data->states.size(), std::size_t{2});
	// Refused: text that does not read (the file keeps what it held), an unknown id, an asset that is not a graph.
	const auto refused = db.save_animgraph_text(id.value(), walked + "transition walk nowhere exit 1\n");
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(mentions(refused.error().message, "line 6"));
	ENGINE_CHECK_EQ(read_text(root / "Animation/Hero.animgraph"), walked);
	ENGINE_CHECK_EQ(db.revision(id.value()), second.value().revision);
	ENGINE_CHECK(!db.save_animgraph_text(AssetId{123}, walked));
	const auto script = db.create_script("Scripts/Thing.lua", "return {}\n");
	ENGINE_REQUIRE(static_cast<bool>(script));
	ENGINE_CHECK(!db.save_animgraph_text(script.value(), walked));
	// A fresh database reads the same text.
	auto reopened = open_scanned(root);
	const auto from_disk = reopened.load_animgraph(id.value());
	ENGINE_REQUIRE(static_cast<bool>(from_disk));
	ENGINE_CHECK(*from_disk.value().data == *second.value().data);
}

ENGINE_TEST(the_documented_animgraph_example_parses_and_round_trips)
{
	std::ifstream doc(std::string(GAMEENGINE_TEST_ASSETS_DIR) + "/../../docs/architecture/006-scene-format.md");
	ENGINE_REQUIRE(static_cast<bool>(doc));
	std::string line, example;
	bool inside = false;
	while (std::getline(doc, line)) {
		if (line == "ENGINE_ANIMGRAPH 1") {
			inside = true;
		}
		if (inside) {
			if (line == "```") {
				break;
			}
			example += line + "\n";
		}
	}
	const auto parsed = parse_animgraph(example);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	ENGINE_CHECK(parsed.value() == parse_animgraph(example_animgraph).value());
}

// Object files (Milestone 14, slice 2a), the database's side; what the text may say is in object_file_tests.cpp.
namespace {
const std::string base_object = "ENGINE_OBJECT 1\nname \"Chair\"\nstate spot tucked out\npoint seat at 0 0.45 0\n";
std::string based(const std::string& on, const std::string& more = "") { return "ENGINE_OBJECT 1\nbased_on \"" + on + "\"\n" + more; }
} // namespace

ENGINE_TEST(object_assets_are_listed_loaded_and_shared)
{
	const fs::path root = scratch("objects");
	write_text(root / "Objects/chair.object", base_object);
	write_text(root / "Objects/stool.object", based("Objects/chair.object", "name \"Stool\"\n"));
	write_text(root / "Objects/broken.object", "ENGINE_OBJECT 1\nname \"Broken\"\nstate spot tucked\n");
	write_text(root / "Objects/lost.object", based("Objects/none.object"));
	AssetDatabase db = open_scanned(root);
	ENGINE_CHECK(db.issues().empty());
	const auto found = db.find("Objects/chair.object");
	ENGINE_REQUIRE(found.has_value());
	ENGINE_CHECK(found->type == AssetType::Object);
	ENGINE_CHECK(found->id == asset_id_from_path("Objects/chair.object"));
	const auto stool = db.find("Objects/stool.object")->id;
	const auto loaded = db.load_object(stool);
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	ENGINE_CHECK_EQ(loaded.value().data->name, std::string("Stool"));
	ENGINE_CHECK_EQ(loaded.value().data->states.size(), std::size_t{1});
	ENGINE_CHECK(db.state(stool) == AssetState::Loaded);
	ENGINE_CHECK(db.state(found->id) == AssetState::Loaded); // Read with it.
	ENGINE_CHECK(db.load_object(stool).value().data == loaded.value().data); // The same data, however many ask.
	ENGINE_CHECK(!db.load_effect(stool)); // The wrong type.
	// The errors: the file, its line, and what is wrong.
	const auto broken = db.load_object(db.find("Objects/broken.object")->id);
	ENGINE_REQUIRE(!broken);
	ENGINE_CHECK(mentions(broken.error().message, "Objects/broken.object") && mentions(broken.error().message, "line 3"));
	const auto lost = db.load_object(db.find("Objects/lost.object")->id);
	ENGINE_REQUIRE(!lost);
	ENGINE_CHECK(mentions(lost.error().message, "Objects/lost.object") && mentions(lost.error().message, "line 2"));
	ENGINE_CHECK(mentions(lost.error().message, "there is no file \"Objects/none.object\" in the asset folder"));
	ENGINE_CHECK_EQ(db.validate_all().size(), std::size_t{2});
}

ENGINE_TEST(object_files_based_on_each_other_in_a_ring_are_refused)
{
	const fs::path root = scratch("object_ring");
	write_text(root / "a.object", based("b.object"));
	write_text(root / "b.object", based("c.object"));
	write_text(root / "c.object", based("a.object"));
	write_text(root / "self.object", based("self.object"));
	write_text(root / "outside.object", based("a.object"));
	AssetDatabase db = open_scanned(root);
	const auto refusal = db.load_object(db.find("a.object")->id);
	ENGINE_REQUIRE(!refusal);
	ENGINE_CHECK(mentions(refusal.error().message, "a ring: a.object is based on b.object, which is based on c.object, which is based on a.object"));
	const auto self = db.load_object(db.find("self.object")->id);
	ENGINE_REQUIRE(!self);
	ENGINE_CHECK(mentions(self.error().message, "a ring: self.object is based on self.object"));
	ENGINE_CHECK(!db.load_object(db.find("outside.object")->id));
	// Broken where it closes, all of them can be read.
	ENGINE_REQUIRE(static_cast<bool>(db.save_object_text(db.find("c.object")->id, base_object)));
	const auto mended = db.load_object(db.find("outside.object")->id);
	ENGINE_REQUIRE(static_cast<bool>(mended));
	ENGINE_CHECK_EQ(mended.value().data->name, std::string("Chair"));
	// Saving the text that would close it again is refused, and the file is kept.
	ENGINE_CHECK(!db.save_object_text(db.find("c.object")->id, based("a.object")));
	ENGINE_CHECK_EQ(read_text(root / "c.object"), base_object);
}

ENGINE_TEST(what_is_based_on_an_object_file_follows_its_changes)
{
	const fs::path root = scratch("object_changes");
	write_text(root / "a.object", base_object);
	write_text(root / "b.object", based("a.object"));
	write_text(root / "c.object", based("b.object"));
	AssetDatabase db = open_scanned(root);
	const auto a = db.find("a.object")->id, c = db.find("c.object")->id;
	ENGINE_REQUIRE(static_cast<bool>(db.load_object(c)));
	auto revision = db.revision(c);
	const auto now = [&] {
		const auto loaded = db.load_object(c);
		ENGINE_REQUIRE(static_cast<bool>(loaded));
		ENGINE_CHECK(loaded.value().revision > revision);
		revision = loaded.value().revision;
		return loaded.value().data->name;
	};
	const auto named = [](std::string text, const std::string& name) { return text.replace(text.find("Chair"), 5, name); };
	// Saved here.
	ENGINE_REQUIRE(static_cast<bool>(db.save_object_text(a, named(base_object, "Bench"))));
	ENGINE_CHECK_EQ(now(), std::string("Bench"));
	// Changed on disk, and reloaded.
	write_text(root / "a.object", named(base_object, "Sofa"));
	ENGINE_REQUIRE(static_cast<bool>(db.reload(a)));
	ENGINE_CHECK_EQ(now(), std::string("Sofa"));
	// Gone, and come back.
	fs::remove(root / "a.object");
	ENGINE_REQUIRE(static_cast<bool>(db.scan()));
	ENGINE_CHECK(!db.load_object(c));
	write_text(root / "a.object", base_object);
	ENGINE_REQUIRE(static_cast<bool>(db.scan()));
	ENGINE_CHECK_EQ(now(), std::string("Chair"));
	// The file between them moves, and is not read again before the first one changes: by a save, by a reload.
	const auto b = db.find("b.object")->id;
	ENGINE_REQUIRE(static_cast<bool>(db.move(b, "moved/b.object", true)));
	ENGINE_REQUIRE(static_cast<bool>(db.save_object_text(a, named(base_object, "Bench"))));
	ENGINE_CHECK_EQ(now(), std::string("Bench"));
	ENGINE_REQUIRE(static_cast<bool>(db.move(b, "again/b.object", true)));
	write_text(root / "a.object", named(base_object, "Sofa"));
	ENGINE_REQUIRE(static_cast<bool>(db.reload(a)));
	ENGINE_CHECK_EQ(now(), std::string("Sofa"));
}

// One file cannot be written: those written before it are not kept as they were.
ENGINE_TEST(object_files_written_before_one_that_fails_are_read_again)
{
	const fs::path root = scratch("object_fix_fails");
	write_text(root / "chair.object", base_object);
	write_text(root / "bench.object", std::string(base_object).replace(base_object.find("Chair"), 5, "Bench"));
	write_text(root / "x.object", based("chair.object"));
	write_text(root / "y.object", based("chair.object"));
	AssetDatabase db = open_scanned(root);
	auto first = *db.find("x.object"), second = *db.find("y.object"); // They are written in the order of their ids.
	if (second.id < first.id) {
		std::swap(first, second);
	}
	ENGINE_CHECK_EQ(db.load_object(first.id).value().data->name, std::string("Chair"));
	ENGINE_CHECK_EQ(db.load_object(second.id).value().data->name, std::string("Chair"));
	fs::create_directory(root / (second.path + ".tmp")); // Where the new text would go first.
	const auto to_bench = [](const std::string& path) { return path == "chair.object" ? std::string("bench.object") : path; };
	ENGINE_CHECK(!db.fix_object_paths(to_bench));
	ENGINE_CHECK_EQ(db.load_object(first.id).value().data->name, std::string("Bench"));
	ENGINE_CHECK_EQ(db.load_object(second.id).value().data->name, std::string("Chair"));
}

ENGINE_TEST(object_text_is_created_and_saved_as_typed_after_it_is_checked)
{
	const fs::path root = scratch("object_text");
	AssetDatabase db = open_scanned(root);
	const std::string typed = "ENGINE_OBJECT 1\n# This comment stays.\nname \"Chair\"   # and this one\n";
	ENGINE_CHECK(!db.create_object_text("Objects/Chair.lua", typed));
	const auto broken = db.create_object_text("Objects/Broken.object", "ENGINE_OBJECT 1\nname \"A\"\nstate x y\n");
	ENGINE_REQUIRE(!broken);
	ENGINE_CHECK(mentions(broken.error().message, "line 3"));
	ENGINE_CHECK(!fs::exists(root / "Objects/Broken.object"));
	const auto id = db.create_object_text("Objects/Chair.object", typed);
	ENGINE_REQUIRE(static_cast<bool>(id));
	ENGINE_CHECK_EQ(read_text(root / "Objects/Chair.object"), typed);
	const auto derived = db.create_object_text("Objects/Stool.object", based("Objects/Chair.object", "name \"Stool\"\n"));
	ENGINE_REQUIRE(static_cast<bool>(derived));
	ENGINE_CHECK_EQ(db.load_object(derived.value()).value().data->name, std::string("Stool"));
	const std::string longer = typed + "tag seat\n";
	ENGINE_REQUIRE(static_cast<bool>(db.save_object_text(id.value(), longer)));
	ENGINE_CHECK_EQ(read_text(root / "Objects/Chair.object"), longer);
	ENGINE_CHECK_EQ(db.load_object(derived.value()).value().data->tags.size(), std::size_t{1});
	const auto refused = db.save_object_text(id.value(), longer + "tag seat\n");
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(mentions(refused.error().message, "line 5"));
	ENGINE_CHECK_EQ(read_text(root / "Objects/Chair.object"), longer);
	ENGINE_CHECK(!db.save_object_text(AssetId{123}, longer));

	// Imported from outside: read where it lands, with what the database has; one that does not read leaves nothing.
	const fs::path outside = scratch("object_import_source");
	write_text(outside / "Bench.object", based("Objects/Chair.object"));
	const auto imported = db.import_file(outside / "Bench.object");
	ENGINE_REQUIRE(static_cast<bool>(imported));
	ENGINE_CHECK_EQ(db.load_object(imported.value()).value().data->name, std::string("Chair"));
	write_text(outside / "Bad.object", "ENGINE_OBJECT 1\nname \"A\"\nstate x y\n");
	const auto bad = db.import_file(outside / "Bad.object");
	ENGINE_REQUIRE(!bad);
	ENGINE_CHECK(mentions(bad.error().message, "line 3"));
	ENGINE_CHECK(!db.find("Bad.object").has_value() && !fs::exists(root / "Bad.object"));
}

ENGINE_TEST(object_files_follow_a_moved_file_and_are_written_to_name_it)
{
	const fs::path root = scratch("object_moves");
	write_text(root / "chair.object", base_object);
	write_text(root / "stool.object", based("chair.object", "# the \"chair.object\"\nname \"Stool\"\n"));
	write_text(root / "other.object", base_object);
	AssetDatabase db = open_scanned(root);
	ENGINE_REQUIRE(static_cast<bool>(db.move(db.find("chair.object")->id, "seats/chair.object", true)));
	ENGINE_CHECK(!db.find("chair.object").has_value());
	const auto moved = db.find_moved("chair.object");
	ENGINE_REQUIRE(moved.has_value());
	ENGINE_CHECK_EQ(moved->path, std::string("seats/chair.object"));
	ENGINE_CHECK(!db.find_moved("nothing.object").has_value());
	const auto stool = db.find("stool.object")->id;
	const auto through = db.load_object(stool);
	ENGINE_REQUIRE(static_cast<bool>(through));
	ENGINE_CHECK_EQ(through.value().data->states.size(), std::size_t{1});
	const auto written = db.fix_object_paths([](const std::string& path) { return path == "chair.object" ? "seats/chair.object" : path; });
	ENGINE_REQUIRE(static_cast<bool>(written));
	ENGINE_CHECK_EQ(written.value(), std::size_t{1});
	ENGINE_CHECK_EQ(read_text(root / "stool.object"), based("seats/chair.object", "# the \"chair.object\"\nname \"Stool\"\n"));
	ENGINE_CHECK(static_cast<bool>(db.load_object(stool)));
}

ENGINE_TEST(the_documented_object_example_parses)
{
	std::ifstream doc(std::string(GAMEENGINE_TEST_ASSETS_DIR) + "/../../docs/architecture/006-scene-format.md");
	ENGINE_REQUIRE(static_cast<bool>(doc));
	std::string line, example;
	bool inside = false;
	while (std::getline(doc, line)) {
		inside |= line == "ENGINE_OBJECT 1";
		if (inside && line == "```") {
			break;
		}
		if (inside) {
			example += line + "\n";
		}
	}
	const auto parsed = parse_object(example);
	if (!parsed) {
		std::fprintf(stderr, "%s\n", parsed.error().message.c_str());
	}
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	ENGINE_CHECK_EQ(parsed.value().name, std::string("Drawer"));
}
