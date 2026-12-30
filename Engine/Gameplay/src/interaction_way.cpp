#include "interaction_way.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace engine::gameplay {
namespace {

using PVec3 = physics::Vec3;
constexpr float over = 0.30f;         // m: lower than this is stepped over, as the movers do (their step is 0.35 m).
constexpr float thinner = 0.02f;      // m off the capsule's radius, so that a character beside a wall is not in it.
constexpr double corner_room = 0.06;  // m between a corner and the capsule that goes round it.
constexpr std::size_t most_things = 8; // To go round, besides the one walked to.

double flat(PVec3 a, PVec3 b) { return std::hypot(double(a.x) - double(b.x), double(a.z) - double(b.z)); }

// The mover's capsule as seen from its feet.
std::optional<physics::MoverCapsule> capsule_of(const physics::ScenePhysics& physics, EntityId actor)
{
	auto capsule = physics.character_capsule(actor);
	if (!capsule) {
		return std::nullopt;
	}
	if (capsule->a.y > capsule->b.y) {
		std::swap(capsule->a, capsule->b);
	}
	const float low = capsule->a.y - capsule->radius;
	capsule->radius = std::max(capsule->radius - thinner, 0.05f);
	capsule->a.y -= low;
	capsule->b.y -= low;
	capsule->a.y = std::min(over + capsule->radius, capsule->b.y);
	return capsule;
}

} // namespace

bool WayFinder::clear(EntityId actor, PVec3 from, PVec3 to) const
{
	const auto capsule = capsule_of(physics_, actor);
	if (!capsule) {
		return false;
	}
	const PVec3 way{to.x - from.x, 0, to.z - from.z};
	if (std::hypot(way.x, way.z) < 1e-4f) {
		return true;
	}
	physics::RaycastFilter others;
	others.ignore = actor;
	return physics_.cast_mover(from, *capsule, way, others) >= 0.999f;
}

void WayFinder::widen(Box& box, EntityId entity, bool below) const
{
	const auto view = scene_.view(entity);
	const auto world = view ? scene_.world_transform(entity) : std::nullopt;
	if (!world) {
		return;
	}
	const auto& m = world->matrix;
	for (const ColliderComponent& c : view->colliders()) {
		if (c.sensor) {
			continue;
		}
		Vec3 middle = c.center, half = c.half_extents;
		if (c.shape == ColliderShape::Sphere) {
			half = {c.radius, c.radius, c.radius};
		} else if (c.shape == ColliderShape::Capsule) {
			half = {c.radius, c.half_height + c.radius, c.radius};
		} else if (c.shape != ColliderShape::Box) {
			std::string problem;
			const auto model = bounds_ ? bounds_(c.model, problem) : std::nullopt;
			if (!model) {
				continue;
			}
			middle = {(model->low.x + model->high.x) / 2, (model->low.y + model->high.y) / 2, (model->low.z + model->high.z) / 2};
			half = {(model->high.x - model->low.x) / 2, (model->high.y - model->low.y) / 2, (model->high.z - model->low.z) / 2};
		}
		const Quaternion& q = c.rotation;
		for (int k = 0; k < 8; ++k) {
			const Vec3 v{k & 1 ? half.x : -half.x, k & 2 ? half.y : -half.y, k & 4 ? half.z : -half.z};
			const Vec3 t{2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x)};
			const Vec3 p{middle.x + v.x + q.w * t.x + q.y * t.z - q.z * t.y, middle.y + v.y + q.w * t.y + q.z * t.x - q.x * t.z,
				middle.z + v.z + q.w * t.z + q.x * t.y - q.y * t.x};
			const double x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
			box = {std::min(box.x0, x), std::min(box.z0, z), std::max(box.x1, x), std::max(box.z1, z)};
		}
	}
	if (const auto* children = below ? scene_.children_of(entity) : nullptr) {
		for (const EntityId child : *children) {
			widen(box, child, true);
		}
	}
}

std::optional<std::vector<PVec3>> WayFinder::find(EntityId actor, EntityId object, PVec3 from, PVec3 to) const
{
	const auto capsule = capsule_of(physics_, actor);
	if (!capsule) {
		return std::nullopt;
	}
	std::vector<PVec3> points{from, to};
	std::map<std::pair<std::size_t, std::size_t>, bool> known;
	std::set<EntityId> things{actor};
	std::vector<EntityId> found; // In the way and not gone round yet, in the order found.
	const auto corners = [&](EntityId entity, bool below) {
		Box box;
		widen(box, entity, below);
		if (box.x0 > box.x1) {
			return;
		}
		const double wider = double(capsule->radius) + double(thinner) + corner_room;
		for (const auto& [x, z] : {std::pair{box.x0 - wider, box.z0 - wider}, {box.x0 - wider, box.z1 + wider}, {box.x1 + wider, box.z0 - wider}, {box.x1 + wider, box.z1 + wider}}) {
			points.push_back({float(x), from.y, float(z)});
		}
	};
	physics::RaycastFilter others;
	others.ignore = actor;
	const auto open = [&](std::size_t a, std::size_t b) {
		const auto [entry, first] = known.try_emplace({std::min(a, b), std::max(a, b)}, false);
		if (!first) {
			return entry->second;
		}
		const PVec3 p = points[a], q = points[b];
		entry->second = clear(actor, p, q);
		if (!entry->second) {
			// What it was: the sweep of the capsule does not say, spheres along it do.
			const double way = flat(p, q);
			for (const float height : {capsule->a.y, (capsule->a.y + capsule->b.y) / 2, capsule->b.y}) {
				if (way < 1e-3) {
					break;
				}
				const auto hit = physics_.cast_sphere({p.x, p.y + height, p.z}, capsule->radius, {q.x - p.x, 0, q.z - p.z}, others);
				if (hit && hit->entity && things.insert(hit->entity).second) {
					found.push_back(hit->entity);
				}
			}
		}
		return entry->second;
	};
	if (open(0, 1)) {
		return std::vector<PVec3>{to};
	}
	std::erase_if(found, [&](EntityId entity) {
		std::optional<EntityId> at = entity;
		while (at && *at && *at != object) {
			at = scene_.parent_of(*at);
		}
		return at == object;
	});
	corners(object, true);
	for (std::size_t round = 0;; ++round) {
		// The shortest way over the points there are, each line looked at when it is needed.
		const std::size_t count = points.size();
		std::vector<double> left(count, std::numeric_limits<double>::infinity());
		std::vector<std::size_t> after(count, 1);
		std::vector<bool> done(count);
		left[1] = 0;
		for (;;) {
			std::size_t next = count;
			for (std::size_t i = 0; i < count; ++i) {
				if (!done[i] && std::isfinite(left[i]) && (next == count || left[i] + flat(points[i], from) < left[next] + flat(points[next], from))) {
					next = i;
				}
			}
			if (next == count || next == 0) {
				break;
			}
			done[next] = true;
			for (std::size_t i = 0; i < count; ++i) {
				if (const double way = left[next] + flat(points[i], points[next]); !done[i] && way < left[i] && open(i, next)) {
					left[i] = way;
					after[i] = next;
				}
			}
		}
		if (std::isfinite(left[0])) {
			std::vector<PVec3> way;
			for (std::size_t i = 0; i != 1;) {
				i = after[i];
				way.push_back(points[i]);
			}
			return way;
		}
		if (round == most_things || found.empty()) {
			return std::nullopt;
		}
		const EntityId thing = found.front();
		found.erase(found.begin());
		corners(thing, false);
	}
}

} // namespace engine::gameplay
