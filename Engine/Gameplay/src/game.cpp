#include "engine/gameplay/game.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace engine::gameplay {
namespace {

using physics::ScenePhysics;
using PVec3 = physics::Vec3;

const commands::Context game_context{"gameplay", 3};

double value_of(const BehaviorComponent& behavior, const char* key, double fallback)
{
	for (const auto& [name, value] : behavior.values) {
		if (name == key) {
			return value;
		}
	}
	return fallback;
}

const BehaviorComponent* find_behavior(const EntityRecord& record, const char* type)
{
	for (const auto& behavior : record.components.behaviors) {
		if (behavior.type == type) {
			return &behavior;
		}
	}
	return nullptr;
}

Vec3 widen(const PVec3& v) { return {double(v.x), double(v.y), double(v.z)}; }
double distance(const PVec3& a, const PVec3& b) { return std::hypot(double(b.x) - double(a.x), double(b.y) - double(a.y), double(b.z) - double(a.z)); }
bool finite(const PVec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

Quaternion yaw_pitch(double yaw, double pitch)
{
	// Yaw around +Y, then pitch around the turned +X.
	const double cy = std::cos(yaw / 2), sy = std::sin(yaw / 2), cp = std::cos(pitch / 2), sp = std::sin(pitch / 2);
	return {cy * sp, sy * cp, -sy * sp, cy * cp};
}

// ---- Flecs components, on the runtime scene's entities. The scene never saves these. ----

struct PlayerController {
	double walk_speed, sprint_speed, jump_speed, acceleration, air_acceleration, look_sensitivity, spawn_floor;
};

// The player's keys only a kinematic player reads (Milestone 11), with their defaults: the character mover's.
const std::vector<std::pair<const char*, double>>& player_mover_keys()
{
	static const CharacterSettings d;
	static const std::vector<std::pair<const char*, double>> keys{{"step_height", d.step_height}, {"max_slope", d.max_slope},
		{"snap_distance", d.snap_distance}, {"coyote_time", d.coyote_time}, {"jump_buffer", d.jump_buffer}, {"push_force", d.push_force},
		{"terminal_speed", d.terminal_speed}};
	return keys;
}

// A kinematic player's mover, from its player keys: the same speeds and acceleration, the air acceleration as a share
// of it, and the jump height that jump_speed reaches (v^2 / 2g), so the jump peaks where a dynamic player's does. It
// keeps its body's authored rotation: only the first-person camera turns.
CharacterSettings player_settings(const PlayerController& p, const BehaviorComponent& b, double gravity_scale, double gravity_y)
{
	const auto number = [&](const char* key, double fallback) { return value_of(b, key, fallback); };
	CharacterSettings c;
	c.speed = std::max(p.walk_speed, 0.0);
	c.sprint_speed = std::max(p.sprint_speed, 0.0);
	c.acceleration = std::max(p.acceleration, 0.0);
	c.air_control = c.acceleration > 0 ? std::clamp(p.air_acceleration / c.acceleration, 0.0, 1.0) : 0.0;
	c.gravity_scale = gravity_scale;
	const double g = -gravity_y * gravity_scale;
	c.jump_height = g > 0 ? std::max(p.jump_speed, 0.0) * std::max(p.jump_speed, 0.0) / (2 * g) : 0.0;
	c.terminal_speed = std::max(number("terminal_speed", c.terminal_speed), 0.0);
	c.step_height = std::max(number("step_height", c.step_height), 0.0);
	c.max_slope = std::clamp(number("max_slope", c.max_slope), 0.0, 89.0);
	c.snap_distance = std::max(number("snap_distance", c.snap_distance), 0.0);
	c.coyote_time = std::max(number("coyote_time", c.coyote_time), 0.0);
	c.jump_buffer = std::max(number("jump_buffer", c.jump_buffer), 0.0);
	c.push_force = std::max(number("push_force", c.push_force), 0.0);
	c.turn = false;
	return c;
}
struct WeaponComponent {
	double damage, fire_interval, reload_time, range, impulse;
	int magazine_size, ammo, reserve;
	double cooldown = 0, reloading = 0; // Seconds left.
};
struct WeaponView {
	Transform rest;
	double recoil, recovery;
	double kick = 0;
};
struct HealthComponent {
	double max, current;
};
struct TargetComponent {
	int points;
};
struct MoverComponent {
	Vec3 a, b;
	double speed;
	double travelled = 0; // Along the back-and-forth path, in meters.
};
struct ImpactDamage {
	double min_speed, scale;
};
struct BonusZone {
	int points;
	std::vector<EntityId> scored;
};
struct Pickup {
	int ammo;
	double time;
};
struct Flash {
	Vec3 original;
	double remaining;
};
struct Effect {
	double remaining;
};
// Patrols between two points (D: slice 5). The pose is the host's; this moves the entity and asks for animations.
struct EnemyComponent {
	double walk_speed, pause, turn_rate, flinch_time;
	Vec3 a, b;
	double yaw = 0;
	bool to_b = true;
	double waiting = 0, flinching = 0;
	AnimationCue playing = AnimationCue::Walk;
};
struct BreakableComponent {
	int shards;
	double speed;
};
// Killed into a ragdoll: still in the scene, no longer a living target.
struct Fallen {};
// What stands in the horde's way reaches above the lower and below the higher of these, in metres: below it is floor, above
// it roof.
constexpr float horde_wall_low = 0.4f, horde_wall_high = 2.0f;
// The game's rules, as a Flecs singleton.
struct GameState {
	GamePhase phase = GamePhase::Ready;
	double time_limit = 90, elapsed = 0;
	int score = 0, targets_total = 0, targets_remaining = 0;
};

// The extent of the boxes that overlap `around` and of every box joined to those through boxes that touch or overlap
// (5 cm apart at most: generated tiles meet edge to edge, give or take rounding). Empty (min above max) when no box
// overlaps `around`; boxes that are not finite are never part of it. A sweep along x, so the cost is the boxes times
// those that share their stretch of x, not every box times every box.
horde::Box joined_extent(const std::vector<horde::Box>& boxes, const horde::Box& around)
{
	constexpr float join = 0.05f;
	const auto finite = [](const horde::Box& b) {
		return std::isfinite(b.min.x) && std::isfinite(b.min.z) && std::isfinite(b.max.x) && std::isfinite(b.max.z);
	};
	std::vector<std::uint32_t> order, parent(boxes.size());
	for (std::uint32_t i = 0; i < boxes.size(); ++i) {
		parent[i] = i;
		if (finite(boxes[i])) order.push_back(i);
	}
	const auto root = [&](std::uint32_t i) {
		while (parent[i] != i) {
			parent[i] = parent[parent[i]];
			i = parent[i];
		}
		return i;
	};
	std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) { return boxes[a].min.x < boxes[b].min.x || (boxes[a].min.x == boxes[b].min.x && a < b); });
	std::vector<std::uint32_t> active;
	for (const std::uint32_t i : order) {
		const horde::Box& b = boxes[i];
		// A box that ends before this one begins ends before every later one begins too.
		std::erase_if(active, [&](std::uint32_t j) { return boxes[j].max.x + join < b.min.x; });
		for (const std::uint32_t j : active) {
			const horde::Box& o = boxes[j];
			if (o.min.z <= b.max.z + join && o.max.z + join >= b.min.z) parent[root(i)] = root(j);
		}
		active.push_back(i);
	}
	std::vector<char> taken(boxes.size(), 0);
	for (const std::uint32_t i : order) {
		const horde::Box& b = boxes[i];
		if (b.min.x <= around.max.x && b.max.x >= around.min.x && b.min.z <= around.max.z && b.max.z >= around.min.z) taken[root(i)] = 1;
	}
	horde::Box extent{{1e9f, 1e9f}, {-1e9f, -1e9f}};
	for (const std::uint32_t i : order) {
		if (!taken[root(i)]) continue;
		const horde::Box& b = boxes[i];
		extent.min = {std::min(extent.min.x, b.min.x), std::min(extent.min.z, b.min.z)};
		extent.max = {std::max(extent.max.x, b.max.x), std::max(extent.max.z, b.max.z)};
	}
	return extent;
}

} // namespace

const std::vector<BehaviorComponent>& behavior_templates()
{
	static const std::vector<BehaviorComponent> templates{
		{"game_mode", {{"time_limit", 90}}},
		// Milestone 11: step_height to terminal_speed move a kinematic player (a CharacterMover); a dynamic one ignores them.
		{"player", {{"walk_speed", 5}, {"sprint_speed", 8.5}, {"jump_speed", 5.2}, {"acceleration", 60}, {"air_acceleration", 12}, {"look_sensitivity", 0.0022}, {"spawn_floor", -20},
					   {"step_height", 0.35}, {"max_slope", 45}, {"snap_distance", 0.3}, {"coyote_time", 0.1}, {"jump_buffer", 0.1}, {"push_force", 400}, {"terminal_speed", 50}}},
		{"weapon", {{"damage", 25}, {"fire_interval", 0.12}, {"magazine", 15}, {"reserve", 120}, {"reload_time", 1.4}, {"range", 200}, {"impulse", 60}}},
		{"weapon_view", {{"recoil", 0.04}, {"recoil_recovery", 12}}},
		{"health", {{"max", 50}}},
		{"target", {{"points", 100}}},
		{"mover", {{"ax", 0}, {"ay", 0}, {"az", 0}, {"bx", 0}, {"by", 0}, {"bz", 0}, {"speed", 2}}},
		{"impact_damage", {{"min_speed", 3}, {"scale", 6}}},
		{"bonus_zone", {{"points", 50}}},
		{"pickup", {{"ammo", 0}, {"time", 0}}},
		{"impact_effect", {{"lifetime", 0.25}, {"scale", 0.12}}},
		{"enemy", {{"walk_speed", 1.05}, {"ax", 0}, {"az", 0}, {"bx", 0}, {"bz", 0}, {"pause", 1.5}, {"turn_rate", 4}, {"flinch_time", 0.45}}},
		{"muzzle_effect", {}},
		{"footstep_effect", {}},
		{"dust_effect", {{"min_speed", 3}, {"cooldown", 0.25}}},
		{"breakable", {{"shards", 10}, {"speed", 2.5}}},
		{"shard", {{"lifetime", 6}, {"density", 2500}}},
		// Milestone 9: the entity's model is what the horde looks like; its children, if any, are where agents appear.
		{"horde_spawner", {{"rate", 2}, {"max_alive", 60}, {"total", 0}, {"health", 60}, {"speed_min", 1.1}, {"speed_max", 1.6},
						   {"runner_chance", 0.15}, {"runner_speed", 3.6}, {"attack_range", 0.9}, {"attack_damage", 8}, {"attack_interval", 1.2},
						   {"scatter", 1.5}, {"area_x", 0}, {"area_z", 0}, {"variations", 1}, {"points", 10}, {"active", 1}}},
		{"horde_target", {{"radius", 0.45}}},
		// Milestone 12, slice 6: on one entity, the horde finds its way in tiles of `tile` cells of `cell` metres, round every
		// collider's own outline, and with `avoidance` its agents steer clear of each other. The level is `area_x` and `area_z`
		// metres to either side of the entity; 0: what the colliders cover. For large levels; without it nothing changes.
		{"horde_navigation", {{"tile", 16}, {"cell", 0.5}, {"avoidance", 1}, {"area_x", 0}, {"area_z", 0}}},
		// Effects the horde fires: where an agent appears, where one is hit (at `height`), and where one falls.
		{"horde_spawn_effect", {}},
		{"horde_hit_effect", {{"height", 1.2}}},
		{"horde_death_effect", {{"height", 0.4}}},
		// Milestone 10: a character walked by Box3D's mover queries (character_mover.h); input 1 takes the move actions.
		{"character_mover", {{"speed", 4.5}, {"sprint_speed", 7}, {"acceleration", 30}, {"air_control", 0.3}, {"jump_height", 1.2},
								{"gravity_scale", 1}, {"terminal_speed", 50}, {"step_height", 0.35}, {"max_slope", 45}, {"snap_distance", 0.3},
								{"coyote_time", 0.1}, {"jump_buffer", 0.1}, {"turn_rate", 12}, {"push_force", 400}, {"input", 1}}},
		// Milestone 10: on a root camera, following `target` (an entity ID; 0: the first character) from behind.
		{"third_person_camera", {{"distance", 4}, {"height", 1.6}, {"shoulder", 0.5}, {"pitch_min", -60}, {"pitch_max", 70}, {"radius", 0.2},
									{"follow_rate", 10}, {"return_rate", 4}, {"recenter_delay", 1.5}, {"recenter_rate", 1.5}, {"sensitivity", 0.0025},
									{"target", 0}}},
	};
	return templates;
}

const char* to_string(GamePhase phase) noexcept
{
	switch (phase) {
	case GamePhase::Ready:
		return "ready";
	case GamePhase::Playing:
		return "playing";
	case GamePhase::Paused:
		return "paused";
	case GamePhase::Won:
		return "won";
	case GamePhase::Lost:
		return "lost";
	}
	return "unknown";
}

struct Game::Impl {
	Scene& scene;
	commands::CommandBus& bus;
	ScenePhysics& physics;
	flecs::world& world;
	double dt;
	EntityId player = 0, camera = 0, weapon_view = 0, effect_template = 0;
	EntityId muzzle_template = 0, footstep_template = 0, dust_template = 0, shard_template = 0;
	EntityId horde_spawn_template = 0, horde_hit_template = 0, horde_death_template = 0;
	double horde_hit_height = 1.2, horde_death_height = 0.4;
	double dust_min_speed = 3, dust_cooldown = 0.25, shard_lifetime = 6, shard_density = 2500;
	std::map<EntityId, double> dust_wait; // Seconds until a body may raise dust again.
	std::vector<AnimationRequest> animations;
	std::vector<RagdollRequest> ragdolls;
	GameCounters counters;
	std::uint64_t random_state = 0x5eed'1234'abcd'0001;
	Transform player_start;
	Transform camera_rest;
	double yaw = 0, pitch = 0;
	bool view_dirty = true;
	bool grounded = false;
	double jump_cooldown = 0;
	// A kinematic player's mover (Milestone 11); none for a dynamic player, which moves by its velocity.
	std::optional<CharacterMover> player_mover;
	std::uint64_t ticks = 0;
	InputFrame input;
	double effect_lifetime = 0.25, effect_scale = 0.12;
	double hit_marker = 0;
	std::string last_event;
	double last_event_age = 1e9;
	std::string fall_notice;
	std::vector<DamageEvent> damage;
	std::vector<DamageEvent> queued; // From scripts, for the next apply_damage().
	std::vector<DamageEvent> hurt;   // What reached health in the last post_physics().
	std::vector<EntityId> deaths;
	std::vector<ShotResult> shots;
	std::vector<EffectEvent> effects;
	std::vector<std::string> issues;
	std::vector<commands::Command> batch;
	std::set<EntityId> removing;
	std::function<void(EntityId)> on_removal;
	// Hordes (Milestone 9).
	std::unique_ptr<horde::HordeWorld> horde;
	std::vector<EntityId> horde_spawner_entities;
	std::vector<int> horde_points; // Score a kill gives, by spawner.
	std::vector<EntityId> horde_targets;
	std::vector<horde::Event> horde_events;
	std::map<EntityId, bool> horde_spawning; // What scripts set, over the behavior's `active`.
	// Characters (Milestone 10), by entity, so they move in ID order.
	struct Character {
		CharacterMover mover;
		bool input = true;         // The move actions drive it.
		std::optional<PVec3> wish; // From a script, for the next tick only.
		bool jump = false;         // From a script, for the next tick only.
	};
	std::map<EntityId, Character> characters;
	// Held and guided characters (Milestone 14), by entity; the player's among them. A free one is not here.
	struct Hold {
		CharacterControl control = CharacterControl::Free;
		// Guided: where its body's origin goes, the nearest it has been, and the ticks since then and in all.
		PVec3 to;
		double nearest = 0;
		int stuck = 0, walked = 0;
		double most_seconds = guide_most_seconds;
		// Held: where it is and where it is sent.
		PVec3 position;
		double facing = 0, to_facing = 0;
		double speed = held_step_speed, turn_rate = 0;
		std::optional<CharacterView> view;
		double left = 0;
		bool arrived = false;
	};
	std::map<EntityId, Hold> holds;
	std::set<EntityId> blocked; // Whose last walk ended short of its point.
	// Where the first-person eye is under the player, while held and on its way back; none: the camera's own place.
	std::optional<Vec3> eye;
	EntityId view_camera = 0;   // The primary camera: input moves characters relative to its facing.
	InputFrame character_input; // The tick's input, kept from pre_physics for move_characters.
	bool timed = true;          // False for a game of characters alone: no time limit.
	// The third-person camera (Milestone 10): the entity it moves, what it follows, and where that was last tick.
	std::optional<ThirdPersonCamera> orbit;
	EntityId orbit_camera = 0, orbit_target = 0;
	double orbit_wanted_target = 0;
	std::optional<PVec3> orbit_last;
	// Whether the orbit takes the look and steers the characters: it is the view camera, or there is none.
	bool orbit_drives = false;
	// The yaw input moves characters relative to: the orbit's, kept while the same move keys stay held and the player
	// does not turn the camera, so the camera drifting behind a character does not turn the way it goes (a loop).
	double steer_yaw = 0;
	std::pair<double, double> steer_keys{0, 0};

	std::optional<std::uint32_t> spawner_index(EntityId id) const
	{
		for (std::size_t i = 0; i < horde_spawner_entities.size(); ++i)
			if (horde_spawner_entities[i] == id) return std::uint32_t(i);
		return std::nullopt;
	}
	void score_horde_kill(std::uint32_t agent)
	{
		const auto index = horde->index_of(agent);
		const std::size_t spawner = index ? horde->looks()[*index] : horde_points.size();
		state().score += spawner < horde_points.size() ? horde_points[spawner] : 10;
		++counters.horde_kills;
	}

	Impl(Scene& s, commands::CommandBus& b, ScenePhysics& p, double step)
		: scene(s), bus(b), physics(p), world(s.ecs().native()), dt(step)
	{
	}

	flecs::entity native(EntityId id) const { return world.entity(scene.native(id)); }
	// splitmix64, the same stream every run: what breaks scatters the same way given the same shots.
	double random01()
	{
		std::uint64_t z = (random_state += 0x9e37'79b9'7f4a'7c15ull);
		z = (z ^ (z >> 30)) * 0xbf58'476d'1ce4'e5b9ull;
		z = (z ^ (z >> 27)) * 0x94d0'49bb'1331'11ebull;
		z ^= z >> 31;
		return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
	}
	double random(double low, double high) { return low + (high - low) * random01(); }
	bool alive(EntityId id) const { return scene.native(id) != 0 && !removing.contains(id); }
	// The third-person camera moves what hangs under it, so it can follow neither itself nor anything below it.
	bool on_orbit_camera(EntityId id) const
	{
		for (std::optional<EntityId> at = id; at && *at != 0; at = scene.parent_of(*at)) {
			if (*at == orbit_camera) {
				return true;
			}
		}
		return false;
	}
	GameState& state() { return *world.try_get_mut<GameState>(); }
	const GameState& state() const { return *world.try_get_mut<GameState>(); }

	void submit()
	{
		for (std::size_t first = 0; first < batch.size(); first += commands::CommandBus::max_transaction) {
			const std::size_t count = std::min(batch.size() - first, commands::CommandBus::max_transaction);
			auto result = bus.execute(game_context, bus.revision(), std::span<const commands::Command>(batch.data() + first, count));
			if (!result) {
				issues.push_back("Gameplay command failed: " + result.error().message);
			}
		}
		batch.clear();
	}

	void parse(const SceneSnapshot& snapshot)
	{
		world.component<PlayerController>();
		world.component<WeaponComponent>();
		world.component<WeaponView>();
		world.component<HealthComponent>();
		world.component<TargetComponent>();
		world.component<MoverComponent>();
		world.component<ImpactDamage>();
		world.component<BonusZone>();
		world.component<Pickup>();
		world.component<Flash>();
		world.component<Effect>();
		world.component<EnemyComponent>();
		world.component<BreakableComponent>();
		world.component<Fallen>();
		world.component<GameState>();
		GameState rules;
		for (const EntityRecord& record : snapshot.entities) {
			const auto e = native(record.id);
			for (const BehaviorComponent& b : record.components.behaviors) {
				const auto number = [&](const char* key, double fallback) { return value_of(b, key, fallback); };
				if (b.type == "game_mode") {
					rules.time_limit = std::max(number("time_limit", 90), 1.0);
				} else if (b.type == "player") {
					if (player) {
						issues.push_back("More than one entity has a player behavior; '" + record.name + "' is ignored");
						continue;
					}
					// A dynamic body moves as it always has; a kinematic one on a CharacterMover (Milestone 11), which needs what
					// the character_mover behavior needs.
					const auto& rigid = record.components.body;
					const bool kinematic = rigid && rigid->kind == BodyKind::Kinematic;
					const std::string wanted = "Player '" + record.name + "' needs a dynamic body, or a kinematic body with a capsule collider and no parent";
					if (!rigid || (rigid->kind != BodyKind::Dynamic && !kinematic)) {
						issues.push_back(wanted);
						continue;
					}
					if (kinematic) {
						const bool capsule = std::any_of(record.components.colliders.begin(), record.components.colliders.end(),
							[](const ColliderComponent& c) { return c.shape == ColliderShape::Capsule && !c.sensor; });
						// Every reason that applies, so one fix does not uncover the next. A character_mover on it would move
						// it a second time each tick with its own mover.
						const bool character = std::any_of(record.components.behaviors.begin(), record.components.behaviors.end(),
							[](const BehaviorComponent& other) { return other.type == "character_mover"; });
						std::string reasons;
						const auto reason = [&](const char* text) { reasons += (reasons.empty() ? ": " : "; ") + std::string(text); };
						if (!capsule) reason("its kinematic body has no capsule collider (a sensor capsule does not count)");
						if (record.parent != 0) reason("it has a parent");
						if (character) reason("it also has a character_mover behavior");
						if (!reasons.empty()) {
							issues.push_back(wanted + reasons);
							continue;
						}
					}
					player = record.id;
					player_start = record.transform;
					const PlayerController controller{number("walk_speed", 5), number("sprint_speed", 8.5), number("jump_speed", 5.2), number("acceleration", 60),
						number("air_acceleration", 12), number("look_sensitivity", 0.0022), number("spawn_floor", -20)};
					e.set<PlayerController>(controller);
					if (kinematic) {
						const auto& q = record.transform.rotation;
						const double facing = std::atan2(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.x * q.x + q.y * q.y));
						player_mover.emplace(player_settings(controller, b, rigid->gravity_scale, double(physics.config().gravity.y)), facing);
						// Its body stops touching dynamic bodies; the mover pushes them with push_force instead.
						physics.set_character(record.id, true);
					} else {
						// The mover's keys mean nothing to a dynamic body. The editor adds every key at its default, so only a
						// value changed from that is reported.
						std::string unused;
						for (const auto& [key, fallback] : player_mover_keys()) {
							if (number(key, fallback) != fallback) {
								unused += (unused.empty() ? "" : ", ") + std::string(key);
							}
						}
						if (!unused.empty()) {
							issues.push_back("Player '" + record.name + "' has a dynamic body, which does not use " + unused + " (keys for a kinematic player)");
						}
					}
				} else if (b.type == "weapon") {
					const int magazine = std::max(static_cast<int>(number("magazine", 15)), 1);
					e.set<WeaponComponent>({number("damage", 25), std::max(number("fire_interval", 0.12), 0.0), std::max(number("reload_time", 1.4), 0.0),
						std::max(number("range", 200), 0.1), std::max(number("impulse", 60), 0.0), magazine, magazine, static_cast<int>(number("reserve", 120))});
				} else if (b.type == "weapon_view") {
					weapon_view = record.id;
					e.set<WeaponView>({record.transform, number("recoil", 0.04), number("recoil_recovery", 12)});
				} else if (b.type == "health") {
					const double max = std::max(number("max", 50), 0.001);
					e.set<HealthComponent>({max, max});
				} else if (b.type == "target") {
					e.set<TargetComponent>({static_cast<int>(number("points", 100))});
					++rules.targets_total;
				} else if (b.type == "mover") {
					if (!record.components.body || record.components.body->kind != BodyKind::Kinematic) {
						issues.push_back("Mover '" + record.name + "' needs a kinematic body");
						continue;
					}
					e.set<MoverComponent>({Vec3{number("ax", record.transform.position.x), number("ay", record.transform.position.y), number("az", record.transform.position.z)},
						Vec3{number("bx", record.transform.position.x), number("by", record.transform.position.y), number("bz", record.transform.position.z)},
						std::max(number("speed", 2), 0.0)});
				} else if (b.type == "impact_damage") {
					e.set<ImpactDamage>({number("min_speed", 3), number("scale", 6)});
				} else if (b.type == "bonus_zone") {
					e.set<BonusZone>({static_cast<int>(number("points", 50)), {}});
				} else if (b.type == "pickup") {
					e.set<Pickup>({static_cast<int>(number("ammo", 0)), number("time", 0)});
				} else if (b.type == "impact_effect") {
					effect_template = record.id;
					effect_lifetime = std::max(number("lifetime", 0.25), dt);
					effect_scale = std::max(number("scale", 0.12), 0.001);
				} else if (b.type == "enemy") {
					if (!record.components.body || record.components.body->kind != BodyKind::Kinematic || record.parent != 0) {
						issues.push_back("Enemy '" + record.name + "' needs a kinematic body and no parent");
						continue;
					}
					const auto& p = record.transform.position;
					const auto& q = record.transform.rotation;
					EnemyComponent enemy{std::max(number("walk_speed", 1.05), 0.0), std::max(number("pause", 1.5), 0.0), std::max(number("turn_rate", 4), 0.01),
						std::max(number("flinch_time", 0.45), 0.0), Vec3{number("ax", p.x), p.y, number("az", p.z)}, Vec3{number("bx", p.x), p.y, number("bz", p.z)}};
					enemy.yaw = std::atan2(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.x * q.x + q.y * q.y));
					e.set<EnemyComponent>(enemy);
				} else if (b.type == "muzzle_effect") {
					muzzle_template = record.id;
				} else if (b.type == "footstep_effect") {
					footstep_template = record.id;
				} else if (b.type == "dust_effect") {
					dust_template = record.id;
					dust_min_speed = std::max(number("min_speed", 3), 0.0);
					dust_cooldown = std::max(number("cooldown", 0.25), 0.0);
				} else if (b.type == "breakable") {
					e.set<BreakableComponent>({std::clamp(static_cast<int>(number("shards", 10)), 0, 64), std::max(number("speed", 2.5), 0.0)});
				} else if (b.type == "shard") {
					shard_template = record.id;
					shard_lifetime = std::clamp(number("lifetime", 6), 0.1, 600.0);
					shard_density = std::max(number("density", 2500), 1.0);
				} else if (b.type == "horde_spawn_effect") {
					horde_spawn_template = record.id;
				} else if (b.type == "horde_hit_effect") {
					horde_hit_template = record.id;
					horde_hit_height = std::max(number("height", 1.2), 0.0);
				} else if (b.type == "horde_death_effect") {
					horde_death_template = record.id;
					horde_death_height = std::max(number("height", 0.4), 0.0);
				} else if (b.type == "character_mover") {
					const bool capsule = std::any_of(record.components.colliders.begin(), record.components.colliders.end(),
						[](const ColliderComponent& c) { return c.shape == ColliderShape::Capsule && !c.sensor; });
					if (!record.components.body || record.components.body->kind != BodyKind::Kinematic || record.parent != 0 || !capsule) {
						issues.push_back("Character '" + record.name + "' needs a kinematic body, a capsule collider and no parent");
						continue;
					}
					CharacterSettings c;
					c.speed = std::max(number("speed", c.speed), 0.0);
					c.sprint_speed = std::max(number("sprint_speed", c.sprint_speed), 0.0);
					c.acceleration = std::max(number("acceleration", c.acceleration), 0.0);
					c.air_control = std::clamp(number("air_control", c.air_control), 0.0, 1.0);
					c.jump_height = std::max(number("jump_height", c.jump_height), 0.0);
					c.gravity_scale = number("gravity_scale", c.gravity_scale);
					c.terminal_speed = std::max(number("terminal_speed", c.terminal_speed), 0.0);
					c.step_height = std::max(number("step_height", c.step_height), 0.0);
					c.max_slope = std::clamp(number("max_slope", c.max_slope), 0.0, 89.0);
					c.snap_distance = std::max(number("snap_distance", c.snap_distance), 0.0);
					c.coyote_time = std::max(number("coyote_time", c.coyote_time), 0.0);
					c.jump_buffer = std::max(number("jump_buffer", c.jump_buffer), 0.0);
					c.turn_rate = std::max(number("turn_rate", c.turn_rate), 0.0);
					c.push_force = std::max(number("push_force", c.push_force), 0.0);
					const auto& q = record.transform.rotation;
					const double facing = std::atan2(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.x * q.x + q.y * q.y));
					characters.insert_or_assign(record.id, Character{CharacterMover(c, facing), number("input", 1) != 0, std::nullopt, false});
					// Its body stops touching dynamic bodies; the mover pushes them with push_force instead.
					physics.set_character(record.id, true);
				} else if (b.type == "third_person_camera") {
					if (orbit_camera) {
						issues.push_back("More than one entity has a third_person_camera behavior; '" + record.name + "' is ignored");
						continue;
					}
					if (!record.components.camera || record.parent != 0) {
						issues.push_back("Third-person camera '" + record.name + "' needs a camera and no parent");
						continue;
					}
					ThirdPersonSettings c;
					c.distance = std::max(number("distance", c.distance), 0.0);
					c.height = number("height", c.height);
					c.shoulder = number("shoulder", c.shoulder);
					c.pitch_min = number("pitch_min", c.pitch_min);
					c.pitch_max = number("pitch_max", c.pitch_max);
					c.radius = std::max(number("radius", c.radius), 0.01);
					c.follow_rate = std::max(number("follow_rate", c.follow_rate), 0.0);
					c.return_rate = std::max(number("return_rate", c.return_rate), 0.0);
					c.recenter_delay = std::max(number("recenter_delay", c.recenter_delay), 0.0);
					c.recenter_rate = std::max(number("recenter_rate", c.recenter_rate), 0.0);
					c.sensitivity = number("sensitivity", c.sensitivity);
					// Start looking the way the authored camera does.
					const auto& q = record.transform.rotation;
					const double y = std::atan2(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.x * q.x + q.y * q.y));
					const double p = std::asin(std::clamp(2 * (q.w * q.x - q.y * q.z), -1.0, 1.0));
					orbit.emplace(c, y, p);
					orbit_camera = record.id;
					orbit_wanted_target = number("target", 0);
				} else if (b.type == "horde_spawner" || b.type == "horde_target" || b.type == "horde_navigation") {
					// Set up below, once every entity is known.
				} else {
					issues.push_back("Unknown behavior '" + b.type + "' on '" + record.name + "'");
				}
			}
		}
		rules.targets_remaining = rules.targets_total;
		world.set<GameState>(rules);
		parse_horde(snapshot);
		// Characters move relative to the view: the first primary camera, by entity ID, as Play renders through.
		for (const EntityRecord& record : snapshot.entities) {
			if (record.components.camera && record.components.camera->primary && (!view_camera || record.id < view_camera)) {
				view_camera = record.id;
			}
		}
		// The third-person camera follows the entity its `target` names, else the first character; with neither it stays
		// as authored.
		if (orbit) {
			const auto wanted = orbit_wanted_target >= 1 && orbit_wanted_target < 1.8e19 ? EntityId(orbit_wanted_target) : EntityId{0};
			const bool under_camera = wanted && on_orbit_camera(wanted);
			if (wanted && !under_camera && scene.native(wanted)) {
				orbit_target = wanted;
			} else if (!characters.empty()) {
				orbit_target = characters.begin()->first;
			}
			if (wanted && orbit_target != wanted) {
				issues.push_back("Third-person camera target " + std::to_string(wanted) +
					(under_camera ? " is the camera or hangs under it" : " is not an entity of the scene"));
			}
			if (!orbit_target) {
				issues.push_back("Third-person camera has nothing to follow: give it a target, or add a character_mover");
				orbit.reset();
				orbit_camera = 0;
			}
		}
		if (orbit) {
			orbit_drives = view_camera == 0 || view_camera == orbit_camera;
			steer_yaw = orbit->state().yaw;
			if (!orbit_drives) {
				const auto record = scene.inspect(orbit_camera);
				issues.push_back("Third-person camera '" + (record ? record->name : std::string()) +
					"' is not the primary camera: it follows its target, but the look and movement go by the primary camera");
			}
		}
		if (!player) {
			return;
		}
		// The view is the first primary camera below the player; its parent keeps it at eye height.
		for (const EntityRecord& record : snapshot.entities) {
			if (record.parent == player && record.components.camera) {
				camera = record.id;
				camera_rest = record.transform;
				break;
			}
		}
		if (!camera) {
			issues.push_back("Player has no child entity with a camera; aiming has no effect");
		}
		if (camera) {
			// Start looking the way the authored camera does.
			const auto& q = camera_rest.rotation;
			yaw = std::atan2(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.x * q.x + q.y * q.y));
			pitch = std::asin(std::clamp(2 * (q.w * q.x - q.y * q.z), -1.0, 1.0));
		}
	}

	std::optional<std::pair<PVec3, PVec3>> aim() const
	{
		const auto w = scene.world_transform(camera ? camera : player);
		if (!w) {
			return std::nullopt;
		}
		const auto& m = w->matrix;
		const double length = std::hypot(m[8], m[9], m[10]);
		if (!(length > 0)) {
			return std::nullopt;
		}
		return std::make_pair(PVec3{float(m[12]), float(m[13]), float(m[14])},
			PVec3{float(-m[8] / length), float(-m[9] / length), float(-m[10] / length)});
	}

	float standing_distance = 0.9f; // Center to the bottom of the capsule.

	// The horizontal velocity the move input asks for, relative to where the player looks.
	std::pair<double, double> wanted_velocity(const PlayerController& controller) const
	{
		const bool playing = state().phase == GamePhase::Playing;
		double forward = 0, right = 0;
		if (playing) {
			// The move axes when the game's bindings have them (a stick walks slower), else the move actions.
			forward = input.forward();
			right = input.right();
		}
		if (const double length = std::hypot(forward, right); length > 1) {
			forward /= length;
			right /= length;
		}
		const double speed = playing && input.is_held(Action::Sprint) ? controller.sprint_speed : controller.walk_speed;
		return {(-std::sin(yaw) * forward + std::cos(yaw) * right) * speed, (-std::cos(yaw) * forward - std::sin(yaw) * right) * speed};
	}

	// A kinematic player (Milestone 11): its CharacterMover, ticked here where a dynamic player gets its velocity, so it
	// moves before the weapon fires and the scripts run, as before. Its body keeps its authored rotation.
	void move_kinematic_player(const PlayerController& controller, const Hold* guided = nullptr)
	{
		const auto record = scene.inspect(player);
		if (!record) {
			return;
		}
		auto& mover = *player_mover;
		const Transform& t = record->transform;
		if (t.position.y < controller.spawn_floor) {
			batch.push_back(commands::SetTransform{player, player_start});
			const auto& start = player_start.position;
			mover.teleport({float(start.x), float(start.y), float(start.z)});
			// Put there at rest, not swept there: a kinematic body would take the whole distance as one step's speed
			// (clamped by the world, so not even arriving), which scripts and a ragdoll spawned from it would see.
			physics.place(player);
			grounded = false;
			fall_notice = "You fell out of the arena and were returned to the start";
			return;
		}
		auto [wanted_x, wanted_z] = wanted_velocity(controller);
		bool jump = state().phase == GamePhase::Playing && input.was_pressed(Action::Jump);
		if (guided) {
			const PVec3 wish = guided_wish(*guided, t.position, mover.settings());
			wanted_x = double(wish.x);
			wanted_z = double(wish.z);
			jump = false;
		}
		mover.tick(physics, player, {float(t.position.x), float(t.position.y), float(t.position.z)}, {float(wanted_x), 0, float(wanted_z)}, jump, dt);
		const auto& now = mover.state();
		grounded = now.grounded;
		Transform moved = t;
		moved.position = {double(now.position.x), double(now.position.y), double(now.position.z)};
		// Standing still, nothing changes: no command, so the scene is not copied for it.
		if (moved.position != t.position) {
			batch.push_back(commands::SetTransform{player, moved});
		}
	}

	void move_player()
	{
		const auto* controller = native(player).try_get<PlayerController>();
		if (controller && player_mover) {
			if (holds.contains(player)) {
				return; // Held or guided it moves with the characters, after the scripts (move_characters).
			}
			move_kinematic_player(*controller);
			return;
		}
		const auto body = physics.body_state(player);
		if (!controller || !body) {
			return;
		}
		// Falling out of the arena is a bug in the level, not a way to lose: put the player back.
		if (double(body->pose.position.y) < controller->spawn_floor) {
			batch.push_back(commands::SetTransform{player, player_start});
			physics.set_linear_velocity(player, {});
			fall_notice = "You fell out of the arena and were returned to the start";
			return;
		}
		jump_cooldown = std::max(jump_cooldown - dt, 0.0);
		// Rays down from the center and four points around it, so standing on an edge still counts.
		grounded = false;
		const physics::RaycastFilter feet{~std::uint64_t{0}, ~std::uint64_t{0}, player};
		const auto& p = body->pose.position;
		for (const auto& [ox, oz] : {std::pair{0.0f, 0.0f}, {0.25f, 0.0f}, {-0.25f, 0.0f}, {0.0f, 0.25f}, {0.0f, -0.25f}}) {
			const auto hit = physics.raycast({p.x + ox, p.y, p.z + oz}, {0, -1, 0}, standing_distance + 0.12f, feet);
			if (hit && hit->normal.y > 0.6f) {
				grounded = true;
				break;
			}
		}
		const bool playing = state().phase == GamePhase::Playing;
		const auto [wanted_x, wanted_z] = wanted_velocity(*controller);
		const double rate = (grounded ? controller->acceleration : controller->air_acceleration) * dt;
		const auto approach = [rate](double current, double wanted) { return current + std::clamp(wanted - current, -rate, rate); };
		PVec3 velocity = body->linear_velocity;
		velocity.x = float(approach(double(velocity.x), wanted_x));
		velocity.z = float(approach(double(velocity.z), wanted_z));
		if (playing && input.was_pressed(Action::Jump) && grounded && jump_cooldown <= 0) {
			velocity.y = float(controller->jump_speed);
			jump_cooldown = 0.25;
			grounded = false;
		}
		physics.set_linear_velocity(player, velocity);
	}

	// ---- Held and guided characters (Milestone 14) ----

	CharacterMover* mover_of(EntityId id)
	{
		if (id == player && player_mover) {
			return &*player_mover;
		}
		const auto found = characters.find(id);
		return found == characters.end() ? nullptr : &found->second.mover;
	}
	const CharacterMover* mover_of(EntityId id) const { return const_cast<Impl*>(this)->mover_of(id); }

	// A character that can be held, or why it cannot.
	Result<CharacterMover*> holdable(EntityId id)
	{
		const auto record = id && alive(id) ? scene.inspect(id) : std::nullopt;
		if (!record) {
			return fail(ErrorCode::NotFound, "Entity " + std::to_string(id) + " is not in the scene");
		}
		if (auto* mover = mover_of(id)) {
			if (record->parent != 0) {
				return fail(ErrorCode::InvalidState, "'" + record->name + "' has a parent, so it cannot be moved as a character");
			}
			if (!physics.character_capsule(id)) {
				return fail(ErrorCode::InvalidState, "'" + record->name + "' has no body with a capsule collider");
			}
			return mover;
		}
		if (id == player) {
			return fail(ErrorCode::InvalidArgument, "Player '" + record->name + "' is on a dynamic body and cannot be held or guided: give it a kinematic body");
		}
		return fail(ErrorCode::InvalidArgument, "'" + record->name + "' is no character: give it a character_mover behavior");
	}

	// From a body's origin to the lowest point of its capsule.
	double feet_below(EntityId id) const
	{
		const auto capsule = physics.character_capsule(id);
		return capsule ? double(std::min(capsule->a.y, capsule->b.y)) - double(capsule->radius) : 0;
	}
	PVec3 origin_at(EntityId id, PVec3 feet) const { return {feet.x, float(double(feet.y) - feet_below(id)), feet.z}; }

	// Where a character faces: a held player is turned by its hold, a free one faces where it looks.
	double facing_of(EntityId id) const
	{
		if (const auto hold = holds.find(id); hold != holds.end() && hold->second.control == CharacterControl::Held) {
			return hold->second.facing;
		}
		return id == player ? facing_of_view(yaw) : mover_of(id)->state().yaw;
	}

	PVec3 guided_wish(const Hold& hold, const Vec3& from, const CharacterSettings& settings) const
	{
		const double x = double(hold.to.x) - from.x, z = double(hold.to.z) - from.z, left = std::hypot(x, z);
		if (!(left > 1e-6)) {
			return {};
		}
		const double speed = approach_speed(left, settings.speed, settings.acceleration, dt);
		return {float(x / left * speed), 0, float(z / left * speed)};
	}

	// After a guided character's tick: there, or no nearer for too long. False when its walk is over.
	bool still_guided(EntityId id, Hold& hold, const CharacterMover& mover)
	{
		const Vec3 p = widen(mover.state().position), to = widen(hold.to);
		hold.left = std::hypot(to.x - p.x, to.z - p.z);
		const double level = std::max(mover.settings().step_height, 0.1);
		hold.arrived = hold.left <= guide_reach && std::abs(to.y - p.y) <= level;
		if (hold.arrived) {
			hold.stuck = hold.walked = 0;
			hold.nearest = hold.left;
			return true;
		}
		// Creeping along a wall is not getting nearer. Each tick counts by itself: added up, any creep would do.
		const double least = std::min(guide_least_speed, mover.settings().speed / 2) * dt;
		hold.stuck = hold.nearest - hold.left > least ? 0 : hold.stuck + 1;
		hold.nearest = std::min(hold.nearest, hold.left);
		++hold.walked;
		if (double(hold.stuck) * dt < guide_stuck_seconds - dt / 2 && double(hold.walked) * dt < hold.most_seconds - dt / 2) {
			return true;
		}
		blocked.insert(id);
		return false;
	}

	void move_held(EntityId id, Hold& hold, CharacterMover& mover, const Transform& t)
	{
		const HeldPose next = step_held(hold.position, hold.facing, hold.to, hold.to_facing, hold.speed, hold.turn_rate, dt);
		const PVec3 gone{next.position.x - hold.position.x, next.position.y - hold.position.y, next.position.z - hold.position.z};
		const double turned = std::remainder(next.facing - hold.facing, 2 * std::numbers::pi);
		hold.position = next.position;
		hold.facing = next.facing;
		hold.arrived = next.arrived;
		hold.left = distance(next.position, hold.to);
		// Sent far at once it is put there, not swept there at a speed that would throw things or make a graph run.
		const bool put = std::hypot(gone.x, gone.y, gone.z) > 0.5f;
		const float rate = put ? 0.0f : float(1 / dt);
		mover.hold(next.position, {gone.x * rate, gone.y * rate, gone.z * rate}, next.facing);
		if (put) {
			physics.place(id);
		}
		Transform moved = t;
		moved.position = {double(next.position.x), double(next.position.y), double(next.position.z)};
		if (id == player) {
			grounded = true;
			turn_held_view(hold, turned);
		} else {
			moved.rotation = {0, std::sin(next.facing / 2), 0, std::cos(next.facing / 2)};
		}
		if (moved.position != t.position || moved.rotation != t.rotation) {
			batch.push_back(commands::SetTransform{id, moved});
		}
	}

	// The held player's view turns as it is turned, and glides back within a cone that has become narrower.
	void turn_held_view(const Hold& hold, double turned)
	{
		const double was_yaw = yaw, was_pitch = pitch, most = radians(held_view_turn_degrees) * dt;
		if (turned != 0) {
			yaw = std::remainder(yaw + turned, 2 * std::numbers::pi);
		}
		if (hold.view) {
			const double side = std::remainder(yaw - view_of_facing(hold.facing), 2 * std::numbers::pi);
			const double limit = radians(std::clamp(hold.view->yaw_limit, 0.0, 180.0));
			if (std::abs(side) > limit) {
				yaw = std::remainder(yaw - std::copysign(std::min(std::abs(side) - limit, most), side), 2 * std::numbers::pi);
			}
			const auto [low, high] = pitch_limits(*hold.view);
			pitch += std::clamp(std::clamp(pitch, low, high) - pitch, -most, most);
		}
		if (yaw != was_yaw || pitch != was_pitch) {
			view_moved = true;
		}
	}

	static double radians(double degrees) { return degrees * std::numbers::pi / 180; }
	static constexpr double look_limit = std::numbers::pi / 2 - 0.02;
	static std::pair<double, double> pitch_limits(const CharacterView& view)
	{
		const double low = std::clamp(radians(view.pitch_min), -look_limit, look_limit);
		return {low, std::clamp(radians(view.pitch_max), low, look_limit)};
	}

	// A look while held: as far as the cone lets it, and from outside the cone only inwards.
	void look_held(const CharacterView& view, double by_yaw, double by_pitch)
	{
		const double base = facing_of(player), limit = radians(std::clamp(view.yaw_limit, 0.0, 180.0));
		const auto [low, high] = pitch_limits(view);
		pitch = std::clamp(pitch + by_pitch, std::min(pitch, low), std::max(pitch, high));
		if (limit >= std::numbers::pi) {
			yaw = std::remainder(yaw + by_yaw, 2 * std::numbers::pi);
			return;
		}
		const double side = std::remainder(yaw - view_of_facing(base), 2 * std::numbers::pi);
		const double now = std::clamp(side + by_yaw, std::min(side, -limit), std::max(side, limit));
		yaw = std::remainder(view_of_facing(base) + now, 2 * std::numbers::pi);
	}

	bool view_moved = false; // The tick turned the held player's view or moved its eye.

	// The first-person eye, gliding to where the held player sees from and back to its own place; then the camera.
	void place_eye()
	{
		if (!camera || !alive(camera) || !alive(player)) {
			return;
		}
		const auto hold = holds.find(player);
		const CharacterView* view = hold != holds.end() && hold->second.view ? &*hold->second.view : nullptr;
		const bool lowered = view && (view->eye || view->height);
		if (lowered || eye) {
			Vec3 wanted = camera_rest.position;
			if (const auto record = lowered ? scene.inspect(player) : std::nullopt) {
				// Into the player's own space: its position is this tick's, still on its way to the scene.
				const Vec3 at = widen(hold->second.position);
				const auto& q = record->transform.rotation;
				const auto& s = record->transform.scale;
				const auto turn_back = [&](Vec3 v) {
					const Vec3 u{-q.x, -q.y, -q.z};
					const Vec3 c{u.y * v.z - u.z * v.y + q.w * v.x, u.z * v.x - u.x * v.z + q.w * v.y, u.x * v.y - u.y * v.x + q.w * v.z};
					return Vec3{v.x + 2 * (u.y * c.z - u.z * c.y), v.y + 2 * (u.z * c.x - u.x * c.z), v.z + 2 * (u.x * c.y - u.y * c.x)};
				};
				if (view->eye) {
					const Vec3 to = widen(*view->eye);
					const Vec3 way = turn_back({to.x - at.x, to.y - at.y, to.z - at.z});
					wanted = {way.x / s.x, way.y / s.y, way.z / s.z};
				} else {
					wanted.y = (feet_below(player) + *view->height) / s.y;
				}
			}
			const Vec3 from = eye.value_or(camera_rest.position);
			const double share = 1 - std::exp(-eye_rate * dt);
			Vec3 now{from.x + (wanted.x - from.x) * share, from.y + (wanted.y - from.y) * share, from.z + (wanted.z - from.z) * share};
			if (std::hypot(wanted.x - now.x, wanted.y - now.y, wanted.z - now.z) < 5e-4) {
				now = wanted;
			}
			view_moved = view_moved || now != from;
			eye = now;
			if (!lowered && now == camera_rest.position) {
				eye.reset();
			}
		}
		if (std::exchange(view_moved, false)) {
			batch.push_back(commands::SetTransform{camera, view_transform()});
			view_dirty = false;
		}
	}
	static constexpr double eye_rate = 10; // 1/s: as the third-person camera follows.

	Transform view_transform() const
	{
		Transform t = camera_rest;
		if (eye) {
			t.position = *eye;
		}
		t.rotation = yaw_pitch(yaw, pitch);
		return t;
	}

	void forget_the_gone()
	{
		std::erase_if(holds, [&](const auto& entry) { return !alive(entry.first); });
		std::erase_if(blocked, [&](EntityId id) { return !alive(id); });
	}

	// The held or guided player, here and not in pre_physics, so whoever holds it has had its say this tick.
	void move_held_player()
	{
		if (const auto found = holds.find(player); player_mover && found != holds.end()) {
			const auto* controller = native(player).try_get<PlayerController>();
			const auto record = scene.inspect(player);
			if (controller && record && found->second.control == CharacterControl::Held) {
				move_held(player, found->second, *player_mover, record->transform);
			} else if (controller && record) {
				move_kinematic_player(*controller, &found->second);
				if (!still_guided(player, found->second, *player_mover)) {
					holds.erase(found);
				}
			}
		}
		place_eye();
	}

	// The third-person camera's tick: after physics, so it follows where the target went this tick.
	void update_orbit()
	{
		if (!orbit || !alive(orbit_camera) || !alive(orbit_target)) {
			return;
		}
		const auto target = scene.world_transform(orbit_target);
		const auto record = scene.inspect(orbit_camera);
		if (!target || !record) {
			return;
		}
		const auto& m = target->matrix;
		const PVec3 at{float(m[12]), float(m[13]), float(m[14])};
		// Its facing is where its +Z points; its speed, how far it went since the last tick.
		const double facing = std::atan2(m[8], m[10]);
		double speed = 0;
		if (orbit_last) {
			speed = std::hypot(double(at.x - orbit_last->x), double(at.z - orbit_last->z)) / dt;
		}
		orbit_last = at;
		// A held target may be inside furniture, whatever its view; in a posture it is looked at from that posture's height
		// (Milestone 14).
		const auto hold = holds.find(orbit_target);
		const bool is_held = hold != holds.end() && hold->second.control == CharacterControl::Held;
		const bool lowered = is_held && hold->second.view && hold->second.view->height;
		orbit->set_held(is_held, lowered ? std::optional(feet_below(orbit_target) + *hold->second.view->height) : std::nullopt);
		orbit->tick(physics, orbit_target, {m[12], m[13], m[14]}, facing, speed, dt);
		const auto& now = orbit->state();
		Transform placed = record->transform;
		placed.position = now.position;
		placed.rotation = now.rotation;
		if (placed != record->transform) {
			batch.push_back(commands::SetTransform{orbit_camera, placed});
		}
		submit();
	}

	void move_characters()
	{
		forget_the_gone();
		move_held_player();
		// The move actions as the player's are, relative to where the view looks, flattened onto the ground.
		const bool playing = state().phase == GamePhase::Playing;
		const InputFrame& in = character_input;
		double forward = in.forward();
		double right = in.right();
		double fx = 0, fz = -1;
		if (orbit && orbit_drives) {
			// The orbit's own yaw: the mouse turns it between ticks, before the camera entity follows. Its drift behind
			// the character does not count while the same keys stay held: the way a held key goes is kept until the
			// player turns the camera (its idle time is then 0, since its last tick) or changes keys.
			const std::pair<double, double> keys{forward, right};
			if (keys != steer_keys || orbit->state().idle == 0) {
				steer_yaw = orbit->state().yaw;
			}
			steer_keys = keys;
			fx = -std::sin(steer_yaw);
			fz = -std::cos(steer_yaw);
		} else if (const auto w = view_camera ? scene.world_transform(view_camera) : std::nullopt) {
			const double x = -w->matrix[8], z = -w->matrix[10], length = std::hypot(x, z);
			if (length > 1e-6) {
				fx = x / length;
				fz = z / length;
			}
		}
		if (const double length = std::hypot(forward, right); length > 1) {
			forward /= length;
			right /= length;
		}
		for (auto& [id, c] : characters) {
			const auto record = alive(id) ? scene.inspect(id) : std::nullopt;
			if (!record || record->parent != 0) {
				continue;
			}
			PVec3 wish;
			const bool from_input = c.input && playing;
			if (c.wish) {
				wish = *c.wish;
			} else if (from_input) {
				const auto& s = c.mover.settings();
				const double speed = in.is_held(Action::Sprint) ? s.sprint_speed : s.speed;
				wish = {float((fx * forward - fz * right) * speed), 0, float((fz * forward + fx * right) * speed)};
			}
			bool jump = c.jump || (from_input && in.was_pressed(Action::Jump));
			c.wish.reset();
			c.jump = false;
			const auto& t = record->transform;
			const auto hold = holds.find(id);
			if (hold != holds.end()) {
				if (hold->second.control == CharacterControl::Held) {
					move_held(id, hold->second, c.mover, t);
					continue;
				}
				wish = guided_wish(hold->second, t.position, c.mover.settings());
				jump = false;
			}
			c.mover.tick(physics, id, {float(t.position.x), float(t.position.y), float(t.position.z)}, wish, jump, dt);
			const auto& now = c.mover.state();
			Transform moved = t;
			moved.position = {double(now.position.x), double(now.position.y), double(now.position.z)};
			moved.rotation = {0, std::sin(now.yaw / 2), 0, std::cos(now.yaw / 2)};
			// Standing still, nothing changes: no command, so the scene is not copied for it.
			if (moved.position != t.position || moved.rotation != t.rotation) {
				batch.push_back(commands::SetTransform{id, moved});
			}
			if (hold != holds.end() && !still_guided(id, hold->second, c.mover)) {
				holds.erase(hold);
			}
		}
		character_input.pressed = {};
		submit();
	}

	void spawn_effect(const PVec3& at, const PVec3& normal)
	{
		Transform t;
		t.position = {double(at.x) + double(normal.x) * 0.02, double(at.y) + double(normal.y) * 0.02, double(at.z) + double(normal.z) * 0.02};
		t.scale = {effect_scale, effect_scale, effect_scale};
		Components components;
		if (const auto source = effect_template ? scene.inspect(effect_template) : std::nullopt) {
			if (source->components.emitter) {
				// Particles instead of an entity: nothing enters the scene, so the bus is not touched.
				effects.push_back({effect_template, {static_cast<float>(t.position.x), static_cast<float>(t.position.y), static_cast<float>(t.position.z)},
					normal, 1.0});
				return;
			}
			components.mesh = source->components.mesh;
		}
		if (!components.mesh) {
			components.mesh = MeshComponent{BuiltinMesh::Sphere, {1, 0.75, 0.3}, 0.6, 0};
		}
		auto created = bus.execute(game_context, bus.revision(), commands::Command(commands::CreateEntity{"Impact", t, 0, 0, std::move(components)}));
		if (!created) {
			issues.push_back("Impact effect failed: " + created.error().message);
			return;
		}
		native(created.value().created.front()).set<Effect>({effect_lifetime});
	}

	// The ground plan of an entity's box colliders: their corners in the world, as boxes on the ground.
	std::vector<horde::Box> footprints(const EntityRecord& record, float& low, float& high) const
	{
		std::vector<horde::Box> boxes;
		const auto w = scene.world_transform(record.id);
		if (!w) {
			return boxes;
		}
		const auto& m = w->matrix;
		for (const auto& c : record.components.colliders) {
			if (c.shape != ColliderShape::Box) {
				continue;
			}
			horde::Box box{{1e9f, 1e9f}, {-1e9f, -1e9f}};
			low = 1e9f;
			high = -1e9f;
			for (int k = 0; k < 8; ++k) {
				const double x = c.center.x + ((k & 1) ? c.half_extents.x : -c.half_extents.x);
				const double y = c.center.y + ((k & 2) ? c.half_extents.y : -c.half_extents.y);
				const double z = c.center.z + ((k & 4) ? c.half_extents.z : -c.half_extents.z);
				const float wx = float(m[0] * x + m[4] * y + m[8] * z + m[12]);
				const float wy = float(m[1] * x + m[5] * y + m[9] * z + m[13]);
				const float wz = float(m[2] * x + m[6] * y + m[10] * z + m[14]);
				box.min = {std::min(box.min.x, wx), std::min(box.min.z, wz)};
				box.max = {std::max(box.max.x, wx), std::max(box.max.z, wz)};
				low = std::min(low, wy);
				high = std::max(high, wy);
			}
			boxes.push_back(box);
		}
		return boxes;
	}

	// A horde_navigation behavior's settings (Milestone 12, slice 6); values it cannot use are cut to what it can.
	void parse_navigation(const EntityRecord& record, horde::Settings& settings, std::optional<horde::Box>& area)
	{
		const BehaviorComponent& b = *find_behavior(record, "horde_navigation");
		const auto within = [&](const char* key, double fallback, double least, double most) {
			const double asked = value_of(b, key, fallback), used = asked >= least ? std::min(asked, most) : least;
			if (used != asked) {
				const auto text = [](double v) {
					std::string s = std::to_string(v);
					s.erase(s.find_last_not_of('0') + 1);
					if (s.back() == '.') s.pop_back();
					return s;
				};
				issues.push_back("Horde navigation '" + record.name + "': " + key + " " + text(asked) + " is not from " + text(least) + " to " + text(most) + "; it takes " + text(used));
			}
			return used;
		};
		settings.tiles = int(std::lround(within("tile", 16, horde::FlowTiles::min_tile, horde::FlowTiles::max_tile)));
		settings.cell = float(within("cell", 0.5, 0.25, 2));
		settings.avoidance = value_of(b, "avoidance", 1) != 0;
		const double x = within("area_x", 0, 0, 1e6), z = within("area_z", 0, 0, 1e6);
		if (x <= 0 && z <= 0) return;
		if (x <= 0 || z <= 0) {
			issues.push_back("Horde navigation '" + record.name + "' needs both area_x and area_z, or neither; the level is what the colliders cover");
			return;
		}
		if (const auto w = scene.world_transform(record.id)) {
			const float cx = float(w->matrix[12]), cz = float(w->matrix[14]);
			area = {{cx - float(x), cz - float(z)}, {cx + float(x), cz + float(z)}};
		}
	}

	void parse_horde(const SceneSnapshot& snapshot)
	{
		std::vector<const EntityRecord*> spawners;
		const EntityRecord* navigation = nullptr;
		for (const EntityRecord& record : snapshot.entities) {
			if (find_behavior(record, "horde_navigation")) {
				if (navigation) {
					issues.push_back("Horde navigation on '" + record.name + "' is not used: a scene has one, and '" + navigation->name + "' has it");
				} else {
					navigation = &record;
				}
			}
			if (find_behavior(record, "horde_spawner")) spawners.push_back(&record);
			if (find_behavior(record, "horde_target")) horde_targets.push_back(record.id);
		}
		if (spawners.empty()) {
			return;
		}
		const auto at = [&](EntityId id) {
			const auto w = scene.world_transform(id);
			return w ? horde::Vec2{float(w->matrix[12]), float(w->matrix[14])} : horde::Vec2{};
		};
		const auto grow = [](horde::Box& box, const horde::Box& other) {
			box.min = {std::min(box.min.x, other.min.x), std::min(box.min.z, other.min.z)};
			box.max = {std::max(box.max.x, other.max.x), std::max(box.max.z, other.max.z)};
		};
		// Where the horde lives: its spawners (their places, points and areas), its targets and the player.
		horde::Box reach{{1e9f, 1e9f}, {-1e9f, -1e9f}};
		const auto take = [&](horde::Vec2 p) { grow(reach, {p, p}); };
		for (const EntityRecord* record : spawners) {
			const BehaviorComponent& b = *find_behavior(*record, "horde_spawner");
			const auto c = at(record->id);
			const float area_x = float(std::clamp(value_of(b, "area_x", 0), 0.0, 1e6)), area_z = float(std::clamp(value_of(b, "area_z", 0), 0.0, 1e6));
			grow(reach, {{c.x - area_x, c.z - area_z}, {c.x + area_x, c.z + area_z}});
		}
		std::vector<EntityId> spawner_ids;
		for (const EntityRecord* record : spawners) spawner_ids.push_back(record->id);
		std::sort(spawner_ids.begin(), spawner_ids.end());
		for (const EntityRecord& record : snapshot.entities) {
			if (record.parent && std::binary_search(spawner_ids.begin(), spawner_ids.end(), record.parent)) take(at(record.id));
		}
		for (const EntityId id : horde_targets) take(at(id));
		if (player) take(at(player));
		// The level: everything with a box collider and no dynamic body. What lies below knee height is floor; above
		// head height, roof. The level's extent is that of the colliders within horde_level_reach of all that, and of
		// every collider joined to those through others that touch or overlap (a floor of many tiles is the same level
		// as one of a single box); a stray box away from all of it is not the horde's. Walls outside the level block
		// nothing.
		const horde::Box around{{reach.min.x - horde_level_reach, reach.min.z - horde_level_reach},
			{reach.max.x + horde_level_reach, reach.max.z + horde_level_reach}};
		horde::Settings settings;
		settings.seed = 0x5eed;
		std::vector<horde::Box> walls, boxes;
		std::optional<horde::Box> area;
		if (navigation) {
			parse_navigation(*navigation, settings, area);
			// Milestone 12, slice 6: the shapes physics has, each with its own outline.
			for (const auto& e : physics.ground_extents()) boxes.push_back({{e.low.x, e.low.z}, {e.high.x, e.high.z}});
		} else {
			for (const EntityRecord& record : snapshot.entities) {
				if (record.components.colliders.empty() || (record.components.body && record.components.body->kind == BodyKind::Dynamic)) {
					continue;
				}
				float low = 0, high = 0;
				for (const auto& box : footprints(record, low, high)) {
					boxes.push_back(box);
					if (high > horde_wall_low && low < horde_wall_high) walls.push_back(box);
				}
			}
			// Placed pieces (Milestone 12) by the box round each, whatever they collide as.
			for (const auto& piece : physics.instance_bounds()) {
				boxes.push_back({{piece.low.x, piece.low.z}, {piece.high.x, piece.high.z}});
				if (piece.high.y > horde_wall_low && piece.low.y < horde_wall_high) walls.push_back(boxes.back());
			}
		}
		horde::Box bounds = area ? *area : joined_extent(boxes, around);
		if (bounds.min.x > bounds.max.x) {
			bounds = {{-30, -30}, {30, 30}};
		}
		if (area && (reach.min.x < area->min.x || reach.min.z < area->min.z || reach.max.x > area->max.x || reach.max.z > area->max.z)) {
			issues.push_back("Horde navigation '" + navigation->name + "': its area leaves out a spawner, a target or the player, and agents neither appear nor walk outside it");
		}
		// The flow field covers the level, so its size sets the cost of a tick, but with horde_navigation: over
		// horde_slow_level_cells a level is a content problem. Over horde_max_level_cells it is also cut down to what lies
		// near the horde, with horde_navigation too.
		const double cell = double(settings.cell);
		const auto cells = [cell](const horde::Box& b) {
			return std::ceil((double(b.max.x) - double(b.min.x) + 2) / cell) *
				std::ceil((double(b.max.z) - double(b.min.z) + 2) / cell);
		};
		const auto metres = [](const horde::Box& b) {
			return std::to_string(std::lround(b.max.x - b.min.x)) + " x " + std::to_string(std::lround(b.max.z - b.min.z)) + " m";
		};
		const float slow_side = float(std::sqrt(horde_slow_level_cells) * cell) - 2; // Less the metre round the level.
		if (cells(bounds) > horde_max_level_cells) {
			const horde::Box was = bounds;
			bounds = {{std::max(bounds.min.x, around.min.x), std::max(bounds.min.z, around.min.z)},
				{std::min(bounds.max.x, around.max.x), std::min(bounds.max.z, around.max.z)}};
			if (cells(bounds) > horde_max_level_cells) {
				// The horde itself is spread wider: a square of the most cells round the middle of where it lives.
				const float half = float(std::sqrt(horde_max_level_cells) * cell / 2) - 1;
				const horde::Vec2 mid{(reach.min.x + reach.max.x) / 2, (reach.min.z + reach.max.z) / 2};
				bounds = {{std::max(bounds.min.x, mid.x - half), std::max(bounds.min.z, mid.z - half)},
					{std::min(bounds.max.x, mid.x + half), std::min(bounds.max.z, mid.z + half)}};
			}
			const float side = float(std::sqrt(horde_max_level_cells) * cell);
			issues.push_back("Horde level of " + metres(was) + " cut to " + metres(bounds) +
				" round the spawners, targets and player: a horde's level is at most " + metres({{0, 0}, {side, side}}) +
				(navigation ? std::string() : " (ticks miss 60 Hz from about " + metres({{0, 0}, {slow_side, slow_side}}) + ")"));
		} else if (!navigation && cells(bounds) > horde_slow_level_cells) {
			// Kept whole, but its flow field takes most of a 60 Hz tick (1,000 agents: 15 ms a tick at 700 m, 32 ms at
			// 1,000 m; LIMITS.md issue 6).
			issues.push_back("Horde level of " + metres(bounds) + " is over " + metres({{0, 0}, {slow_side, slow_side}}) +
				": its flow field makes ticks miss 60 Hz; keep the horde's floor smaller or split it from the rest of the level");
		}
		horde = std::make_unique<horde::HordeWorld>(settings);
		const horde::Box level{{bounds.min.x - 1, bounds.min.z - 1}, {bounds.max.x + 1, bounds.max.z + 1}};
		if (navigation) {
			horde->begin_level(area ? bounds : level);
			std::vector<horde::Vec2> outline;
			physics.ground_outlines(horde_wall_low, horde_wall_high, [&](std::span<const physics::GroundPoint> points) {
				outline.clear();
				for (const auto p : points) outline.push_back({p.x, p.z});
				horde->add_wall(outline);
			});
			// A mesh is a shell, so what lies inside a closed one is open ground nobody gets out of: it is blocked, but where
			// the player, a target or a spawner starts on the ground.
			std::vector<horde::Vec2> places;
			std::vector<horde::Box> areas;
			const auto keep = [&](EntityId id) {
				const auto w = scene.world_transform(id);
				if (w && w->matrix[13] < double(horde_wall_high)) places.push_back(at(id));
			};
			if (player) keep(player);
			for (const EntityId id : horde_targets) keep(id);
			for (const EntityRecord* record : spawners) {
				const BehaviorComponent& b = *find_behavior(*record, "horde_spawner");
				bool points = false;
				for (const EntityRecord& child : snapshot.entities) {
					if (child.parent != record->id) continue;
					points = true;
					places.push_back(at(child.id));
				}
				const float area_x = float(std::clamp(value_of(b, "area_x", 0), 0.0, 1e6)), area_z = float(std::clamp(value_of(b, "area_z", 0), 0.0, 1e6));
				const auto c = at(record->id);
				if (points) continue;
				if (area_x > 0 || area_z > 0) areas.push_back({{c.x - area_x, c.z - area_z}, {c.x + area_x, c.z + area_z}});
				else places.push_back(c);
			}
			horde->close_pockets(places, areas);
			horde->end_level();
		} else {
			horde->set_level(level, std::move(walls));
		}
		for (const EntityRecord* record : spawners) {
			const BehaviorComponent& b = *find_behavior(*record, "horde_spawner");
			const auto number = [&](const char* key, double fallback) { return value_of(b, key, fallback); };
			horde::Spawner s;
			s.kind.look = std::uint32_t(horde_spawner_entities.size());
			s.kind.variations = std::uint8_t(std::clamp(number("variations", 1), 1.0, 16.0));
			s.kind.health = float(std::max(number("health", 60), 1.0));
			s.kind.speed_min = float(std::max(number("speed_min", 1.1), 0.0));
			s.kind.speed_max = float(std::max(number("speed_max", 1.6), double(s.kind.speed_min)));
			s.kind.runner_chance = float(std::clamp(number("runner_chance", 0.15), 0.0, 1.0));
			s.kind.runner_speed = float(std::max(number("runner_speed", 3.6), 0.0));
			s.kind.attack_range = float(std::max(number("attack_range", 0.9), 0.1));
			s.kind.attack_damage = float(std::max(number("attack_damage", 8), 0.0));
			s.kind.attack_interval = float(std::max(number("attack_interval", 1.2), 0.1));
			s.scatter = float(std::max(number("scatter", 1.5), 0.0));
			s.rate = float(std::max(number("rate", 2), 0.0));
			s.max_alive = std::uint32_t(std::clamp(number("max_alive", 60), 0.0, double(settings.max_agents)));
			if (number("max_alive", 60) > double(settings.max_agents))
				issues.push_back("Horde spawner '" + record->name + "': max_alive " + std::to_string(std::llround(std::min(number("max_alive", 60), 1e15))) +
					" is more than a horde holds; it keeps at most " + std::to_string(settings.max_agents) + " agents");
			s.total = std::uint32_t(std::clamp(number("total", 0), 0.0, 1e9));
			s.active = number("active", 1) != 0;
			// Where agents appear: the spawner's children, or its own place, or an area round it.
			for (const EntityRecord& child : snapshot.entities) {
				if (child.parent == record->id) s.points.push_back(at(child.id));
			}
			const double area_x = number("area_x", 0), area_z = number("area_z", 0);
			if (s.points.empty() && (area_x > 0 || area_z > 0)) {
				const auto c = at(record->id);
				s.area = {{c.x - float(area_x), c.z - float(area_z)}, {c.x + float(area_x), c.z + float(area_z)}};
			} else if (s.points.empty()) {
				s.points.push_back(at(record->id));
			}
			horde->add_spawner(std::move(s));
			horde_spawner_entities.push_back(record->id);
			horde_points.push_back(int(number("points", 10)));
		}
	}

	// The horde's tick: it chases the player and the horde targets, and what it does becomes damage and score.
	void update_horde()
	{
		horde_events.clear();
		if (!horde) {
			return;
		}
		std::vector<horde::Target> targets;
		const auto add = [&](EntityId id, float radius) {
			if (!alive(id) || native(id).has<Fallen>()) return;
			if (const auto w = scene.world_transform(id)) targets.push_back({std::uint32_t(id), {float(w->matrix[12]), float(w->matrix[14])}, radius, true});
		};
		if (player) add(player, 0.45f);
		for (const EntityId id : horde_targets) {
			const auto record = scene.inspect(id);
			const auto* b = record ? find_behavior(*record, "horde_target") : nullptr;
			add(id, b ? float(value_of(*b, "radius", 0.45)) : 0.45f);
		}
		horde->set_targets(std::move(targets));
		// Spawning waits for the round to start; the horde still moves in Ready so a scene can be looked at.
		for (std::uint32_t i = 0; i < horde->spawner_count(); ++i) {
			const auto record = scene.inspect(horde_spawner_entities[i]);
			const auto* b = record ? find_behavior(*record, "horde_spawner") : nullptr;
			const auto set = horde_spawning.find(horde_spawner_entities[i]);
			const bool on = set != horde_spawning.end() ? set->second : (!b || value_of(*b, "active", 1) != 0);
			horde->spawner(i).active = state().phase == GamePhase::Playing && on;
		}
		horde->step(float(dt));
		for (const auto& e : horde->take_events()) {
			if (e.kind == horde::EventKind::Attacked) {
				++counters.horde_attacks;
				const EntityId target = EntityId(e.target);
				queued.push_back({target, double(e.amount), DamageCause::Horde, {0, 0, 0}, {e.position.x, 1.0f, e.position.z}});
			}
			horde_events.push_back(e);
			// Its effect: dust where one rises, a spray away from the player where one is hit, a burst where one falls.
			const PVec3 at{e.position.x, 0.05f, e.position.z};
			if (e.kind == horde::EventKind::Spawned && horde_spawn_template) {
				effects.push_back({horde_spawn_template, at, {0, 1, 0}, 1.0});
			} else if (e.kind == horde::EventKind::Hit && horde_hit_template) {
				PVec3 away{0, 0.4f, 0};
				if (const auto w = player ? scene.world_transform(player) : std::nullopt) {
					const float dx = e.position.x - float(w->matrix[12]), dz = e.position.z - float(w->matrix[14]);
					const float length = std::hypot(dx, dz);
					if (length > 1e-3f) away = {dx / length, 0.4f, dz / length};
				}
				effects.push_back({horde_hit_template, {at.x, float(horde_hit_height), at.z}, away, std::clamp(double(e.amount) / 25.0, 0.5, 2.0)});
			} else if (e.kind == horde::EventKind::Died && horde_death_template) {
				effects.push_back({horde_death_template, {at.x, float(horde_death_height), at.z}, {0, 1, 0}, 1.0});
			}
		}
	}

	void fire(WeaponComponent& weapon)
	{
		const auto ray = aim();
		if (!ray) {
			return;
		}
		--weapon.ammo;
		weapon.cooldown = weapon.fire_interval;
		if (auto* view = weapon_view && alive(weapon_view) ? native(weapon_view).try_get_mut<WeaponView>() : nullptr) {
			view->kick = view->recoil;
		}
		ShotResult shot;
		const auto& [origin, direction] = *ray;
		physics::RaycastFilter filter;
		filter.ignore = player;
		const auto hit = physics.raycast(origin, direction, float(weapon.range), filter);
		bool took = false; // By a horde agent.
		// A horde agent nearer than what the ray hit takes the shot: agents are cylinders a person tall.
		if (horde) {
			const float flat = std::sqrt(direction.x * direction.x + direction.z * direction.z);
			if (flat > 1e-3f) {
				const horde::Vec2 from{origin.x, origin.z}, along{direction.x / flat, direction.z / flat};
				const float reach = (hit ? hit->distance : float(weapon.range)) * flat;
				if (const auto agent = horde->raycast(from, along, reach)) {
					const float t = agent->second / flat; // Along the 3D ray.
					const float y = origin.y + direction.y * t;
					if (y > -0.1f && y < 2.0f) {
						const PVec3 point{origin.x + direction.x * t, y, origin.z + direction.z * t};
						shot.point = point;
						shot.normal = {-direction.x, -direction.y, -direction.z};
						shot.horde_agent = agent->first;
						shot.horde_kill = horde->damage(agent->first, float(weapon.damage), {along.x * 0.25f, along.z * 0.25f});
						++counters.horde_hits;
						hit_marker = 1;
						if (shot.horde_kill) {
							score_horde_kill(agent->first); // A dying agent is still in the arrays: its look is its spawner's.
						}
						// The horde's own hit effect, if the scene names one, replaces the impact (update_horde fires it).
						if (!horde_hit_template) spawn_effect(point, shot.normal);
						took = true;
					}
				}
			}
		}
		if (hit && !took) {
			shot.entity = hit->entity;
			shot.point = hit->point;
			shot.normal = hit->normal;
			const PVec3 impulse{direction.x * float(weapon.impulse), direction.y * float(weapon.impulse), direction.z * float(weapon.impulse)};
			shot.pushed = physics.apply_impulse(hit->entity, impulse, hit->point);
			if (hit->entity && scene.native(hit->entity) && native(hit->entity).has<HealthComponent>()) {
				shot.damaged = true;
				damage.push_back({hit->entity, weapon.damage, DamageCause::Weapon, impulse, hit->point});
			}
			spawn_effect(hit->point, hit->normal);
		}
		shots.push_back(shot);
		// The flash at the barrel, along the aim, as the gun is this tick.
		if (muzzle_template && alive(muzzle_template)) {
			if (const auto w = scene.world_transform(muzzle_template)) {
				effects.push_back({muzzle_template, {float(w->matrix[12]), float(w->matrix[13]), float(w->matrix[14])}, direction, 1.0});
				++counters.muzzle_flashes;
			}
		}
	}

	void cue(EntityId id, AnimationCue wanted)
	{
		animations.push_back({id, wanted});
	}

	void update_enemies()
	{
		std::vector<std::pair<EntityId, EnemyComponent*>> enemies;
		world.each([&](flecs::entity e, const StableId& id, EnemyComponent& enemy) {
			if (!e.has<Fallen>()) {
				enemies.emplace_back(id.value, &enemy);
			}
		});
		std::sort(enemies.begin(), enemies.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& [id, enemy] : enemies) {
			if (!alive(id)) {
				continue;
			}
			auto record = scene.inspect(id);
			Vec3 p = record->transform.position;
			AnimationCue wanted = enemy->playing;
			if (enemy->flinching > 0) {
				// Staggered: it stands where it was hit.
				enemy->flinching = std::max(enemy->flinching - dt, 0.0);
			} else if (enemy->waiting > 0) {
				enemy->waiting = std::max(enemy->waiting - dt, 0.0);
				wanted = enemy->waiting > 0 ? AnimationCue::Idle : AnimationCue::Walk;
			} else {
				const Vec3& goal = enemy->to_b ? enemy->b : enemy->a;
				const double dx = goal.x - p.x, dz = goal.z - p.z, far = std::hypot(dx, dz);
				if (far < 0.02) {
					// An end of the patrol: stand a while, then go back.
					enemy->to_b = !enemy->to_b;
					enemy->waiting = enemy->pause;
					wanted = enemy->pause > 0 ? AnimationCue::Idle : AnimationCue::Walk;
				} else {
					const double turn = std::remainder(std::atan2(dx, dz) - enemy->yaw, 2 * std::numbers::pi);
					const double step = enemy->turn_rate * dt;
					enemy->yaw = std::remainder(enemy->yaw + std::clamp(turn, -step, step), 2 * std::numbers::pi);
					// It walks once it roughly faces the way, and stays on its line.
					if (std::abs(turn) < 0.8) {
						const double go = std::min(enemy->walk_speed * dt, far);
						p.x += dx / far * go;
						p.z += dz / far * go;
					}
					wanted = AnimationCue::Walk;
				}
			}
			if (wanted != enemy->playing) {
				enemy->playing = wanted;
				cue(id, wanted);
			}
			// Standing or staggered, nothing changes: no command, so the scene is not copied for it.
			const Quaternion facing{0, std::sin(enemy->yaw / 2), 0, std::cos(enemy->yaw / 2)};
			if (p != record->transform.position || facing != record->transform.rotation) {
				record->transform.position = p;
				record->transform.rotation = facing;
				batch.push_back(commands::SetTransform{id, record->transform});
			}
		}
	}

	// Pieces of debris like the shard template, through the entity's box and along the shot, and the template's particles.
	void break_apart(EntityId id, const BreakableComponent& breakable, const DamageEvent& cause)
	{
		const auto w = scene.world_transform(id);
		const auto look = shard_template ? scene.inspect(shard_template) : std::nullopt;
		const auto look_world = shard_template ? scene.world_transform(shard_template) : std::nullopt;
		if (!w || !look || !look->components.mesh || !look_world) {
			return;
		}
		const auto& m = w->matrix;
		const auto column = [](const std::array<double, 16>& matrix, int c) { return Vec3{matrix[std::size_t(c * 4)], matrix[std::size_t(c * 4 + 1)], matrix[std::size_t(c * 4 + 2)]}; };
		const Vec3 x = column(m, 0), y = column(m, 1), z = column(m, 2);
		const auto length = [](const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
		const Vec3 piece{length(column(look_world->matrix, 0)), length(column(look_world->matrix, 1)), length(column(look_world->matrix, 2))};
		const double push = length(Vec3{double(cause.impulse.x), double(cause.impulse.y), double(cause.impulse.z)});
		const Vec3 along = push > 0 ? Vec3{double(cause.impulse.x) / push, double(cause.impulse.y) / push, double(cause.impulse.z) / push} : Vec3{};
		for (int i = 0; i < breakable.shards; ++i) {
			const double u = random(-0.5, 0.5), v = random(-0.5, 0.5), s = random(-0.5, 0.5);
			physics::Debris debris;
			debris.look = shard_template;
			debris.pose.position = {float(m[12] + x.x * u + y.x * v + z.x * s), float(m[13] + x.y * u + y.y * v + z.y * s),
				float(m[14] + x.z * u + y.z * v + z.z * s)};
			const double angle = random(0, 2 * std::numbers::pi), ax = random(-1, 1), ay = random(-1, 1), az = random(-1, 1);
			const double axis = std::max(std::sqrt(ax * ax + ay * ay + az * az), 1e-6), half = std::sin(angle / 2) / axis;
			debris.pose.rotation = {float(ax * half), float(ay * half), float(az * half), float(std::cos(angle / 2))};
			const double speed = breakable.speed * random(0.6, 1.4);
			debris.linear_velocity = {float(along.x * speed + random(-0.8, 0.8)), float(along.y * speed + random(0, 1.2)),
				float(along.z * speed + random(-0.8, 0.8))};
			debris.angular_velocity = {float(random(-8, 8)), float(random(-8, 8)), float(random(-8, 8))};
			debris.collider.shape = physics::BoxShape{{float(piece.x / 2), float(piece.y / 2), float(piece.z / 2)}, {}};
			debris.collider.density = float(shard_density);
			debris.collider.friction = 0.5f;
			debris.collider.restitution = 0.2f;
			debris.lifetime = shard_lifetime;
			if (physics.spawn_debris(debris)) {
				++counters.shards;
			}
		}
		if (look->components.emitter) {
			const bool shot = cause.cause == DamageCause::Weapon;
			effects.push_back({shard_template, shot ? cause.point : PVec3{float(m[12]), float(m[13]), float(m[14])},
				push > 0 ? PVec3{float(along.x), float(along.y), float(along.z)} : PVec3{0, 1, 0}, 1.0});
		}
	}

	void update_weapon()
	{
		auto* weapon = native(player).try_get_mut<WeaponComponent>();
		if (!weapon) {
			return;
		}
		weapon->cooldown = std::max(weapon->cooldown - dt, 0.0);
		if (weapon->reloading > 0) {
			weapon->reloading -= dt;
			if (weapon->reloading <= 0) {
				weapon->reloading = 0;
				const int wanted = weapon->magazine_size - weapon->ammo;
				const int taken = weapon->reserve < 0 ? wanted : std::min(wanted, weapon->reserve);
				weapon->ammo += taken;
				if (weapon->reserve >= 0) {
					weapon->reserve -= taken;
				}
			}
			return;
		}
		if (state().phase != GamePhase::Playing) {
			return;
		}
		if (holds.contains(player)) {
			return; // Something else has the hands of a held or guided player (Milestone 14, slice 1c): no shot, no reload.
		}
		const bool can_reload = weapon->ammo < weapon->magazine_size && weapon->reserve != 0;
		if (input.was_pressed(Action::Reload) && can_reload) {
			weapon->reloading = weapon->reload_time;
			return;
		}
		if (!input.is_held(Action::Fire) || weapon->cooldown > 0) {
			return;
		}
		if (weapon->ammo > 0) {
			fire(*weapon);
		} else if (can_reload && input.was_pressed(Action::Fire)) {
			weapon->reloading = weapon->reload_time; // Pulling the trigger on empty starts a reload.
		}
	}

	void update_movers()
	{
		std::vector<std::pair<EntityId, MoverComponent*>> movers;
		world.each([&](flecs::entity, const StableId& id, MoverComponent& mover) { movers.emplace_back(id.value, &mover); });
		std::sort(movers.begin(), movers.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		for (const auto& [id, mover] : movers) {
			if (!alive(id)) {
				continue;
			}
			const double length = std::hypot(mover->b.x - mover->a.x, mover->b.y - mover->a.y, mover->b.z - mover->a.z);
			if (length <= 0) {
				continue;
			}
			mover->travelled = std::fmod(mover->travelled + mover->speed * dt, 2 * length);
			const double along = (mover->travelled <= length ? mover->travelled : 2 * length - mover->travelled) / length;
			auto record = scene.inspect(id);
			record->transform.position = {mover->a.x + (mover->b.x - mover->a.x) * along, mover->a.y + (mover->b.y - mover->a.y) * along,
				mover->a.z + (mover->b.z - mover->a.z) * along};
			batch.push_back(commands::SetTransform{id, record->transform});
		}
	}

	void update_effects()
	{
		std::vector<std::pair<EntityId, double*>> items;
		world.each([&](flecs::entity, const StableId& id, Effect& effect) { items.emplace_back(id.value, &effect.remaining); });
		for (const auto& [id, remaining] : items) {
			*remaining -= dt;
			if (*remaining <= 0) {
				remove(id);
			}
		}
		std::vector<std::pair<EntityId, Flash*>> flashes;
		world.each([&](flecs::entity, const StableId& id, Flash& flash) { flashes.emplace_back(id.value, &flash); });
		for (const auto& [id, flash] : flashes) {
			flash->remaining -= dt;
			if (flash->remaining <= 0 && alive(id)) {
				auto mesh = scene.inspect(id)->components.mesh;
				if (mesh) {
					mesh->color = flash->original;
					batch.push_back(commands::SetMesh{id, mesh});
				}
				native(id).remove<Flash>();
			}
		}
		if (weapon_view && alive(weapon_view)) {
			auto* view = native(weapon_view).try_get_mut<WeaponView>();
			if (view && view->kick > 0) {
				view->kick = std::max(view->kick - view->kick * view->recovery * dt - 1e-4, 0.0);
				Transform t = view->rest;
				t.position.z += view->kick;
				batch.push_back(commands::SetTransform{weapon_view, t});
			}
		}
	}

	void remove(EntityId id)
	{
		if (alive(id)) {
			if (on_removal) {
				on_removal(id);
			}
			removing.insert(id);
			batch.push_back(commands::DeleteEntity{id});
		}
	}

	void announce(std::string text)
	{
		last_event = std::move(text);
		last_event_age = 0;
	}

	void apply_damage()
	{
		for (const DamageEvent& event : damage) {
			if (!alive(event.target)) {
				continue;
			}
			const auto e = native(event.target);
			auto* health = e.try_get_mut<HealthComponent>();
			if (!health || e.has<Fallen>()) {
				continue;
			}
			health->current -= event.amount;
			hurt.push_back(event);
			if (event.cause == DamageCause::Weapon) {
				hit_marker = 1;
			}
			if (health->current <= 0) {
				destroyed(event.target, event);
				continue;
			}
			// A shot staggers an enemy, which flinches on top of what it was doing.
			if (auto* enemy = e.try_get_mut<EnemyComponent>(); enemy && event.cause == DamageCause::Weapon) {
				enemy->flinching = enemy->flinch_time;
				cue(event.target, AnimationCue::Flinch);
				++counters.flinches;
			}
			// A short red tint on the runtime copy.
			auto mesh = scene.inspect(event.target)->components.mesh;
			if (mesh && !e.has<Flash>()) {
				e.set<Flash>({mesh->color, 0.1});
				mesh->color = {1, 0.15, 0.1};
				batch.push_back(commands::SetMesh{event.target, mesh});
			}
		}
	}

	void destroyed(EntityId id, const DamageEvent& cause)
	{
		const auto e = native(id);
		auto& rules = state();
		const auto record = scene.inspect(id);
		deaths.push_back(id);
		if (const auto* target = e.try_get<TargetComponent>()) {
			rules.score += target->points;
			--rules.targets_remaining;
			announce("+" + std::to_string(target->points) + "  " + (record ? record->name : std::string("Target")) + " destroyed");
		}
		// A model whose Ragdoll falls on death stays, and falls from its pose with the killing shot's push.
		if (record && record->components.ragdoll && record->components.ragdoll->trigger == RagdollTrigger::OnDeath && record->components.mesh &&
			!record->components.mesh->mesh_asset.empty()) {
			e.add<Fallen>();
			e.remove<HealthComponent>();
			ragdolls.push_back({id, cause.cause == DamageCause::Weapon, cause.impulse, cause.point});
			++counters.ragdolls;
			return;
		}
		if (const auto* breakable = e.try_get<BreakableComponent>()) {
			break_apart(id, *breakable, cause);
		}
		remove(id);
	}

	void handle_events()
	{
		auto& rules = state();
		for (const physics::CollisionEvent& event : physics.events()) {
			if (event.kind == physics::CollisionEvent::Kind::Hit) {
				for (const EntityId id : {event.a, event.b}) {
					if (!id || !scene.native(id)) {
						continue;
					}
					const auto* impact = native(id).try_get<ImpactDamage>();
					if (impact && double(event.approach_speed) > impact->min_speed) {
						damage.push_back({id, (double(event.approach_speed) - impact->min_speed) * impact->scale, DamageCause::Impact, {}, event.point});
					}
				}
				// Dust where something hit hard: once a cooldown for each moving body, never for the player.
				if (dust_template && double(event.approach_speed) > dust_min_speed) {
					for (const EntityId id : {event.a, event.b}) {
						if (!id || id == player || !scene.native(id) || dust_wait.contains(id)) {
							continue;
						}
						const auto moving = physics.body_state(id);
						if (!moving || moving->type != physics::BodyType::Dynamic) {
							continue;
						}
						dust_wait[id] = dust_cooldown;
						effects.push_back({dust_template, event.point, event.normal, std::clamp(double(event.approach_speed) / std::max(dust_min_speed, 0.1), 1.0, 3.0)});
						++counters.dust;
						break;
					}
				}
			} else if (event.kind == physics::CollisionEvent::Kind::SensorBegin && event.a && event.b && scene.native(event.a) && scene.native(event.b)) {
				const auto sensor = native(event.a);
				if (auto* zone = sensor.try_get_mut<BonusZone>()) {
					const auto visitor = physics.body_state(event.b);
					const bool fresh = std::find(zone->scored.begin(), zone->scored.end(), event.b) == zone->scored.end();
					if (visitor && visitor->type == physics::BodyType::Dynamic && event.b != player && fresh) {
						zone->scored.push_back(event.b);
						rules.score += zone->points;
						announce("+" + std::to_string(zone->points) + "  Bonus");
					}
				}
				if (const auto* pickup = sensor.try_get<Pickup>(); pickup && event.b == player && alive(event.a)) {
					if (auto* weapon = native(player).try_get_mut<WeaponComponent>(); weapon && weapon->reserve >= 0) {
						weapon->reserve += pickup->ammo;
					}
					rules.time_limit += pickup->time;
					announce(pickup->time > 0 ? "+" + std::to_string(static_cast<int>(pickup->time)) + " seconds" : "Ammo collected");
					remove(event.a);
				}
			}
		}
	}

};

Game::Game(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Game::~Game() = default;

std::unique_ptr<Game> Game::create(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics, std::chrono::nanoseconds fixed_step)
{
	const SceneSnapshot snapshot = scene.snapshot();
	const auto has = [&](const char* type) {
		return std::any_of(snapshot.entities.begin(), snapshot.entities.end(), [&](const EntityRecord& e) { return find_behavior(e, type) != nullptr; });
	};
	if (!has("game_mode") && !has("player") && !has("character_mover") && !has("third_person_camera")) {
		return nullptr;
	}
	auto impl = std::make_unique<Impl>(scene, bus, physics, std::chrono::duration<double>(fixed_step).count());
	impl->timed = has("game_mode") || has("player");
	impl->parse(snapshot);
	// Center to the bottom of the capsule, for ground checks.
	if (const auto record = impl->player ? scene.inspect(impl->player) : std::nullopt) {
		for (const ColliderComponent& k : record->components.colliders) {
			if (k.shape == ColliderShape::Capsule) {
				impl->standing_distance = static_cast<float>(k.half_height + k.radius - k.center.y);
			}
		}
	}
	return std::unique_ptr<Game>(new Game(std::move(impl)));
}

void Game::set_input(const InputFrame& input)
{
	// Accumulates presses until a tick consumes them, so a frame with no tick loses nothing.
	for (std::size_t i = 0; i < action_count; ++i) {
		impl_->input.pressed[i] = impl_->input.pressed[i] || input.pressed[i];
	}
	impl_->input.held = input.held;
	// The move axes (Milestone 10): what the move actions are when a stick drives them.
	impl_->input.move_x = input.move_x;
	impl_->input.move_y = input.move_y;
}

void Game::look(double dx, double dy)
{
	auto& g = *impl_;
	if (g.state().phase != GamePhase::Playing || (dx == 0 && dy == 0)) {
		return;
	}
	// A third-person camera that is the view takes the look, at its own sensitivity (Milestone 10).
	if (g.orbit && g.orbit_drives) {
		g.orbit->look(dx, dy);
		return;
	}
	if (!g.player) {
		return;
	}
	const auto* controller = g.native(g.player).try_get<PlayerController>();
	if (!controller) {
		return;
	}
	if (const auto hold = g.holds.find(g.player); hold != g.holds.end() && hold->second.view) {
		g.look_held(*hold->second.view, -dx * controller->look_sensitivity, -dy * controller->look_sensitivity);
	} else {
		const double limit = Impl::look_limit;
		g.yaw = std::remainder(g.yaw - dx * controller->look_sensitivity, 2 * std::numbers::pi);
		g.pitch = std::clamp(g.pitch - dy * controller->look_sensitivity, -limit, limit);
	}
	g.view_dirty = true;
}

void Game::update_view()
{
	auto& g = *impl_;
	if (!g.view_dirty || !g.camera || !g.alive(g.camera)) {
		return;
	}
	g.view_dirty = false;
	g.batch.push_back(commands::SetTransform{g.camera, g.view_transform()});
	g.submit();
}

std::optional<Game::PlayerView> Game::player_view() const
{
	if (!impl_->player || !impl_->alive(impl_->player)) {
		return std::nullopt;
	}
	return PlayerView{impl_->yaw, impl_->pitch};
}

void Game::start()
{
	if (impl_->state().phase == GamePhase::Ready) {
		impl_->state().phase = GamePhase::Playing;
	}
}

void Game::pause()
{
	if (impl_->state().phase == GamePhase::Playing) {
		impl_->state().phase = GamePhase::Paused;
	}
}

void Game::resume()
{
	if (impl_->state().phase == GamePhase::Paused) {
		impl_->state().phase = GamePhase::Playing;
	}
}

void Game::pre_physics()
{
	auto& g = *impl_;
	++g.ticks;
	g.damage.clear();
	g.hurt.clear();
	g.deaths.clear();
	g.shots.clear();
	g.effects.clear();
	g.animations.clear();
	g.ragdolls.clear();
	g.removing.clear();
	g.fall_notice.clear();
	for (auto it = g.dust_wait.begin(); it != g.dust_wait.end();) {
		it->second -= g.dt;
		it = it->second <= 0 ? g.dust_wait.erase(it) : std::next(it);
	}
	auto& rules = g.state();
	if (rules.phase == GamePhase::Playing) {
		rules.elapsed += g.dt;
	}
	g.hit_marker = std::max(g.hit_marker - g.dt * 4, 0.0);
	g.last_event_age += g.dt;
	if (g.player && g.alive(g.player)) {
		g.move_player();
		g.update_weapon();
	}
	g.update_movers();
	g.update_horde();
	g.update_enemies();
	g.update_effects();
	g.submit();
	if (g.orbit && rules.phase == GamePhase::Playing && g.input.was_pressed(Action::Shoulder)) {
		g.orbit->switch_shoulder();
	}
	// Characters move after scripts have had their say (move_characters); they keep this tick's input till then.
	g.character_input = g.input;
	g.input.pressed = {};
}

void Game::hear(std::span<const AnimationNotice> notices)
{
	auto& g = *impl_;
	for (const AnimationNotice& notice : notices) {
		if (!g.alive(notice.entity) || g.native(notice.entity).has<Fallen>() || notice.name.find("footstep") == std::string::npos) {
			continue;
		}
		++g.counters.footsteps;
		if (g.footstep_template && g.alive(g.footstep_template)) {
			g.effects.push_back({g.footstep_template, notice.point, {0, 1, 0}, 1.0});
		}
	}
}

void Game::post_physics()
{
	auto& g = *impl_;
	g.handle_events();
	g.damage.insert(g.damage.end(), g.queued.begin(), g.queued.end());
	g.queued.clear();
	g.apply_damage();
	g.submit();
	g.update_orbit();
	auto& rules = g.state();
	if (rules.phase != GamePhase::Playing) {
		return;
	}
	if (g.horde && g.player && (!g.alive(g.player) || g.native(g.player).has<Fallen>())) {
		rules.phase = GamePhase::Lost;
	} else if (rules.targets_total > 0 && rules.targets_remaining <= 0) {
		rules.phase = GamePhase::Won;
	} else if (g.timed && rules.elapsed >= rules.time_limit) {
		// Against a horde the time limit is how long to hold out; otherwise it is how long there was to win.
		rules.phase = g.horde ? GamePhase::Won : GamePhase::Lost;
	}
}

GamePhase Game::phase() const noexcept
{
	return impl_->state().phase;
}

HudState Game::hud() const
{
	const auto& g = *impl_;
	const auto& rules = g.state();
	HudState hud;
	hud.phase = rules.phase;
	hud.score = rules.score;
	hud.targets_remaining = rules.targets_remaining;
	hud.targets_total = rules.targets_total;
	hud.timed = g.timed;
	if (g.timed) {
		hud.time_limit = rules.time_limit;
		hud.time_remaining = std::max(rules.time_limit - rules.elapsed, 0.0);
	}
	hud.hit_marker = g.hit_marker;
	hud.last_event = g.last_event;
	hud.last_event_age = g.last_event_age;
	hud.fall_notice = g.fall_notice;
	if (g.horde) {
		hud.horde = true;
		hud.horde_alive = int(g.horde->alive());
		hud.horde_kills = int(g.counters.horde_kills);
	}
	if (g.player && g.scene.native(g.player)) {
		if (const auto* health = g.native(g.player).try_get<HealthComponent>()) {
			hud.health = std::max(health->current, 0.0);
			hud.health_max = health->max;
		}
		if (const auto* weapon = g.native(g.player).try_get<WeaponComponent>()) {
			hud.ammo = weapon->ammo;
			hud.magazine = weapon->magazine_size;
			hud.reserve = weapon->reserve;
			hud.reloading = weapon->reloading > 0;
			hud.reload_progress = weapon->reload_time > 0 ? 1 - weapon->reloading / weapon->reload_time : 1;
		}
	}
	return hud;
}

EntityId Game::player() const noexcept { return impl_->player; }
EntityId Game::camera() const noexcept { return impl_->camera; }
bool Game::grounded() const noexcept { return impl_->grounded; }
std::optional<physics::Vec3> Game::player_velocity() const
{
	const auto& g = *impl_;
	if (!g.player || !g.alive(g.player)) return std::nullopt;
	if (g.player_mover) return g.player_mover->state().velocity;
	const auto body = g.physics.body_state(g.player);
	if (!body) return std::nullopt;
	return body->linear_velocity;
}
const CharacterState* Game::player_character() const
{
	const auto& g = *impl_;
	return g.player_mover && g.player && g.alive(g.player) ? &g.player_mover->state() : nullptr;
}
std::uint64_t Game::ticks() const noexcept { return impl_->ticks; }
const std::vector<DamageEvent>& Game::damage_events() const noexcept { return impl_->damage; }
const std::vector<ShotResult>& Game::shots() const noexcept { return impl_->shots; }
const std::vector<EffectEvent>& Game::effect_events() const noexcept { return impl_->effects; }
const std::vector<AnimationRequest>& Game::animation_requests() const noexcept { return impl_->animations; }
const std::vector<RagdollRequest>& Game::ragdoll_requests() const noexcept { return impl_->ragdolls; }
GameCounters Game::counters() const noexcept { return impl_->counters; }

std::vector<EntityId> Game::standing_targets() const
{
	const auto& g = *impl_;
	std::vector<EntityId> ids;
	g.world.each([&](flecs::entity e, const StableId& id, const TargetComponent&) {
		if (!e.has<Fallen>() && g.alive(id.value)) {
			ids.push_back(id.value);
		}
	});
	std::sort(ids.begin(), ids.end());
	return ids;
}
const std::vector<std::string>& Game::setup_issues() const noexcept { return impl_->issues; }
const horde::HordeWorld* Game::horde() const noexcept { return impl_->horde.get(); }
horde::HordeWorld* Game::horde() noexcept { return impl_->horde.get(); }
const std::vector<EntityId>& Game::horde_spawners() const noexcept { return impl_->horde_spawner_entities; }
const std::vector<horde::Event>& Game::horde_events() const noexcept { return impl_->horde_events; }
std::size_t Game::spawn_horde(EntityId spawner, std::size_t count)
{
	auto& g = *impl_;
	const auto index = g.horde ? g.spawner_index(spawner) : std::nullopt;
	if (!index) return 0;
	// At most a horde's worth asked of it, as before; what was asked past a full horde counts as refused, so the run says
	// the horde is full (Milestone 12, fix F5) as it does for spawners.
	const auto refused_before = g.horde->stats().refused_full;
	const std::size_t made = g.horde->spawn_from(*index, std::uint32_t(std::min<std::size_t>(count, g.horde->settings().max_agents)));
	if (made < count && g.horde->size() >= g.horde->settings().max_agents) {
		const auto refused = g.horde->stats().refused_full - refused_before; // The one spawn_from was refused, if any.
		g.horde->note_refused_full(count - made - std::min<std::uint64_t>(refused, count - made));
	}
	return made;
}
bool Game::set_horde_spawning(EntityId spawner, bool on)
{
	auto& g = *impl_;
	if (!g.horde || !g.spawner_index(spawner)) return false;
	g.horde_spawning[spawner] = on;
	return true;
}
std::size_t Game::damage_horde(physics::Vec3 center, double radius, double amount)
{
	auto& g = *impl_;
	if (!g.horde) return 0;
	// Each killed agent is scored as its spawner says.
	std::vector<std::uint32_t> before(g.horde->ids());
	std::vector<horde::State> states(g.horde->states());
	const auto killed = g.horde->damage_within({center.x, center.z}, float(radius), float(amount));
	for (std::size_t i = 0; i < before.size(); ++i) {
		const auto now = g.horde->index_of(before[i]);
		if (states[i] != horde::State::Dying && now && g.horde->states()[*now] == horde::State::Dying) g.score_horde_kill(before[i]);
	}
	return killed;
}

void Game::add_score(int points, std::string_view message)
{
	impl_->state().score += points;
	if (!message.empty()) impl_->announce(std::string(message));
}

void Game::announce(std::string_view message) { impl_->announce(std::string(message)); }

void Game::damage(EntityId target, double amount, physics::Vec3 point)
{
	if (!std::isfinite(amount) || amount <= 0) return;
	impl_->queued.push_back({target, amount, DamageCause::Script, {}, point});
}

std::optional<double> Game::health(EntityId entity) const
{
	if (!impl_->alive(entity)) return std::nullopt;
	const auto* health = impl_->native(entity).try_get<HealthComponent>();
	if (!health) return std::nullopt;
	return health->current;
}

void Game::add_time(double seconds)
{
	if (std::isfinite(seconds)) impl_->state().time_limit += seconds;
}

void Game::give_ammo(int rounds)
{
	auto& g = *impl_;
	if (!g.player || !g.alive(g.player)) return;
	if (auto* weapon = g.native(g.player).try_get_mut<WeaponComponent>(); weapon && weapon->reserve >= 0) weapon->reserve += rounds;
}

void Game::win()
{
	if (impl_->state().phase == GamePhase::Playing) impl_->state().phase = GamePhase::Won;
}

void Game::lose()
{
	if (impl_->state().phase == GamePhase::Playing) impl_->state().phase = GamePhase::Lost;
}

void Game::move_characters() { impl_->move_characters(); }
bool Game::is_character(EntityId entity) const noexcept { return impl_->characters.contains(entity); }

bool Game::character_move(EntityId entity, double x, double z)
{
	const auto found = impl_->characters.find(entity);
	if (found == impl_->characters.end()) return false;
	found->second.wish = PVec3{std::isfinite(x) ? float(x) : 0.0f, 0, std::isfinite(z) ? float(z) : 0.0f};
	return true;
}

bool Game::character_jump(EntityId entity)
{
	const auto found = impl_->characters.find(entity);
	if (found == impl_->characters.end()) return false;
	found->second.jump = true;
	return true;
}

const ThirdPersonCamera* Game::third_person_camera() const noexcept { return impl_->orbit ? &*impl_->orbit : nullptr; }
ThirdPersonCamera* Game::third_person_camera() noexcept { return impl_->orbit ? &*impl_->orbit : nullptr; }
EntityId Game::third_person_camera_entity() const noexcept { return impl_->orbit_camera; }
EntityId Game::third_person_target() const noexcept { return impl_->orbit_target; }
bool Game::set_third_person_target(EntityId target)
{
	auto& g = *impl_;
	if (!g.orbit || target == 0 || !g.alive(target) || g.on_orbit_camera(target)) return false;
	if (target != g.orbit_target) {
		g.orbit_target = target;
		// Its speed is measured afresh: the step from the old target to the new one is no movement.
		g.orbit_last.reset();
	}
	return true;
}
bool Game::switch_shoulder()
{
	if (!impl_->orbit) return false;
	impl_->orbit->switch_shoulder();
	return true;
}

const CharacterState* Game::character(EntityId entity) const noexcept
{
	const auto found = impl_->characters.find(entity);
	return found == impl_->characters.end() ? nullptr : &found->second.mover.state();
}

EntityId Game::controlled() const
{
	const auto& g = *impl_;
	if (g.player && g.alive(g.player)) return g.player;
	return g.orbit && g.alive(g.orbit_target) ? g.orbit_target : 0;
}

std::optional<CharacterStatus> Game::character_status(EntityId entity) const
{
	const auto& g = *impl_;
	const auto* mover = entity && g.alive(entity) ? g.mover_of(entity) : nullptr;
	const auto record = mover ? g.scene.inspect(entity) : std::nullopt;
	if (!record) return std::nullopt;
	CharacterStatus status;
	PVec3 at{float(record->transform.position.x), float(record->transform.position.y), float(record->transform.position.z)};
	if (const auto hold = g.holds.find(entity); hold != g.holds.end()) {
		status.control = hold->second.control;
		status.arrived = hold->second.arrived;
		status.left = hold->second.left;
		if (status.control == CharacterControl::Held) at = hold->second.position;
	}
	status.blocked = g.blocked.contains(entity);
	status.speed = mover->settings().speed;
	status.place = {{at.x, float(double(at.y) + g.feet_below(entity)), at.z}, g.facing_of(entity)};
	return status;
}

bool Game::character_fits(EntityId entity, const CharacterPlace& place, std::span<const EntityId> beside) const
{
	const auto& g = *impl_;
	return entity && g.alive(entity) && g.mover_of(entity) && std::isfinite(place.facing) &&
		g.physics.character_fits(g.scene, entity, g.origin_at(entity, place.feet), beside);
}

void Game::on_removal(std::function<void(EntityId)> told) { impl_->on_removal = std::move(told); }
std::vector<EntityId> Game::characters() const
{
	const auto& g = *impl_;
	std::vector<EntityId> out;
	for (const auto& [id, character] : g.characters) {
		(void)character;
		if (g.alive(id)) out.push_back(id);
	}
	if (g.player && g.player_mover && g.alive(g.player)) out.insert(std::ranges::lower_bound(out, g.player), g.player);
	return out;
}

Result<void> Game::walk_character_to(EntityId entity, physics::Vec3 feet, double most_seconds)
{
	auto& g = *impl_;
	const auto mover = g.holdable(entity);
	if (!mover) return mover.error();
	if (!finite(feet)) return fail(ErrorCode::InvalidArgument, "A point to walk to is three finite numbers");
	if (!(most_seconds > 0) || !std::isfinite(most_seconds)) return fail(ErrorCode::InvalidArgument, "A walk is given a time above 0");
	if (const auto hold = g.holds.find(entity); hold != g.holds.end() && hold->second.control == CharacterControl::Held)
		return fail(ErrorCode::InvalidState, "The character is held: let it go before it walks");
	const auto at = g.scene.inspect(entity)->transform.position;
	Impl::Hold hold;
	hold.control = CharacterControl::Guided;
	hold.to = g.origin_at(entity, feet);
	hold.most_seconds = most_seconds;
	hold.left = hold.nearest = std::hypot(double(hold.to.x) - at.x, double(hold.to.z) - at.z);
	g.holds.insert_or_assign(entity, std::move(hold));
	g.blocked.erase(entity);
	return {};
}

bool Game::stop_walking(EntityId entity)
{
	auto& g = *impl_;
	const auto hold = g.holds.find(entity);
	if (hold == g.holds.end() || hold->second.control != CharacterControl::Guided) return false;
	g.holds.erase(hold);
	return true;
}

Result<void> Game::hold_character(EntityId entity)
{
	auto& g = *impl_;
	const auto mover = g.holdable(entity);
	if (!mover) return mover.error();
	if (const auto hold = g.holds.find(entity); hold != g.holds.end() && hold->second.control == CharacterControl::Held) return {};
	const auto at = g.scene.inspect(entity)->transform.position;
	Impl::Hold hold;
	hold.control = CharacterControl::Held;
	hold.position = hold.to = {float(at.x), float(at.y), float(at.z)};
	hold.facing = hold.to_facing = g.facing_of(entity);
	hold.arrived = true;
	g.holds.insert_or_assign(entity, std::move(hold));
	g.blocked.erase(entity);
	return {};
}

Result<void> Game::step_character(EntityId entity, const CharacterPlace& to, double speed, std::optional<double> turn)
{
	auto& g = *impl_;
	const auto mover = g.holdable(entity);
	if (!mover) return mover.error();
	const auto hold = g.holds.find(entity);
	if (hold == g.holds.end() || hold->second.control != CharacterControl::Held) return fail(ErrorCode::InvalidState, "The character is not held");
	const double degrees = turn.value_or(entity == g.player ? held_view_turn_degrees : held_turn_degrees);
	if (!finite(to.feet) || !std::isfinite(to.facing) || !(speed >= 0) || !(degrees >= 0))
		return fail(ErrorCode::InvalidArgument, "A place is finite numbers, and a character steps and turns at 0 or more");
	auto& h = hold->second;
	h.to = g.origin_at(entity, to.feet);
	h.to_facing = to.facing;
	h.speed = speed;
	h.turn_rate = Impl::radians(degrees);
	h.left = distance(h.position, h.to);
	h.arrived = h.left == 0 && std::remainder(h.to_facing - h.facing, 2 * std::numbers::pi) == 0;
	return {};
}

Result<void> Game::set_character_view(EntityId entity, const std::optional<CharacterView>& view)
{
	auto& g = *impl_;
	const auto hold = g.holds.find(entity);
	if (hold == g.holds.end() || hold->second.control != CharacterControl::Held) return fail(ErrorCode::InvalidState, "The character is not held");
	if (view && ((view->height && !std::isfinite(*view->height)) || (view->eye && !finite(*view->eye)) || !(view->yaw_limit >= 0) ||
			!(view->pitch_min <= view->pitch_max)))
		return fail(ErrorCode::InvalidArgument, "A view's height, eye and limits are finite numbers, its lowest pitch not above its highest");
	hold->second.view = view;
	return {};
}

Result<void> Game::release_character(EntityId entity)
{
	auto& g = *impl_;
	const auto hold = g.holds.find(entity);
	if (hold == g.holds.end() || hold->second.control != CharacterControl::Held || !g.alive(entity))
		return fail(ErrorCode::InvalidState, "The character is not held");
	const PVec3 at = hold->second.position;
	if (!g.physics.character_fits(g.scene, entity, at)) return fail(ErrorCode::Conflict, "The character has no room to be let go here");
	// The mover starts from the scene, where a script may have put it since the last tick: back to where there is room.
	Transform t = g.scene.inspect(entity)->transform;
	if (PVec3{float(t.position.x), float(t.position.y), float(t.position.z)} != at) {
		t.position = widen(at);
		g.batch.push_back(commands::SetTransform{entity, t});
		g.submit();
	}
	g.mover_of(entity)->let_go(g.physics, entity, at);
	g.holds.erase(hold);
	return {};
}

bool Game::drop_character(EntityId entity)
{
	auto& g = *impl_;
	const auto hold = g.holds.find(entity);
	if (hold == g.holds.end()) return false;
	if (hold->second.control == CharacterControl::Held && g.alive(entity) && g.mover_of(entity)) g.mover_of(entity)->let_go(g.physics, entity, hold->second.position);
	g.holds.erase(hold);
	return true;
}

const std::vector<DamageEvent>& Game::damage_taken() const noexcept { return impl_->hurt; }
const std::vector<EntityId>& Game::deaths() const noexcept { return impl_->deaths; }

} // namespace engine::gameplay
