#include <engine/horde/horde.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <queue>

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

namespace {

constexpr float wall_margin = 0.3f; // Walls are grown by about an agent's radius in the grid, so agents keep off them.
constexpr float pi = 3.14159265f;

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

// The first of 0 .. n - 1 for which `test` holds, or n; `test` is false and then true along the range.
template <class Test>
int first_where(int n, Test test)
{
	int low = 0, high = n;
	while (low < high) {
		const int mid = low + (high - low) / 2;
		if (test(mid)) {
			high = mid;
		} else {
			low = mid + 1;
		}
	}
	return low;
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
	// A cell is blocked when its centre lies inside a wall grown by the margin. Centres only grow along a row or a
	// column, so each wall covers one run of columns and one of rows, found by bisection: the cost is the cells walls
	// cover, not every cell times every wall.
	const auto centre_x = [&](int c) { return bounds_.min.x + (float(c) + 0.5f) * cell; };
	const auto centre_z = [&](int r) { return bounds_.min.z + (float(r) + 0.5f) * cell; };
	for (const auto &w : walls_) {
		const int c0 = first_where(columns_, [&](int c) { return centre_x(c) > w.min.x - wall_margin; });
		const int c1 = first_where(columns_, [&](int c) { return !(centre_x(c) < w.max.x + wall_margin); });
		const int r0 = first_where(rows_, [&](int r) { return centre_z(r) > w.min.z - wall_margin; });
		const int r1 = first_where(rows_, [&](int r) { return !(centre_z(r) < w.max.z + wall_margin); });
		for (int r = r0; r < r1; ++r) {
			for (int c = c0; c < c1; ++c) {
				blocked_[std::size_t(r) * std::size_t(columns_) + std::size_t(c)] = 1;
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
	while (!open.empty()) {
		const auto [d, index] = open.top();
		open.pop();
		if (d > distance_[index]) {
			continue;
		}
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
			if (distance_[next] < 0 || nd < distance_[next]) {
				distance_[next] = nd;
				open.push({nd, next});
			}
		}
	}
	++stats_.flow_rebuilds;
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

std::optional<std::uint32_t> HordeWorld::spawn(const AgentKind &kind, Vec2 at, std::uint32_t spawner)
{
	if (id_.size() >= settings_.max_agents) {
		++stats_.refused_full;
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
	state_.push_back(State::Chase);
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
	for (std::size_t i = 0; i < id_.size(); ++i) {
		if (id_[i] == id) return i;
	}
	return std::nullopt;
}

std::size_t HordeWorld::alive() const
{
	return std::size_t(std::count_if(state_.begin(), state_.end(), [](State s) { return s != State::Dying; }));
}

bool HordeWorld::damage(std::uint32_t id, float amount, Vec2 push)
{
	const auto found = index_of(id);
	if (!found || state_[*found] == State::Dying) {
		return false;
	}
	const std::size_t i = *found;
	position_[i] = resolve_walls(position_[i], position_[i] + push, radius_[i]);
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
		events_.push_back({EventKind::Died, id, position_[i], 0, amount});
		return true;
	}
	state_[i] = State::Hit;
	timer_[i] = settings_.hit_seconds;
	clip_[i] = Clip::Hit;
	clip_time_[i] = 0;
	events_.push_back({EventKind::Hit, id, position_[i], 0, amount});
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
	const auto move = [&](auto &v) {
		v[i] = v[last];
		v.pop_back();
	};
	move(id_); move(position_); move(velocity_); move(yaw_); move(speed_); move(speed_now_); move(clip_); move(clip_time_);
	move(scale_); move(health_); move(timer_); move(attack_timer_); move(radius_); move(range_); move(damage_); move(interval_);
	move(state_); move(look_); move(variation_); move(from_spawner_);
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
			if (timer_[i] <= 0) state_[i] = State::Chase;
		} else if (target && gap <= range_[i]) {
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
				events_.push_back({EventKind::Attacked, id_[i], before, target->id, damage_[i]});
			}
		} else {
			state_[i] = State::Chase;
			if (target) desired = flow_direction(before) * speed_[i];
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
