#pragma once
// Hordes (Milestone 9, slice 3): many characters simulated as one group, not as entities. A horde lives on the ground
// plane (x, z) of a small level: walls and cover are boxes, targets are what the horde goes for (players, objectives).
// Each step:
//   steer     a flow field over the level points every cell towards the nearest target round the walls; it is rebuilt
//             a few times a second, not every step. Agents follow it, and push apart from their neighbours through a
//             spatial hash, so a crowd spreads instead of stacking.
//   act       an agent beside a target attacks it now and then (an event the game turns into damage); one that is hit
//             flinches; one that dies plays its death and is removed after.
//   animate   each agent has a clip (idle, walk, run, attack, hit, die) and its own time in it, so a crowd is never in
//             step.
// Spawners add agents at their points or in their area, at a rate, up to a number alive. Everything is deterministic
// for one seed and the same calls, so a host and a test agree. Nothing here draws; the renderer reads the arrays.
//
// Large levels (Milestone 12, slice 6), both off unless Settings asks: `tiles` works the flow field out in tiles, a little
// each step (flow_tiles.h), instead of all of it a few times a second; `avoidance` has agents steer clear of each other
// (orca.h), but for the last 3 m to a target, where they crowd in, instead of only being pushed apart once they touch.
#include <engine/horde/flow_tiles.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace engine::horde {

struct Vec2 {
	float x = 0, z = 0;
};
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.z + b.z}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.z - b.z}; }
inline Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.z * s}; }
float length(Vec2);

// An axis-aligned box on the ground nothing walks through.
struct Box {
	Vec2 min, max;
};

enum class Clip : std::uint8_t { Idle, Walk, Run, Attack, Hit, Die, Count };
const char *to_string(Clip);

enum class State : std::uint8_t { Chase, Attack, Hit, Dying };

// What a spawner makes. Ranges are picked from per agent, by the world's random numbers.
struct AgentKind {
	std::uint32_t look = 0;         // Which model the renderer draws it with: the game gives its spawner's index.
	std::uint8_t variations = 1;    // How many tints or textures that look has; each agent gets one.
	float health = 60;
	float speed_min = 1.1f, speed_max = 1.6f; // Metres a second.
	float runner_chance = 0;        // Of agents that run instead of walk.
	float runner_speed = 3.6f;
	float scale_min = 0.92f, scale_max = 1.08f;
	float attack_range = 0.9f;      // From the target's edge.
	float attack_interval = 1.2f;   // Seconds between attacks.
	float attack_damage = 10;
	float radius = 0.32f;
};

struct Spawner {
	AgentKind kind;
	std::vector<Vec2> points;       // Where agents appear; empty: anywhere in `area`.
	Box area{};
	float scatter = 0.8f;           // Metres round a point.
	float rate = 2;                 // Agents a second.
	std::uint32_t max_alive = 100;  // Of this spawner's agents at once.
	std::uint32_t total = 0;        // Over its whole life; 0: no end.
	bool active = true;
};

struct Target {
	std::uint32_t id = 0;
	Vec2 position;
	float radius = 0.4f;
	bool active = true;             // A downed player is not chased.
};

enum class EventKind : std::uint8_t { Spawned, Attacked, Hit, Died, Removed };
struct Event {
	EventKind kind;
	std::uint32_t agent = 0;        // Its id.
	Vec2 position;
	std::uint32_t target = 0;       // Attacked: the target's id.
	float amount = 0;               // Attacked: the damage; Hit: what was taken.
};

// Walls of any outline: convex shapes on the ground, one after another in `points`, either way round. A shape of two points
// is a line, of one a dot.
struct Outlines {
	std::vector<Vec2> points;
	std::vector<std::uint32_t> ends; // Per shape, where its points end.
};

struct Settings {
	float cell = 0.5f;              // Of the flow field, in metres. Gaps narrower than about max(0.6, cell) + cell may be shut (a slanting one up to 2.24 cells).
	float flow_rebuild = 0.2f;      // Seconds between rebuilds.
	float separation = 1.0f;        // How strongly neighbours push apart.
	float turn_rate = 10;           // Radians a second.
	float hit_seconds = 0.35f, death_seconds = 2.0f;
	std::uint32_t max_agents = 4096;
	std::uint32_t seed = 1;
	// Milestone 12, slice 6. How many cells wide a tile of the flow field is (8 to 32), 0 for the whole field at once; then
	// `flow_rebuild` is only the least time between two searches for a target that stays in its tile.
	int tiles = 0;
	FlowTiles::Budget tile_work;    // What a step may spend on it.
	bool avoidance = false;
	float avoid_seconds = 0.3f;     // How far ahead agents see each other coming; more, and a crowd leaves wider gaps and is slower.
};

struct Stats {
	double step_ms = 0, flow_ms = 0;
	double navigation_ms = 0; // Of the last step: finding ways round the walls, a part of step_ms.
	std::uint32_t flow_rebuilds = 0;
	std::uint32_t spawned = 0, killed = 0;
	// Spawns refused because the horde held max_agents already (Milestone 12, fix F5): a game says so once.
	std::uint64_t refused_full = 0;
};

class HordeWorld {
public:
	explicit HordeWorld(Settings settings = {});
	const Settings &settings() const { return settings_; }

	// The level: its bounds on the ground and what blocks. Rebuilds the flow field's walls.
	void set_level(Box bounds, std::vector<Box> walls);
	// The same with walls of any outline: the cells they touch, or whose middles are within an agent's radius of them, are
	// blocked, and no others are looked at.
	void set_outlined_level(Box bounds, const Outlines &walls);
	// The same one wall at a time, a convex outline as Outlines has them. The level is there once it is ended.
	void begin_level(Box bounds);
	void add_wall(std::span<const Vec2> outline);
	// Before the level is ended: ground walls close off all round, such as the inside of a hollow rock, is blocked too, or
	// agents that appear there would never come out. The widest ground always stays open, and that where one of `places`
	// stands, or one of `areas` that has none of the widest.
	void close_pockets(std::span<const Vec2> places, std::span<const Box> areas);
	void end_level();
	const Box &bounds() const { return bounds_; }
	std::uint32_t add_spawner(Spawner);
	Spawner &spawner(std::uint32_t index) { return spawners_[index]; }
	const Spawner &spawner(std::uint32_t index) const { return spawners_[index]; }
	std::size_t spawner_count() const { return spawners_.size(); }
	// Of a spawner's agents: how many it has made, and how many of them are alive and not dying.
	std::uint32_t spawned_from(std::uint32_t spawner) const { return spawner < spawned_by_.size() ? spawned_by_[spawner] : 0; }
	std::uint32_t alive_from(std::uint32_t spawner) const { return spawner < alive_by_.size() ? alive_by_[spawner] : 0; }
	void set_targets(std::vector<Target>);

	// One agent now, at `at` (moved out of walls); its id, or nothing when the horde is full.
	std::optional<std::uint32_t> spawn(const AgentKind &, Vec2 at, std::uint32_t spawner = UINT32_MAX);
	// Up to `count` agents from a spawner now, at its points or in its area, past its rate but within the horde's
	// limit; how many came.
	std::uint32_t spawn_from(std::uint32_t spawner, std::uint32_t count);
	// For a host that cuts a request to the horde's limit before asking: counts those it cut as refused (Stats).
	void note_refused_full(std::uint64_t count) { stats_.refused_full += count; }
	// Advances everything by `seconds` (a fixed step suits it best).
	void step(float seconds);

	// Takes `amount` from an agent, pushing it by `push`; true when that killed it. Dying agents take nothing.
	bool damage(std::uint32_t id, float amount, Vec2 push = {});
	// The first living agent a ray from `from` along the unit `direction` meets within `range`, and how far.
	std::optional<std::pair<std::uint32_t, float>> raycast(Vec2 from, Vec2 direction, float range) const;
	// The nearest living agent within `range`.
	std::optional<std::uint32_t> nearest(Vec2 at, float range) const;
	// Every living agent kills now (the end of a wave, a test).
	void kill_all();
	// `amount` to every living agent within `radius` of `at`, pushed outwards; how many it killed.
	std::uint32_t damage_within(Vec2 at, float radius, float amount);

	// ---- What there is, as arrays the renderer and the network read; index i is one agent ----
	std::size_t size() const { return id_.size(); }     // Dying ones included until removed.
	std::size_t alive() const;                           // Not dying.
	const std::vector<std::uint32_t> &ids() const { return id_; }
	const std::vector<Vec2> &positions() const { return position_; }
	const std::vector<float> &yaws() const { return yaw_; }     // 0 faces -z, as the scene's cameras.
	const std::vector<float> &speeds() const { return speed_now_; }
	const std::vector<Clip> &clips() const { return clip_; }
	const std::vector<float> &clip_times() const { return clip_time_; }
	const std::vector<float> &scales() const { return scale_; }
	const std::vector<std::uint32_t> &looks() const { return look_; }
	const std::vector<std::uint8_t> &variations() const { return variation_; }
	const std::vector<State> &states() const { return state_; }
	const std::vector<float> &healths() const { return health_; }
	std::optional<std::size_t> index_of(std::uint32_t id) const;

	std::vector<Event> take_events();
	const Stats &stats() const { return stats_; }
	// The flow field's distance to the nearest target at a point, in metres; nothing outside or in a wall.
	std::optional<float> distance_to_target(Vec2 at) const;
	// Everything the flow field has left to do, at once, where it is worked out in tiles: for loading, tests and tools.
	void settle_navigation();
	const FlowTiles *flow_tiles() const { return settings_.tiles > 0 ? &tiles_ : nullptr; }
	bool blocked(Vec2 at) const;

private:
	void rebuild_flow();
	std::uint32_t cell_at(Vec2) const; // The nearest cell of the level.
	void nearest_open(std::uint32_t cell, std::vector<FlowTiles::Goal> &out) const; // The cell itself, or those of the first ring with any.
	void set_tile_goals();
	void step_tiles();
	void find_neighbours();
	template <class Visit> void each_neighbour(std::size_t place, Visit visit) const;
	Vec2 steer_clear(std::size_t place, Vec2 wanted) const;
	void spawn_from_spawners(float seconds);
	Vec2 spawn_point(const Spawner &);
	Vec2 flow_direction(Vec2 at) const;
	void remove(std::size_t index);
	Vec2 resolve_walls(Vec2 from, Vec2 to, float radius) const;
	float random01();

	Settings settings_;
	Box bounds_{{-20, -20}, {20, 20}};
	int columns_ = 0, rows_ = 0;
	std::vector<std::uint8_t> blocked_;   // Per cell.
	std::vector<float> distance_;          // Per cell, to the nearest target; < 0 unreachable.
	float flow_timer_ = 0;
	bool flow_dirty_ = true;
	FlowTiles tiles_;
	std::vector<std::uint32_t> agent_cells_;
	std::vector<std::uint32_t> goal_cells_; // Where the active targets were when tiles_ was last given its goals.
	// A wall's edge that runs neither along the rows nor the columns, and how far to its sides the cells it blocks go.
	struct Slant {
		Vec2 a, along;
		float least, most;
	};
	std::vector<Slant> slants_; // For the length of add_wall.

	std::vector<Spawner> spawners_;
	std::vector<float> spawn_credit_;
	std::vector<std::uint32_t> spawned_by_, alive_by_;
	std::vector<Target> targets_;

	// Agents, structure of arrays.
	std::vector<std::uint32_t> id_;
	std::vector<Vec2> position_, velocity_;
	std::vector<float> yaw_, speed_, speed_now_, clip_time_, scale_, health_, timer_, attack_timer_, radius_, range_, damage_,
		interval_;
	std::vector<Clip> clip_;
	std::vector<State> state_;
	std::vector<std::uint32_t> look_; // 32 bits: a game's spawner index, which went past 255 (Milestone 12, fix F3).
	std::vector<std::uint8_t> variation_;
	std::vector<std::uint32_t> from_spawner_;
	std::uint32_t next_id_ = 1;
	std::uint32_t random_;

	// The spatial hash, made anew each step: the living agents sorted by cell and then by index, with what their
	// neighbours ask of them, and per cell where its agents begin. Only the cells of the step before are cleared, so a step
	// costs what there are agents and not what the level is wide.
	struct Placed {
		std::uint32_t cell, index;
		Vec2 position, velocity;
		float radius;
		bool stands; // Attacks or reels: it will not give way.
	};
	std::vector<Placed> placed_, unsorted_;
	std::vector<std::uint32_t> hash_first_;
	std::vector<Vec2> push_, desired_, chosen_; // Per agent, for the length of a step.
	std::vector<std::uint8_t> crowding_;         // So near its target that it no longer makes room.
	int hash_columns_ = 0, hash_rows_ = 0;
	float hash_cell_ = 1;

	std::vector<Event> events_;
	Stats stats_;
};

} // namespace engine::horde
