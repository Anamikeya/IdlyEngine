// Levels of detail made at import (Milestone 12, slice 3): asked for in the .meta, the same every time, and no further from
// the model than lod.error allows.

#include "engine/assets/asset_database.h"
#include "engine/assets/importers.h"
#include "engine/test/test.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace engine::assets;
namespace fs = std::filesystem;

namespace {

using Point = std::array<double, 3>;

Point minus(const Point& a, const Point& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Point& a, const Point& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point along(const Point& a, const Point& d, double t) { return {a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t}; }
double length(const Point& a) { return std::sqrt(dot(a, a)); }

// From a point to a triangle (Ericson, Real-Time Collision Detection, 5.1.5).
double distance(const Point& p, const Point& a, const Point& b, const Point& c)
{
	const Point ab = minus(b, a), ac = minus(c, a), ap = minus(p, a);
	const double d1 = dot(ab, ap), d2 = dot(ac, ap);
	if (d1 <= 0 && d2 <= 0) return length(ap);
	const Point bp = minus(p, b);
	const double d3 = dot(ab, bp), d4 = dot(ac, bp);
	if (d3 >= 0 && d4 <= d3) return length(bp);
	const double vc = d1 * d4 - d3 * d2;
	if (vc <= 0 && d1 >= 0 && d3 <= 0) return length(minus(p, along(a, ab, d1 / (d1 - d3))));
	const Point cp = minus(p, c);
	const double d5 = dot(ab, cp), d6 = dot(ac, cp);
	if (d6 >= 0 && d5 <= d6) return length(cp);
	const double vb = d5 * d2 - d1 * d6;
	if (vb <= 0 && d2 >= 0 && d6 <= 0) return length(minus(p, along(a, ac, d2 / (d2 - d6))));
	const double va = d3 * d6 - d5 * d4;
	if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return length(minus(p, along(b, minus(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6)))));
	const double whole = va + vb + vc;
	return length(minus(p, along(along(a, ab, vb / whole), ac, vc / whole)));
}

Point at(const MeshData& mesh, std::uint32_t vertex)
{
	const auto& p = mesh.vertices[vertex].position;
	return {double(p[0]), double(p[1]), double(p[2])};
}

double longest_side(const MeshData& mesh)
{
	double most = 0;
	for (std::size_t a = 0; a < 3; ++a) {
		const auto [low, high] = std::minmax_element(mesh.vertices.begin(), mesh.vertices.end(),
			[&](const MeshVertex& x, const MeshVertex& y) { return x.position[a] < y.position[a]; });
		most = std::max(most, double(high->position[a]) - double(low->position[a]));
	}
	return most;
}

// The furthest a vertex of the model is from the level's surface, as a share of the model's longest side.
double furthest(const MeshData& mesh, const MeshLevel& level)
{
	double most = 0;
	for (const std::uint32_t vertex : std::set<std::uint32_t>(mesh.indices.begin(), mesh.indices.end())) {
		const Point p = at(mesh, vertex);
		double nearest = 1e30;
		for (std::size_t i = 0; i < level.indices.size(); i += 3) {
			nearest = std::min(nearest, distance(p, at(mesh, level.indices[i]), at(mesh, level.indices[i + 1]), at(mesh, level.indices[i + 2])));
		}
		most = std::max(most, nearest);
	}
	return most / longest_side(mesh);
}

// Edges by the places of their ends: how often each is run along one way less how often the other. All zero: no hole.
std::size_t open_edges(const MeshData& mesh, const std::vector<std::uint32_t>& indices)
{
	std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> edges;
	for (std::size_t i = 0; i < indices.size(); i += 3) {
		for (std::size_t k = 0; k < 3; ++k) {
			const auto& a = mesh.vertices[indices[i + k]].position;
			const auto& b = mesh.vertices[indices[i + (k + 1) % 3]].position;
			if (a < b) ++edges[{a, b}];
			else --edges[{b, a}];
		}
	}
	return std::size_t(std::count_if(edges.begin(), edges.end(), [](const auto& e) { return e.second != 0; }));
}

// A ball of radius 5 whose lower and upper halves are parts of their own, each with its own vertices along the seam.
MeshData ball(std::uint32_t slices, std::uint32_t stacks)
{
	MeshData mesh;
	for (std::uint32_t half = 0; half < 2; ++half) {
		const auto first_vertex = std::uint32_t(mesh.vertices.size());
		SubMesh part;
		part.first_index = std::uint32_t(mesh.indices.size());
		for (std::uint32_t i = 0; i <= stacks; ++i) {
			const double theta = 3.14159265358979 * (double(half) + double(i) / stacks) / 2;
			for (std::uint32_t j = 0; j < slices; ++j) {
				const double phi = 2 * 3.14159265358979 * j / slices;
				MeshVertex v;
				v.normal = {float(std::sin(theta) * std::cos(phi)), float(std::cos(theta)), float(std::sin(theta) * std::sin(phi))};
				v.position = {v.normal[0] * 5, v.normal[1] * 5, v.normal[2] * 5};
				if (half == 0 && i == stacks) v.position[1] = 0;
				if (half == 1 && i == 0) v.position = mesh.vertices[first_vertex - slices + j].position;
				if ((half == 0 && i == 0) || (half == 1 && i == stacks)) v.position = {0, half == 0 ? 5.f : -5.f, 0};
				mesh.vertices.push_back(v);
			}
		}
		for (std::uint32_t i = 0; i < stacks; ++i) {
			for (std::uint32_t j = 0; j < slices; ++j) {
				const std::uint32_t a = first_vertex + i * slices + j, b = first_vertex + i * slices + (j + 1) % slices;
				const std::uint32_t c = a + slices, d = b + slices;
				if (!(half == 0 && i == 0)) mesh.indices.insert(mesh.indices.end(), {a, b, c});
				if (!(half == 1 && i == stacks - 1)) mesh.indices.insert(mesh.indices.end(), {b, d, c});
			}
		}
		part.index_count = std::uint32_t(mesh.indices.size()) - part.first_index;
		mesh.submeshes.push_back(part);
	}
	mesh.bounds = {{-5, -5, -5}, {5, 5, 5}};
	return mesh;
}

// A bumpy field as OBJ text: n by n cells, no normals.
std::string field(int n)
{
	std::string text;
	for (int y = 0; y <= n; ++y) {
		for (int x = 0; x <= n; ++x) {
			text += "v " + std::to_string(x) + " " + std::to_string(0.02 * std::sin(x * 0.9) * std::cos(y * 0.7)) + " " + std::to_string(y) + "\n";
		}
	}
	for (int y = 0; y < n; ++y) {
		for (int x = 1; x <= n; ++x) {
			const int a = y * (n + 1) + x;
			text += "f " + std::to_string(a) + " " + std::to_string(a + n + 1) + " " + std::to_string(a + n + 2) + " " + std::to_string(a + 1) + "\n";
		}
	}
	return text;
}

ImportSettings levels(std::uint32_t count, float ratio = 0.5f, float error = 0.01f)
{
	ImportSettings settings;
	settings.lod_count = count;
	settings.lod_ratio = ratio;
	settings.lod_error = error;
	return settings;
}

std::vector<std::uint8_t> read_bytes(const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Bars of a square section, 5 to 10 m along each axis of a 20 m cube, in `steps` pieces each: long triangles that slant
// through it, as those of trusses and cables do.
MeshData bars(std::uint32_t count, std::uint32_t steps)
{
	MeshData mesh;
	std::uint32_t seed = 1;
	const auto random = [&] {
		seed = seed * 1664525u + 1013904223u;
		return double(seed >> 8) / double(1u << 24) * 10;
	};
	for (std::uint32_t bar = 0; bar < count; ++bar) {
		Point a{random(), random(), random()}, b{};
		for (std::size_t axis = 0; axis < 3; ++axis) {
			b[axis] = a[axis] + 5 + random() / 2;
			if (random() < 5) std::swap(a[axis], b[axis]);
		}
		const auto first = std::uint32_t(mesh.vertices.size());
		for (std::uint32_t step = 0; step <= steps; ++step)
			for (std::uint32_t corner = 0; corner < 4; ++corner) {
				const Point p = along(a, minus(b, a), double(step) / steps);
				MeshVertex v;
				v.position = {float(p[0] + (corner == 1 || corner == 2 ? 0.05 : 0)), float(p[1] + (corner >= 2 ? 0.05 : 0)), float(p[2])};
				mesh.vertices.push_back(v);
			}
		const auto quad = [&](std::uint32_t p, std::uint32_t q, std::uint32_t r, std::uint32_t s) {
			for (const std::uint32_t i : {p, q, r, p, r, s}) mesh.indices.push_back(first + i);
		};
		for (std::uint32_t step = 0; step < steps; ++step)
			for (std::uint32_t corner = 0; corner < 4; ++corner)
				quad(step * 4 + corner, step * 4 + (corner + 1) % 4, step * 4 + 4 + (corner + 1) % 4, step * 4 + 4 + corner);
		quad(3, 2, 1, 0);
		quad(steps * 4, steps * 4 + 1, steps * 4 + 2, steps * 4 + 3);
	}
	return mesh;
}

// A build without Filament has no meshoptimizer (docs/build/dependencies.md): a model asked for levels loads without
// them, and says so once. True when that is this build, with the promise checked; the case then has no more to look at.
bool none_are_made(MeshData mesh)
{
	if (mesh_levels_available()) return false;
	mesh.warnings.clear();
	make_mesh_levels(mesh, levels(3));
	ENGINE_CHECK(mesh.levels.empty());
	ENGINE_CHECK_EQ(mesh.warnings.size(), std::size_t(1));
	ENGINE_CHECK(!mesh.warnings.empty() && mesh.warnings[0].find("meshoptimizer") != std::string::npos);
	return true;
}

} // namespace

ENGINE_TEST(levels_take_triangles_away_within_the_error)
{
	MeshData mesh = ball(64, 32);
	if (none_are_made(mesh)) return;
	const auto vertices = mesh.vertices;
	const auto indices = mesh.indices;
	ENGINE_REQUIRE(open_edges(mesh, mesh.indices) == 0);
	make_mesh_levels(mesh, levels(4));
	ENGINE_CHECK(mesh.vertices == vertices); // The model is as it was.
	ENGINE_CHECK(mesh.indices == indices);
	ENGINE_CHECK(mesh.warnings.empty());
	ENGINE_REQUIRE(mesh.levels.size() == 3);
	std::size_t before = mesh.indices.size();
	float error = 0;
	for (const MeshLevel& level : mesh.levels) {
		const double off = furthest(mesh, level);
		printf("%zu triangles of %zu, error %.5f, furthest vertex %.5f\n", level.indices.size() / 3, mesh.indices.size() / 3, double(level.error), off);
		ENGINE_CHECK(double(level.indices.size()) <= double(before) * worthwhile_level_share);
		ENGINE_CHECK(level.error >= error);
		ENGINE_CHECK(level.error > 0);
		ENGINE_CHECK(level.error <= 0.01f);
		ENGINE_CHECK_NEAR(off, double(level.error), 1e-6); // Measured, vertex by vertex.
		ENGINE_CHECK_EQ(open_edges(mesh, level.indices), std::size_t(0)); // The parts still meet.
		ENGINE_REQUIRE(level.parts.size() == 2);
		ENGINE_CHECK_EQ(level.parts[0].first_index, 0u);
		ENGINE_CHECK_EQ(level.parts[1].first_index, level.parts[0].index_count);
		ENGINE_CHECK_EQ(std::size_t(level.parts[1].first_index) + level.parts[1].index_count, level.indices.size());
		// Each part draws its own vertices.
		const auto half = std::uint32_t(vertices.size() / 2);
		for (std::uint32_t i = 0; i < level.indices.size(); ++i) {
			ENGINE_REQUIRE(level.indices[i] < vertices.size());
			ENGINE_REQUIRE((level.indices[i] < half) == (i < level.parts[0].index_count));
		}
		before = level.indices.size();
		error = level.error;
	}
	ENGINE_CHECK(mesh.levels[1].indices.size() <= indices.size() / 4 + 6);
}

ENGINE_TEST(levels_are_the_same_every_time)
{
	MeshData first = ball(48, 24), second = ball(48, 24);
	if (none_are_made(first)) return;
	make_mesh_levels(first, levels(4, 0.4f, 0.02f));
	make_mesh_levels(second, levels(4, 0.4f, 0.02f));
	ENGINE_REQUIRE(!first.levels.empty());
	ENGINE_CHECK(first.levels == second.levels);
	make_mesh_levels(second, levels(4, 0.4f, 0.02f)); // Made again, not added to.
	ENGINE_CHECK(first.levels == second.levels);
}

ENGINE_TEST(levels_stop_at_the_error_and_are_only_made_when_asked)
{
	MeshData mesh = ball(64, 32);
	make_mesh_levels(mesh, levels(1));
	ENGINE_CHECK(mesh.levels.empty());
	ENGINE_CHECK(mesh.warnings.empty());
	if (none_are_made(mesh)) return;

	// A tight bound holds although the ratio asks for far fewer triangles.
	make_mesh_levels(mesh, levels(4, 0.1f, 0.001f));
	for (const MeshLevel& level : mesh.levels) {
		ENGINE_CHECK(level.error <= 0.001f);
		ENGINE_CHECK(double(level.indices.size()) > double(mesh.indices.size()) * 0.1);
	}
	// One no level can keep makes none, and says so.
	mesh.levels.clear();
	mesh.warnings.clear();
	make_mesh_levels(mesh, levels(4, 0.5f, 1e-7f));
	ENGINE_CHECK(mesh.levels.empty());
	ENGINE_REQUIRE(mesh.warnings.size() == 1);
	ENGINE_CHECK(mesh.warnings[0].find("lod.error") != std::string::npos);
	// Settings no .meta can hold are not followed.
	for (const auto& odd : {levels(3, 0), levels(3, 1), levels(3, 0.5f, 0), levels(3, std::nanf(""))}) {
		make_mesh_levels(mesh, odd);
		ENGINE_CHECK(mesh.levels.empty());
	}
	// Nothing, a point, a line.
	MeshData bare;
	make_mesh_levels(bare, levels(3));
	ENGINE_CHECK(bare.levels.empty());
	bare.vertices.resize(3);
	bare.indices = {0, 1, 2};
	make_mesh_levels(bare, levels(3));
	ENGINE_CHECK(bare.levels.empty());
}

ENGINE_TEST(importers_make_levels_from_the_settings)
{
	const auto plain = import_obj(field(24));
	ENGINE_REQUIRE(plain);
	ENGINE_CHECK(plain.value().levels.empty());
	const auto detailed = import_obj(field(24), levels(3));
	ENGINE_REQUIRE(detailed);
	ENGINE_CHECK(detailed.value().vertices == plain.value().vertices);
	ENGINE_CHECK(detailed.value().indices == plain.value().indices);
	if (none_are_made(plain.value())) {
		ENGINE_CHECK(detailed.value().levels.empty());
		ENGINE_CHECK_EQ(detailed.value().warnings.size(), plain.value().warnings.size() + 1);
		return;
	}
	ENGINE_REQUIRE(detailed.value().levels.size() == 2);
	ENGINE_REQUIRE(detailed.value().levels[0].parts.size() == 1); // An OBJ has no parts: one for the whole.
	ENGINE_CHECK_EQ(std::size_t(detailed.value().levels[0].parts[0].index_count), detailed.value().levels[0].indices.size());
	// Its size does not matter to the shape: a hundredth of it gives as many triangles.
	auto small = levels(3);
	small.mesh_scale = 0.01f;
	const auto scaled = import_obj(field(24), small);
	ENGINE_REQUIRE(scaled);
	ENGINE_REQUIRE(scaled.value().levels.size() == 2);
	ENGINE_CHECK_NEAR(double(scaled.value().levels[1].error), double(detailed.value().levels[1].error), 1e-4);
}

ENGINE_TEST(a_faceted_model_is_simplified_and_keeps_its_seams)
{
	// Every triangle with its own three vertices and its own normal, as flat-shaded models have them.
	const MeshData smooth = ball(32, 16);
	MeshData faceted;
	faceted.submeshes = smooth.submeshes;
	for (std::size_t i = 0; i < smooth.indices.size(); i += 3) {
		const Point a = at(smooth, smooth.indices[i]), b = at(smooth, smooth.indices[i + 1]), c = at(smooth, smooth.indices[i + 2]);
		const Point u = minus(b, a), w = minus(c, a);
		Point n{u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
		const double size = length(n);
		for (std::size_t k = 0; k < 3; ++k) {
			MeshVertex v = smooth.vertices[smooth.indices[i + k]];
			v.normal = {float(n[0] / size), float(n[1] / size), float(n[2] / size)};
			faceted.indices.push_back(std::uint32_t(faceted.vertices.size()));
			faceted.vertices.push_back(v);
		}
	}
	if (none_are_made(faceted)) return;
	MeshData textured = faceted;
	make_mesh_levels(faceted, levels(3, 0.5f, 0.03f));
	ENGINE_REQUIRE(faceted.levels.size() == 2);
	for (const MeshLevel& level : faceted.levels) {
		ENGINE_CHECK_EQ(open_edges(faceted, level.indices), std::size_t(0));
		ENGINE_CHECK_NEAR(furthest(faceted, level), double(level.error), 1e-6);
		// Each corner took, of the normals in its place, the one nearest to the way its triangle faces.
		double least = 1;
		for (std::size_t i = 0; i < level.indices.size(); i += 3) {
			const Point a = at(faceted, level.indices[i]);
			const Point u = minus(at(faceted, level.indices[i + 1]), a), w = minus(at(faceted, level.indices[i + 2]), a);
			const Point n{u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
			for (std::size_t k = 0; k < 3; ++k) {
				const auto& normal = faceted.vertices[level.indices[i + k]].normal;
				const double along = dot(n, {double(normal[0]), double(normal[1]), double(normal[2])}) / length(n);
				least = std::min(least, along);
				const auto part = level.indices[i + k] < faceted.submeshes[0].index_count;
				for (std::uint32_t other = 0; other < faceted.vertices.size(); ++other) {
					if (faceted.vertices[other].position != faceted.vertices[level.indices[i + k]].position || (other < faceted.submeshes[0].index_count) != part) continue;
					const auto& rival = faceted.vertices[other].normal;
					ENGINE_REQUIRE(dot(n, {double(rival[0]), double(rival[1]), double(rival[2])}) / length(n) <= along + 1e-9);
				}
			}
		}
		printf("faceted: %zu triangles of %zu, a normal at most %.0f degrees off\n", level.indices.size() / 3, faceted.indices.size() / 3, std::acos(least) * 57.29578);
		ENGINE_CHECK(least > 0.85);
	}
	// Each triangle with texture coordinates of its own: joining those would smear the texture, so nothing moves.
	for (std::size_t i = 0; i < textured.vertices.size(); ++i) textured.vertices[i].uv = {float(i), float(i % 7)};
	make_mesh_levels(textured, levels(3, 0.5f, 0.03f));
	ENGINE_CHECK(textured.levels.empty());
	ENGINE_CHECK_EQ(textured.warnings.size(), std::size_t(1));
}

ENGINE_TEST(a_skinned_model_keeps_its_skeleton_beside_its_levels)
{
	const fs::path path = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter/Assets/models/Mannequin.glb";
	const auto bytes = read_bytes(path);
	ENGINE_REQUIRE(!bytes.empty());
	const auto plain = import_glb(bytes);
	const auto detailed = import_glb(bytes, levels(3));
	ENGINE_REQUIRE(plain);
	ENGINE_REQUIRE(detailed);
	ENGINE_CHECK(plain.value().levels.empty());
	ENGINE_CHECK(detailed.value().vertices == plain.value().vertices);
	ENGINE_CHECK(detailed.value().indices == plain.value().indices);
	ENGINE_CHECK(detailed.value().skin == plain.value().skin);
	ENGINE_CHECK(detailed.value().clips == plain.value().clips);
	ENGINE_CHECK(detailed.value().bounds == plain.value().bounds);
	if (none_are_made(plain.value())) {
		ENGINE_CHECK(detailed.value().levels.empty());
		return;
	}
	ENGINE_REQUIRE(!detailed.value().levels.empty());
	for (const MeshLevel& level : detailed.value().levels) {
		ENGINE_CHECK_EQ(level.parts.size(), plain.value().submeshes.size());
		ENGINE_CHECK(level.error <= 0.01f);
		printf("Mannequin: %zu triangles of %zu, error %.5f\n", level.indices.size() / 3, plain.value().indices.size() / 3, double(level.error));
	}
}

ENGINE_TEST(long_slanting_triangles_are_measured_exactly)
{
	MeshData mesh = bars(60, 4);
	if (none_are_made(mesh)) return;
	make_mesh_levels(mesh, levels(2, 0.35f));
	ENGINE_REQUIRE(mesh.levels.size() == 1);
	ENGINE_CHECK(mesh.levels[0].error > 0);
	ENGINE_CHECK_NEAR(furthest(mesh, mesh.levels[0]), double(mesh.levels[0].error), 1e-6);
}

ENGINE_TEST(levels_of_long_slanting_triangles_are_made_in_time)
{
	// A grid that lists a triangle in every cell its box touches took 2.4 s and a gigabyte for such a model.
	MeshData mesh = bars(800, 4);
	if (none_are_made(mesh)) return;
	ENGINE_REQUIRE(mesh.indices.size() == 28800 * 3);
	std::vector<double> took;
	for (int i = 0; i < 3; ++i) {
		const auto start = std::chrono::steady_clock::now();
		make_mesh_levels(mesh, levels(2, 0.35f));
		took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	}
	std::sort(took.begin(), took.end());
	ENGINE_REQUIRE(mesh.levels.size() == 1);
	printf("800 bars, %zu triangles: a level of %zu in %.1f ms\n", mesh.indices.size() / 3, mesh.levels[0].indices.size() / 3, took[1]);
	ENGINE_CHECK(took[1] < 400);
}

ENGINE_TEST(meta_holds_the_level_settings)
{
	const auto meta = parse_meta("version = 1\nlod.count = 3\nlod.ratio = 0.25\nlod.error = 0.02\n");
	ENGINE_REQUIRE(meta);
	ENGINE_CHECK_EQ(meta.value().settings.lod_count, 3u);
	ENGINE_CHECK_EQ(meta.value().settings.lod_ratio, 0.25f);
	ENGINE_CHECK_EQ(meta.value().settings.lod_error, 0.02f);
	const auto again = parse_meta(write_meta(meta.value()));
	ENGINE_REQUIRE(again);
	ENGINE_CHECK(again.value().settings == meta.value().settings);
	// The defaults are not written, so a .meta without levels stays as it was.
	const std::string bare = write_meta(MetaFile{});
	ENGINE_CHECK(bare.find("lod") == std::string::npos);
	const auto defaults = parse_meta("version = 1\n");
	ENGINE_REQUIRE(defaults);
	ENGINE_CHECK_EQ(defaults.value().settings.lod_count, 1u);
	for (const std::string bad : {"lod.count = 0", "lod.count = 5", "lod.count = 2.5", "lod.count = -1", "lod.count = 3\nlod.count = 3", "lod.ratio = 0",
			 "lod.ratio = 1", "lod.ratio = nan", "lod.ratio = 0.5\nlod.ratio = 0.5", "lod.error = 0", "lod.error = 1.5", "lod.error = x",
			 "lod.error = 0.1\nlod.error = 0.1", "lod.levels = 3"}) {
		const auto refused = parse_meta("version = 1\n" + bad + "\n");
		ENGINE_CHECK(!refused);
		if (!refused) ENGINE_CHECK(refused.error().message.find("lod.") != std::string::npos);
	}
}

ENGINE_TEST(changing_the_level_settings_imports_the_model_again)
{
	const fs::path root = fs::current_path() / "asset_tests_tmp" / "mesh_levels";
	fs::remove_all(root);
	fs::create_directories(root);
	const auto write = [&](const char* name, const std::string& text) {
		std::ofstream out(root / name, std::ios::binary);
		out << text;
	};
	write("field.obj", field(24));
	write("field.obj.meta", "version = 1\nid = 00000000000000f1\n");
	auto opened = AssetDatabase::open(root);
	ENGINE_REQUIRE(opened);
	AssetDatabase database = std::move(opened.value());
	ENGINE_REQUIRE(database.scan());
	const AssetId id{0xf1};
	const auto plain = database.load_mesh(id);
	ENGINE_REQUIRE(plain);
	ENGINE_CHECK(plain.value().data->levels.empty());
	write("field.obj.meta", "version = 1\nid = 00000000000000f1\nlod.count = 3\n");
	ENGINE_REQUIRE(database.scan());
	const auto detailed = database.load_mesh(id);
	ENGINE_REQUIRE(detailed);
	ENGINE_CHECK_EQ(detailed.value().data->levels.size(), std::size_t(mesh_levels_available() ? 2 : 0));
	ENGINE_CHECK(detailed.value().revision != plain.value().revision);
}

// Prints only: what making levels adds to an import. With GAMEENGINE_TEST_MODELS naming a folder, its .glb files with the
// settings of their .meta (docs/evidence/m12-lod).
ENGINE_TEST(what_levels_cost)
{
	const auto ms = [](const auto& work) {
		std::vector<double> took;
		for (int i = 0; i < 5; ++i) {
			const auto start = std::chrono::steady_clock::now();
			work();
			took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
		}
		std::sort(took.begin(), took.end());
		return took[2];
	};
	for (const std::uint32_t size : {32u, 128u, 256u}) {
		MeshData mesh = ball(size * 2, size);
		const double took = ms([&] { make_mesh_levels(mesh, levels(3)); });
		printf("a ball of %zu triangles: 2 levels in %.2f ms\n", mesh.indices.size() / 3, took);
	}
	const char* folder = std::getenv("GAMEENGINE_TEST_MODELS");
	if (!folder) return;
	std::size_t models = 0, full = 0, vertices = 0, bytes = 0;
	double with = 0, without = 0, slowest = 0, worst = 0;
	std::array<std::size_t, max_mesh_levels> triangles{}, made{};
	for (const auto& entry : fs::directory_iterator(folder)) {
		if (entry.path().extension() != ".glb") continue;
		const auto data = read_bytes(entry.path());
		const auto text = read_bytes(entry.path().string() + ".meta");
		const auto meta = parse_meta(std::string(text.begin(), text.end()));
		ENGINE_REQUIRE(meta);
		ImportSettings plain = meta.value().settings;
		plain.lod_count = 1;
		const auto mesh = import_glb(data, meta.value().settings);
		ENGINE_REQUIRE(mesh);
		const double long_way = ms([&] { ENGINE_REQUIRE(import_glb(data, meta.value().settings)); });
		const double short_way = ms([&] { ENGINE_REQUIRE(import_glb(data, plain)); });
		++models;
		with += long_way;
		without += short_way;
		slowest = std::max(slowest, long_way - short_way);
		full += mesh.value().indices.size() / 3;
		vertices += mesh.value().vertices.size();
		std::string said;
		for (std::size_t k = 0; k < mesh.value().levels.size(); ++k) {
			const auto& level = mesh.value().levels[k];
			const double off = furthest(mesh.value(), level);
			++made[k];
			triangles[k] += level.indices.size() / 3;
			bytes += level.indices.size() * 4;
			worst = std::max(worst, off / double(level.error));
			said += ", " + std::to_string(level.indices.size() / 3) + " (error " + std::to_string(level.error) + ", furthest " + std::to_string(off) + ")";
		}
		printf("%s, %.1f m: %zu%s\n", entry.path().filename().string().c_str(), longest_side(mesh.value()), mesh.value().indices.size() / 3, said.c_str());
	}
	printf("%zu models, %zu vertices, %zu triangles\n", models, vertices, full);
	for (std::size_t k = 0; k < made.size(); ++k)
		if (made[k]) printf("level %zu: %zu models have one, %zu triangles in all\n", k + 1, made[k], triangles[k]);
	printf("import without levels %.1f ms, with them %.1f ms; the most one model's levels took %.2f ms\n", without, with, slowest);
	printf("index bytes added %zu; a vertex's distance to a level is at most %.1f times the level's error\n", bytes, worst);
}
