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
// For larger levels and Last Man Standing (LMS work, on top of Milestone 11):
//   notice    an agent whose kind has a sight range starts unaware: it stands or shuffles about until it sees a target
//             (in range, in front, with no wall between), hears a noise, or is hit. Aware, it chases; when it loses the
//             target for long enough it goes to where it last saw it, then gives up. A kind with no sight range is
//             always aware, as the Milestone 9 horde was.
//   limbs     damage can land on a part: a head takes more, an arm or a leg that takes enough comes off (an event the
//             game turns into gore). An agent with a leg off crawls; one with an arm off hits less hard.
//   range     the flow field can stop at a distance from the targets, so a level hundreds of metres across costs what
//             the ground near the players costs; agents beyond it head straight for their target.
// The AI director that paces spawning by how hard the players are pressed is in director.h.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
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

// Idle and Investigate (LMS work) come last so the values of the first four stay as they were.
enum class State : std::uint8_t { Chase, Attack, Hit, Dying, Idle, Investigate };
const char *to_string(State);

// Where a hit lands. An arm or a leg can come off; the head takes more damage.
enum class Part : std::uint8_t { Body, Head, LeftArm, RightArm, LeftLeg, RightLeg, Count };
const char *to_string(Part);
// A part as a bit of `lost_parts()`.
constexpr std::uint8_t bit(Part p) { return std::uint8_t(1u << unsigned(p)); }
// The part a hit lands on, from how high up the agent it is (0 its feet, 1 the top of its head) and how far to its side
// (-1 its left edge, 1 its right, as the agent faces). For a game that knows where on a model a shot struck.
Part part_at(float height, float side);

// What a spawner makes. Ranges are picked from per agent, by the world's random numbers.
struct AgentKind {
	std::uint8_t look = 0;          // Which model the renderer draws it with.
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
	// Noticing (LMS work). With no sight range it is always aware and chases from the moment it appears.
	float sight_range = 0;          // Metres; 0: always aware.
	float sight_angle = 140;        // Degrees of its view, centred ahead. Anything within `touch` is noticed whatever.
	float hearing = 1;              // Scales the radius of a noise for it.
	float forget_seconds = 6;       // How long it keeps after a target it no longer sees.
	float wander_speed = 0.45f;     // Metres a second it shuffles about at while unaware; 0: stands still.
	// Limbs (LMS work).
	float limb_health = 25;         // Damage an arm or a leg takes before it comes off; 0: they never do.
	float head_multiplier = 3;      // A hit on the head takes this many times its amount.
	float limb_share = 0.5f;        // Of a hit on an arm or a leg, what the agent's health also loses.
	float crawl_speed = 0.6f;       // Metres a second, with a leg off (half that with both).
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

// Dismembered and Alerted (LMS work) come last so the values of the first five stay as they were.
enum class EventKind : std::uint8_t { Spawned, Attacked, Hit, Died, Removed, Dismembered, Alerted };
struct Event {
	EventKind kind;
	std::uint32_t agent = 0;        // Its id.
	Vec2 position;
	std::uint32_t target = 0;       // Attacked: the target's id; Alerted: the one it saw, 0 for a noise or a hit.
	float amount = 0;               // Attacked: the damage; Hit: what was taken.
	Part part = Part::Body;         // Hit and Died: where; Dismembered: what came off.
};

struct Settings {
	float cell = 0.5f;              // Of the flow field, in metres.
	float flow_rebuild = 0.2f;      // Seconds between rebuilds.
	float separation = 1.0f;        // How strongly neighbours push apart.
	float turn_rate = 10;           // Radians a second.
	float hit_seconds = 0.35f, death_seconds = 2.0f;
	std::uint32_t max_agents = 4096;
	std::uint32_t seed = 1;
	float flow_range = 0;           // Metres from the targets the flow field reaches; 0: the whole level (LMS work).
	float sense_interval = 0.25f;   // Seconds between an unaware agent's looks round, spread over the horde.
	float touch = 1.5f;             // Metres within which a target is noticed in any direction.
};

struct Stats {
	double step_ms = 0, flow_ms = 0;
	std::uint32_t flow_rebuilds = 0;
	std::uint32_t spawned = 0, killed = 0;
	std::uint32_t flow_cells = 0;   // Cells the last flow field reached.
	std::uint32_t dismembered = 0;  // Limbs off, over the run.
};

class HordeWorld {
public:
	explicit HordeWorld(Settings settings = {});

	// The level: its bounds on the ground and what blocks. Rebuilds the flow field's walls.
	void set_level(Box bounds, std::vector<Box> walls);
	const Box &bounds() const { return bounds_; }
	std::uint32_t add_spawner(Spawner);
	Spawner &spawner(std::uint32_t index) { return spawners_[index]; }
	const Spawner &spawner(std::uint32_t index) const { return spawners_[index]; }
	std::size_t spawner_count() const { return spawners_.size(); }
	// Of a spawner's agents: how many it has made, and how many of them are alive and not dying.
	std::uint32_t spawned_from(std::uint32_t spawner) const { return spawner < spawned_by_.size() ? spawned_by_[spawner] : 0; }
	std::uint32_t alive_from(std::uint32_t spawner) const { return spawner < alive_by_.size() ? alive_by_[spawner] : 0; }
	void set_targets(std::vector<Target>);
	const std::vector<Target> &targets() const { return targets_; }
	// How far `at` is from the nearest active target's edge in a straight line; nothing without one.
	std::optional<float> nearest_target(Vec2 at) const;

	// One agent now, at `at` (moved out of walls); its id, or nothing when the horde is full.
	std::optional<std::uint32_t> spawn(const AgentKind &, Vec2 at, std::uint32_t spawner = UINT32_MAX);
	// Up to `count` agents from a spawner now, at its points or in its area, past its rate but within the horde's
	// limit; how many came.
	std::uint32_t spawn_from(std::uint32_t spawner, std::uint32_t count);
	// Advances everything by `seconds` (a fixed step suits it best).
	void step(float seconds);

	// Takes `amount` from an agent, pushing it by `push`; true when that killed it. Dying agents take nothing. A hit
	// makes an agent aware.
	bool damage(std::uint32_t id, float amount, Vec2 push = {});
	// The same, on a part: the head takes `head_multiplier` times the amount; an arm or a leg takes it into its own
	// health, and the agent `limb_share` of it, and comes off when its health runs out (a Dismembered event).
	bool damage_part(std::uint32_t id, Part part, float amount, Vec2 push = {});
	// A sound at `at` (a shot, a car alarm, a scream): unaware agents within `radius` (times their hearing) go to see.
	// With `alert` they know where the targets are at once and chase. Returns how many it reached.
	std::uint32_t noise(Vec2 at, float radius, bool alert = false);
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
	const std::vector<std::uint8_t> &looks() const { return look_; }
	const std::vector<std::uint8_t> &variations() const { return variation_; }
	const std::vector<State> &states() const { return state_; }
	const std::vector<float> &healths() const { return health_; }
	const std::vector<std::uint8_t> &lost_parts() const { return lost_; }  // bit(Part) for each part that came off.
	bool crawling(std::size_t index) const { return (lost_[index] & (bit(Part::LeftLeg) | bit(Part::RightLeg))) != 0; }
	bool aware(std::size_t index) const;
	// Where an agent is in the arrays, by its id; constant time.
	std::optional<std::size_t> index_of(std::uint32_t id) const;

	std::vector<Event> take_events();
	const Stats &stats() const { return stats_; }
	// The flow field's distance to the nearest target at a point, in metres; nothing outside or in a wall.
	std::optional<float> distance_to_target(Vec2 at) const;
	bool blocked(Vec2 at) const;

private:
	void rebuild_flow();
	void spawn_from_spawners(float seconds);
	Vec2 spawn_point(const Spawner &);
	Vec2 flow_direction(Vec2 at) const;
	void remove(std::size_t index);
	Vec2 resolve_walls(Vec2 from, Vec2 to, float radius) const;
	bool clear_line(Vec2 from, Vec2 to) const;
	const Target *sees(std::size_t index) const;
	void become_aware(std::size_t index, Vec2 last_seen, std::uint32_t target);
	Vec2 wander(std::size_t index, float seconds);
	float random01();

	Settings settings_;
	Box bounds_{{-20, -20}, {20, 20}};
	std::vector<Box> walls_;
	int columns_ = 0, rows_ = 0;
	std::vector<std::uint8_t> blocked_;   // Per cell.
	std::vector<float> distance_;          // Per cell, to the nearest target; < 0 unreachable.
	float flow_timer_ = 0;
	bool flow_dirty_ = true;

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
	std::vector<std::uint8_t> look_, variation_;
	std::vector<std::uint32_t> from_spawner_;
	// Noticing and limbs (LMS work): what an agent knows, and what is left of it.
	struct Mind {
		float sight = 0, view_cos = -1, hearing = 1, forget = 6, wander_speed = 0;
		float aware_timer = 0, sense_timer = 0, wander_timer = 0;
		Vec2 goal{}, wander_dir{};
	};
	struct Limbs {
		std::array<float, 4> health{};  // Left arm, right arm, left leg, right leg.
		float head_multiplier = 3, share = 0.5f, crawl_speed = 0.6f;
	};
	std::vector<Mind> mind_;
	std::vector<Limbs> limbs_;
	std::vector<std::uint8_t> lost_;
	std::unordered_map<std::uint32_t, std::uint32_t> index_by_id_;
	std::uint32_t next_id_ = 1;
	std::uint32_t random_;

	// The spatial hash, rebuilt each step: agents sorted by cell.
	std::vector<std::uint32_t> hash_start_, hash_items_;
	int hash_columns_ = 0, hash_rows_ = 0;
	float hash_cell_ = 1;

	std::vector<Event> events_;
	Stats stats_;
};

} // namespace engine::horde
