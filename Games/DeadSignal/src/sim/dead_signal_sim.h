#pragma once
// Dead Signal's rules (Milestone 8, slice 4): survivors, zombies, waves, downs and revives, on the ground plane (x, z).
// The host runs it at a fixed 30 ticks a second from the players' inputs; everyone else draws its snapshots. No engine
// type and no clock: equal inputs give equal games, and the tests run it with none of the rest.
//
//   Lobby ── start() ──> Intermission (a few seconds) ──> Wave ── every zombie of it dead ──> Intermission ...
//                                                          └── every survivor down ──> Over ── restart() ──> Lobby
//
// In the lobby survivors walk about and nothing attacks. A survivor at no health is down: it cannot move or shoot, and
// zombies leave it. A survivor standing by it for three seconds gets it up with some health. When all are down the run
// is over; its score is the wave reached and the zombies killed. A player who joins during a run comes in at a start
// point; one who leaves is gone.
#include <engine/net/replication.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace dead_signal {

struct Vec2 {
	float x = 0, z = 0;
	friend Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.z + b.z}; }
	friend Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.z - b.z}; }
	friend Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.z * s}; }
	friend bool operator==(const Vec2 &, const Vec2 &) = default;
};
float length(Vec2);
float distance(Vec2, Vec2);

// An axis-aligned box on the ground that nothing walks or shoots through.
struct Wall {
	Vec2 min, max;
};

struct Arena {
	std::vector<Wall> walls;
	std::vector<Vec2> survivor_starts; // At least one.
	std::vector<Vec2> zombie_spawns;   // At least one.
	float half_extent = 20;            // Nothing leaves |x|, |z| <= this.
};

inline constexpr int tick_rate = 30;
inline constexpr float tick_seconds = 1.0f / tick_rate;
inline constexpr std::uint8_t max_players = 4;
inline constexpr std::size_t max_zombies_alive = 40;

// Input buttons (engine::net::InputCommand::buttons).
inline constexpr std::uint16_t button_fire = 1;

// What the entities' kinds and animations are on the wire.
enum class Kind : std::uint8_t { Survivor = 0, Zombie = 1 };
enum class Clip : std::uint8_t {
	Idle, Run, Shoot, Down, Revive, ZombieWalk, ZombieRun, ZombieAttack, ZombieDeath, ZombieHit, Count
};
// The mannequin's clip each plays.
const char *clip_name(Clip);
bool clip_loops(Clip);

// EntityState::flags.
inline constexpr std::uint8_t flag_down = 1, flag_firing = 2, flag_hurt = 4, flag_reviving = 8, flag_dying = 16, flag_runner = 32;

enum class Phase : std::uint8_t { Lobby, Intermission, Wave, Over };
const char *to_string(Phase);

struct Survivor {
	std::uint8_t slot = 0;
	Vec2 position;
	float yaw = 0;                 // Radians about +y; 0 faces -z.
	float health = 100;
	bool down = false;
	float revive = 0;              // Seconds of revive received, while down.
	float fire_cooldown = 0;
	float hurt = 0;                // Seconds left of the hurt flash.
	float firing = 0;              // Seconds left of the shot pose.
	Clip clip = Clip::Idle;
	float clip_time = 0;
	bool moving = false;
	bool reviving_someone = false;
	std::uint32_t kills = 0, revives = 0, downs = 0;
};

struct Zombie {
	std::uint32_t id = 0;
	Vec2 position;
	float yaw = 0;
	float health = 0, max_health = 0;
	float speed = 1;
	bool runner = false;
	float attack_cooldown = 0;
	float attack = 0;              // Seconds left of the swing.
	float hit = 0;                 // Seconds left of the flinch.
	float dying = 0;               // Seconds left before it is removed, once dead.
	float detour = 0;              // Seconds left of going round something in the way...
	float detour_side = 1;         // ...to this side of the way to its target.
	Clip clip = Clip::ZombieWalk;
	float clip_time = 0;
};

// A shot this tick: from the survivor to what it hit (a zombie, a wall, or its range).
struct Shot {
	std::uint32_t tick = 0;        // The tick it was fired in: a view draws each once.
	std::uint8_t slot = 0;
	Vec2 from, to;
	bool hit_zombie = false;
};

// The run's state that is not an entity, as snapshots carry it (EntityState for the rest).
struct PlayerScore {
	std::uint8_t slot = 0;
	std::uint32_t kills = 0, revives = 0, downs = 0;
	std::uint8_t revive_percent = 0; // How far along a revive of this survivor is.
	friend bool operator==(const PlayerScore &, const PlayerScore &) = default;
};
struct GameState {
	Phase phase = Phase::Lobby;
	std::uint16_t wave = 0;
	float timer = 0;                 // Intermission: seconds to the wave.
	std::uint16_t zombies_left = 0;  // Of this wave: alive plus still to come.
	std::uint32_t kills = 0;
	std::uint32_t tick = 0;
	std::uint16_t best_wave = 0;     // Reached in the run that ended (Over).
	std::vector<PlayerScore> players;
	std::vector<Shot> shots;         // Since the last snapshot.
};
void write_game_state(engine::net::ByteWriter &, const GameState &);
std::optional<GameState> read_game_state(std::span<const std::byte>);

struct Tuning {
	float survivor_speed = 4.5f;
	float survivor_radius = 0.4f;
	float zombie_radius = 0.4f;
	float fire_interval = 1.0f / 6;  // Six shots a second.
	float shot_damage = 34;
	float shot_range = 22;
	float aim_dead_zone = 0.25f;     // The aim stick turns the survivor beyond this...
	float aim_fire = 0.6f;           // ...and fires beyond this, without the fire button.
	float zombie_damage = 12;
	float zombie_reach = 1.0f;
	float zombie_attack_interval = 1.1f;
	float revive_seconds = 3;
	float revive_reach = 1.6f;
	float revive_health = 40;
	float intermission_seconds = 5;
	float first_intermission_seconds = 3;
};

class Simulation {
public:
	explicit Simulation(Arena arena, Tuning tuning = {}, std::uint64_t seed = 1);

	// Players come and go at any time. A new survivor appears at a free start point.
	void add_player(std::uint8_t slot);
	void remove_player(std::uint8_t slot);
	// From the lobby, a fresh run; from Over, back to the lobby.
	void start();
	void restart();

	// One tick with each player's input (missing players stand still).
	void tick(std::span<const std::pair<std::uint8_t, engine::net::InputCommand>> inputs);

	[[nodiscard]] Phase phase() const noexcept { return state_.phase; }
	[[nodiscard]] const GameState &state() const noexcept { return state_; }
	[[nodiscard]] const std::vector<Survivor> &survivors() const noexcept { return survivors_; }
	[[nodiscard]] const std::vector<Zombie> &zombies() const noexcept { return zombies_; }
	[[nodiscard]] const Arena &arena() const noexcept { return arena_; }
	[[nodiscard]] const Tuning &tuning() const noexcept { return tuning_; }
	[[nodiscard]] const Survivor *survivor(std::uint8_t slot) const;

	// The world as a snapshot: survivors (id 1 + slot) and zombies (their ids, from 1000), and the game state with the
	// shots fired since forget_shots().
	[[nodiscard]] engine::net::Snapshot snapshot() const;
	// After a snapshot went out to everyone: its shots need not go again.
	void forget_shots() { shots_.clear(); }

	// For tests.
	Survivor *survivor_mut(std::uint8_t slot);
	Zombie &spawn_zombie(Vec2 at);
	std::vector<Zombie> &zombies_mut() { return zombies_; }

private:
	void begin_wave();
	void spawn_due();
	void move_survivor(Survivor &, const engine::net::InputCommand &);
	void fire(Survivor &, Vec2 direction);
	void update_zombie(Zombie &);
	void update_revives();
	void separate();
	void pose(Survivor &);
	void pose(Zombie &);
	float random01();
	void score();

	Arena arena_;
	Tuning tuning_;
	std::uint64_t rng_;
	GameState state_;
	std::vector<Survivor> survivors_;
	std::vector<Zombie> zombies_;
	std::vector<Shot> shots_;
	std::uint32_t next_zombie_ = 1000;
	std::uint16_t to_spawn_ = 0;
	float spawn_timer_ = 0;
};

// Moving a circle through the arena: where it ends up after `step`, sliding along walls and kept inside the arena.
// The host's survivors and a client predicting its own use the same.
Vec2 slide(const Arena &, Vec2 from, Vec2 step, float radius);
// Where a ray from `from` along the unit `direction` first meets a wall, within `range`.
float ray_to_wall(const Arena &, Vec2 from, Vec2 direction, float range);
// The survivor's movement for one input, as the host does it (no zombies pushing): for client prediction.
Vec2 predict_step(const Arena &, const Tuning &, Vec2 from, const engine::net::InputCommand &);

} // namespace dead_signal
