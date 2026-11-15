#include "dead_signal_sim.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dead_signal {

using engine::net::ByteReader;
using engine::net::ByteWriter;
using engine::net::EntityState;
using engine::net::InputCommand;

float length(Vec2 v)
{
	return std::sqrt(v.x * v.x + v.z * v.z);
}

float distance(Vec2 a, Vec2 b)
{
	return length(a - b);
}

namespace {

constexpr float pi = std::numbers::pi_v<float>;

// The yaw that faces a direction on the ground: 0 faces -z, as a model rotated about +y.
float yaw_of(Vec2 d)
{
	return std::atan2(-d.x, -d.z);
}

Vec2 facing(float yaw)
{
	return {-std::sin(yaw), -std::cos(yaw)};
}

float turn_towards(float from, float to, float max_step)
{
	float d = std::fmod(to - from, 2 * pi);
	if (d > pi) {
		d -= 2 * pi;
	} else if (d < -pi) {
		d += 2 * pi;
	}
	return from + std::clamp(d, -max_step, max_step);
}

// Pushes a circle out of every wall it overlaps, along the shallower axis, and keeps it in the arena.
Vec2 resolve(const Arena &arena, Vec2 p, float r)
{
	for (const auto &w : arena.walls) {
		const float cx = std::clamp(p.x, w.min.x, w.max.x), cz = std::clamp(p.z, w.min.z, w.max.z);
		const float dx = p.x - cx, dz = p.z - cz;
		const float d2 = dx * dx + dz * dz;
		if (d2 >= r * r) {
			continue;
		}
		if (d2 > 1e-8f) {
			const float d = std::sqrt(d2);
			p.x = cx + dx / d * r;
			p.z = cz + dz / d * r;
		} else {
			// The centre is inside the box: out through the nearest side.
			const float left = p.x - w.min.x, right = w.max.x - p.x, near = p.z - w.min.z, far = w.max.z - p.z;
			const float m = std::min({left, right, near, far});
			if (m == left) {
				p.x = w.min.x - r;
			} else if (m == right) {
				p.x = w.max.x + r;
			} else if (m == near) {
				p.z = w.min.z - r;
			} else {
				p.z = w.max.z + r;
			}
		}
	}
	const float h = arena.half_extent - r;
	p.x = std::clamp(p.x, -h, h);
	p.z = std::clamp(p.z, -h, h);
	return p;
}

Vec2 stick(float x, float y)
{
	Vec2 v{x, y};
	const float l = length(v);
	return l > 1 ? v * (1 / l) : v;
}

// Where a ray first enters a circle, or nothing.
std::optional<float> ray_circle(Vec2 from, Vec2 dir, Vec2 centre, float radius)
{
	const Vec2 m = from - centre;
	const float b = m.x * dir.x + m.z * dir.z;
	const float c = m.x * m.x + m.z * m.z - radius * radius;
	if (c > 0 && b > 0) {
		return std::nullopt;
	}
	const float disc = b * b - c;
	if (disc < 0) {
		return std::nullopt;
	}
	return std::max(0.0f, -b - std::sqrt(disc));
}

} // namespace

Vec2 slide(const Arena &arena, Vec2 from, Vec2 step, float radius)
{
	// Each axis on its own, so a wall met at an angle is slid along.
	Vec2 p = resolve(arena, {from.x + step.x, from.z}, radius);
	p = resolve(arena, {p.x, p.z + step.z}, radius);
	return p;
}

float ray_to_wall(const Arena &arena, Vec2 from, Vec2 dir, float range)
{
	float best = range;
	for (const auto &w : arena.walls) {
		// Slab test.
		float t0 = 0, t1 = best;
		bool hit = true;
		for (int axis = 0; axis < 2 && hit; ++axis) {
			const float o = axis ? from.z : from.x, d = axis ? dir.z : dir.x;
			const float lo = axis ? w.min.z : w.min.x, hi = axis ? w.max.z : w.max.x;
			if (std::abs(d) < 1e-8f) {
				hit = o >= lo && o <= hi;
			} else {
				float a = (lo - o) / d, b = (hi - o) / d;
				if (a > b) {
					std::swap(a, b);
				}
				t0 = std::max(t0, a);
				t1 = std::min(t1, b);
				hit = t0 <= t1;
			}
		}
		if (hit && t0 < best) {
			best = t0;
		}
	}
	return best;
}

Vec2 predict_step(const Arena &arena, const Tuning &tuning, Vec2 from, const InputCommand &in)
{
	const Vec2 move = stick(in.move_x, in.move_y);
	return slide(arena, from, move * (tuning.survivor_speed * tick_seconds), tuning.survivor_radius);
}

const char *clip_name(Clip c)
{
	switch (c) {
	case Clip::Idle: return "Pistol_Idle_Loop";
	case Clip::Run: return "Jog_Fwd_Loop";
	case Clip::Shoot: return "Pistol_Shoot";
	case Clip::Down: return "Death01";
	case Clip::Revive: return "Fixing_Kneeling";
	case Clip::ZombieWalk: return "Walk_Loop";
	case Clip::ZombieRun: return "Jog_Fwd_Loop";
	case Clip::ZombieAttack: return "Punch_Jab";
	case Clip::ZombieDeath: return "Death01";
	case Clip::ZombieHit: return "Hit_Chest";
	case Clip::Count: break;
	}
	return "Idle_Loop";
}

bool clip_loops(Clip c)
{
	return c == Clip::Idle || c == Clip::Run || c == Clip::Revive || c == Clip::ZombieWalk || c == Clip::ZombieRun;
}

const char *to_string(Phase p)
{
	switch (p) {
	case Phase::Lobby: return "lobby";
	case Phase::Intermission: return "intermission";
	case Phase::Wave: return "wave";
	case Phase::Over: return "over";
	}
	return "?";
}

// ---- Game state on the wire ----------------------------------------------------------------------------------------

void write_game_state(ByteWriter &w, const GameState &s)
{
	w.write_u8(static_cast<std::uint8_t>(s.phase));
	w.write_u16(s.wave);
	w.write_f32(s.timer);
	w.write_u16(s.zombies_left);
	w.write_u32(s.kills);
	w.write_u32(s.tick);
	w.write_u16(s.best_wave);
	w.write_u8(static_cast<std::uint8_t>(std::min<std::size_t>(s.players.size(), max_players)));
	for (std::size_t i = 0; i < s.players.size() && i < max_players; ++i) {
		const auto &p = s.players[i];
		w.write_u8(p.slot);
		w.write_varuint(p.kills);
		w.write_varuint(p.revives);
		w.write_varuint(p.downs);
		w.write_u8(p.revive_percent);
	}
	const std::size_t shots = std::min<std::size_t>(s.shots.size(), 32);
	w.write_u8(static_cast<std::uint8_t>(shots));
	for (std::size_t i = s.shots.size() - shots; i < s.shots.size(); ++i) {
		const auto &shot = s.shots[i];
		w.write_u32(shot.tick);
		w.write_u8(shot.slot);
		w.write_f32(shot.from.x);
		w.write_f32(shot.from.z);
		w.write_f32(shot.to.x);
		w.write_f32(shot.to.z);
		w.write_bool(shot.hit_zombie);
	}
}

std::optional<GameState> read_game_state(std::span<const std::byte> bytes)
{
	ByteReader r(bytes);
	GameState s;
	const std::uint8_t phase = r.read_u8();
	if (phase > static_cast<std::uint8_t>(Phase::Over)) {
		return std::nullopt;
	}
	s.phase = static_cast<Phase>(phase);
	s.wave = r.read_u16();
	s.timer = r.read_f32();
	s.zombies_left = r.read_u16();
	s.kills = r.read_u32();
	s.tick = r.read_u32();
	s.best_wave = r.read_u16();
	const std::uint8_t players = r.read_u8();
	if (players > max_players) {
		return std::nullopt;
	}
	for (std::uint8_t i = 0; i < players && r.ok(); ++i) {
		PlayerScore p;
		p.slot = r.read_u8();
		p.kills = static_cast<std::uint32_t>(std::min<std::uint64_t>(r.read_varuint(), 0xffffffffu));
		p.revives = static_cast<std::uint32_t>(std::min<std::uint64_t>(r.read_varuint(), 0xffffffffu));
		p.downs = static_cast<std::uint32_t>(std::min<std::uint64_t>(r.read_varuint(), 0xffffffffu));
		p.revive_percent = r.read_u8();
		s.players.push_back(p);
	}
	const std::uint8_t shots = r.read_u8();
	if (shots > 32) {
		return std::nullopt;
	}
	for (std::uint8_t i = 0; i < shots && r.ok(); ++i) {
		Shot shot;
		shot.tick = r.read_u32();
		shot.slot = r.read_u8();
		shot.from.x = r.read_f32();
		shot.from.z = r.read_f32();
		shot.to.x = r.read_f32();
		shot.to.z = r.read_f32();
		shot.hit_zombie = r.read_bool();
		s.shots.push_back(shot);
	}
	if (!r.fully_consumed() || !std::isfinite(s.timer)) {
		return std::nullopt;
	}
	return s;
}

// ---- The simulation ------------------------------------------------------------------------------------------------

Simulation::Simulation(Arena arena, Tuning tuning, std::uint64_t seed)
	: arena_(std::move(arena)), tuning_(tuning), rng_(seed ? seed : 0x9e3779b97f4a7c15ull)
{
	if (arena_.survivor_starts.empty()) {
		arena_.survivor_starts.push_back({0, 0});
	}
	if (arena_.zombie_spawns.empty()) {
		arena_.zombie_spawns.push_back({0, -arena_.half_extent + 1});
	}
}

float Simulation::random01()
{
	rng_ ^= rng_ << 13;
	rng_ ^= rng_ >> 7;
	rng_ ^= rng_ << 17;
	return static_cast<float>((rng_ >> 40) & 0xffffffu) / static_cast<float>(0x1000000);
}

const Survivor *Simulation::survivor(std::uint8_t slot) const
{
	const auto it = std::find_if(survivors_.begin(), survivors_.end(), [&](const Survivor &s) { return s.slot == slot; });
	return it == survivors_.end() ? nullptr : &*it;
}

Survivor *Simulation::survivor_mut(std::uint8_t slot)
{
	return const_cast<Survivor *>(survivor(slot));
}

void Simulation::add_player(std::uint8_t slot)
{
	if (survivor(slot) || slot >= max_players) {
		return;
	}
	Survivor s;
	s.slot = slot;
	// The start point furthest from everyone already here.
	Vec2 best = arena_.survivor_starts[slot % arena_.survivor_starts.size()];
	float best_room = -1;
	for (const Vec2 start : arena_.survivor_starts) {
		float room = 1e9f;
		for (const auto &o : survivors_) {
			room = std::min(room, distance(o.position, start));
		}
		if (room > best_room + 0.01f) {
			best_room = room;
			best = start;
		}
	}
	s.position = resolve(arena_, best, tuning_.survivor_radius);
	survivors_.push_back(s);
	std::sort(survivors_.begin(), survivors_.end(), [](const Survivor &a, const Survivor &b) { return a.slot < b.slot; });
	score();
}

void Simulation::remove_player(std::uint8_t slot)
{
	std::erase_if(survivors_, [&](const Survivor &s) { return s.slot == slot; });
	score();
}

void Simulation::start()
{
	if (state_.phase != Phase::Lobby) {
		return;
	}
	zombies_.clear();
	shots_.clear();
	state_.wave = 0;
	state_.kills = 0;
	state_.best_wave = 0;
	to_spawn_ = 0;
	for (auto &s : survivors_) {
		s.health = 100;
		s.down = false;
		s.revive = 0;
		s.kills = s.revives = s.downs = 0;
	}
	state_.phase = Phase::Intermission;
	state_.timer = tuning_.first_intermission_seconds;
	score();
}

void Simulation::restart()
{
	if (state_.phase != Phase::Over) {
		return;
	}
	zombies_.clear();
	to_spawn_ = 0;
	state_.phase = Phase::Lobby;
	state_.wave = 0;
	state_.timer = 0;
	for (auto &s : survivors_) {
		s.health = 100;
		s.down = false;
		s.revive = 0;
	}
	score();
}

void Simulation::begin_wave()
{
	++state_.wave;
	const float players = static_cast<float>(std::max<std::size_t>(1, survivors_.size()));
	const float count = (5.0f + 3.0f * static_cast<float>(state_.wave - 1)) * (1.0f + 0.35f * (players - 1));
	to_spawn_ = static_cast<std::uint16_t>(std::lround(count));
	spawn_timer_ = 0.5f;
	state_.phase = Phase::Wave;
}

Zombie &Simulation::spawn_zombie(Vec2 at)
{
	Zombie z;
	z.id = next_zombie_++;
	z.position = resolve(arena_, at, tuning_.zombie_radius);
	const float wave = static_cast<float>(std::max<std::uint16_t>(1, state_.wave));
	z.max_health = z.health = 50 + 8 * wave;
	z.speed = std::min(2.6f, 1.3f + 0.06f * wave);
	z.runner = random01() < std::min(0.4f, 0.05f * (wave - 1));
	if (z.runner) {
		z.speed *= 1.8f;
		z.max_health = z.health = z.health * 0.7f;
	}
	z.yaw = random01() * 2 * pi;
	z.attack_cooldown = 0.5f;
	zombies_.push_back(z);
	return zombies_.back();
}

void Simulation::spawn_due()
{
	if (to_spawn_ == 0) {
		return;
	}
	spawn_timer_ -= tick_seconds;
	const auto alive = static_cast<std::size_t>(std::count_if(zombies_.begin(), zombies_.end(), [](const Zombie &z) { return z.dying <= 0; }));
	if (spawn_timer_ > 0 || alive >= max_zombies_alive) {
		return;
	}
	// A spawn point away from every survivor, if there is one; tried in a random order.
	const std::size_t n = arena_.zombie_spawns.size();
	const std::size_t first = static_cast<std::size_t>(random01() * static_cast<float>(n)) % n;
	Vec2 at = arena_.zombie_spawns[first];
	for (std::size_t i = 0; i < n; ++i) {
		const Vec2 candidate = arena_.zombie_spawns[(first + i) % n];
		const bool clear = std::all_of(survivors_.begin(), survivors_.end(), [&](const Survivor &s) { return distance(s.position, candidate) > 7; });
		if (clear) {
			at = candidate;
			break;
		}
	}
	// A little scatter, so a crowd does not stack on one point.
	at.x += (random01() - 0.5f) * 1.5f;
	at.z += (random01() - 0.5f) * 1.5f;
	spawn_zombie(at);
	--to_spawn_;
	const float players = static_cast<float>(std::max<std::size_t>(1, survivors_.size()));
	spawn_timer_ = std::max(0.3f, 1.4f - 0.08f * static_cast<float>(state_.wave)) / (1.0f + 0.3f * (players - 1));
}

void Simulation::move_survivor(Survivor &s, const InputCommand &in)
{
	s.moving = false;
	if (s.down) {
		return;
	}
	const Vec2 move = stick(in.move_x, in.move_y);
	const Vec2 aim = stick(in.aim_x, in.aim_y);
	const float moved = length(move);
	if (moved > 0.05f) {
		s.position = slide(arena_, s.position, move * (tuning_.survivor_speed * tick_seconds), tuning_.survivor_radius);
		s.moving = true;
	}
	const float aimed = length(aim);
	if (aimed > tuning_.aim_dead_zone) {
		s.yaw = yaw_of(aim);
	} else if (moved > 0.05f) {
		s.yaw = turn_towards(s.yaw, yaw_of(move), 12 * tick_seconds);
	}
	s.fire_cooldown = std::max(0.0f, s.fire_cooldown - tick_seconds);
	const bool wants_fire = aimed > tuning_.aim_fire || (in.buttons & button_fire) != 0;
	if (wants_fire && s.fire_cooldown <= 0) {
		fire(s, facing(s.yaw));
		s.fire_cooldown = tuning_.fire_interval;
		s.firing = 0.25f;
	}
}

void Simulation::fire(Survivor &s, Vec2 dir)
{
	const Vec2 from = s.position + dir * 0.5f;
	const float range = ray_to_wall(arena_, from, dir, tuning_.shot_range);
	Zombie *target = nullptr;
	float nearest = range;
	for (auto &z : zombies_) {
		if (z.dying > 0) {
			continue;
		}
		if (const auto t = ray_circle(from, dir, z.position, tuning_.zombie_radius + 0.1f); t && *t < nearest) {
			nearest = *t;
			target = &z;
		}
	}
	Shot shot{state_.tick, s.slot, from, from + dir * nearest, target != nullptr};
	if (target) {
		target->health -= tuning_.shot_damage;
		target->hit = 0.25f;
		if (target->health <= 0) {
			target->health = 0;
			target->dying = 1.6f;
			target->clip_time = 0;
			++s.kills;
			++state_.kills;
		}
	}
	shots_.push_back(shot);
	if (shots_.size() > 64) {
		shots_.erase(shots_.begin()); // Nobody has taken them: a game with no one to send to.
	}
}

void Simulation::update_zombie(Zombie &z)
{
	z.hit = std::max(0.0f, z.hit - tick_seconds);
	z.attack = std::max(0.0f, z.attack - tick_seconds);
	z.attack_cooldown = std::max(0.0f, z.attack_cooldown - tick_seconds);
	if (z.dying > 0) {
		z.dying -= tick_seconds;
		return;
	}
	Survivor *target = nullptr;
	float nearest = 1e9f;
	for (auto &s : survivors_) {
		if (!s.down) {
			if (const float d = distance(s.position, z.position); d < nearest) {
				nearest = d;
				target = &s;
			}
		}
	}
	if (!target || state_.phase == Phase::Over) {
		return; // Nobody standing: it waits.
	}
	const Vec2 to = target->position - z.position;
	z.yaw = turn_towards(z.yaw, yaw_of(to), 6 * tick_seconds);
	if (nearest > tuning_.zombie_reach * 0.9f) {
		if (z.attack <= 0) {
			const float speed = z.speed * (z.hit > 0 ? 0.35f : 1.0f);
			const Vec2 straight = to * (1 / nearest);
			// A wall between it and its target: go round, on the side that looks clearer, until the way is open.
			const bool blocked = ray_to_wall(arena_, z.position, straight, nearest) < nearest - 0.05f;
			if (blocked) {
				if (z.detour <= 0) {
					const Vec2 side{-straight.z, straight.x};
					const auto clear = [&](float s) {
						const Vec2 from = slide(arena_, z.position, side * (3 * s), tuning_.zombie_radius);
						const Vec2 d = target->position - from;
						const float l = std::max(length(d), 0.01f);
						return ray_to_wall(arena_, from, d * (1 / l), l) - l + distance(from, z.position);
					};
					const float left = clear(1), right = clear(-1);
					z.detour_side = left == right ? (random01() < 0.5f ? 1.0f : -1.0f) : (left > right ? 1.0f : -1.0f);
				}
				z.detour = 0.6f;
			} else {
				z.detour = std::max(0.0f, z.detour - tick_seconds);
			}
			Vec2 way = straight;
			if (z.detour > 0) {
				way = straight * 0.25f + Vec2{-straight.z * z.detour_side, straight.x * z.detour_side};
				way = way * (1 / length(way));
			}
			z.position = slide(arena_, z.position, way * (speed * tick_seconds), tuning_.zombie_radius);
		}
	} else if (z.attack_cooldown <= 0) {
		z.attack = 0.6f;
		z.attack_cooldown = tuning_.zombie_attack_interval;
		z.clip_time = 0;
		target->health -= tuning_.zombie_damage;
		target->hurt = 0.3f;
		if (target->health <= 0) {
			target->health = 0;
			target->down = true;
			target->revive = 0;
			target->clip_time = 0;
			++target->downs;
		}
	}
}

void Simulation::update_revives()
{
	for (auto &s : survivors_) {
		s.reviving_someone = false;
	}
	for (auto &down : survivors_) {
		if (!down.down) {
			continue;
		}
		Survivor *helper = nullptr;
		for (auto &s : survivors_) {
			if (!s.down && distance(s.position, down.position) <= tuning_.revive_reach) {
				helper = &s;
				break;
			}
		}
		if (!helper) {
			down.revive = std::max(0.0f, down.revive - tick_seconds * 0.5f);
			continue;
		}
		helper->reviving_someone = !helper->moving;
		down.revive += tick_seconds;
		if (down.revive >= tuning_.revive_seconds) {
			down.down = false;
			down.revive = 0;
			down.health = tuning_.revive_health;
			down.clip_time = 0;
			++helper->revives;
		}
	}
}

void Simulation::separate()
{
	const float zz = 2 * tuning_.zombie_radius, zs = tuning_.zombie_radius + tuning_.survivor_radius;
	for (std::size_t i = 0; i < zombies_.size(); ++i) {
		Zombie &a = zombies_[i];
		if (a.dying > 0) {
			continue;
		}
		for (std::size_t j = i + 1; j < zombies_.size(); ++j) {
			Zombie &b = zombies_[j];
			if (b.dying > 0) {
				continue;
			}
			const Vec2 d = b.position - a.position;
			const float l = length(d);
			if (l < zz && l > 1e-5f) {
				const Vec2 push = d * ((zz - l) * 0.5f / l);
				a.position = a.position - push;
				b.position = b.position + push;
			}
		}
		// Zombies give way to survivors, so a survivor's own movement is all the host and its predicting client differ by.
		for (const auto &s : survivors_) {
			const Vec2 d = a.position - s.position;
			const float l = length(d);
			if (l < zs && l > 1e-5f) {
				a.position = s.position + d * (zs / l);
			}
		}
		a.position = resolve(arena_, a.position, tuning_.zombie_radius);
	}
}

void Simulation::pose(Survivor &s)
{
	Clip next = Clip::Idle;
	if (s.down) {
		next = Clip::Down;
	} else if (s.reviving_someone) {
		next = Clip::Revive;
	} else if (s.moving) {
		next = Clip::Run;
	} else if (s.firing > 0) {
		next = Clip::Shoot;
	}
	if (next != s.clip) {
		s.clip = next;
		s.clip_time = 0;
	} else {
		s.clip_time += tick_seconds;
	}
	s.firing = std::max(0.0f, s.firing - tick_seconds);
	s.hurt = std::max(0.0f, s.hurt - tick_seconds);
}

void Simulation::pose(Zombie &z)
{
	Clip next = z.runner ? Clip::ZombieRun : Clip::ZombieWalk;
	if (z.dying > 0) {
		next = Clip::ZombieDeath;
	} else if (z.attack > 0) {
		next = Clip::ZombieAttack;
	} else if (z.hit > 0) {
		next = Clip::ZombieHit;
	}
	if (next != z.clip) {
		z.clip = next;
		z.clip_time = 0;
	} else {
		// A walk plays as fast as the zombie goes.
		const float rate = next == Clip::ZombieWalk ? z.speed / 1.3f : next == Clip::ZombieRun ? z.speed / 4.0f : 1.0f;
		z.clip_time += tick_seconds * rate;
	}
}

void Simulation::score()
{
	state_.players.clear();
	for (const auto &s : survivors_) {
		state_.players.push_back({s.slot, s.kills, s.revives, s.downs,
			static_cast<std::uint8_t>(std::clamp(s.revive / tuning_.revive_seconds * 100.0f, 0.0f, 100.0f))});
	}
	const auto alive = static_cast<std::size_t>(std::count_if(zombies_.begin(), zombies_.end(), [](const Zombie &z) { return z.dying <= 0; }));
	state_.zombies_left = static_cast<std::uint16_t>(std::min<std::size_t>(0xffff, alive + to_spawn_));
}

void Simulation::tick(std::span<const std::pair<std::uint8_t, InputCommand>> inputs)
{
	++state_.tick;
	for (auto &s : survivors_) {
		InputCommand in{};
		for (const auto &[slot, given] : inputs) {
			if (slot == s.slot) {
				in = given;
			}
		}
		if (state_.phase != Phase::Over) {
			move_survivor(s, in);
		} else {
			s.moving = false;
		}
	}
	if (state_.phase == Phase::Intermission) {
		state_.timer -= tick_seconds;
		if (state_.timer <= 0) {
			state_.timer = 0;
			begin_wave();
		}
	}
	if (state_.phase == Phase::Wave) {
		spawn_due();
	}
	for (auto &z : zombies_) {
		update_zombie(z);
	}
	std::erase_if(zombies_, [](const Zombie &z) { return z.dying < 0; });
	separate();
	if (state_.phase == Phase::Intermission || state_.phase == Phase::Wave) {
		update_revives();
	}
	for (auto &s : survivors_) {
		pose(s);
	}
	for (auto &z : zombies_) {
		pose(z);
	}
	score();

	if (state_.phase == Phase::Wave) {
		if (!survivors_.empty() && std::all_of(survivors_.begin(), survivors_.end(), [](const Survivor &s) { return s.down; })) {
			state_.phase = Phase::Over;
			state_.best_wave = state_.wave;
		} else if (state_.zombies_left == 0) {
			// The wave is cleared: everyone down gets up for the next.
			for (auto &s : survivors_) {
				if (s.down) {
					s.down = false;
					s.health = tuning_.revive_health;
					s.revive = 0;
				}
				s.health = std::min(100.0f, s.health + 25);
			}
			state_.phase = Phase::Intermission;
			state_.timer = tuning_.intermission_seconds;
			score();
		}
	} else if (state_.phase == Phase::Intermission && !survivors_.empty() &&
			   std::all_of(survivors_.begin(), survivors_.end(), [](const Survivor &s) { return s.down; })) {
		state_.phase = Phase::Over;
		state_.best_wave = state_.wave;
	}
}

engine::net::Snapshot Simulation::snapshot() const
{
	engine::net::Snapshot snap;
	snap.tick = state_.tick;
	snap.entities.reserve(survivors_.size() + zombies_.size());
	for (const auto &s : survivors_) {
		std::uint8_t flags = 0;
		flags |= s.down ? flag_down : 0;
		flags |= s.firing > 0 ? flag_firing : 0;
		flags |= s.hurt > 0 ? flag_hurt : 0;
		flags |= s.reviving_someone ? flag_reviving : 0;
		snap.entities.push_back(EntityState{1u + s.slot, static_cast<std::uint8_t>(Kind::Survivor), s.slot, s.position.x, 0, s.position.z, s.yaw,
			static_cast<std::uint8_t>(s.clip), s.clip_time, static_cast<std::uint8_t>(std::clamp(std::lround(s.health), 0L, 100L)), flags});
	}
	for (const auto &z : zombies_) {
		std::uint8_t flags = 0;
		flags |= z.hit > 0 ? flag_hurt : 0;
		flags |= z.dying > 0 ? flag_dying : 0;
		flags |= z.runner ? flag_runner : 0;
		const float health = z.max_health > 0 ? z.health / z.max_health * 100 : 0;
		snap.entities.push_back(EntityState{z.id, static_cast<std::uint8_t>(Kind::Zombie), engine::net::no_player, z.position.x, 0, z.position.z, z.yaw,
			static_cast<std::uint8_t>(z.clip), z.clip_time, static_cast<std::uint8_t>(std::clamp(std::lround(health), 0L, 100L)), flags});
	}
	GameState state = state_;
	state.shots = shots_;
	ByteWriter w(16 * 1024);
	write_game_state(w, state);
	snap.game = std::move(w).take();
	return snap;
}

} // namespace dead_signal
