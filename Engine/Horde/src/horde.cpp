#include <engine/horde/horde.h>
#include <engine/horde/orca.h>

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

namespace {

constexpr float wall_margin = 0.3f; // Walls are grown by about an agent's radius in the grid, so agents keep off them.
constexpr float touching_margin = 1e-3f; // Added to half a cell, for a wall that runs along the edge between two.
constexpr float pi = 3.14159265f;
constexpr std::uint32_t no_agent = 0xffffffffu;
constexpr float crowd_metres = 3.0f; // This near a target nobody makes room any more: they crowd in on it.
constexpr float seen_metres = 1.0f; // The hash's cells: neighbours are looked for in the nine round an agent.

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

// The first of 0 .. n - 1 for which `test` holds, or n; `test` is false and then true along the range. It is looked for
// from `about`, near which it should be.
template <class Test>
int first_where(int n, float about, Test test)
{
	int at = about > 0 ? int(std::min(about, float(n))) : 0;
	while (at < n && !test(at)) ++at;
	while (at > 0 && test(at - 1)) --at;
	return at;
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

void HordeWorld::begin_level(Box bounds)
{
	bounds_ = bounds;
	const float cell = settings_.cell;
	columns_ = std::max(1, int(std::ceil((bounds_.max.x - bounds_.min.x) / cell)));
	rows_ = std::max(1, int(std::ceil((bounds_.max.z - bounds_.min.z) / cell)));
	blocked_.assign(std::size_t(columns_) * std::size_t(rows_), 0);
}

void HordeWorld::add_wall(std::span<const Vec2> shape)
{
	if (shape.empty()) return;
	const float cell = settings_.cell;
	// A cell is blocked when its centre lies inside a wall grown by the margin, or the wall touches it at all: with cells
	// over 0.6 m a thin wall could lie between the centres and stop nobody. Touching is the same test with half the cell's
	// width, as seen along the edge's normal, for a margin. Centres only grow along a row or a column, so each wall covers
	// one run of columns and one of rows: the cost is the cells walls cover, not every cell times every wall.
	const float half_cell = 0.5f * cell + touching_margin, margin = std::max(wall_margin, half_cell);
	const auto centre_x = [&](int c) { return bounds_.min.x + (float(c) + 0.5f) * cell; };
	const auto centre_z = [&](int r) { return bounds_.min.z + (float(r) + 0.5f) * cell; };
	// About which column or row a place is in.
	const float cells = 1 / cell;
	const auto column = [&](float x) { return (x - bounds_.min.x) * cells; };
	const auto row_of = [&](float z) { return (z - bounds_.min.z) * cells; };
	Box w{shape.front(), shape.front()};
	for (const Vec2 p : shape) {
		w.min = {std::min(w.min.x, p.x), std::min(w.min.z, p.z)};
		w.max = {std::max(w.max.x, p.x), std::max(w.max.z, p.z)};
	}
	const int c0 = first_where(columns_, column(w.min.x - margin), [&](int c) { return centre_x(c) > w.min.x - margin; });
	const int c1 = first_where(columns_, column(w.max.x + margin), [&](int c) { return !(centre_x(c) < w.max.x + margin); });
	const int r0 = first_where(rows_, row_of(w.min.z - margin), [&](int r) { return centre_z(r) > w.min.z - margin; });
	const int r1 = first_where(rows_, row_of(w.max.z + margin), [&](int r) { return !(centre_z(r) < w.max.z + margin); });
	if (c0 >= c1 || r0 >= r1) return;
	// A model's many small triangles mostly fall where one before them did.
	bool news = false;
	for (int r = r0; r < r1 && !news; ++r) {
		const auto first = blocked_.begin() + std::ptrdiff_t(r) * columns_;
		news = std::find(first + c0, first + c1, std::uint8_t(0)) != first + c1;
	}
	if (!news) return;
	// Its slanting edges cut each row's run shorter: a cell is off the wall when, across one of them, it is past all of the
	// wall's points and the margin. Both sides are looked at, not the outer one alone: which that is cannot be told of a
	// triangle seen edge on, whose area is nothing but rounding. The box round it stands for the straight edges.
	slants_.clear();
	for (std::size_t i = 0; i < shape.size(); ++i) {
		const Vec2 a = shape[i], along = shape[(i + 1) % shape.size()] - a;
		if (along.x == 0 || along.z == 0) continue;
		float least = 0, most = 0;
		for (const Vec2 p : shape) {
			const float across = (p.x - a.x) * along.z - (p.z - a.z) * along.x;
			least = std::min(least, across);
			most = std::max(most, across);
		}
		const float off = std::max(wall_margin * length(along), half_cell * (std::abs(along.x) + std::abs(along.z)));
		slants_.push_back({a, along, least - off, most + off});
	}
	for (int r = r0; r < r1; ++r) {
		const float z = centre_z(r);
		float low = -std::numeric_limits<float>::max(), high = std::numeric_limits<float>::max();
		for (const Slant &s : slants_) {
			const float at = (z - s.a.z) * s.along.x, one = s.a.x + (at + s.least) / s.along.z, other = s.a.x + (at + s.most) / s.along.z;
			low = std::max(low, std::min(one, other));
			high = std::min(high, std::max(one, other));
		}
		const auto row = blocked_.begin() + std::ptrdiff_t(r) * columns_;
		int from = c0, to = c1;
		if (low > centre_x(from)) from = first_where(columns_, column(low), [&](int c) { return centre_x(c) > low; });
		if (high < centre_x(to - 1)) to = first_where(columns_, column(high), [&](int c) { return !(centre_x(c) < high); });
		if (from < to) std::fill(row + from, row + to, std::uint8_t(1));
	}
}

void HordeWorld::close_pockets(std::span<const Vec2> places, std::span<const Box> areas)
{
	// Runs of open cells along the rows, joined with those they lie against in the row before: agents cut no corners, so
	// that is just what can be walked between.
	struct Run {
		int from, to;
		std::uint32_t joined; // To a run before it, or itself.
		std::size_t cells = 0;
	};
	std::vector<Run> runs;
	std::vector<std::uint32_t> first(std::size_t(rows_) + 1, 0); // Per row, its first run.
	const auto root = [&](std::uint32_t i) {
		while (runs[i].joined != i) i = runs[i].joined = runs[runs[i].joined].joined;
		return i;
	};
	for (int r = 0; r < rows_; ++r) {
		const auto row = blocked_.begin() + std::ptrdiff_t(r) * columns_, end = row + columns_;
		std::uint32_t before = r > 0 ? first[std::size_t(r) - 1] : 0;
		const std::uint32_t before_end = first[std::size_t(r)];
		for (auto at = std::find(row, end, std::uint8_t(0)); at != end;) {
			const auto stop = std::find(at, end, std::uint8_t(1));
			const std::uint32_t me = std::uint32_t(runs.size());
			runs.push_back({int(at - row), int(stop - row), me});
			while (before < before_end && runs[before].to <= runs[me].from) ++before;
			for (std::uint32_t k = before; k < before_end && runs[k].from < runs[me].to; ++k) {
				const std::uint32_t a = root(k), b = root(me);
				runs[std::max(a, b)].joined = std::min(a, b);
			}
			at = std::find(stop, end, std::uint8_t(0));
		}
		first[std::size_t(r) + 1] = std::uint32_t(runs.size());
	}
	if (runs.empty()) return;
	for (std::uint32_t i = 0; i < runs.size(); ++i) runs[root(i)].cells += std::size_t(runs[i].to - runs[i].from);
	std::vector<std::uint8_t> kept(runs.size(), 0);
	std::uint32_t widest = 0;
	for (std::uint32_t i = 0; i < runs.size(); ++i)
		if (runs[i].cells > runs[widest].cells) widest = i;
	kept[widest] = 1;
	std::vector<FlowTiles::Goal> cells;
	for (const Vec2 p : places) nearest_open(cell_at(p), cells);
	for (const FlowTiles::Goal &g : cells) {
		const int c = int(g.cell) % columns_, r = int(g.cell) / columns_;
		for (std::uint32_t i = first[std::size_t(r)]; i < first[std::size_t(r) + 1]; ++i)
			if (runs[i].from <= c && c < runs[i].to) kept[root(i)] = 1;
	}
	// Of an area the ground it has most of, unless it reaches the widest: one round a hollow rock does not mean the rock's inside.
	std::vector<std::size_t> covered(areas.empty() ? 0 : runs.size());
	for (const Box &area : areas) {
		std::fill(covered.begin(), covered.end(), std::size_t(0));
		const std::uint32_t low = cell_at(area.min), high = cell_at(area.max);
		const int c0 = int(low) % columns_, c1 = int(high) % columns_;
		std::uint32_t most = no_agent;
		for (int r = int(low) / columns_; r <= int(high) / columns_; ++r) {
			for (std::uint32_t i = first[std::size_t(r)]; i < first[std::size_t(r) + 1]; ++i) {
				const int over = std::min(runs[i].to, c1 + 1) - std::max(runs[i].from, c0);
				if (over <= 0) continue;
				const std::uint32_t of = root(i);
				covered[of] += std::size_t(over);
				if (most == no_agent || covered[of] > covered[most]) most = of;
			}
		}
		if (most != no_agent && covered[widest] == 0) kept[most] = 1;
	}
	for (int r = 0; r < rows_; ++r) {
		const auto row = blocked_.begin() + std::ptrdiff_t(r) * columns_;
		for (std::uint32_t i = first[std::size_t(r)]; i < first[std::size_t(r) + 1]; ++i)
			if (!kept[root(i)]) std::fill(row + runs[i].from, row + runs[i].to, std::uint8_t(1));
	}
}

void HordeWorld::end_level()
{
	distance_.assign(settings_.tiles > 0 ? 0 : blocked_.size(), -1);
	if (settings_.tiles > 0) {
		tiles_.build(columns_, rows_, blocked_, settings_.tiles);
		goal_cells_.clear();
		set_tile_goals();
	}
	hash_cell_ = seen_metres;
	hash_columns_ = std::max(1, int(std::ceil((bounds_.max.x - bounds_.min.x) / hash_cell_)));
	hash_rows_ = std::max(1, int(std::ceil((bounds_.max.z - bounds_.min.z) / hash_cell_)));
	hash_first_.assign(std::size_t(hash_columns_) * std::size_t(hash_rows_), no_agent);
	placed_.clear();
	flow_dirty_ = true;
}

void HordeWorld::set_level(Box bounds, std::vector<Box> walls)
{
	begin_level(bounds);
	for (const Box &w : walls) {
		// Upside down or not a number: no wall. A box with no size is a line or a dot, which the margin still grows.
		if (!(w.min.x <= w.max.x && w.min.z <= w.max.z)) continue;
		add_wall(std::array<Vec2, 4>{w.min, Vec2{w.max.x, w.min.z}, w.max, Vec2{w.min.x, w.max.z}});
	}
	end_level();
}

void HordeWorld::set_outlined_level(Box bounds, const Outlines &walls)
{
	begin_level(bounds);
	std::uint32_t first = 0;
	for (const std::uint32_t end : walls.ends) {
		if (end > first && end <= walls.points.size()) add_wall(std::span(walls.points).subspan(first, end - first));
		first = end;
	}
	end_level();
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
	if (settings_.tiles > 0) {
		set_tile_goals();
		return;
	}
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
	const std::size_t index = std::size_t(r) * std::size_t(columns_) + std::size_t(c);
	if (settings_.tiles > 0) {
		const std::uint32_t steps = tiles_.distance(std::uint32_t(index));
		return steps == FlowTiles::none ? std::nullopt : std::optional(float(steps) * settings_.cell / float(FlowTiles::straight));
	}
	const float d = distance_[index];
	if (d < 0) {
		return std::nullopt;
	}
	return d;
}

std::uint32_t HordeWorld::cell_at(Vec2 at) const
{
	// Clamped before it is a whole number: a place far off, or not a number, is still a cell.
	const auto clamped = [](float v, int count) { return v > 0 ? int(std::min(v, float(count - 1))) : 0; };
	const int c = clamped((at.x - bounds_.min.x) / settings_.cell, columns_), r = clamped((at.z - bounds_.min.z) / settings_.cell, rows_);
	return std::uint32_t(r * columns_ + c);
}

void HordeWorld::nearest_open(std::uint32_t cell, std::vector<FlowTiles::Goal> &out) const
{
	if (!blocked_[cell]) {
		out.push_back({cell, 0});
		return;
	}
	const int c = int(cell) % columns_, r = int(cell) / columns_;
	bool found = false;
	for (int ring = 1; ring < std::max(columns_, rows_) && !found; ++ring) {
		for (int dr = -ring; dr <= ring; ++dr) {
			for (int dc = -ring; dc <= ring; dc += std::abs(dr) == ring ? 1 : 2 * ring) {
				const int nc = c + dc, nr = r + dr;
				if (nc < 0 || nr < 0 || nc >= columns_ || nr >= rows_ || blocked_[std::size_t(nr) * std::size_t(columns_) + std::size_t(nc)]) continue;
				const int shorter = std::min(std::abs(dc), std::abs(dr));
				out.push_back({std::uint32_t(nr * columns_ + nc), FlowTiles::across * std::uint32_t(shorter) + FlowTiles::straight * std::uint32_t(ring - shorter)});
				found = true;
			}
		}
	}
}

void HordeWorld::set_tile_goals()
{
	std::vector<std::uint32_t> cells;
	for (const Target &t : targets_)
		if (t.active) cells.push_back(cell_at(t.position));
	// Looked for only when one is in another cell: from the middle of a wide roof the open ground is many cells off.
	if (cells == goal_cells_) return;
	goal_cells_ = std::move(cells);
	std::vector<FlowTiles::Goal> goals;
	// A target inside a wall's margin, or on top of one: the open cells nearest to it, however far.
	for (const std::uint32_t cell : goal_cells_) nearest_open(cell, goals);
	tiles_.set_goals(std::move(goals));
}

void HordeWorld::step_tiles()
{
	agent_cells_.clear();
	for (std::size_t i = 0; i < id_.size(); ++i)
		if (state_[i] != State::Dying) agent_cells_.push_back(cell_at(position_[i]));
}

void HordeWorld::settle_navigation()
{
	if (settings_.tiles <= 0) return;
	step_tiles();
	tiles_.settle(agent_cells_);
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
	if (settings_.tiles > 0) {
		const int k = tiles_.next(std::uint32_t(r * columns_ + c));
		if (k == FlowTiles::waiting) return {};
		if (k == FlowTiles::at_goal) return toward_nearest();
		const Vec2 centre{bounds_.min.x + (float(c + FlowTiles::neighbour_column[k]) + 0.5f) * cell, bounds_.min.z + (float(r + FlowTiles::neighbour_row[k]) + 0.5f) * cell};
		const Vec2 to = centre - at;
		const float l = length(to);
		return l > 1e-5f ? to * (1 / l) : toward_nearest();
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

void HordeWorld::find_neighbours()
{
	for (const Placed &p : placed_) hash_first_[p.cell] = no_agent;
	placed_.clear();
	for (std::size_t i = 0; i < id_.size(); ++i) {
		if (state_[i] == State::Dying) continue;
		const Vec2 p = position_[i];
		const int c = std::clamp(int((p.x - bounds_.min.x) / hash_cell_), 0, hash_columns_ - 1);
		const int r = std::clamp(int((p.z - bounds_.min.z) / hash_cell_), 0, hash_rows_ - 1);
		placed_.push_back({std::uint32_t(r * hash_columns_ + c), std::uint32_t(i), p, velocity_[i], radius_[i] * scale_[i], false});
	}
	// Sorted by the cell's digits from the last to the first, each time keeping the order there was: by index in a cell.
	constexpr std::uint32_t bits = 8, digits = 1u << bits;
	unsorted_.resize(placed_.size());
	for (std::uint32_t shift = 0; (std::uint64_t(hash_first_.size() - 1) >> shift) > 0; shift += bits) {
		std::array<std::uint32_t, digits> start{};
		for (const Placed &p : placed_) ++start[(p.cell >> shift) & (digits - 1)];
		std::uint32_t before = 0;
		for (std::uint32_t &s : start) before += std::exchange(s, before);
		for (const Placed &p : placed_) unsorted_[start[(p.cell >> shift) & (digits - 1)]++] = p;
		placed_.swap(unsorted_);
	}
	for (std::size_t k = placed_.size(); k-- > 0;) hash_first_[placed_[k].cell] = std::uint32_t(k);
}

// The agents in the nine cells of the hash round one, given by their places in placed_: in the order of the cells and
// then of the agents.
template <class Visit>
void HordeWorld::each_neighbour(std::size_t place, Visit visit) const
{
	const int hc = int(placed_[place].cell) % hash_columns_, hr = int(placed_[place].cell) / hash_columns_;
	const int c0 = std::max(0, hc - 1), c1 = std::min(hash_columns_ - 1, hc + 1);
	for (int r = std::max(0, hr - 1); r <= std::min(hash_rows_ - 1, hr + 1); ++r) {
		// The cells of a row lie side by side in placed_.
		const std::uint32_t row = std::uint32_t(r * hash_columns_), end = row + std::uint32_t(c1);
		std::uint32_t k = no_agent;
		for (int c = c0; c <= c1 && k == no_agent; ++c) k = hash_first_[row + std::uint32_t(c)];
		for (; k < placed_.size() && placed_[k].cell <= end; ++k) {
			if (k != place) visit(placed_[k]);
		}
	}
}

Vec2 HordeWorld::steer_clear(std::size_t place, Vec2 wanted) const
{
	const Placed &self = placed_[place];
	// The nearest neighbours, nearest first and then by index.
	struct Near {
		float apart_sq;
		const Placed *who;
		bool before(const Near &o) const { return apart_sq < o.apart_sq || (apart_sq == o.apart_sq && who->index < o.who->index); }
	};
	std::array<Near, orca_neighbours> nearest;
	std::size_t count = 0;
	each_neighbour(place, [&](const Placed &other) {
		const Vec2 d = other.position - self.position;
		const Near entry{d.x * d.x + d.z * d.z, &other};
		if (count == nearest.size() && !entry.before(nearest.back())) return;
		std::size_t at = count < nearest.size() ? count++ : nearest.size() - 1;
		for (; at > 0 && entry.before(nearest[at - 1]); --at) nearest[at] = nearest[at - 1];
		nearest[at] = entry;
	});
	if (count == 0) return wanted;
	std::array<OrcaNeighbour, orca_neighbours> found;
	for (std::size_t k = 0; k < count; ++k) {
		const Placed &other = *nearest[k].who;
		// One that attacks or reels stands where it is: the others go round it.
		found[k] = {other.position - self.position, other.stands ? Vec2{} : other.velocity, self.radius + other.radius, other.stands ? 1.0f : 0.5f};
	}
	constexpr float part_seconds = 0.25f; // Slower than at once, or a crowd would shake.
	return orca_velocity(self.velocity, wanted, speed_[self.index], std::span(found).first(count), settings_.avoid_seconds, part_seconds);
}

void HordeWorld::step(float dt)
{
	const auto start = std::chrono::steady_clock::now();
	if (dt <= 0) return;
	stats_.navigation_ms = 0;
	if (settings_.tiles > 0) {
		step_tiles();
		tiles_.step(agent_cells_, settings_.tile_work, std::uint32_t(std::max(1.0f, settings_.flow_rebuild / dt)));
		stats_.flow_rebuilds = std::uint32_t(tiles_.counters().searches);
		stats_.navigation_ms = stats_.flow_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	} else {
		flow_timer_ -= dt;
		if (flow_dirty_ || flow_timer_ <= 0) {
			rebuild_flow();
			stats_.navigation_ms = stats_.flow_ms;
			flow_timer_ = settings_.flow_rebuild;
			flow_dirty_ = false;
		}
	}
	spawn_from_spawners(dt);

	const std::size_t n = id_.size();
	find_neighbours();
	// Agents that touch are pushed apart, each by half.
	const float touching = settings_.avoidance ? 1.0f : 1.1f;
	push_.assign(n, {});
	for (std::size_t k = 0; k < placed_.size(); ++k) {
		const Placed &self = placed_[k];
		Vec2 push{};
		each_neighbour(k, [&](const Placed &other) {
			const Vec2 d = self.position - other.position;
			const float reach = (self.radius + other.radius) * touching;
			const float dist_sq = d.x * d.x + d.z * d.z;
			if (dist_sq >= reach * reach) return;
			const float dist = std::sqrt(dist_sq);
			// Two on one spot part by their indices, so it stays deterministic.
			const Vec2 away = dist > 1e-4f ? d * (1 / dist) : Vec2{self.index < other.index ? 1.0f : -1.0f, 0};
			push = push + away * ((reach - dist) * 0.5f);
		});
		push_[self.index] = push;
	}

	// What each does and where it wants to go.
	std::vector<std::size_t> finished;
	desired_.assign(n, {});
	crowding_.assign(n, 0);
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
		if (state_[i] == State::Hit) {
			timer_[i] -= dt;
			if (timer_[i] <= 0) state_[i] = State::Chase;
		} else if (target && gap <= range_[i]) {
			if (state_[i] != State::Attack) {
				state_[i] = State::Attack;
				clip_time_[i] = 0;
			}
			desired_[i] = target->position - before; // Where it looks; it stands.
			attack_timer_[i] -= dt;
			if (attack_timer_[i] <= 0) {
				attack_timer_[i] = interval_[i];
				clip_time_[i] = 0;
				events_.push_back({EventKind::Attacked, id_[i], before, target->id, damage_[i]});
			}
		} else {
			state_[i] = State::Chase;
			if (target) desired_[i] = flow_direction(before) * speed_[i];
			crowding_[i] = gap < crowd_metres;
		}
	}
	// Speed eases towards what it wants; hits slow it.
	const float ease = std::min(1.0f, dt * 6);
	chosen_.assign(n, {});
	if (settings_.avoidance)
		for (Placed &p : placed_) p.stands = state_[p.index] != State::Chase;
	for (std::size_t k = 0; k < placed_.size(); ++k) {
		const std::size_t i = placed_[k].index;
		const Vec2 desired = state_[i] == State::Attack ? Vec2{} : desired_[i];
		const float slow = state_[i] == State::Hit ? 0.25f : 1.0f;
		chosen_[i] = velocity_[i] + (desired * slow - velocity_[i]) * ease;
		if (settings_.avoidance && state_[i] == State::Chase && !crowding_[i]) chosen_[i] = steer_clear(k, chosen_[i]);
	}
	for (std::size_t i = 0; i < n; ++i) {
		if (state_[i] == State::Dying) continue;
		const Vec2 before = position_[i];
		float face = yaw_[i];
		bool facing_set = false;
		if (state_[i] == State::Attack) {
			face = yaw_of(desired_[i]);
			facing_set = true;
		}
		velocity_[i] = chosen_[i];
		Vec2 to = before + velocity_[i] * dt + push_[i] * std::min(1.0f, settings_.separation * dt * 12);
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
