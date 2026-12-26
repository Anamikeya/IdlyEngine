// Levels of detail of a model (Milestone 12, slice 3): coarser index lists over the model's own vertices, made by
// meshoptimizer 0.18, the copy Filament carries (cmake/GameEngineDependencies.cmake links it).

#include "engine/assets/importers.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef ENGINE_ASSETS_HAVE_MESHOPTIMIZER
#include <meshoptimizer.h>
#endif

namespace engine::assets {

#ifndef ENGINE_ASSETS_HAVE_MESHOPTIMIZER

bool mesh_levels_available() noexcept { return false; }

void make_mesh_levels(MeshData& mesh, const ImportSettings& settings)
{
	mesh.levels.clear();
	if (settings.lod_count > 1) {
		mesh.warnings.push_back("levels of detail were asked for, but this build has no meshoptimizer to make them: the model is drawn in full detail");
	}
}

#else

namespace {

using Point = std::array<double, 3>;

Point minus(const Point& a, const Point& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Point& a, const Point& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point cross(const Point& a, const Point& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double square_from(const Point& p, const Point& a, const Point& d, double t)
{
	const Point off = minus(p, {a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t});
	return dot(off, off);
}

// The square of the distance from a point to a triangle: to the plane where the point is above the triangle, otherwise to
// the nearest edge. Those of no area have their edges.
double square_distance(const Point& p, const std::array<Point, 3>& t)
{
	double least = std::numeric_limits<double>::max();
	const Point ab = minus(t[1], t[0]), ac = minus(t[2], t[0]);
	const Point n = cross(ab, ac);
	bool above = dot(n, n) > 0;
	for (std::size_t k = 0; k < 3; ++k) {
		const Point &a = t[k], edge = minus(t[(k + 1) % 3], a), to = minus(p, a);
		const double length = dot(edge, edge);
		least = std::min(least, square_from(p, a, edge, length > 0 ? std::clamp(dot(to, edge) / length, 0.0, 1.0) : 0));
		const Point inwards = cross(n, edge);
		above = above && dot(inwards, to) >= 0;
	}
	if (!above) return least;
	const double off = dot(n, minus(p, t[0]));
	return std::min(least, off * off / dot(n, n));
}

// Finds how far a point is from the triangles of a level. They are in a tree of boxes, halved by their middles along the
// longest side. The box of a long slanting triangle holds much that is not near it, so such a one has up to 8 boxes, each
// around a piece of it. So the tree's size goes by the number of triangles alone.
class Surface {
public:
	Surface(const std::vector<float>& positions, const std::uint32_t* indices, std::size_t count)
	{
		triangles_.reserve(count / 3);
		for (std::size_t i = 0; i < count; i += 3) {
			auto& t = triangles_.emplace_back();
			for (std::size_t c = 0; c < 3; ++c)
				for (std::size_t a = 0; a < 3; ++a) t[c][a] = double(positions[std::size_t(indices[i + c]) * 3 + a]);
			box(t, std::uint32_t(triangles_.size() - 1), 8);
		}
		nodes_.reserve(boxes_.size());
		add(0, boxes_.size());
	}

	// Exact when it is more than `enough`; otherwise only known not to be. Begins with the triangle that was nearest to
	// the point before: vertices that follow each other mostly lie together.
	double square_to(const Point& p, double enough)
	{
		double least = square_distance(p, triangles_[nearest_]);
		if (least <= enough) return least;
		std::array<std::pair<std::uint32_t, double>, 64> open; // Halving 2^32 boxes goes no deeper than 32.
		std::size_t waiting = 0;
		open[waiting++] = {0, 0.0};
		while (waiting > 0) {
			const auto [at, off] = open[--waiting];
			if (off >= least) continue;
			const Node& node = nodes_[at];
			if (node.right == 0) {
				for (std::uint32_t i = node.first; i < node.last; ++i) {
					if (square_to_box(p, boxes_[i]) >= least) continue;
					const double square = square_distance(p, triangles_[boxes_[i].triangle]);
					if (square < least) {
						least = square;
						nearest_ = boxes_[i].triangle;
					}
				}
				if (least <= enough) return least;
				continue;
			}
			std::pair<std::uint32_t, double> closer{at + 1, square_to_box(p, nodes_[at + 1])}, further{node.right, square_to_box(p, nodes_[node.right])};
			if (further.second < closer.second) std::swap(closer, further);
			open[waiting++] = further;
			open[waiting++] = closer;
		}
		return least;
	}

private:
	struct Box {
		Point low, high;
		std::uint32_t triangle = 0;
	};
	struct Node {
		Point low, high;
		std::uint32_t first = 0, last = 0; // Its boxes.
		std::uint32_t right = 0;           // Its second half; the first comes just after it. 0: not halved.
	};

	// Boxes `t`, a triangle or a piece of one, in up to `most` pieces.
	void box(const std::array<Point, 3>& t, std::uint32_t triangle, int most)
	{
		Box out;
		for (std::size_t a = 0; a < 3; ++a) {
			out.low[a] = std::min(std::min(t[0][a], t[1][a]), t[2][a]);
			out.high[a] = std::max(std::max(t[0][a], t[1][a]), t[2][a]);
		}
		out.triangle = triangle;
		const Point side = minus(out.high, out.low), n = cross(minus(t[1], t[0]), minus(t[2], t[0]));
		const double around = side[0] * side[1] + side[1] * side[2] + side[2] * side[0];
		if (most == 1 || around * around <= 64 * dot(n, n)) { // Upright and square to an axis, it is as large as `n` is long.
			boxes_.push_back(out);
			return;
		}
		std::size_t longest = 0;
		double most_square = 0;
		for (std::size_t k = 0; k < 3; ++k) {
			const Point edge = minus(t[(k + 1) % 3], t[k]);
			if (dot(edge, edge) > most_square) {
				most_square = dot(edge, edge);
				longest = k;
			}
		}
		const Point &a = t[longest], &b = t[(longest + 1) % 3], &c = t[(longest + 2) % 3];
		const Point middle{(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2};
		box({a, middle, c}, triangle, most / 2);
		box({middle, b, c}, triangle, most / 2);
	}
	std::uint32_t add(std::size_t first, std::size_t last)
	{
		const auto at = std::uint32_t(nodes_.size());
		Node node;
		node.low.fill(std::numeric_limits<double>::max());
		node.high.fill(std::numeric_limits<double>::lowest());
		node.first = std::uint32_t(first);
		node.last = std::uint32_t(last);
		for (std::size_t i = first; i < last; ++i)
			for (std::size_t a = 0; a < 3; ++a) {
				node.low[a] = std::min(node.low[a], boxes_[i].low[a]);
				node.high[a] = std::max(node.high[a], boxes_[i].high[a]);
			}
		nodes_.push_back(node);
		if (last - first > 4) {
			std::size_t axis = 0;
			for (std::size_t a = 1; a < 3; ++a)
				if (node.high[a] - node.low[a] > node.high[axis] - node.low[axis]) axis = a;
			const std::size_t half = first + (last - first) / 2;
			std::nth_element(boxes_.begin() + std::ptrdiff_t(first), boxes_.begin() + std::ptrdiff_t(half), boxes_.begin() + std::ptrdiff_t(last),
				[axis](const Box& a, const Box& b) { return a.low[axis] + a.high[axis] < b.low[axis] + b.high[axis]; });
			add(first, half);
			const std::uint32_t right = add(half, last);
			nodes_[at].right = right;
		}
		return at;
	}
	static double square_to_box(const Point& p, const auto& box)
	{
		double square = 0;
		for (std::size_t a = 0; a < 3; ++a) {
			const double beyond = std::max(std::max(box.low[a] - p[a], p[a] - box.high[a]), 0.0); // Two calls: a list of three is slow here.
			square += beyond * beyond;
		}
		return square;
	}

	std::vector<std::array<Point, 3>> triangles_;
	std::vector<Box> boxes_;
	std::vector<Node> nodes_;
	std::uint32_t nearest_ = 0;
};

// Vertices of the model taken as one: in one place, with one texture coordinate and the same bones.
using Corner = std::vector<std::uint32_t>;
using CornerKey = std::array<float, 13>;
struct CornerHash {
	std::size_t operator()(const CornerKey& key) const noexcept
	{
		std::uint64_t hash = 14695981039346656037ull;
		for (const float value : key) hash = (hash ^ std::bit_cast<std::uint32_t>(value)) * 1099511628211ull;
		return static_cast<std::size_t>(hash ^ (hash >> 32));
	}
};

CornerKey corner_key(const MeshData& mesh, std::uint32_t vertex)
{
	const MeshVertex& v = mesh.vertices[vertex];
	CornerKey key{v.position[0], v.position[1], v.position[2], v.uv[0], v.uv[1]};
	if (vertex < mesh.skin.influences.size()) {
		const VertexInfluence& follows = mesh.skin.influences[vertex];
		for (std::size_t k = 0; k < 4; ++k) {
			key[5 + k] = float(follows.binding[k]);
			key[9 + k] = follows.weight[k];
		}
	}
	for (float& value : key) value += 0.0f; // -0 is 0.
	return key;
}

// Of the vertices taken as one, the one whose normal is nearest to the way a triangle faces; the first of equals.
std::uint32_t facing_most(const MeshData& mesh, const Corner& corner, const Point& facing)
{
	std::uint32_t best = corner.front();
	double most = std::numeric_limits<double>::lowest();
	for (const std::uint32_t vertex : corner) {
		const auto& n = mesh.vertices[vertex].normal;
		const double along = dot(facing, {double(n[0]), double(n[1]), double(n[2])});
		if (along > most) {
			most = along;
			best = vertex;
		}
	}
	return best;
}

// The furthest a vertex of the model is from a level's surface. meshoptimizer's own figure is a mean over areas: on the
// models tried, vertices were from a quarter of it to 1.8 times it away. At least `none`: so near counts as on the surface,
// or the rounding of flat faces would have every vertex measured against all that is around it.
constexpr double least_told = 1e-6; // Of the model's longest side.
double strays(const std::vector<float>& positions, const std::uint32_t* indices, std::size_t count, double none)
{
	Surface surface(positions, indices, count);
	std::vector<bool> drawn(positions.size() / 3);
	for (std::size_t i = 0; i < count; ++i) drawn[indices[i]] = true; // On the surface: a corner of it.
	double most = none * none;
	for (std::size_t v = 0; v < drawn.size(); ++v)
		if (!drawn[v]) most = std::max(most, surface.square_to({double(positions[v * 3]), double(positions[v * 3 + 1]), double(positions[v * 3 + 2])}, most));
	return std::sqrt(most);
}

} // namespace

bool mesh_levels_available() noexcept { return true; }

void make_mesh_levels(MeshData& mesh, const ImportSettings& settings)
{
	mesh.levels.clear();
	const std::uint32_t count = std::min(settings.lod_count, max_mesh_levels);
	if (count < 2 || mesh.indices.empty() || mesh.vertices.empty() || !(settings.lod_ratio > 0) || !(settings.lod_ratio < 1) || !(settings.lod_error > 0)) {
		return;
	}
	std::vector<IndexRange> ranges;
	for (const SubMesh& part : mesh.submeshes) {
		ranges.push_back({part.first_index, part.index_count});
	}
	if (ranges.empty()) {
		ranges.push_back({0, static_cast<std::uint32_t>(mesh.indices.size())});
	}
	// All parts are simplified together, or the edges where they meet could not be: to each alone they are its border. Each
	// gets vertices of its own for it, so that a triangle still tells its part: meshoptimizer sees two vertices in one place
	// as a seam and moves both. Three or more it never moves, so those of one part that differ only in their normals are
	// one here, or a faceted model could not be simplified at all.
	constexpr std::uint32_t unused = std::numeric_limits<std::uint32_t>::max();
	std::vector<Corner> corners;
	std::vector<std::uint32_t> part_of;
	std::vector<float> positions;
	std::vector<std::uint32_t> indices;
	std::vector<std::uint32_t> local(mesh.vertices.size(), unused);
	std::unordered_map<CornerKey, std::uint32_t, CornerHash> joined;
	for (std::size_t p = 0; p < ranges.size(); ++p) {
		std::vector<std::uint32_t> taken;
		joined.clear();
		for (std::uint32_t i = 0; i < ranges[p].index_count; ++i) {
			const std::uint32_t vertex = mesh.indices[ranges[p].first_index + i];
			if (local[vertex] == unused) {
				const auto [at, fresh] = joined.try_emplace(corner_key(mesh, vertex), static_cast<std::uint32_t>(corners.size()));
				if (fresh) {
					corners.emplace_back();
					part_of.push_back(static_cast<std::uint32_t>(p));
					const auto& position = mesh.vertices[vertex].position;
					positions.insert(positions.end(), position.begin(), position.end());
				}
				local[vertex] = at->second;
				corners[at->second].push_back(vertex);
				taken.push_back(vertex);
			}
			indices.push_back(local[vertex]);
		}
		for (const std::uint32_t vertex : taken) {
			local[vertex] = unused;
		}
	}
	if (indices.empty()) {
		return;
	}

	double extent = 0; // The longest side.
	for (std::size_t a = 0; a < 3; ++a) {
		float low = positions[a], high = positions[a];
		for (std::size_t i = a; i < positions.size(); i += 3) {
			low = std::min(low, positions[i]);
			high = std::max(high, positions[i]);
		}
		extent = std::max(extent, double(high) - double(low));
	}
	if (!(extent > 0) || !std::isfinite(extent)) {
		return;
	}

	std::size_t before = indices.size();
	float error = 0;
	double share = 1;
	std::vector<std::uint32_t> simplified(indices.size());
	std::vector<std::vector<std::uint32_t>> by_part(ranges.size());
	for (std::uint32_t k = 1; k < count; ++k) {
		share *= static_cast<double>(settings.lod_ratio);
		// Each level is made from the model itself, not from the level before it, so its error is against the model. The
		// model's outer border is locked, so pieces that meet along one still do.
		const auto target = static_cast<std::size_t>(static_cast<double>(indices.size() / 3) * share) * 3;
		// meshoptimizer keeps to a mean error; a level with a vertex further off than lod.error is made again under a
		// tighter one, and given up after a few times.
		std::size_t kept = 0;
		double strayed = 0;
		float bound = settings.lod_error;
		for (int tries = 0; tries < 4; ++tries) {
			kept = meshopt_simplify(simplified.data(), indices.data(), indices.size(), positions.data(), corners.size(), sizeof(float) * 3, target, bound,
				meshopt_SimplifyLockBorder, nullptr);
			if (kept == 0) {
				break;
			}
			strayed = strays(positions, simplified.data(), kept, extent * least_told) / extent;
			if (strayed <= double(settings.lod_error)) {
				break;
			}
			kept = 0;
			bound *= std::min(0.9f * settings.lod_error / float(strayed), 0.7f);
		}
		// A level that takes little away is not worth a renderable of its own, and those after it would take no more.
		if (kept == 0 || static_cast<double>(kept) > static_cast<double>(before) * worthwhile_level_share) {
			break;
		}
		MeshLevel level;
		for (std::size_t i = 0; i < kept; i += 3) {
			auto& part = by_part[part_of[simplified[i]]];
			std::array<Point, 3> at;
			for (std::size_t c = 0; c < 3; ++c) {
				for (std::size_t a = 0; a < 3; ++a) at[c][a] = double(positions[std::size_t(simplified[i + c]) * 3 + a]);
			}
			const Point facing = cross(minus(at[1], at[0]), minus(at[2], at[0]));
			for (std::size_t c = 0; c < 3; ++c) {
				part.push_back(facing_most(mesh, corners[simplified[i + c]], facing));
			}
		}
		for (auto& part : by_part) {
			level.parts.push_back({static_cast<std::uint32_t>(level.indices.size()), static_cast<std::uint32_t>(part.size())});
			level.indices.insert(level.indices.end(), part.begin(), part.end());
			part.clear();
		}
		error = std::max(error, float(strayed));
		level.error = error;
		before = kept;
		mesh.levels.push_back(std::move(level));
	}
	if (mesh.levels.empty()) {
		mesh.warnings.push_back("levels of detail were asked for, but the model cannot be simplified within lod.error: it is drawn in full detail");
	}
}

#endif

} // namespace engine::assets
