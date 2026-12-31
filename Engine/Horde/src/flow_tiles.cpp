// The horde's flow field in tiles (Milestone 12, slice 6). See flow_tiles.h for what it does and why.
#include <engine/horde/flow_tiles.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <utility>

namespace engine::horde {

namespace {

constexpr std::uint16_t no_way = 0xffff;
constexpr std::uint32_t bucket_count = 32; // More than the dearest step, so a bucket holds one distance at a time.
constexpr std::size_t most_window = std::size_t(FlowTiles::max_tile + 2) * std::size_t(FlowTiles::max_tile + 2);

std::uint64_t heap_item(std::uint32_t distance, std::uint32_t node)
{
	return std::uint64_t(distance) << 32 | node;
}

} // namespace

std::uint32_t FlowTiles::tile_of(std::uint32_t cell) const
{
	const int c = int(cell) % columns_, r = int(cell) / columns_;
	return std::uint32_t((r / tile_) * tiles_x_ + c / tile_);
}

std::uint32_t FlowTiles::in_window(std::uint32_t cell, std::uint32_t tile) const
{
	const int c = int(cell) % columns_ - int(tile) % tiles_x_ * tile_ + 1, r = int(cell) / columns_ - int(tile) / tiles_x_ * tile_ + 1;
	return std::uint32_t(r * (tile_ + 2) + c);
}

std::uint32_t FlowTiles::window_cell(std::uint32_t at, std::uint32_t tile) const
{
	const int c = int(at) % (tile_ + 2) - 1 + int(tile) % tiles_x_ * tile_, r = int(at) / (tile_ + 2) - 1 + int(tile) / tiles_x_ * tile_;
	return std::uint32_t(r * columns_ + c);
}

void FlowTiles::build(int columns, int rows, std::span<const std::uint8_t> blocked, int tile)
{
	*this = {};
	columns_ = std::max(columns, 1);
	rows_ = std::max(rows, 1);
	tile_ = std::clamp(tile, min_tile, max_tile);
	tiles_x_ = (columns_ + tile_ - 1) / tile_;
	tiles_z_ = (rows_ + tile_ - 1) / tile_;
	const std::size_t tiles = tile_count();
	field_of_.assign(tiles, -1);
	seen_.assign(tiles, 0);
	open_.assign(std::size_t(columns_) * std::size_t(rows_), 0);
	for (std::size_t i = 0; i < open_.size() && i < blocked.size(); ++i) open_[i] = blocked[i] ? 0 : 1;
	// Where one can go from each cell: to an open neighbour, and across a corner only between two open cells.
	moves_.assign(open_.size(), 0);
	for (int r = 0; r < rows_; ++r) {
		const std::uint8_t *row = open_.data() + std::size_t(r) * std::size_t(columns_);
		const std::uint8_t *below = r > 0 ? row - columns_ : nullptr, *above = r + 1 < rows_ ? row + columns_ : nullptr;
		std::uint8_t *out = moves_.data() + std::size_t(r) * std::size_t(columns_);
		for (int c = 0; c < columns_; ++c) {
			if (!row[c]) continue;
			const bool right = c + 1 < columns_ && row[c + 1], left = c > 0 && row[c - 1];
			const bool up = above && above[c], down = below && below[c];
			out[c] = std::uint8_t((right ? 1 : 0) | (left ? 2 : 0) | (up ? 4 : 0) | (down ? 8 : 0) | (right && up && above[c + 1] ? 16 : 0) |
								  (right && down && below[c + 1] ? 32 : 0) | (left && up && above[c - 1] ? 64 : 0) |
								  (left && down && below[c - 1] ? 128 : 0));
		}
	}
	find_portals();
	first_way_.assign(tiles + 1, 0);
	for (std::size_t t = 0; t < tiles; ++t) {
		const std::uint32_t n = first_node_[t + 1] - first_node_[t];
		first_way_[t + 1] = first_way_[t] + n * n;
	}
	ways_.assign(first_way_.back(), no_way);
	for (std::uint32_t t = 0; t < tiles; ++t) {
		if (first_node_[t] == first_node_[t + 1]) continue;
		bool open = true;
		const int c0 = int(t) % tiles_x_ * tile_, r0 = int(t) / tiles_x_ * tile_;
		for (int r = r0; open && r < std::min(r0 + tile_, rows_); ++r) {
			const auto begin = open_.begin() + std::ptrdiff_t(r) * columns_ + c0;
			open = std::find(begin, begin + std::min(tile_, columns_ - c0), std::uint8_t(0)) == begin + std::min(tile_, columns_ - c0);
		}
		measure_tile(t, open);
	}
	to_goal_.assign(nodes_.size(), none);
	node_base_.assign(nodes_.size(), none);
}

void FlowTiles::find_portals()
{
	// Along one edge: the runs of cells open on both sides, cut into pieces about even.
	std::vector<Node> found;
	const auto edge = [&](int first, int step, int length, int across_by) {
		for (int i = 0; i < length;) {
			const auto both = [&](int k) { return open_[std::size_t(first + k * step)] && open_[std::size_t(first + k * step + across_by)]; };
			if (!both(i)) {
				++i;
				continue;
			}
			int end = i + 1;
			while (end < length && both(end)) ++end;
			const int pieces = (end - i + portal_cells - 1) / portal_cells;
			for (int p = 0; p < pieces; ++p) {
				const int a = i + (end - i) * p / pieces, b = i + (end - i) * (p + 1) / pieces, middle = a + (b - a) / 2;
				Node near_side, far_side;
				near_side.cell = std::uint32_t(first + middle * step);
				far_side.cell = near_side.cell + std::uint32_t(across_by);
				near_side.tile = tile_of(near_side.cell);
				far_side.tile = tile_of(far_side.cell);
				near_side.before = far_side.before = std::uint8_t(middle - a);
				near_side.after = far_side.after = std::uint8_t(b - 1 - middle);
				near_side.twin = std::uint32_t(found.size() + 1);
				far_side.twin = std::uint32_t(found.size());
				found.push_back(near_side);
				found.push_back(far_side);
			}
			i = end;
		}
	};
	for (int tz = 0; tz < tiles_z_; ++tz) {
		for (int tx = 0; tx < tiles_x_; ++tx) {
			const int c0 = tx * tile_, r0 = tz * tile_, c1 = std::min(c0 + tile_, columns_), r1 = std::min(r0 + tile_, rows_);
			if (tx + 1 < tiles_x_) edge(r0 * columns_ + c1 - 1, columns_, r1 - r0, 1);
			if (tz + 1 < tiles_z_) edge((r1 - 1) * columns_ + c0, 1, c1 - c0, columns_);
		}
	}
	// By tile, in the order found.
	first_node_.assign(tile_count() + 1, 0);
	for (const Node &n : found) ++first_node_[n.tile + 1];
	for (std::size_t t = 1; t < first_node_.size(); ++t) first_node_[t] += first_node_[t - 1];
	std::vector<std::uint32_t> place(found.size()), fill(first_node_.begin(), first_node_.end() - 1);
	for (std::size_t i = 0; i < found.size(); ++i) place[i] = fill[found[i].tile]++;
	nodes_.resize(found.size());
	for (std::size_t i = 0; i < found.size(); ++i) {
		nodes_[place[i]] = found[i];
		nodes_[place[i]].twin = place[found[i].twin];
	}
}

void FlowTiles::measure_tile(std::uint32_t tile, bool open)
{
	const std::uint32_t first = first_node_[tile], n = first_node_[tile + 1] - first;
	std::uint16_t *ways = ways_.data() + first_way_[tile];
	if (open) {
		// Nothing in the way: the fewest steps, straight and across.
		for (std::uint32_t i = 0; i < n; ++i) {
			const int ci = int(nodes_[first + i].cell) % columns_, ri = int(nodes_[first + i].cell) / columns_;
			for (std::uint32_t j = 0; j < n; ++j) {
				const int dc = std::abs(int(nodes_[first + j].cell) % columns_ - ci), dr = std::abs(int(nodes_[first + j].cell) / columns_ - ri);
				const int shorter = std::min(dc, dr);
				ways[i * n + j] = std::uint16_t(int(across) * shorter + int(straight) * (std::max(dc, dr) - shorter));
			}
		}
		return;
	}
	std::vector<std::uint32_t> window;
	std::vector<Seed> seeds;
	for (std::uint32_t i = 0; i < n; ++i) {
		make_window(tile, window);
		seeds.assign(1, {0, in_window(nodes_[first + i].cell, tile)});
		spread(tile, seeds, window);
		for (std::uint32_t j = 0; j < n; ++j) {
			const std::uint32_t d = window[in_window(nodes_[first + j].cell, tile)];
			ways[i * n + j] = d >= no_way ? no_way : std::uint16_t(d);
		}
	}
}

void FlowTiles::make_window(std::uint32_t tile, std::vector<std::uint32_t> &window) const
{
	// The cells round the tile hold 0, which nothing betters, so spreading stays inside; as do those past the level's end.
	const int side = tile_ + 2, wide = std::min(tile_, columns_ - int(tile) % tiles_x_ * tile_), high = std::min(tile_, rows_ - int(tile) / tiles_x_ * tile_);
	window.assign(std::size_t(side) * std::size_t(side), 0);
	for (int r = 1; r <= high; ++r) std::fill_n(window.begin() + std::ptrdiff_t(r) * side + 1, wide, none);
}

void FlowTiles::spread(std::uint32_t tile, std::vector<Seed> &seeds, std::vector<std::uint32_t> &window) const
{
	std::sort(seeds.begin(), seeds.end(), [](const Seed &a, const Seed &b) { return a.distance < b.distance || (a.distance == b.distance && a.at < b.at); });
	// Dijkstra with a ring of buckets, one a distance: a cell comes into one at most once a distance.
	static thread_local std::array<std::array<std::uint16_t, most_window>, bucket_count> buckets;
	std::array<std::uint32_t, bucket_count> held{};
	const int side = tile_ + 2;
	const std::uint32_t corner = window_cell(std::uint32_t(side + 1), tile); // The tile's first cell.
	std::array<int, 8> by{};
	for (std::size_t k = 0; k < 8; ++k) by[k] = neighbour_row[k] * side + neighbour_column[k];
	std::size_t next_seed = 0, pending = 0;
	std::uint32_t distance = 0;
	const auto leave = [&](std::uint32_t at) {
		const int r = int(at) / side - 1, c = int(at) % side - 1;
		unsigned moves = moves_[std::size_t(std::int64_t(corner) + std::int64_t(r) * columns_ + c)];
		for (std::size_t k = 0; moves; ++k, moves >>= 1) {
			if (!(moves & 1)) continue;
			const std::uint32_t to = std::uint32_t(int(at) + by[k]), d = distance + (k < 4 ? straight : across);
			// From round the tile some ways lead out of the window: past its ends, or into the cells round it again.
			if (to >= window.size() || d >= window[to]) continue;
			window[to] = d;
			auto &count = held[d % bucket_count];
			buckets[d % bucket_count][count++] = std::uint16_t(to);
			++pending;
		}
	};
	while (pending || next_seed < seeds.size()) {
		if (!pending) distance = std::max(distance, seeds[next_seed].distance);
		for (; next_seed < seeds.size() && seeds[next_seed].distance <= distance; ++next_seed) {
			const Seed &seed = seeds[next_seed];
			const int r = int(seed.at) / side, c = int(seed.at) % side;
			const bool inside = r > 0 && c > 0 && r <= tile_ && c <= tile_;
			if (inside) {
				if (window[seed.at] <= seed.distance) continue;
				window[seed.at] = seed.distance;
			}
			leave(seed.at);
		}
		auto &count = held[distance % bucket_count];
		// Leaving only ever fills later buckets.
		for (std::uint32_t i = 0; i < count; ++i) {
			const std::uint32_t at = buckets[distance % bucket_count][i];
			if (window[at] == distance) leave(at);
		}
		pending -= count;
		count = 0;
		++distance;
	}
}

void FlowTiles::set_goals(std::vector<Goal> goals)
{
	std::sort(goals.begin(), goals.end(), [](const Goal &a, const Goal &b) { return a.cell < b.cell || (a.cell == b.cell && a.cost < b.cost); });
	goals.erase(std::unique(goals.begin(), goals.end(), [](const Goal &a, const Goal &b) { return a.cell == b.cell; }), goals.end());
	if (goals == goals_) return;
	goals_ = std::move(goals);
	++goal_number_;
	const auto tiles = [&](const std::vector<Goal> &of) {
		std::vector<std::uint32_t> found;
		for (const Goal &g : of) found.push_back(tile_of(g.cell));
		std::sort(found.begin(), found.end());
		found.erase(std::unique(found.begin(), found.end()), found.end());
		return found;
	};
	const auto &heading = searching_ ? coming_goals_ : searched_goals_;
	goals_changed_ = goals_ != heading;
	goals_changed_tile_ = goals_changed_ && tiles(goals_) != tiles(heading);
}

void FlowTiles::start_search()
{
	searching_ = true;
	since_search_ = 0;
	goals_changed_ = goals_changed_tile_ = false;
	coming_goals_ = goals_;
	coming_.assign(nodes_.size(), none);
	crossed_.assign(nodes_.size(), 0);
	open_nodes_.clear();
	// The nodes of the goals' tiles, from the goals; both tables are few cells, so they are not counted.
	std::vector<std::uint32_t> window;
	std::vector<Seed> seeds;
	for (std::size_t i = 0; i < coming_goals_.size(); ++i) {
		const std::uint32_t tile = tile_of(coming_goals_[i].cell);
		if (std::any_of(coming_goals_.begin(), coming_goals_.begin() + std::ptrdiff_t(i), [&](const Goal &g) { return tile_of(g.cell) == tile; })) continue;
		seeds.clear();
		for (const Goal &g : coming_goals_)
			if (tile_of(g.cell) == tile) seeds.push_back({g.cost, in_window(g.cell, tile)});
		make_window(tile, window);
		spread(tile, seeds, window);
		for (std::uint32_t n = first_node_[tile]; n < first_node_[tile + 1]; ++n) {
			coming_[n] = window[in_window(nodes_[n].cell, tile)];
			if (coming_[n] != none) open_nodes_.push_back(heap_item(coming_[n], n));
		}
	}
	std::make_heap(open_nodes_.begin(), open_nodes_.end(), std::greater<>());
}

bool FlowTiles::search(std::uint32_t edges)
{
	const auto reach = [&](std::uint32_t node, std::uint32_t distance, bool crossed) {
		if (distance >= coming_[node]) return;
		coming_[node] = distance;
		crossed_[node] = crossed ? 1 : 0;
		open_nodes_.push_back(heap_item(distance, node));
		std::push_heap(open_nodes_.begin(), open_nodes_.end(), std::greater<>());
	};
	std::uint32_t looked = 0;
	while (!open_nodes_.empty()) {
		if (looked >= edges) return false;
		std::pop_heap(open_nodes_.begin(), open_nodes_.end(), std::greater<>());
		const std::uint32_t distance = std::uint32_t(open_nodes_.back() >> 32), node = std::uint32_t(open_nodes_.back());
		open_nodes_.pop_back();
		++looked;
		if (distance > coming_[node]) continue;
		const Node &n = nodes_[node];
		if (!crossed_[node]) {
			// Come through its tile, so it goes on across the edge: another way inside the tile would have been taken at once.
			reach(n.twin, distance + straight, true);
			continue;
		}
		const std::uint32_t first = first_node_[n.tile], count = first_node_[n.tile + 1] - first;
		const std::uint16_t *ways = ways_.data() + first_way_[n.tile] + std::size_t(node - first) * count;
		for (std::uint32_t j = 0; j < count; ++j) {
			if (ways[j] != no_way) reach(first + j, distance + ways[j], false);
		}
		looked += count;
	}
	searching_ = false;
	std::swap(to_goal_, coming_);
	searched_goals_ = coming_goals_;
	++version_;
	++counters_.searches;
	return true;
}

bool FlowTiles::still_good(std::uint32_t tile, Field &field) const
{
	// The same but for all the distances round it having grown or shrunk together.
	std::uint32_t least = none;
	for (std::uint32_t n = first_node_[tile]; n < first_node_[tile + 1]; ++n) least = std::min(least, to_goal_[nodes_[n].twin]);
	for (std::uint32_t n = first_node_[tile]; n < first_node_[tile + 1]; ++n) {
		const std::uint32_t d = to_goal_[nodes_[n].twin];
		if (node_base_[n] != (d == none ? none : d - least)) return false;
	}
	field.base = least == none ? 0 : least;
	field.version = version_;
	return true;
}

bool FlowTiles::make_field(std::uint32_t tile)
{
	std::vector<Seed> goals, edges;
	std::vector<std::uint32_t> inner; // Of each edge's cell, the one inside the tile it lies against.
	const auto here = [&](const std::vector<Goal> &from) {
		for (const Goal &g : from)
			if (tile_of(g.cell) == tile) goals.push_back({g.cost, in_window(g.cell, tile)});
	};
	here(goals_);
	const bool own = !goals.empty();
	// While the search has not caught up with the goals: a tile one has just left still leads to where it stood, as the
	// tiles round it do, and one it has come to leads to it first, for the ways out were measured from elsewhere.
	const bool behind = goals_ != searched_goals_;
	if (!own && behind) here(searched_goals_);
	if (version_ == 0 && !own) return false;
	const std::uint64_t whose = own ? goal_number_ : goals.empty() ? 0 : 1;
	std::uint32_t least = none;
	if (version_ != 0) {
		for (std::uint32_t n = first_node_[tile]; n < first_node_[tile + 1]; ++n) least = std::min(least, to_goal_[nodes_[n].twin]);
	}
	std::uint32_t base = least == none ? 0 : least;
	if (!goals.empty()) base = 0;
	const int side = tile_ + 2;
	for (std::uint32_t n = first_node_[tile]; n < first_node_[tile + 1]; ++n) {
		const Node &node = nodes_[n];
		const std::uint32_t d = version_ == 0 ? none : to_goal_[node.twin];
		node_base_[n] = d == none ? none : d - (least == none ? 0 : least);
		if (d == none) continue;
		const std::uint32_t twin = nodes_[node.twin].cell;
		const int middle = int(in_window(twin, tile)), own_cell = int(in_window(node.cell, tile)), along = std::abs(middle - own_cell) == 1 ? side : 1;
		for (int k = -int(node.before); k <= int(node.after); ++k) {
			edges.push_back({d - base + straight * std::uint32_t(std::abs(k)), std::uint32_t(middle + k * along)});
			inner.push_back(std::uint32_t(own_cell + k * along));
		}
	}
	const std::vector<Seed> given = edges; // Spreading sorts them.
	bool goals_first = false;
	if (field_of_[tile] < 0) {
		field_of_[tile] = std::int32_t(fields_.size());
		fields_.emplace_back();
	}
	Field &field = fields_[std::size_t(field_of_[tile])];
	std::vector<std::uint32_t> reached;
	make_window(tile, field.distance);
	if (own && behind) {
		goals_first = true;
		spread(tile, goals, field.distance);
		// Only cells the goals cannot be reached from inside the tile take the way out: all that the goals reached keeps
		// its distance, which is put back after.
		reached = field.distance;
		make_window(tile, field.distance);
		spread(tile, edges, field.distance);
		for (std::size_t i = 0; i < reached.size(); ++i)
			if (reached[i] != none) field.distance[i] = reached[i];
	} else {
		goals.insert(goals.end(), edges.begin(), edges.end());
		spread(tile, goals, field.distance);
	}
	// The cells round it: what they were given, or no way.
	for (int i = 0; i < side; ++i) {
		for (const int at : {i, (side - 1) * side + i, i * side, i * side + side - 1}) field.distance[std::size_t(at)] = none;
	}
	for (std::size_t i = 0; i < given.size(); ++i) {
		if (goals_first && reached[inner[i]] != none) continue;
		field.distance[given[i].at] = std::min(field.distance[given[i].at], given[i].distance);
	}
	field.base = base;
	field.version = version_;
	field.goals = whose;
	++counters_.fields_made;
	return true;
}

void FlowTiles::step(std::span<const std::uint32_t> agent_cells, const Budget &budget, std::uint32_t patience)
{
	++step_;
	++since_search_;
	asked_.clear();
	for (const std::uint32_t cell : agent_cells) {
		const std::uint32_t tile = tile_of(cell);
		if (seen_[tile] == step_) continue;
		seen_[tile] = step_;
		asked_.push_back(tile);
	}
	std::uint32_t made = 0;
	// First the goals' own tiles, when a goal has moved in them or into them; then tiles without a field; then those whose
	// field an ended search has put out of date.
	bool left = false;
	const auto make = [&](std::uint32_t tile) {
		if (made >= budget.fields) {
			left = true;
			return;
		}
		if (make_field(tile)) ++made;
	};
	for (const Goal &g : goals_) {
		const std::uint32_t tile = tile_of(g.cell);
		if (seen_[tile] == step_ && (field_of_[tile] < 0 || fields_[std::size_t(field_of_[tile])].goals != goal_number_)) make(tile);
	}
	for (const std::uint32_t tile : asked_)
		if (field_of_[tile] < 0) make(tile);
	// Goals can come back to where the last search had them before one ran for where they were meanwhile: then none will, and
	// a tile that got its field for them there must not go on leading to it.
	const bool search_owed = searching_ || goals_ != searched_goals_;
	for (const std::uint32_t tile : asked_) {
		if (field_of_[tile] < 0) continue;
		Field &field = fields_[std::size_t(field_of_[tile])];
		const bool deserted = field.goals > 1 && field.goals != goal_number_ && !search_owed;
		if (field.version == version_ && !deserted) continue;
		// A tile a goal is in, or was in when the field was made, is always made anew.
		const bool goal_near = std::any_of(goals_.begin(), goals_.end(), [&](const Goal &g) { return tile_of(g.cell) == tile; });
		if (field.version == version_ && goal_near) continue; // Seen to above.
		if (field.goals == 0 && !goal_near && still_good(tile, field)) {
			++counters_.fields_kept;
			continue;
		}
		make(tile);
	}
	// A new search only when every field is up with the last one, or goals that keep moving would leave some far behind.
	if (!searching_ && !left && (version_ == 0 ? !goals_.empty() : goals_changed_ && (goals_changed_tile_ || since_search_ >= patience))) start_search();
	if (searching_) search(budget.edges);
}

void FlowTiles::settle(std::span<const std::uint32_t> agent_cells)
{
	const Budget all{none, none};
	for (int i = 0; i < 3; ++i) step(agent_cells, all, 0);
}

int FlowTiles::next(std::uint32_t cell) const
{
	const std::uint32_t tile = tile_of(cell);
	if (field_of_[tile] < 0) return waiting;
	const Field &field = fields_[std::size_t(field_of_[tile])];
	const std::uint32_t at = in_window(cell, tile);
	std::uint32_t best = field.distance[at];
	int found = at_goal;
	if (best == none) return found;
	const int side = tile_ + 2;
	unsigned moves = moves_[cell];
	for (int k = 0; moves; ++k, moves >>= 1) {
		if (!(moves & 1)) continue;
		const std::uint32_t d = field.distance[std::size_t(int(at) + neighbour_row[k] * side + neighbour_column[k])];
		if (d >= best) continue;
		best = d;
		found = k;
	}
	return found;
}

std::uint32_t FlowTiles::distance(std::uint32_t cell) const
{
	if (version_ == 0) return none;
	const std::uint32_t tile = tile_of(cell);
	// Worked out here: the fields kept may be a search behind.
	std::vector<Seed> seeds;
	for (const Goal &g : searched_goals_)
		if (tile_of(g.cell) == tile) seeds.push_back({g.cost, in_window(g.cell, tile)});
	for (std::uint32_t n = first_node_[tile]; n < first_node_[tile + 1]; ++n) {
		const Node &node = nodes_[n];
		if (to_goal_[node.twin] == none) continue;
		const std::uint32_t twin = nodes_[node.twin].cell;
		const int middle = int(in_window(twin, tile)), along = std::abs(middle - int(in_window(node.cell, tile))) == 1 ? tile_ + 2 : 1;
		for (int k = -int(node.before); k <= int(node.after); ++k)
			seeds.push_back({to_goal_[node.twin] + straight * std::uint32_t(std::abs(k)), std::uint32_t(middle + k * along)});
	}
	std::vector<std::uint32_t> window;
	make_window(tile, window);
	spread(tile, seeds, window);
	return window[in_window(cell, tile)];
}

} // namespace engine::horde
