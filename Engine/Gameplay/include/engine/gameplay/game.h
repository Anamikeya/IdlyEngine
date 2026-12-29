#pragma once

// A game configured by scene data. Entities carry BehaviorComponents; Game::create parses them into typed Flecs
// components on the runtime scene and runs the rules on them, one fixed tick at a time:
//
//   pre_physics()    input, player movement, firing (raycasts, impulses), moving platforms, one command batch
//   ScenePhysics::fixed_update()   the host calls this: sync, step, publish
//   post_physics()   collision and sensor events, damage, score, win and loss
//
// Box3D events are read after the step, so nothing touches the physics world during a callback. Entities are removed
// through the runtime command bus, which takes effect at the next sync. Everything here is driven by ticks and input,
// so a run is reproducible; rendering and the wall clock play no part.
//
// Behaviors, with their keys and defaults:
//   game_mode      time_limit 90
//   player         walk_speed 5, sprint_speed 8.5, jump_speed 5.2, acceleration 60, air_acceleration 12,
//                  look_sensitivity 0.0022, spawn_floor -20 (falling below this returns the player to the start),
//                  step_height 0.35, max_slope 45, snap_distance 0.3, coyote_time 0.1, jump_buffer 0.1, push_force 400,
//                  terminal_speed 50. On a dynamic body (with a capsule, lock_rotation) it moves by its velocity, grounded by
//                  rays, and the keys from step_height on are not used. On a kinematic body (Milestone 11: a root with a
//                  capsule collider and no character_mover behavior) a CharacterMover moves it in pre_physics: walk_speed and sprint_speed as its speeds,
//                  air_acceleration as a share of acceleration, jump_speed as the jump height it reaches (v^2 / 2g), the
//                  other keys as character_mover's. Either way the body keeps its rotation and only the camera turns.
//   weapon         damage 25, fire_interval 0.12, magazine 15, reserve 120 (-1: unlimited), reload_time 1.4,
//                  range 200, impulse 60. On the player entity.
//   weapon_view    recoil 0.04, recoil_recovery 12. On a child of the camera: the visible gun.
//   health         max 50
//   target         points 100. Destroying every target wins the game.
//   mover          ax ay az bx by bz (world positions), speed 2. Moves a kinematic body back and forth.
//   impact_damage  min_speed 3, scale 6. Hit events above min_speed hurt: (speed - min_speed) * scale.
//   bonus_zone     points 50. A sensor awarding points once for each dynamic body that enters.
//   pickup         ammo 0, time 0. A sensor the player collects; it is then removed.
//   impact_effect  lifetime 0.25, scale 0.12. Template entity marking where shots land. With a particle emitter, each
//                  hit fires that emitter's effect along the surface normal (effect_events()). Without one, copies of its
//                  mesh appear there for `lifetime` seconds at `scale`.
//   enemy          walk_speed 1.05, ax az bx bz (the ends of its patrol on the floor; it keeps its own height), pause 1.5
//                  (seconds it stands at each end), turn_rate 4 (radians a second), flinch_time 0.45 (seconds a hit stops
//                  it). On a root entity with a kinematic body, health and usually target. It walks back and forth facing
//                  the way it goes (its model's +Z is forward) and asks the host for its walk, idle and flinch animations
//                  (animation_requests()). Killed, an entity whose Ragdoll falls on death asks for one (ragdoll_requests()),
//                  taking the killing shot's push, and stays where it fell instead of being removed.
//   muzzle_effect  Template with a particle emitter under the gun, at the barrel's tip: each shot fires it there along the aim.
//   footstep_effect Template with a particle emitter: fired where an animated entity's foot is when its clip crosses an event
//                  whose name has "footstep" in it (hear()).
//   dust_effect    min_speed 3, cooldown 0.25. Template with a particle emitter: a hit event above min_speed fires it at the
//                  contact along the normal, stronger the harder the hit, at most once per cooldown for each body.
//   breakable      shards 10, speed 2.5. Destroyed, the entity breaks into that many pieces of debris like the shard
//                  template, spread through its box and thrown along the killing shot, and fires the template's emitter.
//   shard          lifetime 6, density 2500. Template for the pieces breakables break into: its mesh at its scale, as a box.
//   character_mover speed 4.5, sprint_speed 7, acceleration 30, air_control 0.3, jump_height 1.2, gravity_scale 1,
//                  terminal_speed 50, step_height 0.35, max_slope 45 (degrees), snap_distance 0.3, coyote_time 0.1,
//                  jump_buffer 0.1, turn_rate 12, push_force 400, input 1 (Milestone 10). On a root entity with a kinematic
//                  body and a capsule collider: walked by Box3D's mover queries (character_mover.h), by the move actions
//                  relative to the primary camera's facing when input is 1, or by scripts (character_move()).
//   third_person_camera distance 4, height 1.6, shoulder 0.5, pitch_min -60, pitch_max 70 (degrees), radius 0.2,
//                  follow_rate 10, return_rate 4, recenter_delay 1.5, recenter_rate 1.5, sensitivity 0.0025, target 0
//                  (Milestone 10). On a root camera: orbits `target` (an entity ID; 0: the first character) with the look
//                  input, over a shoulder the Shoulder action swaps, its spring arm kept out of walls
//                  (third_person_camera.h). Characters then move relative to its yaw, the way a held move key goes kept
//                  while the keys and the mouse stay the same (so its drift behind them never turns them round). It takes
//                  the look and steers only as the primary camera (or with none); otherwise it just follows, and setup
//                  says so. With nothing to follow it stays put.
//
// Physics collision layers used by convention: a ray from the player's weapon skips the player's own body.

#include "engine/gameplay/character_mover.h"
#include "engine/gameplay/input.h"
#include "engine/gameplay/third_person_camera.h"

#include <engine/commands/CommandBus.hpp>
#include <engine/horde/horde.h>
#include <engine/physics/scene_physics.h>
#include <engine/scene/Scene.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::gameplay {

// A horde's level: the static box colliders that come within this many metres of where the horde lives (its
// spawners' places, points and areas, its targets and the player), and every collider joined to those through others
// that touch or overlap; colliders apart from all of them are not part of it. A level over horde_slow_level_cells
// flow-field cells (0.5 m each; 700 m square and the metre round it) is a setup issue: its ticks miss 60 Hz. One over
// horde_max_level_cells (1,024 m square) is also cut down to that size round the horde.
// With a horde_navigation behavior (Milestone 12, slice 6) every solid collider that no force moves counts, by its own
// outline (ScenePhysics::ground_outlines), and only the last limit holds, for cells of its size.
inline constexpr float horde_level_reach = 64.0f;
inline constexpr double horde_slow_level_cells = 1404.0 * 1404.0;
inline constexpr double horde_max_level_cells = 2048.0 * 2048.0;

// Every behavior type this module understands, with its keys at their default values, for an editor to offer.
[[nodiscard]] const std::vector<BehaviorComponent>& behavior_templates();

enum class GamePhase : std::uint8_t {
	Ready,   // Waiting for start(). The world simulates so stacks settle; the timer does not run.
	Playing,
	Paused,
	Won,
	Lost,
};

[[nodiscard]] const char* to_string(GamePhase phase) noexcept;

// Everything a HUD needs, as plain data. A standalone runtime can draw this without any of the editor.
struct HudState {
	GamePhase phase = GamePhase::Ready;
	int score = 0;
	int targets_remaining = 0;
	int targets_total = 0;
	// False for a game of characters alone: no time limit, no targets to brief, no crosshair; both times are then 0.
	bool timed = true;
	double time_remaining = 0.0;
	double time_limit = 0.0;
	int ammo = 0;
	int magazine = 0;
	int reserve = 0; // -1: unlimited.
	bool reloading = false;
	double reload_progress = 0.0; // [0, 1]
	double hit_marker = 0.0;      // 1 just after a shot hurt something, fading to 0.
	std::string last_event;       // The latest scoring event, for a short message.
	double last_event_age = 0.0;
	std::string fall_notice;      // Set when the player was returned to the start after falling out of the arena.
	// A horde game (Milestone 9): the HUD counts zombies instead of targets, and the time is how long to hold out.
	bool horde = false;
	int horde_alive = 0, horde_kills = 0;
	double health = -1, health_max = 0; // The player's; -1 when they have none.
};

// ---- Holding a character (Milestone 14): what sits, opens a drawer or is walked to one ----

enum class CharacterControl : std::uint8_t {
	Free,   // It walks by the input or a script, as always.
	Guided, // Walked in a straight line to a point; the input and scripts do not move it.
	Held,   // Out of the physics' hands: it stands where it is told, facing where it is told, through anything.
};

struct CharacterStatus {
	CharacterControl control = CharacterControl::Free;
	bool arrived = false; // Guided: within guide_reach of the point. Held: at the place, facing as told.
	bool blocked = false; // The last walk ended short of its point and the character is free again.
	double left = 0;      // m to the point or place, as the last tick left it.
	CharacterPlace place; // Where it stands and faces now.
	double speed = 0;     // m/s it walks at, sprinting apart.
};

// A guided character has arrived this close to its point, in m across the ground (and within its step height of it).
inline constexpr double guide_reach = 0.05;
// It is blocked after this long without getting nearer, or this long on its way unless told otherwise, in s. A tick that brings it nearer by
// less than guide_least_speed, in m/s, or than half its own speed if that is slower, is not getting nearer.
inline constexpr double guide_stuck_seconds = 0.5, guide_most_seconds = 4, guide_least_speed = 0.06;
// How fast a held character steps and turns unless told otherwise: m/s, and degrees a second for a character seen from
// outside and for the first-person player, whose view turns with it.
inline constexpr double held_step_speed = 1, held_turn_degrees = 360, held_view_turn_degrees = 180;

// How a held character sees (Milestone 14): seated it looks from lower, and a first-person player only so far round.
struct CharacterView {
	// m above its feet: the first-person eye's height, and what a third-person camera following it looks from.
	std::optional<double> height;
	// The first-person eye's place in the world, in place of `height`. The third-person camera does not use it.
	std::optional<physics::Vec3> eye;
	// The first-person look: this many degrees to either side of where the character faces, and between these pitches.
	double yaw_limit = 180, pitch_min = -90, pitch_max = 90;
};

enum class DamageCause : std::uint8_t { Weapon, Impact, Script, Horde };

struct DamageEvent {
	EntityId target = 0;
	double amount = 0.0;
	DamageCause cause = DamageCause::Weapon;
	physics::Vec3 impulse; // The shot's push, N*s; zero for impacts.
	physics::Vec3 point;   // Where it landed, in the world.
};

// An animation the game wants an entity to play; the host maps it to one of the entity's clips. Animation is visual,
// so the game does not wait for it.
enum class AnimationCue : std::uint8_t {
	Walk,   // The Animator's own clip.
	Idle,   // A clip with "idle" in its name.
	Flinch, // A clip with "hit" in its name, played once on top of the current one.
};

struct AnimationRequest {
	EntityId entity = 0;
	AnimationCue cue = AnimationCue::Walk;
};

// An entity to turn into a ragdoll from its pose, with a push at a world point when a shot killed it.
struct RagdollRequest {
	EntityId entity = 0;
	bool pushed = false;
	physics::Vec3 impulse;
	physics::Vec3 point;
};

// A clip event the host heard, at the lowest joint of the entity's pose: where a foot lands.
struct AnimationNotice {
	EntityId entity = 0;
	std::string name;
	physics::Vec3 point;
};

// Running totals since the game began, for tests and logs.
struct GameCounters {
	std::uint64_t flinches = 0, ragdolls = 0, footsteps = 0, shards = 0, dust = 0, muzzle_flashes = 0;
	std::uint64_t horde_hits = 0, horde_kills = 0, horde_attacks = 0;
};

// A one-shot particle effect gameplay asks for: the effect of the emitter on `source`, fired at `point` along
// `direction`. Particles are visual, so the host plays them or not; the game does not depend on it.
struct EffectEvent {
	EntityId source = 0;
	physics::Vec3 point;
	physics::Vec3 direction;
	double strength = 1;
};

// One shot's result this tick.
struct ShotResult {
	EntityId entity = 0; // 0: a miss.
	physics::Vec3 point;
	physics::Vec3 normal;
	bool damaged = false; // The entity has health.
	bool pushed = false;  // The entity has a dynamic body, which took the impulse.
	std::uint32_t horde_agent = 0; // A horde agent hit (Milestone 9); `entity` is 0 then.
	bool horde_kill = false;
};

class Game {
public:
	// Parses the scene's behaviors. Empty when it has none of `game_mode`, `player`, `character_mover`: that scene runs no
	// game. A game of characters alone has no time limit.
	// Reports what it could not use in setup_issues().
	static std::unique_ptr<Game> create(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics, std::chrono::nanoseconds fixed_step);
	~Game();
	Game(const Game&) = delete;
	Game& operator=(const Game&) = delete;

	// Input for the next tick. Actions are ignored outside the Playing phase.
	void set_input(const InputFrame& input);
	// Mouse movement in device units, applied at once so the view responds between ticks.
	void look(double dx, double dy);
	// Writes the camera's aim into the scene; the host calls it once per rendered frame, and it is a no-op unless aim changed.
	void update_view();
	// How the player looks now, in radians, with every look() that no frame has written into the scene yet: what a tick has to
	// go by, or its outcome would depend on the frames. Nothing without a first-person player.
	struct PlayerView {
		double yaw = 0, pitch = 0;
	};
	[[nodiscard]] std::optional<PlayerView> player_view() const;

	void start();  // Ready to Playing.
	void pause();  // Playing to Paused.
	void resume(); // Paused to Playing.

	void pre_physics();
	// Clip events of this tick, after the host advanced its animations; call it before post_physics().
	void hear(std::span<const AnimationNotice> notices);
	void post_physics();

	[[nodiscard]] GamePhase phase() const noexcept;
	[[nodiscard]] HudState hud() const;
	[[nodiscard]] EntityId player() const noexcept;
	[[nodiscard]] EntityId camera() const noexcept;
	// Told of each entity the rules remove, just before it goes with all under it (Interactions::removing).
	void on_removal(std::function<void(EntityId)> told);
	[[nodiscard]] bool grounded() const noexcept;
	// The player's velocity in m/s: a kinematic player's mover's, a dynamic player's body's; none without a player, or
	// once its entity is gone.
	[[nodiscard]] std::optional<physics::Vec3> player_velocity() const;
	// A kinematic player's mover, where the last tick left it (Milestone 11); null for a dynamic player, without a
	// player, or once its entity is gone.
	[[nodiscard]] const CharacterState* player_character() const;
	[[nodiscard]] std::uint64_t ticks() const noexcept;
	// Damage dealt and shots fired in the last tick.
	[[nodiscard]] const std::vector<DamageEvent>& damage_events() const noexcept;
	[[nodiscard]] const std::vector<ShotResult>& shots() const noexcept;
	// Particle effects asked for in the last tick.
	[[nodiscard]] const std::vector<EffectEvent>& effect_events() const noexcept;
	// Animations and ragdolls asked for in the last tick, for the host to carry out.
	[[nodiscard]] const std::vector<AnimationRequest>& animation_requests() const noexcept;
	[[nodiscard]] const std::vector<RagdollRequest>& ragdoll_requests() const noexcept;
	// Targets still standing, ascending. A target that died into a ragdoll is still in the scene, but not here.
	[[nodiscard]] std::vector<EntityId> standing_targets() const;
	[[nodiscard]] GameCounters counters() const noexcept;
	// Behaviors that could not be used, and failed runtime commands.
	[[nodiscard]] const std::vector<std::string>& setup_issues() const noexcept;

	// ---- Hordes (Milestone 9): entities with a horde_spawner behavior ----
	// The horde, or null in a scene without spawners. Agents live here, not in the scene.
	[[nodiscard]] const horde::HordeWorld* horde() const noexcept;
	horde::HordeWorld* horde() noexcept;
	// For each of the horde's spawners, by index, the entity it came from: its model is what its agents look like.
	[[nodiscard]] const std::vector<EntityId>& horde_spawners() const noexcept;
	// The horde's events this tick (spawns, attacks, hits, deaths), for effects and scripts.
	[[nodiscard]] const std::vector<horde::Event>& horde_events() const noexcept;
	// For scripts: agents from a spawner entity now; whether it spawns by itself (it also waits for the round to start);
	// damage over an area, scored like shots. Each returns what it did; nothing without a horde.
	std::size_t spawn_horde(EntityId spawner, std::size_t count);
	bool set_horde_spawning(EntityId spawner, bool on);
	std::size_t damage_horde(physics::Vec3 center, double radius, double amount);

	// ---- Characters (Milestone 10): entities with a character_mover behavior ----
	// Moves every character one tick, by what a script asked or by the input. The host calls it after the scripts'
	// pre_physics and before the physics step, so a script's character_move() acts in the same tick.
	void move_characters();
	[[nodiscard]] bool is_character(EntityId entity) const noexcept;
	// For the next move_characters(), in place of the input: the horizontal velocity wanted in m/s, and a jump press.
	// False for an entity that is no character.
	bool character_move(EntityId entity, double x, double z);
	bool character_jump(EntityId entity);
	// Where the last tick left it; null for an entity that is no character.
	[[nodiscard]] const CharacterState* character(EntityId entity) const noexcept;

	// ---- Holding characters (Milestone 14), both kinds alike: a character_mover, and the player on a kinematic body ----
	// For one owner in the host, called before move_characters(), which moves them. Errors name what is wrong: no such
	// character, or a player on a dynamic body, which cannot be held.

	// The entity the person plays: the player, else what the third-person camera follows, else 0. 0 once it is gone.
	[[nodiscard]] EntityId controlled() const;
	// Nothing for an entity that cannot be held, or is gone.
	[[nodiscard]] std::optional<CharacterStatus> character_status(EntityId entity) const;
	// Whether its whole capsule has room there (ScenePhysics::character_fits), also beside what was moved in this tick: that
	// is in the way where it was and where it goes, so what moves out of the way is asked again a tick later. False for a
	// place that is not finite.
	// `beside`: entities whose bodies are looked past, such as the door it goes through with.
	[[nodiscard]] bool character_fits(EntityId entity, const CharacterPlace& place, std::span<const EntityId> beside = {}) const;
	// Everybody who walks about: the player on a kinematic body and each character_mover, ascending.
	[[nodiscard]] std::vector<EntityId> characters() const;
	// Walks it to a point in a straight line at its own speed, with the mover's steps, slopes and walls. At the point it
	// stands guided until it is held or stopped, so no input slips between. Blocked, it is free again and the status says
	// so. Asked again it starts anew, with its whole time, `most_seconds`: a point further than it walks in that is not reached. A held character has to be let go first.
	Result<void> walk_character_to(EntityId entity, physics::Vec3 feet, double most_seconds = guide_most_seconds);
	// Ends such a walk; false when there is none.
	bool stop_walking(EntityId entity);
	// Takes it: no gravity, no sweep, no walking, no Jump. It stays where it is until it is sent somewhere. Again, no change.
	Result<void> hold_character(EntityId entity);
	// Sends a held character to a place, now and until told otherwise: called each tick it follows a moving one. `speed` in
	// m/s and `turn` in degrees a second; infinity is at once, and no `turn` is the kind's own.
	Result<void> step_character(EntityId entity, const CharacterPlace& to, double speed = held_step_speed, std::optional<double> turn = std::nullopt);
	// How it sees while held; nothing gives it its own view back. Letting it go does too.
	Result<void> set_character_view(EntityId entity, const std::optional<CharacterView>& view);
	// Lets it go where it was held, also when something moved it since the last tick. Where its capsule has no room it stays
	// held, and this is an error (Conflict): it is never let go inside anything.
	Result<void> release_character(EntityId entity);
	// Ends a hold or a walk where it is and asks for no room: for one who has fallen (a ragdoll) or died, whom nothing holds
	// any more. False when there was neither.
	bool drop_character(EntityId entity);

	// ---- The third-person camera (Milestone 10): an entity with a third_person_camera behavior ----
	// Null without one, or when it has nothing to follow; then the camera stays as authored.
	[[nodiscard]] const ThirdPersonCamera* third_person_camera() const noexcept;
	// For scripts (Milestone 11, engine.camera): turned, zoomed and swapped in place. Its next tick places the camera.
	[[nodiscard]] ThirdPersonCamera* third_person_camera() noexcept;
	[[nodiscard]] EntityId third_person_camera_entity() const noexcept;
	[[nodiscard]] EntityId third_person_target() const noexcept;
	// Follows another entity from the next tick, with the behavior's own checks: an entity of the scene that is neither
	// the camera nor under it. The pivot glides there at follow_rate (before the camera's first tick it starts there).
	// False without a third-person camera or for such an entity.
	bool set_third_person_target(EntityId target);
	// Over the other shoulder, as the Shoulder action does; false without a third-person camera.
	bool switch_shoulder();

	// ---- For scripts (Milestone 6) ----
	// Points, and the short message the HUD shows for them when there is one.
	void add_score(int points, std::string_view message);
	void announce(std::string_view message);
	// Hurts an entity with health in the next post_physics(), as a hit would; a death there is reported like any other.
	void damage(EntityId target, double amount, physics::Vec3 point);
	// What an entity with health has left; nothing for one without health, or fallen.
	[[nodiscard]] std::optional<double> health(EntityId entity) const;
	void add_time(double seconds);
	// Rounds for the player's weapon's reserve; nothing when it is unlimited or there is no weapon.
	void give_ammo(int rounds);
	// Ends a game being played.
	void win();
	void lose();
	// Damage that reached an entity's health in the last post_physics(), and the entities it killed there, in order.
	[[nodiscard]] const std::vector<DamageEvent>& damage_taken() const noexcept;
	[[nodiscard]] const std::vector<EntityId>& deaths() const noexcept;

private:
	struct Impl;
	explicit Game(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

} // namespace engine::gameplay
