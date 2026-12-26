#pragma once
// The horde's way to its targets on a large level (Milestone 12, slice 6): the flow field of horde.h, worked out in tiles
// and a little each step, so that its cost goes with the tiles agents stand in and never comes all at once.
//   - The level is cut into square tiles. Along each edge between two tiles every run of open cells is a portal, cut into
//     pieces of at most portal_cells; the middle of each piece is a node on either side.
//   - build() measures the ways between the nodes of a tile once, inside that tile.
//   - A search over the nodes (Dijkstra) gives each its distance to the nearest goal. It starts when a goal has moved, runs
//     over as many steps as its budget asks, and until it ends the distances of the one before stand.
//   - A tile where agents stand gets a field: the distance of each of its cells, from its goals and from the nodes across its
//     edges. It is kept until the nodes' distances change in relation to each other.
// Distances are whole numbers (12 a cell straight on, 17 across a corner), so a tile whose nodes all came one cell nearer
// keeps its field, and every machine gets the same ones. A path goes through the middles of portal pieces where it
// crosses between tiles, so it can be a little longer than the full grid's shortest; it is never shorter, and there is one
// exactly where the full grid has one. Work is counted, never timed: the same calls give the same fields.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace engine::horde {

class FlowTiles {
public:
	static constexpr std::uint32_t straight = 12, across = 17; // The cost of a cell.
	static constexpr std::uint32_t none = 0xffffffffu;          // No way.
	static constexpr int portal_cells = 4;
	static constexpr int min_tile = 8, max_tile = 32;

	// What one step may do: the edges between nodes looked at, and the fields made.
	struct Budget {
		std::uint32_t edges = 16'000;
		std::uint32_t fields = 24;
	};
	// A cell agents go for, and what being there still costs (0 but for a goal that stands inside a wall).
	struct Goal {
		std::uint32_t cell = 0, cost = 0;
		friend bool operator==(const Goal &, const Goal &) = default;
	};
	struct Counters {
		std::uint64_t searches = 0;                    // Finished.
		std::uint64_t fields_made = 0, fields_kept = 0; // Kept: as good after a search as before it.
	};

	// A level of columns x rows cells, row by row, 0 where one can stand; `tile` cells to a tile's side.
	void build(int columns, int rows, std::span<const std::uint8_t> blocked, int tile);
	// Where to go. A goal in another tile is searched for at once, one in another cell of its tile after `patience` steps.
	void set_goals(std::vector<Goal> goals);
	// A step's work, for agents standing in these cells.
	void step(std::span<const std::uint32_t> agent_cells, const Budget &budget, std::uint32_t patience);
	// All the work there is for those cells, whatever it costs: loading, tests and tools.
	void settle(std::span<const std::uint32_t> agent_cells);

	// The neighbour a cell's agents go to, as its number 0 to 7 (neighbour_column, neighbour_row); at_goal in a goal's cell
	// or without a way; waiting while its tile has no field yet.
	static constexpr int at_goal = -1, waiting = -2;
	static constexpr int neighbour_column[8]{1, -1, 0, 0, 1, 1, -1, -1}, neighbour_row[8]{0, 0, 1, -1, 1, -1, 1, -1};
	int next(std::uint32_t cell) const;
	// The way from a cell to the nearest goal, by the last search that ended; `none` before the first, or without one.
	std::uint32_t distance(std::uint32_t cell) const;

	std::size_t tile_count() const { return std::size_t(tiles_x_) * std::size_t(tiles_z_); }
	std::size_t node_count() const { return nodes_.size(); }
	const Counters &counters() const { return counters_; }
	bool searching() const { return searching_; }

private:
	struct Node {
		std::uint32_t cell = 0, tile = 0, twin = 0; // The twin is across the edge.
		std::uint8_t before = 0, after = 0;           // Cells of its piece of the portal on either side of the middle.
	};
	struct Field {
		std::vector<std::uint32_t> distance; // Of the tile and one cell round it, less `base`; none where there is no way.
		std::uint32_t base = 0;
		std::uint64_t version = 0;            // The search it is good for.
		std::uint64_t goals = 0;              // 0 for a tile with no goal in it, else goal_number_ when it was made (1: goals that had left).
	};
	struct Seed {
		std::uint32_t distance = 0;
		std::uint32_t at = 0; // In the window.
	};

	std::uint32_t tile_of(std::uint32_t cell) const;
	std::uint32_t in_window(std::uint32_t cell, std::uint32_t tile) const;
	std::uint32_t window_cell(std::uint32_t at, std::uint32_t tile) const;
	void find_portals();
	void measure_tile(std::uint32_t tile, bool open);
	// Spreads from the seeds over the tile's cells in `window`, never into the cells round it; the seeds get sorted.
	void spread(std::uint32_t tile, std::vector<Seed> &seeds, std::vector<std::uint32_t> &window) const;
	void make_window(std::uint32_t tile, std::vector<std::uint32_t> &window) const;
	bool make_field(std::uint32_t tile);
	bool still_good(std::uint32_t tile, Field &field) const;
	void start_search();
	bool search(std::uint32_t edges);

	int columns_ = 0, rows_ = 0, tile_ = 16, tiles_x_ = 0, tiles_z_ = 0;
	std::vector<std::uint8_t> moves_;       // Per cell, a bit for each neighbour one can go to; blocked cells have none.
	std::vector<std::uint8_t> open_;
	std::vector<Node> nodes_;               // By tile.
	std::vector<std::uint32_t> first_node_; // Per tile, and one past the end.
	std::vector<std::uint32_t> first_way_;  // Per tile, where its table of ways begins.
	std::vector<std::uint16_t> ways_;       // Per tile, node by node; 0xffff: no way inside the tile.

	std::vector<Goal> goals_, searched_goals_, coming_goals_; // Now; of the last search that ended; of the one running.
	std::uint64_t goal_number_ = 1;  // Changes with goals_.
	bool goals_changed_ = false, goals_changed_tile_ = false;
	std::uint32_t since_search_ = 0;

	std::vector<std::uint32_t> to_goal_, coming_; // Per node: of the last search that ended, and of the one running.
	std::vector<std::uint8_t> crossed_;             // Per node: the running search came to it from its twin.
	std::vector<std::uint64_t> open_nodes_;       // A heap: distance, then node.
	bool searching_ = false;
	std::uint64_t version_ = 0;

	std::vector<std::int32_t> field_of_;  // Per tile, into fields_; -1 without.
	std::vector<Field> fields_;
	std::vector<std::uint32_t> node_base_; // Per node: its twin's distance less the field's base, when that was made.
	std::vector<std::uint32_t> seen_;       // Per tile: the step it was last asked for in.
	std::uint32_t step_ = 0;
	std::vector<std::uint32_t> asked_;
	Counters counters_;
};

} // namespace engine::horde
