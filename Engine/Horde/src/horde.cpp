#include <engine/horde/horde.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>

namespace engine::horde {

float length(Vec2 v)
{
	return std::sqrt(v.x * v.x + v.z * v.z);
}

const char *to_string(Clip c)
{
	switch (c) {
	case Clip::Idle: return "idle";
	case Clip::Walk: return "walk";
	case Clip::Run: return "run";
	case Clip::Attack: return "attack";
	case Clip::Hit: return "hit";
	case Clip::Die: return "die";
	case Clip::Count: break;
	}
	return "?";
}

const char *to_string(State s)
{
	switch (s) {
	case State::Chase: return "chase";
	case State::Attack: return "attack";
	case State::Hit: return "hit";
	case State::Dying: return "dying";
	case State::Idle: return "idle";
	case State::Investigate: return "investigate";
	}
	return "?";
}

const char *to_string(Part p)
{
	switch (p) {
	case Part::Body: return "body";
	case Part::Head: return "head";
	case Part::LeftArm: return "left_arm";
	case Part::RightArm: return "right_arm";
	case Part::LeftLeg: return "left_leg";
	case Part::RightLeg: return "right_leg";
	case Part::Count: break;
	}
	return "?";
}

Part part_at(float height, float side)
{
	// Proportions of a standing person: the head is the top seventh, the legs the lower half, the arms hang beside the
	// chest and belly.
	if (height >= 0.86f) return Part::Head;
	if (height < 0.47f) return side < 0 ? Part::LeftLeg : Part::RightLeg;
	if (side <= -0.55f) return Part::LeftArm;
	if (side >= 0.55f) return Part::RightArm;
	return Part::Body;
}

namespace {

constexpr float wall_margin = 0.3f; // Walls are grown by about an agent's radius in the grid, so agents keep off them.
constexpr float pi = 3.14159265f;
constexpr float investigate_seconds = 15; // How long an agent keeps going to a noise or a last sight before it gives up.

float wrap_angle(float a)
{
	while (a > pi) a -= 2 * pi;
	while (a < -pi) a += 2 * pi;
	return a;
}

float yaw_of(Vec2 d)
{
	return std::atan2(-d.x, -d.z);
}

// The unit vector an agent at yaw `y` faces (0 faces -z).
Vec2 facing(float y)
{
	return {-std::sin(y), -std::cos(y)};
}

// Index of an arm or a leg in Limbs::health; -1 for the body and the head.
int limb_index(Part p)
{
	switch (p) {
	case Part::LeftArm: return 0;
	case Part::RightArm: return 1;
	case Part::LeftLeg: return 2;
	case Part::RightLeg: return 3;
	default: return -1;
	}
}

} // namespace

HordeWorld::HordeWorld(Settings settings) : settings_(settings), random_(settings.seed ? settings.seed : 1)
{
	set_level(bounds_, {});
}

float HordeWorld::random01()
{
	// xorshift32: the same numbers for the same seed on every machine.
	random_ ^= random_ << 13;
	random_ ^= random_ >> 17;
	random_ ^= random_ << 5;
	return float(random_ >> 8) / float(1u << 24);
}

void HordeWorld::set_level(Box bounds, std::vector<Box> walls)
{
	bounds_ = bounds;
	walls_ = std::move(walls);
	const float cell = settings_.cell;
	columns_ = std::max(1, int(std::ceil((bounds_.max.x - bounds_.min.x) / cell)));
	rows_ = std::max(1, int(std::ceil((bounds_.max.z - bounds_.min.z) / cell)));
	blocked_.assign(std::size_t(columns_) * std::size_t(rows_), 0);
	for (int r = 0; r < rows_; ++r) {
		for (int c = 0; c < columns_; ++c) {
			const Vec2 centre{bounds_.min.x + (float(c) + 0.5f) * cell, bounds_.min.z + (float(r) + 0.5f) * cell};
			for (const auto &w : walls_) {
				if (centre.x > w.min.x - wall_margin && centre.x < w.max.x + wall_margin && centre.z > w.min.z - wall_margin && centre.z < w.max.z + wall_margin) {
					blocked_[std::size_t(r) * std::size_t(columns_) + std::size_t(c)] = 1;
					break;
				}
			}
		}
	}
	distance_.assign(blocked_.size(), -1);
	hash_cell_ = 1.0f;
	hash_columns_ = std::max(1, int(std::ceil((bounds_.max.x - bounds_.min.x) / hash_cell_)));
	hash_rows_ = std::max(1, int(std::ceil((bounds_.max.z - bounds_.min.z) / hash_cell_)));
	flow_dirty_ = true;
}

std::uint32_t HordeWorld::add_spawner(Spawner s)
{
	spawners_.push_back(std::move(s));
	spawn_credit_.push_back(0);
	spawned_by_.push_back(0);
	alive_by_.push_back(0);
	return std::uint32_t(spawners_.size() - 1);
}

void HordeWorld::set_targets(std::vector<Target> targets)
{
	targets_ = std::move(targets);
	if (flow_dirty_) {
		// The first targets: the field is there before the first step.
		rebuild_flow();
		flow_timer_ = settings_.flow_rebuild;
		flow_dirty_ = false;
	}
}

std::optional<float> HordeWorld::nearest_target(Vec2 at) const
{
	std::optional<float> best;
	for (const auto &t : targets_) {
		if (!t.active) continue;
		const float d = std::max(0.0f, length(t.position - at) - t.radius);
		if (!best || d < *best) best = d;
	}
	return best;
}

bool HordeWorld::blocked(Vec2 at) const
{
	if (at.x < bounds_.min.x || at.z < bounds_.min.z || at.x >= bounds_.max.x || at.z >= bounds_.max.z) {
		return true;
	}
	const int c = int((at.x - bounds_.min.x) / settings_.cell), r = int((at.z - bounds_.min.z) / settings_.cell);
	if (c < 0 || r < 0 || c >= columns_ || r >= rows_) {
		return true;
	}
	return blocked_[std::size_t(r) * std::size_t(columns_) + std::size_t(c)] != 0;
}

std::optional<float> HordeWorld::distance_to_target(Vec2 at) const
{
	if (blocked(at)) {
		return std::nullopt;
	}
	const int c = int((at.x - bounds_.min.x) / settings_.cell), r = int((at.z - bounds_.min.z) / settings_.cell);
	const float d = distance_[std::size_t(r) * std::size_t(columns_) + std::size_t(c)];
	if (d < 0) {
		return std::nullopt;
	}
	return d;
}

void HordeWorld::rebuild_flow()
{
	const auto start = std::chrono::steady_clock::now();
	std::fill(distance_.begin(), distance_.end(), -1.0f);
	using Item = std::pair<float, std::uint32_t>;
	std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
	const float cell = settings_.cell;
	for (const auto &t : targets_) {
		if (!t.active) {
			continue;
		}
		int c = int((t.position.x - bounds_.min.x) / cell), r = int((t.position.z - bounds_.min.z) / cell);
		c = std::clamp(c, 0, columns_ - 1);
		r = std::clamp(r, 0, rows_ - 1);
		const auto index = std::uint32_t(r * columns_ + c);
		distance_[index] = 0;
		open.push({0.0f, index});
	}
	static constexpr int dc[8]{1, -1, 0, 0, 1, 1, -1, -1}, dr[8]{0, 0, 1, -1, 1, -1, 1, -1};
	const float diagonal = cell * 1.41421356f;
	std::uint32_t reached = 0;
	while (!open.empty()) {
		const auto [d, index] = open.top();
		open.pop();
		if (d > distance_[index]) {
			continue;
		}
		++reached;
		const int c = int(index) % columns_, r = int(index) / columns_;
		for (int k = 0; k < 8; ++k) {
			const int nc = c + dc[k], nr = r + dr[k];
			if (nc < 0 || nr < 0 || nc >= columns_ || nr >= rows_) {
				continue;
			}
			const auto next = std::uint32_t(nr * columns_ + nc);
			if (blocked_[next]) {
				continue;
			}
			// No cutting a wall's corner.
			if (k >= 4 && (blocked_[std::size_t(r * columns_ + nc)] || blocked_[std::size_t(nr * columns_ + c)])) {
				continue;
			}
			const float nd = d + (k < 4 ? cell : diagonal);
			if (settings_.flow_range > 0 && nd > settings_.flow_range) {
				continue; // Beyond the field's reach: agents there head straight for their target.
			}
			if (distance_[next] < 0 || nd < distance_[next]) {
				distance_[next] = nd;
				open.push({nd, next});
			}
		}
	}
	++stats_.flow_rebuilds;
	stats_.flow_cells = reached;
	stats_.flow_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

Vec2 HordeWorld::flow_direction(Vec2 at) const
{
	const float cell = settings_.cell;
	const int c = int((at.x - bounds_.min.x) / cell), r = int((at.z - bounds_.min.z) / cell);
	const auto toward_nearest = [&]() -> Vec2 {
		float best = std::numeric_limits<float>::max();
		Vec2 dir{};
		for (const auto &t : targets_) {
			if (!t.active) continue;
			const Vec2 to = t.position - at;
			const float l = length(to);
			if (l < best && l > 1e-4f) {
				best = l;
				dir = to * (1 / l);
			}
		}
		return dir;
	};
	if (c < 0 || r < 0 || c >= columns_ || r >= rows_) {
		return toward_nearest();
	}
	const float here = distance_[std::size_t(r * columns_ + c)];
	if (here <= 0) {
		return toward_nearest(); // In a target's cell, or cut off: straight at it.
	}
	static constexpr int dc[8]{1, -1, 0, 0, 1, 1, -1, -1}, dr[8]{0, 0, 1, -1, 1, -1, 1, -1};
	float best = here;
	Vec2 dir{};
	for (int k = 0; k < 8; ++k) {
		const int nc = c + dc[k], nr = r + dr[k];
		if (nc < 0 || nr < 0 || nc >= columns_ || nr >= rows_) continue;
		const float d = distance_[std::size_t(nr * columns_ + nc)];
		if (d < 0 || d >= best) continue;
		if (k >= 4 && (blocked_[std::size_t(r * columns_ + nc)] || blocked_[std::size_t(nr * columns_ + c)])) continue;
		best = d;
		const Vec2 centre{bounds_.min.x + (float(nc) + 0.5f) * cell, bounds_.min.z + (float(nr) + 0.5f) * cell};
		dir = centre - at;
	}
	const float l = length(dir);
	return l > 1e-5f ? dir * (1 / l) : toward_nearest();
}

Vec2 HordeWorld::resolve_walls(Vec2 from, Vec2 to, float) const
{
	if (!blocked(to)) return to;
	const Vec2 slide_x{to.x, from.z}, slide_z{from.x, to.z};
	if (!blocked(slide_x)) return slide_x;
	if (!blocked(slide_z)) return slide_z;
	return from;
}

bool HordeWorld::clear_line(Vec2 from, Vec2 to) const
{
	// Samples every half cell along the line; walls are at least a cell thick in the grid, so none is stepped over.
	const Vec2 d = to - from;
	const float l = length(d);
	const int samples = int(l / (settings_.cell * 0.5f));
	for (int k = 1; k < samples; ++k) {
		const float t = float(k) / float(samples);
		if (blocked(from + d * t)) return false;
	}
	return true;
}

bool HordeWorld::aware(std::size_t i) const
{
	return mind_[i].sight <= 0 || mind_[i].aware_timer > 0;
}

const Target *HordeWorld::sees(std::size_t i) const
{
	const Mind &m = mind_[i];
	const Vec2 at = position_[i], ahead = facing(yaw_[i]);
	const Target *best = nullptr;
	float best_distance = std::numeric_limits<float>::max();
	for (const auto &t : targets_) {
		if (!t.active) continue;
		const Vec2 to = t.position - at;
		const float l = length(to);
		if (l >= best_distance) continue;
		const bool touching = l <= settings_.touch + t.radius;
		if (!touching) {
			if (l > m.sight) continue;
			if (l > 1e-4f && (to.x * ahead.x + to.z * ahead.z) / l < m.view_cos) continue;
			if (!clear_line(at, t.position)) continue;
		}
		best = &t;
		best_distance = l;
	}
	return best;
}

void HordeWorld::become_aware(std::size_t i, Vec2 last_seen, std::uint32_t target)
{
	Mind &m = mind_[i];
	const bool was = aware(i);
	m.aware_timer = m.forget;
	m.goal = last_seen;
	if (!was) {
		if (state_[i] == State::Idle || state_[i] == State::Investigate) state_[i] = State::Chase;
		events_.push_back({EventKind::Alerted, id_[i], position_[i], target, 0});
	}
}

Vec2 HordeWorld::wander(std::size_t i, float dt)
{
	Mind &m = mind_[i];
	if (m.wander_speed <= 0) return {};
	m.wander_timer -= dt;
	if (m.wander_timer <= 0) {
		// Every few seconds: stand a while, or shuffle off another way.
		m.wander_timer = 2 + random01() * 3;
		if (random01() < 0.4f) {
			m.wander_dir = {};
		} else {
			const float a = random01() * 2 * pi;
			m.wander_dir = {std::cos(a), std::sin(a)};
		}
	}
	// Turned back by a wall ahead.
	if (blocked(position_[i] + m.wander_dir * 0.6f)) m.wander_dir = m.wander_dir * -1.0f;
	return m.wander_dir * m.wander_speed;
}

std::uint32_t HordeWorld::noise(Vec2 at, float radius, bool alert)
{
	std::uint32_t reached = 0;
	for (std::size_t i = 0; i < id_.size(); ++i) {
		if (state_[i] == State::Dying) continue;
		if (length(position_[i] - at) > radius * mind_[i].hearing) continue;
		++reached;
		if (alert) {
			become_aware(i, at, 0);
		} else if (!aware(i)) {
			state_[i] = State::Investigate;
			mind_[i].goal = at;
			mind_[i].wander_timer = investigate_seconds;
		}
	}
	return reached;
}

std::optional<std::uint32_t> HordeWorld::spawn(const AgentKind &kind, Vec2 at, std::uint32_t spawner)
{
	if (id_.size() >= settings_.max_agents) {
		return std::nullopt;
	}
	// Out of a wall: the nearest free spot on rings round it.
	if (blocked(at)) {
		bool found = false;
		for (float ring = settings_.cell; ring < 8 && !found; ring += settings_.cell) {
			for (int k = 0; k < 16 && !found; ++k) {
				const float a = float(k) / 16 * 2 * pi;
				const Vec2 p{at.x + std::cos(a) * ring, at.z + std::sin(a) * ring};
				if (!blocked(p)) {
					at = p;
					found = true;
				}
			}
		}
		if (!found) {
			return std::nullopt;
		}
	}
	const std::uint32_t id = next_id_++;
	const bool runner = random01() < kind.runner_chance;
	id_.push_back(id);
	position_.push_back(at);
	velocity_.push_back({});
	yaw_.push_back(random01() * 2 * pi - pi);
	speed_.push_back(runner ? kind.runner_speed : kind.speed_min + (kind.speed_max - kind.speed_min) * random01());
	speed_now_.push_back(0);
	clip_.push_back(Clip::Idle);
	clip_time_.push_back(random01() * 2); // So a crowd is never in step.
	scale_.push_back(kind.scale_min + (kind.scale_max - kind.scale_min) * random01());
	health_.push_back(kind.health);
	timer_.push_back(0);
	attack_timer_.push_back(kind.attack_interval * random01());
	radius_.push_back(kind.radius);
	range_.push_back(kind.attack_range);
	damage_.push_back(kind.attack_damage);
	interval_.push_back(kind.attack_interval);
	state_.push_back(kind.sight_range > 0 ? State::Idle : State::Chase);
	{
		Mind m;
		m.sight = std::max(0.0f, kind.sight_range);
		m.view_cos = std::cos(std::clamp(kind.sight_angle, 0.0f, 360.0f) * 0.5f * pi / 180);
		m.hearing = std::max(0.0f, kind.hearing);
		m.forget = std::max(0.0f, kind.forget_seconds);
		m.wander_speed = std::max(0.0f, kind.wander_speed);
		// Spread the looks round over the horde, so they do not all come on one step. Only agents that notice draw
		// these numbers, so an always-aware horde gets the same numbers from a seed as before.
		if (m.sight > 0) {
			m.sense_timer = random01() * settings_.sense_interval;
			m.wander_timer = random01() * 2;
		}
		mind_.push_back(m);
		Limbs l;
		l.health.fill(kind.limb_health > 0 ? kind.limb_health : std::numeric_limits<float>::infinity());
		l.head_multiplier = std::max(0.0f, kind.head_multiplier);
		l.share = std::clamp(kind.limb_share, 0.0f, 1.0f);
		l.crawl_speed = std::max(0.0f, kind.crawl_speed);
		limbs_.push_back(l);
		lost_.push_back(0);
	}
	index_by_id_[id] = std::uint32_t(id_.size() - 1);
	look_.push_back(kind.look);
	variation_.push_back(std::uint8_t(kind.variations > 1 ? std::min<std::uint32_t>(std::uint32_t(random01() * float(kind.variations)), kind.variations - 1u) : 0));
	from_spawner_.push_back(spawner);
	if (spawner < spawners_.size()) {
		++spawned_by_[spawner];
		++alive_by_[spawner];
	}
	++stats_.spawned;
	events_.push_back({EventKind::Spawned, id, at, 0, 0});
	return id;
}

Vec2 HordeWorld::spawn_point(const Spawner &sp)
{
	if (!sp.points.empty()) {
		const auto i = std::min<std::size_t>(std::size_t(random01() * float(sp.points.size())), sp.points.size() - 1);
		const float a = random01() * 2 * pi, r = std::sqrt(random01()) * sp.scatter;
		return sp.points[i] + Vec2{std::cos(a) * r, std::sin(a) * r};
	}
	return {sp.area.min.x + (sp.area.max.x - sp.area.min.x) * random01(), sp.area.min.z + (sp.area.max.z - sp.area.min.z) * random01()};
}

std::uint32_t HordeWorld::spawn_from(std::uint32_t spawner, std::uint32_t count)
{
	if (spawner >= spawners_.size()) return 0;
	std::uint32_t made = 0;
	for (; made < count; ++made) {
		if (!spawn(spawners_[spawner].kind, spawn_point(spawners_[spawner]), spawner)) break;
	}
	return made;
}

std::uint32_t HordeWorld::damage_within(Vec2 at, float radius, float amount)
{
	std::vector<std::pair<std::uint32_t, Vec2>> struck;
	for (std::size_t i = 0; i < id_.size(); ++i) {
		if (state_[i] == State::Dying) continue;
		const Vec2 d = position_[i] - at;
		const float l = length(d);
		if (l <= radius) struck.push_back({id_[i], l > 1e-3f ? d * (0.4f / l) : Vec2{}});
	}
	std::uint32_t killed = 0;
	for (const auto &[id, push] : struck) killed += damage(id, amount, push) ? 1u : 0u;
	return killed;
}

void HordeWorld::spawn_from_spawners(float seconds)
{
	for (std::uint32_t s = 0; s < spawners_.size(); ++s) {
		const Spawner &sp = spawners_[s];
		if (!sp.active || (sp.total && spawned_by_[s] >= sp.total)) {
			continue;
		}
		spawn_credit_[s] += sp.rate * seconds;
		while (spawn_credit_[s] >= 1 && alive_by_[s] < sp.max_alive && (!sp.total || spawned_by_[s] < sp.total)) {
			spawn_credit_[s] -= 1;
			if (!spawn(sp.kind, spawn_point(sp), s)) {
				break;
			}
		}
		// Waiting for room does not save up a burst.
		spawn_credit_[s] = std::min(spawn_credit_[s], 1.0f);
	}
}

std::optional<std::size_t> HordeWorld::index_of(std::uint32_t id) const
{
	const auto found = index_by_id_.find(id);
	if (found == index_by_id_.end()) return std::nullopt;
	return std::size_t(found->second);
}

std::size_t HordeWorld::alive() const
{
	return std::size_t(std::count_if(state_.begin(), state_.end(), [](State s) { return s != State::Dying; }));
}

bool HordeWorld::damage(std::uint32_t id, float amount, Vec2 push)
{
	return damage_part(id, Part::Body, amount, push);
}

bool HordeWorld::damage_part(std::uint32_t id, Part part, float amount, Vec2 push)
{
	const auto found = index_of(id);
	if (!found || state_[*found] == State::Dying) {
		return false;
	}
	const std::size_t i = *found;
	position_[i] = resolve_walls(position_[i], position_[i] + push, radius_[i]);
	Limbs &limbs = limbs_[i];
	float taken = amount;
	if (part == Part::Head) {
		taken = amount * limbs.head_multiplier;
	} else if (const int limb = limb_index(part); limb >= 0) {
		const std::uint8_t b = bit(part);
		if (!(lost_[i] & b)) {
			limbs.health[std::size_t(limb)] -= amount;
			if (limbs.health[std::size_t(limb)] <= 0) {
				lost_[i] = std::uint8_t(lost_[i] | b);
				++stats_.dismembered;
				events_.push_back({EventKind::Dismembered, id, position_[i], 0, amount, part});
			}
		}
		taken = amount * limbs.share;
	}
	// Shot, it knows something is there: it turns on the nearest target.
	{
		const Target *nearest_target = nullptr;
		float best = std::numeric_limits<float>::max();
		for (const auto &t : targets_) {
			if (!t.active) continue;
			const float l = length(t.position - position_[i]);
			if (l < best) {
				best = l;
				nearest_target = &t;
			}
		}
		if (nearest_target) become_aware(i, nearest_target->position, nearest_target->id);
	}
	amount = taken;
	health_[i] -= amount;
	if (health_[i] <= 0) {
		state_[i] = State::Dying;
		timer_[i] = settings_.death_seconds;
		clip_[i] = Clip::Die;
		clip_time_[i] = 0;
		++stats_.killed;
		if (from_spawner_[i] < alive_by_.size() && alive_by_[from_spawner_[i]] > 0) {
			--alive_by_[from_spawner_[i]];
		}
		events_.push_back({EventKind::Died, id, position_[i], 0, amount, part});
		return true;
	}
	state_[i] = State::Hit;
	timer_[i] = settings_.hit_seconds;
	clip_[i] = Clip::Hit;
	clip_time_[i] = 0;
	events_.push_back({EventKind::Hit, id, position_[i], 0, amount, part});
	return false;
}

void HordeWorld::kill_all()
{
	for (const auto id : std::vector<std::uint32_t>(id_)) {
		damage(id, std::numeric_limits<float>::max());
	}
}

std::optional<std::pair<std::uint32_t, float>> HordeWorld::raycast(Vec2 from, Vec2 direction, float range) const
{
	std::optional<std::pair<std::uint32_t, float>> best;
	for (std::size_t i = 0; i < id_.size(); ++i) {
		if (state_[i] == State::Dying) continue;
		const Vec2 to = position_[i] - from;
		const float along = to.x * direction.x + to.z * direction.z;
		if (along < 0 || along > range + radius_[i]) continue;
		const float off_sq = (to.x * to.x + to.z * to.z) - along * along;
		const float r = radius_[i] * scale_[i];
		if (off_sq > r * r) continue;
		const float t = std::max(0.0f, along - std::sqrt(r * r - off_sq));
		if (t <= range && (!best || t < best->second)) best = std::pair{id_[i], t};
	}
	return best;
}

std::optional<std::uint32_t> HordeWorld::nearest(Vec2 at, float range) const
{
	std::optional<std::uint32_t> best;
	float best_d = range;
	for (std::size_t i = 0; i < id_.size(); ++i) {
		if (state_[i] == State::Dying) continue;
		const float d = length(position_[i] - at);
		if (d <= best_d) {
			best_d = d;
			best = id_[i];
		}
	}
	return best;
}

void HordeWorld::remove(std::size_t i)
{
	events_.push_back({EventKind::Removed, id_[i], position_[i], 0, 0});
	const std::size_t last = id_.size() - 1;
	index_by_id_.erase(id_[i]);
	if (i != last) index_by_id_[id_[last]] = std::uint32_t(i);
	const auto move = [&](auto &v) {
		v[i] = v[last];
		v.pop_back();
	};
	move(id_); move(position_); move(velocity_); move(yaw_); move(speed_); move(speed_now_); move(clip_); move(clip_time_);
	move(scale_); move(health_); move(timer_); move(attack_timer_); move(radius_); move(range_); move(damage_); move(interval_);
	move(state_); move(look_); move(variation_); move(from_spawner_); move(mind_); move(limbs_); move(lost_);
}

void HordeWorld::step(float dt)
{
	const auto start = std::chrono::steady_clock::now();
	if (dt <= 0) return;
	flow_timer_ -= dt;
	if (flow_dirty_ || flow_timer_ <= 0) {
		rebuild_flow();
		flow_timer_ = settings_.flow_rebuild;
		flow_dirty_ = false;
	}
	spawn_from_spawners(dt);

	// The spatial hash: agents counted into cells, then sorted by cell.
	const std::size_t n = id_.size();
	const auto hash_of = [&](Vec2 p) {
		const int c = std::clamp(int((p.x - bounds_.min.x) / hash_cell_), 0, hash_columns_ - 1);
		const int r = std::clamp(int((p.z - bounds_.min.z) / hash_cell_), 0, hash_rows_ - 1);
		return std::size_t(r * hash_columns_ + c);
	};
	hash_start_.assign(std::size_t(hash_columns_) * std::size_t(hash_rows_) + 1, 0);
	for (std::size_t i = 0; i < n; ++i) ++hash_start_[hash_of(position_[i]) + 1];
	for (std::size_t k = 1; k < hash_start_.size(); ++k) hash_start_[k] += hash_start_[k - 1];
	hash_items_.assign(n, 0);
	{
		std::vector<std::uint32_t> fill(hash_start_.begin(), hash_start_.end() - 1);
		for (std::size_t i = 0; i < n; ++i) hash_items_[fill[hash_of(position_[i])]++] = std::uint32_t(i);
	}

	std::vector<Vec2> push(n);
	for (std::size_t i = 0; i < n; ++i) {
		if (state_[i] == State::Dying) continue;
		const Vec2 p = position_[i];
		const int hc = int(hash_of(p) % std::size_t(hash_columns_)), hr = int(hash_of(p) / std::size_t(hash_columns_));
		for (int r = std::max(0, hr - 1); r <= std::min(hash_rows_ - 1, hr + 1); ++r) {
			for (int c = std::max(0, hc - 1); c <= std::min(hash_columns_ - 1, hc + 1); ++c) {
				const std::size_t cell = std::size_t(r * hash_columns_ + c);
				for (std::uint32_t k = hash_start_[cell]; k < hash_start_[cell + 1]; ++k) {
					const std::size_t j = hash_items_[k];
					if (j == i || state_[j] == State::Dying) continue;
					const Vec2 d = p - position_[j];
					const float reach = (radius_[i] * scale_[i] + radius_[j] * scale_[j]) * 1.1f;
					const float dist_sq = d.x * d.x + d.z * d.z;
					if (dist_sq >= reach * reach) continue;
					const float dist = std::sqrt(dist_sq);
					// Two on one spot part by their indices, so it stays deterministic.
					const Vec2 away = dist > 1e-4f ? d * (1 / dist) : Vec2{i < j ? 1.0f : -1.0f, 0};
					push[i] = push[i] + away * ((reach - dist) * 0.5f);
				}
			}
		}
	}

	std::vector<std::size_t> finished;
	for (std::size_t i = 0; i < n; ++i) {
		const Vec2 before = position_[i];
		if (state_[i] == State::Dying) {
			timer_[i] -= dt;
			clip_time_[i] += dt;
			speed_now_[i] = 0;
			if (timer_[i] <= 0) finished.push_back(i);
			continue;
		}
		// Noticing (LMS work): every so often an agent with a sight range looks round. Seeing a target makes it aware,
		// or keeps it aware; aware too long without a sight of one, it goes to where it saw one last.
		Mind &mind = mind_[i];
		if (mind.sight > 0 && state_[i] != State::Hit) {
			mind.sense_timer -= dt;
			if (mind.sense_timer <= 0) {
				mind.sense_timer += settings_.sense_interval;
				if (mind.sense_timer <= 0) mind.sense_timer = settings_.sense_interval;
				if (const Target *seen = sees(i)) become_aware(i, seen->position, seen->id);
			}
			if (mind.aware_timer > 0) {
				mind.aware_timer -= dt;
				if (mind.aware_timer <= 0) {
					mind.aware_timer = 0;
					state_[i] = State::Investigate;
					mind.wander_timer = investigate_seconds;
				}
			}
		}
		const bool knows = aware(i);
		// The nearest target, and how far from its edge.
		const Target *target = nullptr;
		float gap = std::numeric_limits<float>::max();
		for (const auto &t : targets_) {
			if (!t.active) continue;
			const float g = length(t.position - before) - t.radius - radius_[i];
			if (g < gap) {
				gap = g;
				target = &t;
			}
		}
		Vec2 desired{};
		float face = yaw_[i];
		bool facing_set = false;
		if (state_[i] == State::Hit) {
			timer_[i] -= dt;
			if (timer_[i] <= 0) state_[i] = knows ? State::Chase : State::Idle;
		} else if (knows && target && gap <= range_[i]) {
			if (state_[i] != State::Attack) {
				state_[i] = State::Attack;
				clip_time_[i] = 0;
			}
			face = yaw_of(target->position - before);
			facing_set = true;
			attack_timer_[i] -= dt;
			if (attack_timer_[i] <= 0) {
				attack_timer_[i] = interval_[i];
				clip_time_[i] = 0;
				// Each arm off takes a quarter off its blows; it still bites.
				const int arms_off = int((lost_[i] & bit(Part::LeftArm)) != 0) + int((lost_[i] & bit(Part::RightArm)) != 0);
				events_.push_back({EventKind::Attacked, id_[i], before, target->id, damage_[i] * (1 - 0.25f * float(arms_off))});
			}
		} else if (knows) {
			state_[i] = State::Chase;
			if (target) desired = flow_direction(before) * speed_[i];
		} else if (state_[i] == State::Investigate) {
			// Straight for the noise or the last sight, a little slower than a chase; it gives up after a while.
			const Vec2 to_goal = mind.goal - before;
			const float l = length(to_goal);
			mind.wander_timer -= dt;
			if (l < 1.0f || mind.wander_timer <= 0) {
				state_[i] = State::Idle;
				mind.wander_timer = 0;
			} else {
				desired = to_goal * (speed_[i] * 0.8f / l);
			}
		} else {
			state_[i] = State::Idle;
			desired = wander(i, dt);
		}
		// With a leg off it crawls, slower still with both.
		if (const int legs_off = int((lost_[i] & bit(Part::LeftLeg)) != 0) + int((lost_[i] & bit(Part::RightLeg)) != 0)) {
			const float cap = limbs_[i].crawl_speed / float(legs_off), l = length(desired);
			if (l > cap) desired = desired * (cap / l);
		}
		// Speed eases towards what it wants; hits slow it.
		const float ease = std::min(1.0f, dt * 6);
		const float slow = state_[i] == State::Hit ? 0.25f : 1.0f;
		velocity_[i] = velocity_[i] + (desired * slow - velocity_[i]) * ease;
		Vec2 to = before + velocity_[i] * dt + push[i] * std::min(1.0f, settings_.separation * dt * 12);
		to = resolve_walls(before, to, radius_[i]);
		position_[i] = to;
		const Vec2 moved = to - before;
		const float moved_length = length(moved);
		speed_now_[i] = moved_length / dt;
		if (!facing_set && length(velocity_[i]) > 0.2f) {
			face = yaw_of(velocity_[i]);
			facing_set = true;
		}
		if (facing_set) {
			const float delta = wrap_angle(face - yaw_[i]), turn = settings_.turn_rate * dt;
			yaw_[i] = wrap_angle(yaw_[i] + std::clamp(delta, -turn, turn));
		}
		// Its clip, and its time in it: walking and running clips go with the ground covered.
		Clip clip = state_[i] == State::Attack ? Clip::Attack : state_[i] == State::Hit ? Clip::Hit
					: speed_now_[i] > 2.4f												  ? Clip::Run
					: speed_now_[i] > 0.15f											  ? Clip::Walk
																						  : Clip::Idle;
		if (clip != clip_[i] && (clip == Clip::Attack || clip == Clip::Hit || clip_[i] == Clip::Attack || clip_[i] == Clip::Hit)) {
			clip_time_[i] = 0;
		}
		clip_[i] = clip;
		const float pace = clip == Clip::Walk ? speed_now_[i] / 1.4f : clip == Clip::Run ? speed_now_[i] / 3.6f : 1.0f;
		clip_time_[i] += dt * pace;
	}
	for (auto it = finished.rbegin(); it != finished.rend(); ++it) remove(*it);
	stats_.step_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::vector<Event> HordeWorld::take_events()
{
	return std::exchange(events_, {});
}

} // namespace engine::horde
