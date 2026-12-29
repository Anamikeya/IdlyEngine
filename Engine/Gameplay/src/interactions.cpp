#include "engine/gameplay/interactions.h"

#include "engine/gameplay/object_use.h"
#include "interaction_way.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <utility>

namespace engine::gameplay {
namespace {

using assets::ObjectAction;
using assets::ObjectCharacter;
using assets::ObjectCondition;
using assets::ObjectData;
using assets::ObjectHand;
using assets::ObjectVector;
using PVec3 = physics::Vec3;
using Quat4 = std::array<double, 4>;
using Step = InteractionStep;
using Channel = InteractionChannel;
using Refusal = InteractionRefusal;
using Kind = ObjectAction::Kind;

constexpr double degree = std::numbers::pi / 180;
constexpr double whole_turn = 2 * std::numbers::pi;
constexpr double tick_rate = 60;

// How a held body moves, as the proof of slice 1c had it and the user accepted it.
constexpr double take_within = 0.40;  // m: the last bit to a point is stepped, not walked.
constexpr double glide_speed = 0.9;   // m/s at the fastest.
constexpr double glide_turn = 330, glide_view_turn = 170; // Degrees a second at the fastest: seen from outside, and in first person.
constexpr double round_corner = 0.10; // m before and after the point to stand on in which the way bends towards the point that holds.
constexpr double knees = 0.02, knees_rate = 0.0025; // m the body is lower while it steps, and m a tick to get there.
constexpr int settle_step = 26, settle_seat = 26, settle_still = 4; // Ticks for the feet: after a step, after a seat, standing.
constexpr int grab_ticks = 15;        // 0.25 s before it touches a hand sets out (slice 1b).
// Over which shares of the clips the body goes up on something high, and down again.
constexpr double up_from = 0.285, up_for = 0.431, down_from = 0.194, down_for = 0.505;
constexpr double level = 0.35;        // m a free place may be above or below the floor somebody came from.

double ease(double s)
{
	s = std::clamp(s, 0.0, 1.0);
	return s * s * (3 - 2 * s);
}
double shorter(double angle) { return std::remainder(angle, whole_turn); }
double flat(PVec3 a, PVec3 b) { return std::hypot(double(a.x) - double(b.x), double(a.z) - double(b.z)); }
PVec3 mix(PVec3 a, PVec3 b, double t)
{
	const auto one = [t](float from, float to) { return float(double(from) + (double(to) - double(from)) * t); };
	return {one(a.x, b.x), one(a.y, b.y), one(a.z, b.z)};
}
int in_ticks(double seconds) { return int(std::lround(seconds * tick_rate)); }
std::string named(std::string_view text) { return '\'' + std::string(text) + '\''; }

Quat4 operator*(const Quat4& a, const Quat4& b)
{
	return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
		a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
// As Quat.from_euler() has them.
Quat4 from_euler(const ObjectVector& degrees)
{
	const double cx = std::cos(degrees[0] * degree / 2), cy = std::cos(degrees[1] * degree / 2), cz = std::cos(degrees[2] * degree / 2);
	const double sx = std::sin(degrees[0] * degree / 2), sy = std::sin(degrees[1] * degree / 2), sz = std::sin(degrees[2] * degree / 2);
	return {sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz};
}
double length_of(const std::array<double, 16>& m, std::size_t column) { return std::hypot(m[4 * column], m[4 * column + 1], m[4 * column + 2]); }
Quat4 turn_of(const std::array<double, 16>& m)
{
	const double lx = length_of(m, 0), ly = length_of(m, 1), lz = length_of(m, 2);
	const double x0 = m[0] / lx, x1 = m[1] / lx, x2 = m[2] / lx, y0 = m[4] / ly, y1 = m[5] / ly, y2 = m[6] / ly, z0 = m[8] / lz, z1 = m[9] / lz, z2 = m[10] / lz;
	Quat4 q;
	if (const double trace = x0 + y1 + z2; trace > 0) {
		q = {y2 - z1, z0 - x2, x1 - y0, 1 + trace};
	} else if (x0 > y1 && x0 > z2) {
		q = {1 + x0 - y1 - z2, y0 + x1, z0 + x2, y2 - z1};
	} else if (y1 > z2) {
		q = {y0 + x1, 1 + y1 - x0 - z2, z1 + y2, z0 - x2};
	} else {
		q = {z0 + x2, z1 + y2, 1 + z2 - x0 - y1, x1 - y0};
	}
	const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	return {q[0] / l, q[1] / l, q[2] / l, q[3] / l};
}
// Which way the +Z of a turned thing goes, seen from above.
double facing_of(const Quat4& q) { return std::atan2(2 * (q[0] * q[2] + q[1] * q[3]), 1 - 2 * (q[0] * q[0] + q[1] * q[1])); }

InteractionAnswer no(Refusal refusal, std::string text) { return {refusal, std::move(text)}; }

} // namespace

const char* to_string(InteractionStep step) noexcept
{
	constexpr std::array names{"none", "approach", "align", "enter", "loop", "leave"};
	return names[std::size_t(step)];
}
const char* to_string(InteractionRefusal refusal) noexcept
{
	constexpr std::array names{"none", "unavailable", "not_clear", "in_use", "busy", "hands_full", "no_room", "too_far", "blocked", "cancelled"};
	return names[std::size_t(refusal)];
}

struct Interactions::Impl {
	struct Thing {
		std::string key, name;
		AssetRef file;
		std::shared_ptr<const ObjectData> data; // Null: it cannot be read.
		std::vector<std::size_t> values;        // Of data->states: which value each has.
		std::map<std::string, EntityId, std::less<>> parts; // 0: there is no such child.
	};

	enum class Out : std::uint8_t { Clip, Walk, Settle }; // What Leave is at.

	// One action being done.
	struct Activity {
		std::uint64_t request = 0;
		EntityId object = 0;
		std::shared_ptr<const ObjectData> data;
		const ObjectAction* action = nullptr;
		const ObjectAction* then = nullptr; // `action` is only its `first`.
		Step step = Step::Approach;
		int n = 0; // Ticks in this step.
		bool leave_asked = false, cancelled = false, gone = false;
		std::size_t stand = 0; // Which of the action's points; its size: none, it is done from a posture.
		// What holds the body: a point of its own object, or the one of the posture it was begun from.
		EntityId hold_object = 0;
		std::string hold;
		std::vector<PVec3> way;
		bool walking = false;
		int walk_ticks = 0; // The walk is given up after so many.
		// Enter.
		int length = 0, touch = 0;
		std::string clip;
		bool mirrored = false;
		std::vector<bool> made; // Its sets.
		bool said = false;
		std::uint64_t parts_at = 0; // The tick in which the last part it moved arrives.
		std::array<std::string, 2> grips; // By hand: the point it takes, or empty.
		// Leave.
		Out out = Out::Clip;
		std::optional<CharacterPlace> to;
	};

	struct Glide {
		CharacterPlace from;
		bool by_stand = false, outwards = false;
		int wait = 0, move = 0, turn = 0, n = 0;
		[[nodiscard]] int ticks() const { return std::max(wait + move, turn); }
		[[nodiscard]] bool done() const { return n >= ticks(); }
	};

	struct Actor {
		std::string posture = "standing";
		std::vector<Activity> body; // A stay, and what is done on top of it; or one action.
		std::optional<Activity> hands;
		InteractionAnswer last;
		bool fresh = false, let_go = false, pushing = false;
		bool mortal = false; // It had health when it began.
		bool legs = false;
		// While it is held.
		bool held = false;
		CharacterPlace place, began;
		double floor = 0, raised = 0, rise = 0, dip = 0;
		Glide glide;
		InteractionPicture::Clip clip, upper;
		std::array<std::uint64_t, 2> grip_serial{};
		[[nodiscard]] bool busy() const { return !body.empty() || hands; }
	};

	Scene& scene;
	physics::ScenePhysics& physics;
	Game* game;
	InteractionSetup setup;
	WayFinder ways;
	std::map<EntityId, Thing> things;
	std::map<EntityId, Actor> actors;
	std::vector<InteractionReservation> reserved;
	std::vector<std::string> problems;
	std::set<std::string> told;
	std::uint64_t ticks = 0, requests = 0, serials = 0, structure = 0;

	Impl(Scene& s, physics::ScenePhysics& p, Game* g, InteractionSetup u) : scene(s), physics(p), game(g), setup(std::move(u)), ways(s, p, setup.bounds)
	{
		look_round();
		look_over();
	}

	void problem(EntityId entity, const std::string& what)
	{
		const auto thing = things.find(entity);
		const std::string name = thing != things.end() ? thing->second.name : "Entity " + std::to_string(entity);
		std::string text = "Interactions: '" + name + "': " + what;
		if (told.insert(text).second) {
			problems.push_back(std::move(text));
		}
	}

	// ---- The things there are ----

	EntityId child_named(EntityId top, std::string_view name) const
	{
		std::vector<EntityId> waiting{top};
		for (std::size_t i = 0; i < waiting.size(); ++i) {
			const auto view = scene.view(waiting[i]);
			if (!view) {
				continue;
			}
			if (i && view->name() == name) {
				return waiting[i];
			}
			if (i && view->get<InteractComponent>()) {
				continue; // Its children are its own.
			}
			if (const auto* children = scene.children_of(waiting[i])) {
				waiting.insert(waiting.end(), children->begin(), children->end());
			}
		}
		return 0;
	}

	void look_round()
	{
		structure = scene.structure_revision();
		const auto with = scene.with<InteractComponent>();
		const std::set<EntityId> now(with.begin(), with.end());
		std::erase_if(things, [&](const auto& entry) { return !now.contains(entry.first); });
		for (const EntityId id : now) {
			const auto view = scene.view(id);
			const auto& interact = *view->get<InteractComponent>();
			auto [entry, is_new] = things.try_emplace(id);
			Thing& thing = entry->second;
			thing.key = interact.key;
			if (is_new) {
				thing.name = view->name();
				thing.file = interact.object;
				std::string why;
				thing.data = setup.object ? setup.object(interact.object, why) : nullptr;
				if (!thing.data) {
					problem(id, why.empty() ? "it names no object file" : why);
					continue;
				}
				thing.values.assign(thing.data->states.size(), 0);
				for (const auto& start : interact.states) {
					(void)put_state(thing, start.state, start.value);
				}
			}
			if (thing.data) {
				thing.parts.clear();
				thing.parts.emplace(assets::object_self, id);
				for (const auto& part : thing.data->parts) {
					thing.parts.emplace(part.name, child_named(id, part.child));
				}
			}
		}
	}

	const Thing* usable(EntityId id) const
	{
		const auto found = things.find(id);
		return found == things.end() || !found->second.data ? nullptr : &found->second;
	}
	static std::optional<std::string> value(const Thing& thing, std::string_view name)
	{
		for (std::size_t i = 0; i < thing.data->states.size(); ++i) {
			if (thing.data->states[i].name == name) {
				return thing.data->states[i].values[thing.values[i]];
			}
		}
		return std::nullopt;
	}
	static bool put_state(Thing& thing, std::string_view name, std::string_view value)
	{
		for (std::size_t i = 0; i < thing.data->states.size(); ++i) {
			const auto& state = thing.data->states[i];
			if (state.name != name) {
				continue;
			}
			const auto at = std::ranges::find(state.values, value);
			if (at == state.values.end()) {
				return false;
			}
			thing.values[i] = std::size_t(at - state.values.begin());
			return true;
		}
		return false;
	}
	// A state an action changes. Its parts are on their way from here on; gives the tick in which the last arrives.
	std::uint64_t change(EntityId entity, const assets::ObjectValue& to)
	{
		const auto thing = things.find(entity);
		if (thing == things.end() || !thing->second.data) {
			return ticks;
		}
		const auto before = value(thing->second, to.state);
		if (!put_state(thing->second, to.state, to.value)) {
			problem(entity, "it has no state " + named(to.state) + " that can be " + named(to.value) + ", which an action sets");
			return ticks;
		}
		std::uint64_t arrive = ticks;
		if (before != to.value) {
			for (const auto& pose : thing->second.data->poses) {
				if (pose.when == to) {
					arrive = std::max(arrive, ticks + std::uint64_t(in_ticks(pose.time)));
				}
			}
		}
		return arrive;
	}

	std::optional<Point> point(EntityId object, std::string_view name) const
	{
		const Thing* thing = usable(object);
		const auto* p = thing ? thing->data->point(name) : nullptr;
		const auto part = p ? thing->parts.find(p->part) : decltype(thing->parts.end()){};
		if (!p || part == thing->parts.end() || !part->second) {
			return std::nullopt;
		}
		const auto world = scene.world_transform(part->second);
		if (!world) {
			return std::nullopt;
		}
		const auto& m = world->matrix;
		const auto along = [&](std::size_t row) { return float(m[row] * p->at[0] + m[4 + row] * p->at[1] + m[8 + row] * p->at[2] + m[12 + row]); };
		Point out{{along(0), along(1), along(2)}, std::nullopt};
		if (p->rotation) {
			out.rotation = turn_of(m) * from_euler(*p->rotation);
		}
		return out;
	}

	// The floor under a point; nothing when there is none within three metres.
	std::optional<double> floor_under(PVec3 at, EntityId actor) const
	{
		physics::RaycastFilter others;
		others.ignore = actor;
		const auto hit = physics.raycast({at.x, at.y + float(level), at.z}, {0, -1, 0}, 3 + float(level), others);
		return hit && hit->normal.y > 0.5f ? std::optional(double(hit->point.y)) : std::nullopt;
	}
	std::optional<CharacterPlace> on_floor(EntityId object, const ObjectAction& action, std::string_view name, EntityId actor) const
	{
		const auto p = point(object, name);
		const auto floor = p ? floor_under(p->at, actor) : std::nullopt;
		if (!floor) {
			return std::nullopt;
		}
		CharacterPlace place{{p->at.x, float(*floor), p->at.z}, 0};
		if (p->rotation) {
			place.facing = facing_of(*p->rotation);
			return place;
		}
		// A point that does not say faces what is done there.
		auto to = action.hold.empty() ? std::nullopt : point(object, action.hold);
		if (!to && !action.hands.empty()) {
			to = point(object, action.hands[0].points[0]);
		}
		const auto world = to ? std::nullopt : scene.world_transform(object);
		const PVec3 at = to ? to->at : world ? PVec3{float(world->matrix[12]), 0, float(world->matrix[14])} : place.feet;
		if (flat(at, place.feet) > 1e-3) {
			place.facing = std::atan2(double(at.x) - double(place.feet.x), double(at.z) - double(place.feet.z));
		}
		return place;
	}

	// ---- What is wrong with the scene, looked for once ----

	void look_over()
	{
		ObjectSurroundings around;
		around.by_key = [&](std::string_view key) -> ObjectSurroundings::Other {
			const EntityId id = scene.find_by_key(key);
			const auto view = id ? scene.view(id) : std::nullopt;
			return view ? ObjectSurroundings::Other{view->get<InteractComponent>(), usable(id) ? usable(id)->data.get() : nullptr} : ObjectSurroundings::Other{};
		};
		std::vector<EntityId> people;
		for (const auto& [id, thing] : things) {
			if (thing.data && thing.data->character) {
				people.push_back(id);
			}
		}
		for (const auto& [id, thing] : things) {
			if (!thing.data) {
				continue;
			}
			const auto view = scene.view(id);
			const auto& interact = *view->get<InteractComponent>();
			around.has_child = [&, top = id](std::string_view name) { return child_named(top, name) != 0; };
			for (const std::string& wrong : check_object_use(interact, *thing.data, around)) {
				problem(id, wrong);
			}
			const ObjectData& data = *thing.data;
			if (!data.character && interact.key.empty() && (!data.states.empty() || !data.places.empty())) {
				problem(id, "it has a state or a place and no key, so nothing about it is remembered");
			}
			for (const auto& [part, entity] : thing.parts) {
				if (!entity || data.character) {
					continue;
				}
				const auto world = scene.world_transform(entity);
				const double x = length_of(world->matrix, 0), y = length_of(world->matrix, 1), z = length_of(world->matrix, 2);
				const auto here = [&, name = part](const auto& item) { return item.part == name; };
				if (std::max({x, y, z}) - std::min({x, y, z}) > 1e-3 * std::max({x, y, z}) &&
					(entity == id || std::ranges::any_of(data.points, here) || std::ranges::any_of(data.places, here))) {
					problem(id, "its part " + named(part) + " is scaled unevenly, which shears what is under it: put the shape into a child");
				}
				const auto body = scene.view(entity);
				const auto* moves = body->get<RigidBodyComponent>();
				if (std::ranges::any_of(data.poses, here) && !body->colliders().empty() && (!moves || moves->kind != BodyKind::Kinematic)) {
					problem(id, "its part " + named(part) + " moves and has colliders, but no kinematic body: it would jump through things");
				}
			}
			for (const auto& action : data.actions) {
				for (const EntityId person : people) {
					check_person(id, action, person);
				}
			}
		}
		// A stay that can be begun as the scene starts and has no way out.
		const EntityId person = game ? game->controlled() : 0;
		if (!person || !game->character_status(person)) {
			return;
		}
		for (const auto& [id, thing] : things) {
			if (!thing.data) {
				continue;
			}
			for (const auto& action : thing.data->actions) {
				const auto* first = action.first.empty() ? nullptr : thing.data->action(action.first);
				if (action.kind != Kind::Stay || action.hands_only || !meets(action.when, thing, person) || (first && meets(first->when, thing, person))) {
					continue;
				}
				if (std::ranges::none_of(action.exit, [&, object = id](const std::string& name) {
						const auto place = on_floor(object, action, name, person);
						return place && game->character_fits(person, *place);
					})) {
					problem(id, "none of the exits of its action " + named(action.id) + " has room for a person");
				}
			}
		}
	}

	void check_person(EntityId object, const ObjectAction& action, EntityId person)
	{
		const ObjectCharacter& character = *things.at(person).data->character;
		const std::string whose = " of its action " + named(action.id);
		if (!action.posture.empty() && std::ranges::find(character.postures, action.posture, &ObjectCharacter::Posture::name) == character.postures.end()) {
			problem(object, "the posture " + named(action.posture) + whose + " is not in the file of the character '" + things.at(person).name + "'");
		}
		for (const std::string* clip : {&action.enter, &action.loop, &action.leave}) {
			if (!clip->empty()) {
				(void)ticks_of(person, *clip, object, action.id);
			}
		}
		if (action.enter_reach && character.reaches.empty()) {
			problem(object, "'enter reach'" + whose + " needs a reach line in the file of the character '" + things.at(person).name + "'");
		}
		if (action.enter_reach) {
			for (const auto& reach : character.reaches) {
				(void)ticks_of(person, reach.clip, person, reach.name);
			}
		}
	}

	int ticks_of(EntityId actor, const std::string& clip, EntityId user, const std::string& action)
	{
		const auto seconds = setup.clip_seconds ? setup.clip_seconds(actor, clip) : std::optional(0.0);
		if (!seconds) {
			const auto person = things.find(actor);
			problem(user, "the character '" + (person != things.end() ? person->second.name : std::to_string(actor)) + "' has no clip \"" + clip + "\", which " +
				named(action) + " plays: it takes 0.5 s instead");
		}
		return std::max(1, in_ticks(seconds && *seconds > 0 ? *seconds : missing_clip_seconds));
	}

	// ---- Reservations ----

	void reserve(EntityId actor, Channel channel, const Activity& t, InteractionReservation::What what, const std::string& name, EntityId object = 0)
	{
		reserved.push_back({object ? object : t.object, what, name, actor, channel, t.request});
	}
	bool taken(EntityId object, InteractionReservation::What what, std::string_view name, EntityId but) const
	{
		return std::ranges::any_of(reserved, [&](const InteractionReservation& r) { return r.object == object && r.what == what && r.name == name && r.actor != but; });
	}
	static std::set<std::string> states_of(const ObjectAction& action)
	{
		std::set<std::string> out;
		for (const auto& set : action.sets) {
			if (set.of == assets::ObjectSet::Of::Self) {
				out.insert(set.to.state);
			}
		}
		for (const auto& after : action.after) {
			out.insert(after.state);
		}
		return out;
	}
	static std::set<std::string> parts_of(const ObjectData& data, const std::set<std::string>& states)
	{
		std::set<std::string> out;
		for (const auto& pose : data.poses) {
			if (states.contains(pose.when.state)) {
				out.insert(pose.part);
			}
		}
		return out;
	}
	bool in_use(EntityId object, const ObjectData& data, const ObjectAction& action, EntityId actor) const
	{
		using What = InteractionReservation::What;
		const auto states = states_of(action);
		return (!action.hold.empty() && taken(object, What::Point, action.hold, actor)) ||
			std::ranges::any_of(states, [&](const std::string& s) { return taken(object, What::State, s, actor); }) ||
			std::ranges::any_of(parts_of(data, states), [&](const std::string& p) { return taken(object, What::Part, p, actor); });
	}
	void reserve_all(EntityId actor, Channel channel, const Activity& t, const ObjectAction& action)
	{
		using What = InteractionReservation::What;
		const auto states = states_of(action);
		for (const std::string& s : states) {
			reserve(actor, channel, t, What::State, s);
		}
		for (const std::string& p : parts_of(*t.data, states)) {
			reserve(actor, channel, t, What::Part, p);
		}
		if (!action.hold.empty()) {
			reserve(actor, channel, t, What::Point, action.hold);
		} else if (&action == t.action && t.stand < action.stand.size()) {
			reserve(actor, channel, t, What::Point, action.stand[t.stand]);
		}
	}

	// ---- The one way out ----

	// Everything a request had: every action ends here, however it ends.
	void release(Actor& a, std::uint64_t request)
	{
		std::erase_if(reserved, [&](const InteractionReservation& r) { return r.request == request; });
		std::erase_if(a.body, [&](const Activity& t) { return t.request == request; });
		if (a.hands && a.hands->request == request) {
			a.hands.reset();
			a.upper = {};
		}
		if (a.body.empty()) {
			a.posture = "standing";
			a.held = false;
			a.dip = a.raised = a.rise = 0;
			a.glide = {};
			a.clip = {};
		}
	}

	// ---- Checking ----

	bool meets(const std::vector<ObjectCondition>& when, const Thing& thing, EntityId actor) const
	{
		using When = ObjectCondition::Kind;
		return std::ranges::all_of(when, [&](const ObjectCondition& c) {
			switch (c.kind) {
			case When::State:
				return value(thing, c.when.state) == c.when.value;
			case When::Actor: {
				const Thing* person = usable(actor);
				return person && value(*person, c.when.state) == c.when.value;
			}
			case When::SelfFree:
			case When::Clear:
				return true;
			case When::SelfHeld:
			case When::Holding:
				break;
			}
			return false;
		});
	}

	const ObjectCharacter* character(EntityId actor) const
	{
		const Thing* thing = usable(actor);
		return thing && thing->data->character ? &*thing->data->character : nullptr;
	}

	// The point each hand takes, `any` being the hand the reaching clip has if it is free. False when a hand is not free.
	bool choose_hands(EntityId id, const Actor& a, Channel channel, Activity& t, double feet) const
	{
		std::array<bool, 2> used{};
		const auto uses = [&](const Activity& other) {
			for (std::size_t h = 0; h < 2; ++h) {
				used[h] = used[h] || !other.grips[h].empty();
			}
		};
		if (channel == Channel::Hands && !a.body.empty()) {
			uses(a.body.back());
		} else if (channel == Channel::Body && a.hands) {
			uses(*a.hands);
		}
		t.grips = {};
		t.mirrored = false;
		const auto name_of = [&](const assets::ObjectReachFor& hand) { return hand.points[hand.points.size() > 1 ? std::min(t.stand, hand.points.size() - 1) : 0]; };
		const auto* reach = t.action->enter_reach && !t.action->hands.empty() ? reach_for(id, t.object, name_of(t.action->hands[0]), feet) : nullptr;
		const std::size_t clips = reach && reach->hand == ObjectHand::Right ? 1 : 0;
		for (const auto& hand : t.action->hands) {
			std::size_t h = hand.hand == ObjectHand::Left ? 0 : hand.hand == ObjectHand::Right ? 1 : clips;
			if (hand.hand == ObjectHand::Any && used[h]) {
				h = 1 - h;
			}
			if (used[h]) {
				return false;
			}
			used[h] = true;
			t.grips[h] = name_of(hand);
		}
		t.mirrored = t.action->enter_reach && t.grips[clips].empty() && !t.grips[1 - clips].empty();
		return true;
	}
	const ObjectCharacter::Reach* reach_for(EntityId actor, EntityId object, std::string_view grip, double feet) const
	{
		const ObjectCharacter* person = character(actor);
		const auto p = point(object, grip);
		const ObjectCharacter::Reach* best = nullptr;
		double nearest = std::numeric_limits<double>::infinity();
		if (!person || !p) {
			return nullptr;
		}
		const double height = double(p->at.y) - feet;
		for (const auto& reach : person->reaches) {
			if (const double off = std::max({reach.low - height, height - reach.high, 0.0}); off < nearest) {
				nearest = off;
				best = &reach;
			}
		}
		return best;
	}

	// The first of an action's points to stand on that is free, has room and can be walked to in a straight line; when there is
	// none, the one with the shortest way round what stands there.
	InteractionAnswer find_stand(EntityId id, Activity& t, const CharacterPlace& from) const
	{
		using What = InteractionReservation::What;
		bool used = false, far_off = false, room = false;
		std::vector<std::pair<std::size_t, PVec3>> round;
		for (std::size_t i = 0; i < t.action->stand.size(); ++i) {
			const std::string& name = t.action->stand[i];
			if (t.action->hold.empty() && taken(t.object, What::Point, name, id)) {
				used = true;
				continue;
			}
			const auto place = on_floor(t.object, *t.action, name, id);
			if (!place || !game->character_fits(id, *place)) {
				continue;
			}
			if (const auto hold = t.action->hold.empty() ? std::nullopt : point(t.object, t.action->hold); hold && flat(hold->at, place->feet) > longest_align) {
				far_off = true;
				continue;
			}
			room = true;
			if (!ways.clear(id, from.feet, place->feet)) {
				round.emplace_back(i, place->feet);
				continue;
			}
			if (flat(from.feet, place->feet) > longest_way) {
				far_off = true;
				continue;
			}
			t.stand = i;
			t.way = {place->feet};
			return {};
		}
		double shortest = longest_way;
		std::optional<std::size_t> best;
		for (const auto& [i, to] : round) {
			auto way = ways.find(id, t.object, from.feet, to);
			if (!way) {
				continue;
			}
			double metres = 0;
			for (std::size_t k = 0; k < way->size(); ++k) {
				metres += flat(k ? (*way)[k - 1] : from.feet, (*way)[k]);
			}
			if (metres > longest_way) {
				far_off = true;
			} else if (metres < shortest) {
				shortest = metres;
				best = i;
				t.way = std::move(*way);
			}
		}
		if (best) {
			t.stand = *best;
			return {};
		}
		if (used) {
			return no(Refusal::InUse, "Somebody else is using it");
		}
		if (far_off) {
			return no(Refusal::TooFar, "It is too far away");
		}
		return no(Refusal::NoRoom, room ? "There is no way there" : "There is no room to stand there");
	}

	InteractionAnswer use(EntityId id, EntityId object, std::string_view name)
	{
		const auto status = game ? game->character_status(id) : std::nullopt;
		if (!status) {
			return no(Refusal::Unavailable, "Entity " + std::to_string(id) + " is no character that can do anything");
		}
		Actor& a = actors[id];
		a.last = begin(id, a, *status, object, name);
		return a.last;
	}
	InteractionAnswer begin(EntityId id, Actor& a, const CharacterStatus& status, EntityId object, std::string_view name)
	{
		if (scene.structure_revision() != structure) {
			look_round();
		}
		const Thing* thing = usable(object);
		const ObjectAction* action = thing ? thing->data->action(name) : nullptr;
		if (!action) {
			return no(Refusal::Unavailable, thing ? "It has no action " + named(name) : "There is nothing to use");
		}
		if (game->phase() != GamePhase::Playing || (setup.fallen && setup.fallen(id))) {
			return no(Refusal::Unavailable, "Not now");
		}
		if (action->kind == Kind::Take || action->kind == Kind::Put) {
			return no(Refusal::Unavailable, "Nothing can be taken or put down yet"); // Slice 3a.
		}
		const Channel channel = action->hands_only ? Channel::Hands : Channel::Body;
		if (channel == Channel::Hands ? a.hands.has_value() : !a.body.empty() && a.body.back().step != Step::Loop) {
			return no(Refusal::Busy, "Not while doing something else");
		}
		const auto from_here = [&](const ObjectAction& x) { return std::ranges::find(x.from, a.posture) != x.from.end(); };
		if (!from_here(*action)) {
			return no(Refusal::Unavailable, "Not while " + a.posture);
		}
		const bool standing = a.body.empty();
		// What comes first, if it can be done now; then the rest is looked at as it will be after it.
		const ObjectAction* first = action->first.empty() ? nullptr : thing->data->action(action->first);
		if (first && (channel == Channel::Hands || first->hands_only || !standing || !from_here(*first) || !meets(first->when, *thing, id))) {
			first = nullptr;
		}
		Activity t;
		t.object = object;
		t.data = thing->data;
		t.request = requests + 1;
		for (;;) {
			Thing later = *thing;
			if (first) {
				for (const auto& set : first->sets) {
					if (set.of == assets::ObjectSet::Of::Self) {
						(void)put_state(later, set.to.state, set.to.value);
					}
				}
			}
			if (!meets(action->when, later, id)) {
				return no(Refusal::Unavailable, "It cannot be done now");
			}
			if (in_use(object, *thing->data, *action, id) || (first && in_use(object, *thing->data, *first, id))) {
				return no(Refusal::InUse, "Somebody else is using it");
			}
			t.action = first ? first : action;
			t.then = first ? action : nullptr;
			t.stand = t.action->stand.size();
			if (channel == Channel::Hands || !standing) {
				break;
			}
			const auto found = find_stand(id, t, status.place);
			if (found) {
				break;
			}
			if (!first) {
				return found;
			}
			first = nullptr;
		}
		// From a posture the body stays where it is, or goes over to the point the action holds it at.
		if (!standing && channel == Channel::Body && !action->hold.empty()) {
			const auto hold = point(object, action->hold);
			if (!hold || flat(hold->at, a.place.feet) > longest_align) {
				return no(Refusal::TooFar, "It is too far away");
			}
		}
		if (channel == Channel::Hands || (!standing && action->hold.empty())) {
			const double most = action->reach.value_or(hand_reach);
			const auto far_off = [&](PVec3 at) { return flat(at, status.place.feet) > most; };
			bool any = false;
			for (const auto& hand : action->hands) {
				const auto p = point(object, hand.points[0]);
				any = true;
				if (!p || far_off(p->at)) {
					return no(Refusal::TooFar, "It is too far away");
				}
			}
			const auto world = scene.world_transform(object);
			if (!any && channel == Channel::Hands && (!world || far_off({float(world->matrix[12]), 0, float(world->matrix[14])}))) {
				return no(Refusal::TooFar, "It is too far away");
			}
		}
		if (t.then) {
			Activity second = t;
			second.action = t.then;
			if (!choose_hands(id, a, channel, second, double(status.place.feet.y))) {
				return no(Refusal::HandsFull, "The hands are full");
			}
		}
		if (!choose_hands(id, a, channel, t, double(status.place.feet.y))) {
			return no(Refusal::HandsFull, "The hands are full");
		}

		++requests;
		reserve_all(id, channel, t, *t.action);
		if (t.then) {
			reserve_all(id, channel, t, *t.then);
		}
		if (!a.busy()) {
			a.mortal = game->health(id).has_value();
		}
		const ObjectCharacter* person = character(id);
		a.legs = person && person->left_leg && setup.clip_seconds && setup.clip_seconds(id, person->left_leg->stand).value_or(0) > 0;
		a.fresh = true;
		if (channel == Channel::Hands) {
			a.hands = std::move(t);
			begin_enter(id, a, *a.hands, Channel::Hands);
		} else {
			a.body.push_back(std::move(t));
			if (!standing) {
				begin_align(id, a);
			}
		}
		return {};
	}

	// ---- The body ----

	void clip(InteractionPicture::Clip& of, const std::string& name, double blend, bool loop, bool mirrored = false)
	{
		of = {name, ++serials, blend, loop, mirrored, false};
	}
	void stand_still(EntityId id, Actor& a, double blend)
	{
		const ObjectCharacter* person = character(id);
		if (a.legs && person && person->left_leg) {
			clip(a.clip, person->left_leg->stand, blend, true);
		} else {
			a.clip = {};
		}
	}
	void tell(EntityId id, std::string_view text)
	{
		if (game && id == game->controlled()) {
			game->announce(text);
		}
	}

	static Activity* holder(Actor& a)
	{
		for (auto t = a.body.rbegin(); t != a.body.rend(); ++t) {
			if (!t->hold.empty() || t->stand < t->action->stand.size()) {
				return &*t;
			}
		}
		return nullptr;
	}
	// Where the action keeps the body now: its point, however it has moved since.
	std::optional<CharacterPlace> anchor(EntityId id, const Actor& a) const
	{
		const Activity* t = holder(const_cast<Actor&>(a));
		if (!t) {
			return std::nullopt;
		}
		if (t->hold.empty()) {
			const auto p = point(t->object, t->action->stand[t->stand]);
			if (!p) {
				return std::nullopt;
			}
			CharacterPlace place{{p->at.x, float(a.floor), p->at.z}, a.began.facing};
			if (p->rotation) {
				place.facing = facing_of(*p->rotation);
			} else if (const auto other = on_floor(t->object, *t->action, t->action->stand[t->stand], id)) {
				place.facing = other->facing;
			}
			return place;
		}
		const auto p = point(t->hold_object, t->hold);
		if (!p) {
			return std::nullopt;
		}
		CharacterPlace place{{p->at.x, float(a.floor + (double(p->at.y) - a.floor) * a.raised), p->at.z}, a.place.facing};
		if (p->rotation) {
			place.facing = facing_of(*p->rotation);
		} else if (t->stand < t->action->stand.size()) {
			if (const auto stand = on_floor(t->object, *t->action, t->action->stand[t->stand], id)) {
				place.facing = stand->facing;
			}
		}
		return place;
	}

	// A way of the held body to its anchor, or out to where it is let go: eased at both ends, turning meanwhile.
	void start_glide(EntityId id, Actor& a, const CharacterPlace& to, bool outwards, std::optional<PVec3> by = std::nullopt)
	{
		Glide g;
		g.from = a.place;
		g.outwards = outwards;
		g.by_stand = by.has_value();
		const double first = by ? flat(a.place.feet, *by) : 0;
		const double way = by ? first + flat(*by, to.feet) : std::hypot(flat(a.place.feet, to.feet), double(to.feet.y) - double(a.place.feet.y));
		const double angle = std::abs(shorter(to.facing - a.place.facing));
		// Eased, the fastest is half as fast again as the mean.
		g.move = way > 0.005 ? std::max(6, int(std::ceil(1.5 * way / glide_speed * tick_rate))) : 0;
		g.turn = angle > 0.5 * degree ? std::max(6, int(std::ceil(1.5 * angle / ((id == game->player() ? glide_view_turn : glide_turn) * degree) * tick_rate))) : 0;
		if (by && angle > 20 * degree) {
			// Turned before it goes from the point to stand on to the one that holds it: a foot set down on the way with its heel
			// to a chair would be in the chair's leg.
			int there = 0;
			while (there < g.move && way * ease(double(there) / g.move) < first) {
				++there;
			}
			g.wait = std::max(0, g.turn - there);
		}
		a.glide = g;
	}
	CharacterPlace gliding(EntityId id, const Actor& a, int later) const
	{
		const Glide& g = a.glide;
		const Activity* t = a.body.empty() ? nullptr : &a.body.back();
		const auto goal = g.outwards && t && t->to ? t->to : anchor(id, a);
		if (!goal) {
			return a.place;
		}
		const int n = g.n + later;
		if (n >= g.ticks()) {
			return *goal;
		}
		CharacterPlace out;
		const double t_way = g.move ? ease(double(n - g.wait) / g.move) : 1, t_turn = g.turn ? ease(double(n) / g.turn) : 1;
		out.facing = shorter(g.from.facing + shorter(goal->facing - g.from.facing) * t_turn);
		const auto by = g.by_stand && t && t->stand < t->action->stand.size() ? point(t->object, t->action->stand[t->stand]) : std::nullopt;
		if (!by) {
			out.feet = mix(g.from.feet, goal->feet, t_way);
			return out;
		}
		const double first = flat(g.from.feet, by->at), second = flat(by->at, goal->feet), whole = first + second;
		const auto along = [&](double s) {
			return s <= first ? mix(g.from.feet, by->at, first > 0 ? s / first : 1) : mix(by->at, goal->feet, second > 0 ? (s - first) / second : 1);
		};
		// The mean of the way a little before and after: a bend in place of a corner.
		const double s = whole * t_way, wide = std::min({round_corner, s, whole - s});
		const PVec3 p = along(s - wide), q = along(s), r = along(s + wide);
		out.feet = {(p.x + q.x + r.x) / 3, float(double(g.from.feet.y) + (double(goal->feet.y) - double(g.from.feet.y)) * t_way), (p.z + q.z + r.z) / 3};
		return out;
	}

	// Puts the held body where it is to be in this tick.
	void send(EntityId id, Actor& a)
	{
		if (!a.held) {
			return;
		}
		if (!a.glide.done()) {
			++a.glide.n;
			a.place = gliding(id, a, 0);
		} else if (const auto t = a.body.empty() ? nullptr : &a.body.back(); a.glide.outwards && t && t->to) {
			a.place = *t->to;
		} else if (const auto now = anchor(id, a); now && !(t && t->step == Step::Leave && t->out != Out::Clip)) {
			a.place = *now;
		}
		const double wanted = a.legs && a.posture == "standing" && a.glide.ticks() - a.glide.n > 10 ? knees : 0;
		a.dip += std::clamp(wanted - a.dip, -knees_rate, knees_rate);
		put(id, a);
		if (id == game->player() && a.posture != "standing") {
			look(id, a);
		}
	}
	void put(EntityId id, Actor& a)
	{
		constexpr double at_once = std::numeric_limits<double>::infinity();
		CharacterPlace p = a.place;
		p.feet.y -= float(a.dip);
		(void)game->step_character(id, p, at_once, at_once);
	}
	// How somebody in a posture sees.
	void look(EntityId id, Actor& a)
	{
		const ObjectCharacter* person = character(id);
		const auto* posture = person ? [&]() -> const ObjectCharacter::Posture* {
			const auto found = std::ranges::find(person->postures, a.posture, &ObjectCharacter::Posture::name);
			return found == person->postures.end() ? nullptr : &*found;
		}() : nullptr;
		if (!posture) {
			(void)game->set_character_view(id, std::nullopt);
			return;
		}
		CharacterView view;
		view.height = posture->camera;
		const Activity* t = holder(a);
		if (const auto eye = t && id == game->player() ? point(t->hold_object ? t->hold_object : t->object, "eye") : std::nullopt) {
			view.eye = eye->at;
		}
		view.yaw_limit = posture->cone;
		view.pitch_min = -posture->pitch;
		view.pitch_max = posture->pitch;
		(void)game->set_character_view(id, view);
	}

	void begin_align(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		t.step = Step::Align;
		t.n = 0;
		const auto stand = t.stand < t.action->stand.size() ? on_floor(t.object, *t.action, t.action->stand[t.stand], id) : std::nullopt;
		if (!t.action->hold.empty()) {
			t.hold_object = t.object;
			t.hold = t.action->hold;
		}
		if (!a.held) {
			if (const auto held = game->hold_character(id); !held) {
				problem(id, held.error().message);
				(void)game->stop_walking(id);
				broken_off(id, a, Refusal::Unavailable, "Not now");
				return;
			}
			a.held = true;
			a.place = game->character_status(id)->place;
			a.floor = stand ? double(stand->feet.y) : double(a.place.feet.y);
			a.raised = 0;
			stand_still(id, a, 0.2);
		} else {
			a.raised = 1; // From a posture it goes straight to the height of the next.
		}
		a.began = a.place;
		const auto hold = t.hold.empty() ? std::nullopt : point(t.hold_object, t.hold);
		a.rise = hold ? double(hold->at.y) - a.floor : t.hold.empty() ? 0 : a.rise;
		const auto to = anchor(id, a);
		a.glide = {};
		if (to && (!t.hold.empty() || stand)) {
			start_glide(id, a, *to, false, stand && !t.hold.empty() ? std::optional(stand->feet) : std::nullopt);
		}
	}

	void approach(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		const auto status = game->character_status(id);
		const auto stand = on_floor(t.object, *t.action, t.action->stand[t.stand], id);
		if (!stand) {
			broken_off(id, a, Refusal::NoRoom, "There is no room to stand there");
			return;
		}
		const PVec3 feet = status->place.feet;
		const double left = flat(feet, stand->feet);
		const bool there = t.way.size() == 1 && status->control == CharacterControl::Guided && status->arrived;
		if (there || (left <= take_within && ways.clear(id, feet, stand->feet))) {
			begin_align(id, a);
			return;
		}
		// Long enough for the way there is, however slowly the character walks: half as long again as it takes without a stop.
		const auto seconds_for = [&](double metres) { return std::max(guide_most_seconds, 1.5 * metres / std::max(status->speed, 0.1) + 1); };
		if (!t.walking) {
			double metres = 0;
			for (std::size_t i = 0; i < t.way.size(); ++i) {
				metres += flat(i ? t.way[i - 1] : feet, t.way[i]);
			}
			t.walk_ticks = in_ticks(seconds_for(metres));
		}
		if ((t.walking && status->control != CharacterControl::Guided) || t.n > t.walk_ticks) {
			(void)game->stop_walking(id);
			broken_off(id, a, Refusal::Blocked, "Something is in the way");
			return;
		}
		bool changed = !t.walking;
		if (flat(t.way.back(), stand->feet) > 0.01) {
			t.way.back() = stand->feet; // It moved.
			changed = true;
		}
		while (t.way.size() > 1 && (flat(feet, t.way[0]) <= guide_reach || ways.clear(id, feet, t.way[1]))) {
			t.way.erase(t.way.begin());
			changed = true;
		}
		if (changed) {
			PVec3 to = t.way[0];
			if (t.way.size() > 1) {
				to.y = feet.y;
			}
			if (const auto walks = game->walk_character_to(id, to, seconds_for(flat(feet, to))); !walks) {
				problem(id, walks.error().message);
				broken_off(id, a, Refusal::Unavailable, "Not now");
				return;
			}
			t.walking = true;
		}
		++t.n;
	}

	// What Enter plays and how long it takes. The grips were chosen before; the clip goes by how high they are now.
	void begin_enter(EntityId id, Actor& a, Activity& t, Channel channel)
	{
		t.step = Step::Enter;
		t.n = 0;
		t.made.assign(t.action->sets.size(), false);
		t.said = t.action->say.empty();
		t.parts_at = ticks;
		t.touch = grab_ticks;
		t.clip.clear();
		t.length = 0;
		const auto status = game->character_status(id);
		if (t.action->enter_reach) {
			const std::string& grip = t.grips[0].empty() ? t.grips[1] : t.grips[0];
			const auto* reach = grip.empty() ? nullptr : reach_for(id, t.object, grip, status ? double(status->place.feet.y) : a.floor);
			if (reach) {
				t.clip = reach->clip;
				t.touch = in_ticks(reach->touch);
				t.length = ticks_of(id, reach->clip, id, reach->name);
			} else {
				t.length = in_ticks(missing_clip_seconds);
			}
			t.length = std::max(t.length, t.touch);
		} else if (!t.action->enter.empty()) {
			t.clip = t.action->enter;
			t.length = ticks_of(id, t.clip, t.object, t.action->id);
		}
		for (const auto& set : t.action->sets) {
			t.length = std::max(t.length, moment(t, set.at));
		}
		for (const auto& hand : t.action->hands) {
			if (hand.times) {
				t.length = std::max(t.length, in_ticks((*hand.times)[1]));
			}
		}
		if (!t.clip.empty()) {
			clip(channel == Channel::Body ? a.clip : a.upper, t.clip, t.action->enter_reach ? 0.2 : 0.25, false, t.mirrored);
		}
		a.grip_serial = {++serials, ++serials};
	}
	static int moment(const Activity& t, const assets::ObjectMoment& at) { return at.touch ? t.touch : in_ticks(at.seconds); }

	void begin_body_enter(EntityId id, Actor& a)
	{
		if (a.body.size() > 1 && a.body.back().action->kind == Kind::Stay) {
			// From one posture to the next: the new point was reserved before the old one is given back here.
			Activity& old = a.body.front();
			Activity& next = a.body.back();
			if (next.hold.empty()) {
				next.hold = old.hold;
				next.hold_object = old.hold_object;
				if (!old.hold.empty()) {
					reserve(id, Channel::Body, next, InteractionReservation::What::Point, old.hold, old.hold_object);
				}
			}
			(void)make_after(old);
			release(a, old.request);
		}
		Activity& t = a.body.back();
		if (t.action->kind == Kind::Stay) {
			a.posture = t.action->posture.empty() ? "standing" : t.action->posture;
			look(id, a);
			drop_hands_out_of_posture(id, a);
		}
		begin_enter(id, a, t, Channel::Body);
	}
	void drop_hands_out_of_posture(EntityId id, Actor& a)
	{
		if (a.hands && std::ranges::find(a.hands->action->from, a.posture) == a.hands->action->from.end()) {
			leave_hands(id, a, true);
		}
	}

	// One tick of what is done at its times. True once it is over.
	bool enter(EntityId id, Activity& t, InteractionPicture::Clip& shown)
	{
		for (std::size_t i = 0; i < t.action->sets.size(); ++i) {
			const auto& set = t.action->sets[i];
			if (!t.made[i] && moment(t, set.at) <= t.n) {
				t.made[i] = true;
				if (set.of != assets::ObjectSet::Of::Held) {
					t.parts_at = std::max(t.parts_at, change(set.of == assets::ObjectSet::Of::Self ? t.object : id, set.to));
				}
			}
		}
		if (!t.said && t.n >= (t.action->enter_reach ? t.touch : 0)) {
			t.said = true;
			tell(id, t.action->say);
		}
		const bool arrived = ticks >= t.parts_at;
		shown.stopped = t.action->enter_reach && t.n >= t.touch && !arrived;
		const bool all = arrived && t.said && std::ranges::all_of(t.made, [](bool made) { return made; });
		if (all && (t.n >= t.length || (t.leave_asked && t.action->kind != Kind::Stay))) {
			return true;
		}
		++t.n;
		return false;
	}

	void begin_loop(Activity& t, InteractionPicture::Clip& shown)
	{
		t.step = Step::Loop;
		t.n = 0;
		if (!t.action->loop.empty()) {
			clip(shown, t.action->loop, 0.3, true);
		} else if (shown.name != t.clip || t.clip.empty()) {
			shown = {};
		}
	}

	// An action on top of a posture is over: the body goes back to the posture's own point.
	void back_to_posture(EntityId id, Actor& a)
	{
		const std::uint64_t request = a.body.back().request;
		const bool moved = !a.body.back().hold.empty();
		release(a, request);
		Activity& t = a.body.back();
		if (!t.action->loop.empty()) {
			clip(a.clip, t.action->loop, 0.3, true);
		} else {
			stand_still(id, a, 0.3);
		}
		const auto hold = point(t.hold_object, t.hold);
		a.rise = hold ? double(hold->at.y) - a.floor : 0;
		if (const auto to = moved ? anchor(id, a) : std::nullopt) {
			start_glide(id, a, *to, false);
		}
	}

	// ---- Getting free ----

	// A `stay` that was begun is over, however it ends: its `after`, once. Gives the tick in which the last part arrives.
	std::uint64_t make_after(const Activity& t)
	{
		std::uint64_t arrive = ticks;
		if (t.action->kind == Kind::Stay && (t.step == Step::Enter || t.step == Step::Loop)) {
			for (const auto& after : t.action->after) {
				arrive = std::max(arrive, change(t.object, after));
			}
		}
		return arrive;
	}

	// Before or while it is held on the way: the character is free at once where it has room, else after a step to where it has.
	void broken_off(EntityId id, Actor& a, Refusal why, std::string text)
	{
		a.last = no(why, text);
		if (why == Refusal::Blocked || why == Refusal::NoRoom || why == Refusal::InUse || why == Refusal::TooFar) {
			tell(id, text);
		}
		if (a.body.size() > 1) {
			back_to_posture(id, a);
			return;
		}
		a.body.back().cancelled = true;
		a.body.back().then = nullptr;
		if (!a.held) {
			(void)game->stop_walking(id);
			release(a, a.body.back().request);
			return;
		}
		go_out(id, a, 0);
	}

	bool fits(EntityId id, const CharacterPlace& place) const { return game->character_fits(id, place); }
	std::optional<CharacterPlace> free_exit(EntityId id, const Activity& t) const
	{
		for (const std::string& name : t.action->exit) {
			if (const auto place = on_floor(t.object, *t.action, name, id); place && fits(id, *place)) {
				return place;
			}
		}
		return std::nullopt;
	}
	// The nearest place with room that is not on the other side of a wall, looked for in a fixed order.
	std::optional<CharacterPlace> nearest_free(EntityId id, const Actor& a) const
	{
		physics::RaycastFilter others;
		others.ignore = id;
		for (int ring = 0; ring <= 20; ++ring) {
			for (int k = 0; k < (ring ? 16 : 1); ++k) {
				// From straight ahead round to both sides in turn.
				const double angle = a.place.facing + (k % 2 ? 1 : -1) * double((k + 1) / 2) * whole_turn / 16, away = 0.1 * ring;
				const PVec3 at{float(double(a.place.feet.x) + std::sin(angle) * away), float(a.floor), float(double(a.place.feet.z) + std::cos(angle) * away)};
				const auto floor = floor_under(at, id);
				if (!floor || std::abs(*floor - a.floor) > level) {
					continue;
				}
				const CharacterPlace place{{at.x, float(*floor), at.z}, a.place.facing};
				if (!fits(id, place)) {
					continue;
				}
				if (ring && physics.raycast({a.place.feet.x, float(a.floor + 1.3), a.place.feet.z}, {float(std::sin(angle)), 0, float(std::cos(angle))}, float(away), others)) {
					continue;
				}
				return place;
			}
		}
		return std::nullopt;
	}
	std::optional<CharacterPlace> way_out(EntityId id, const Actor& a) const
	{
		const Activity& t = a.body.back();
		CharacterPlace here = a.place;
		here.feet.y = float(a.floor);
		if (!t.gone) {
			if (t.action->kind == Kind::Stay && !t.cancelled) {
				if (const auto exit = free_exit(id, t)) {
					return exit;
				}
			}
			if (fits(id, here)) {
				return here;
			}
			if (t.stand < t.action->stand.size()) {
				if (const auto stand = on_floor(t.object, *t.action, t.action->stand[t.stand], id); stand && fits(id, *stand)) {
					return CharacterPlace{stand->feet, a.place.facing};
				}
			}
			if (fits(id, a.began)) {
				return a.began;
			}
		}
		if (const auto near_by = nearest_free(id, a)) {
			return near_by;
		}
		return fits(id, a.began) ? std::optional(a.began) : std::nullopt;
	}

	// Steps to where there is room and lets go there. `settle`: ticks to stand still before that.
	void go_out(EntityId id, Actor& a, int settle)
	{
		Activity& t = a.body.back();
		if (t.step != Step::Leave) {
			t.step = Step::Leave;
			t.n = 0;
		}
		const bool sat = a.posture != "standing";
		if (sat) {
			a.posture = "standing";
			(void)game->set_character_view(id, std::nullopt);
			drop_hands_out_of_posture(id, a);
		}
		t.grips = {};
		t.to = way_out(id, a);
		t.length = settle;
		if (!t.to) {
			t.out = Out::Settle; // Nowhere yet: it stays where it is, and is looked for again.
			t.n = 1;
			a.glide = {};
			return;
		}
		start_glide(id, a, *t.to, true);
		if (a.glide.done()) {
			a.glide = {};
			a.glide.outwards = true;
			begin_settle(id, a);
			if (settle == 0) {
				let_go(id, a);
			}
			return;
		}
		t.out = Out::Walk;
		if (t.length == 0) {
			t.length = 1;
		}
		if (sat || t.cancelled || t.gone) {
			stand_still(id, a, 0.3);
		}
	}
	void begin_settle(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		t.out = Out::Settle;
		t.n = 0;
		stand_still(id, a, 0.3);
	}
	void let_go(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		if (a.dip > 0) {
			// The knees straight first: with the feet in the floor there is no room.
			a.dip = 0;
			put(id, a);
			return;
		}
		if (t.to && game->release_character(id)) {
			over(id, a);
			return;
		}
		// Something came there meanwhile, or there was nowhere: looked for again, twice a second.
		if (t.n % 30 == 0) {
			if (t.n > 0 && t.n % 120 == 0) {
				tell(id, "No room here");
			}
			if (const auto to = way_out(id, a)) {
				t.to = to;
				start_glide(id, a, *to, true);
				if (!a.glide.done()) {
					t.out = Out::Walk;
				} else {
					a.glide.outwards = true;
				}
			}
		}
	}
	// The body is free again. What it did first may only have been that.
	void over(EntityId id, Actor& a)
	{
		Activity t = std::move(a.body.back());
		release(a, t.request);
		if (!t.then || t.leave_asked || t.cancelled || t.gone) {
			if (t.then && !t.gone) {
				a.last = no(Refusal::Cancelled, ""); // What was asked for was not done, only its `first`.
			}
			return;
		}
		// What the second half needs was reserved with the first; nobody can have come between.
		const auto status = game->character_status(id);
		if (!status) {
			return;
		}
		const bool let_go_before = a.let_go;
		Activity next;
		next.request = ++requests;
		next.object = t.object;
		next.data = t.data;
		next.action = t.then;
		next.stand = next.action->stand.size();
		const Thing* thing = usable(t.object);
		auto answer = !thing || !meets(next.action->when, *thing, id) ? no(Refusal::Unavailable, "It cannot be done now") : find_stand(id, next, status->place);
		if (answer && !choose_hands(id, a, Channel::Body, next, double(status->place.feet.y))) {
			answer = no(Refusal::HandsFull, "The hands are full");
		}
		a.last = answer;
		if (!answer) {
			tell(id, answer.text);
			return;
		}
		reserve_all(id, Channel::Body, next, *next.action);
		a.body.push_back(std::move(next));
		a.let_go = let_go_before;
	}

	// Leaves the posture in the way the file says; false when there is no room, and then it stays.
	bool leave_posture(EntityId id, Actor& a, bool with_clip)
	{
		Activity& t = a.body.back();
		const auto exit = free_exit(id, t);
		if (!exit) {
			a.last = no(Refusal::NoRoom, "No room to get up");
			tell(id, a.last.text);
			t.leave_asked = false;
			return false;
		}
		t.parts_at = make_after(t);
		t.leave_asked = true;
		t.step = Step::Leave;
		t.n = 0;
		t.grips = {};
		(void)game->set_character_view(id, std::nullopt);
		if (!with_clip) {
			go_out(id, a, a.legs ? settle_seat : 0);
			return true;
		}
		t.to = exit;
		t.out = Out::Clip;
		t.length = 0;
		if (!t.action->leave.empty()) {
			t.length = ticks_of(id, t.action->leave, t.object, t.action->id);
			clip(a.clip, t.action->leave, 0.15, false);
		} else {
			stand_still(id, a, 0.3);
		}
		return true;
	}

	void leave_step(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		switch (t.out) {
		case Out::Clip:
			if (a.glide.done()) {
				a.raised = t.length ? 1 - ease((double(t.n + 1) / t.length - down_from) / down_for) : a.raised;
			}
			if (t.n >= t.length - 1 && ticks >= t.parts_at) {
				go_out(id, a, a.legs ? settle_seat : 0);
				return;
			}
			break;
		case Out::Walk:
			if (a.glide.done()) {
				const int settle = t.length;
				begin_settle(id, a);
				t.length = settle;
				return;
			}
			break;
		case Out::Settle:
			// Who walks on need not stand still; but a thumb that has rested on the stick since before the request does not say so.
			if (t.n >= t.length || (a.pushing && (!t.then || t.leave_asked))) {
				let_go(id, a);
				if (a.body.empty() || a.body.back().step != Step::Leave) {
					return;
				}
			}
			break;
		}
		++a.body.back().n;
	}

	// ---- The hands ----

	void leave_hands(EntityId id, Actor& a, bool at_once)
	{
		Activity& t = *a.hands;
		t.grips = {};
		t.parts_at = make_after(t);
		if (at_once || t.action->leave.empty()) {
			release(a, t.request);
			return;
		}
		t.leave_asked = true;
		t.step = Step::Leave;
		t.n = 0;
		t.length = ticks_of(id, t.action->leave, t.object, t.action->id);
		clip(a.upper, t.action->leave, 0.2, false);
	}
	void hands_tick(EntityId id, Actor& a)
	{
		Activity& t = *a.hands;
		if (!there(t)) {
			a.last = no(Refusal::Cancelled, "It is gone");
			t.gone = true;
			leave_hands(id, a, true);
			return;
		}
		switch (t.step) {
		case Step::Enter:
			if (enter(id, t, a.upper)) {
				if (t.action->kind != Kind::Stay) {
					release(a, t.request);
				} else if (t.leave_asked) {
					leave_hands(id, a, false);
				} else {
					begin_loop(t, a.upper);
				}
			}
			break;
		case Step::Loop:
			++t.n;
			// Walked away from it without a new push.
			if (const auto status = game->character_status(id); status && !t.action->hands.empty()) {
				const auto p = point(t.object, t.action->hands[0].points[0]);
				if (p && flat(p->at, status->place.feet) > t.action->reach.value_or(hand_reach) + 0.3) {
					leave_hands(id, a, false);
				}
			}
			break;
		case Step::Leave:
			if (t.n >= t.length && ticks >= t.parts_at) {
				release(a, t.request);
			} else {
				++t.n;
			}
			break;
		default:
			break;
		}
	}

	// ---- What interrupts it ----

	// Whether the object and the points the action goes by are still there.
	bool there(const Activity& t) const
	{
		if (!usable(t.object) || !scene.contains(t.object)) {
			return false;
		}
		if (!t.hold.empty() && !point(t.hold_object, t.hold)) {
			return false;
		}
		if (t.step == Step::Loop || t.step == Step::Leave) {
			return true;
		}
		return (t.stand >= t.action->stand.size() || point(t.object, t.action->stand[t.stand])) &&
			std::ranges::all_of(t.grips, [&](const std::string& grip) { return grip.empty() || point(t.object, grip); });
	}
	void thing_gone(EntityId id, Actor& a, std::size_t which)
	{
		a.last = no(Refusal::Cancelled, "It is gone");
		if (which + 1 < a.body.size()) {
			release(a, a.body.back().request); // On top of a posture whose own thing is gone.
		} else if (a.body.size() > 1) {
			back_to_posture(id, a);
			return;
		}
		Activity& t = a.body.back();
		(void)make_after(t);
		t.gone = true;
		t.then = nullptr;
		if (!a.held) {
			(void)game->stop_walking(id);
			release(a, t.request);
			return;
		}
		go_out(id, a, a.legs ? settle_step : 0);
	}

	bool leave(EntityId id)
	{
		const auto found = actors.find(id);
		if (found == actors.end()) {
			return false;
		}
		Actor& a = found->second;
		std::uint64_t newest = a.hands && a.hands->action->kind == Kind::Stay ? a.hands->request : 0;
		for (const Activity& t : a.body) {
			if (t.action->kind == Kind::Stay || (t.then && t.then->kind == Kind::Stay)) {
				newest = std::max(newest, t.request);
			}
		}
		bool any = false;
		if (!a.body.empty()) {
			Activity& t = a.body.back();
			if (t.step == Step::Approach || t.step == Step::Align) {
				broken_off(id, a, Refusal::Cancelled, "");
				any = true;
			} else if (t.step == Step::Enter && !t.leave_asked) {
				t.leave_asked = any = true;
			} else if (t.step == Step::Loop && t.request == newest) {
				(void)leave_posture(id, a, true);
				any = true;
			} else if (t.step == Step::Leave && t.then && !t.leave_asked) {
				t.leave_asked = any = true; // A `first` that is done: what comes after it is not begun.
			}
		}
		if (a.hands) {
			Activity& t = *a.hands;
			if (t.step == Step::Enter && !t.leave_asked) {
				t.leave_asked = any = true;
			} else if (t.step == Step::Loop && t.request == newest) {
				leave_hands(id, a, false);
				any = true;
			}
		}
		return any;
	}

	bool cancel(EntityId id)
	{
		const auto found = actors.find(id);
		if (found == actors.end() || !found->second.busy()) {
			return false;
		}
		Actor& a = found->second;
		// What is on its way out already goes on, and was not broken off.
		if ((a.hands && a.hands->step != Step::Leave) || a.body.size() > 1 || (!a.body.empty() && (a.body.back().step != Step::Leave || a.body.back().then))) {
			a.last = no(Refusal::Cancelled, "");
		}
		if (a.hands && a.hands->step != Step::Leave) {
			leave_hands(id, a, a.hands->step == Step::Enter);
		}
		if (a.body.size() > 1) {
			release(a, a.body.back().request);
			Activity& t = a.body.back();
			if (const auto to = anchor(id, a); to && !leave_posture(id, a, true)) {
				begin_loop(t, a.clip);
				start_glide(id, a, *to, false);
			}
			return true;
		}
		if (a.body.empty()) {
			return true;
		}
		Activity& t = a.body.back();
		switch (t.step) {
		case Step::Approach:
		case Step::Align:
			broken_off(id, a, Refusal::Cancelled, "");
			break;
		case Step::Enter:
			t.then = nullptr;
			if (t.action->kind != Kind::Stay) {
				t.cancelled = true;
				go_out(id, a, 0);
			} else if (!leave_posture(id, a, false)) {
				begin_loop(t, a.clip);
				a.raised = 1;
				if (const auto to = anchor(id, a)) {
					start_glide(id, a, *to, false);
				}
			}
			break;
		case Step::Loop:
			(void)leave_posture(id, a, true);
			break;
		case Step::Leave:
			t.then = nullptr;
			break;
		default:
			break;
		}
		return true;
	}

	void lost(EntityId id)
	{
		const auto found = actors.find(id);
		if (found == actors.end() || !found->second.busy()) {
			return;
		}
		Actor& a = found->second;
		while (!a.body.empty()) {
			(void)make_after(a.body.back());
			release(a, a.body.back().request);
		}
		if (a.hands) {
			(void)make_after(*a.hands);
			release(a, a.hands->request);
		}
		if (game) {
			(void)game->drop_character(id);
		}
		a.last = no(Refusal::Cancelled, "");
	}
	bool dead(EntityId id, const Actor& a) const
	{
		const auto health = a.mortal ? game->health(id) : std::optional(1.0);
		return !health || *health <= 0;
	}

	// ---- The tick ----

	void tick(const InputFrame& input)
	{
		++ticks;
		if (scene.structure_revision() != structure) {
			look_round();
		}
		if (!game) {
			return;
		}
		const EntityId person = game->controlled();
		const double push = std::hypot(input.forward(), input.right());
		std::erase_if(actors, [&](const auto& entry) { return !entry.second.busy() && !scene.contains(entry.first); });
		for (auto& [id, a] : actors) {
			if (!a.busy()) {
				continue;
			}
			const auto status = scene.contains(id) ? game->character_status(id) : std::nullopt;
			if (!status || (setup.fallen && setup.fallen(id)) || dead(id, a) || (a.held && status->control != CharacterControl::Held)) {
				lost(id);
				continue;
			}
			a.pushing = id == person && push > 0.5;
			if (std::exchange(a.fresh, false)) {
				a.let_go = push < 0.2; // Only a push begun after the request counts.
			} else if (id == person) {
				if (push < 0.2) {
					a.let_go = true;
				} else if (a.pushing && a.let_go) {
					a.let_go = false;
					(void)leave(id);
				}
			}
			if (!a.body.empty()) {
				body_tick(id, a);
			}
			if (a.hands) {
				hands_tick(id, a);
			}
			send(id, a);
		}
	}
	void body_tick(EntityId id, Actor& a)
	{
		for (std::size_t i = 0; i < a.body.size(); ++i) {
			if (!a.body[i].gone && !there(a.body[i])) {
				thing_gone(id, a, i);
				if (a.body.empty()) {
					return;
				}
				break;
			}
		}
		Activity& t = a.body.back();
		switch (t.step) {
		case Step::Approach:
			approach(id, a);
			break;
		case Step::Align:
			++t.n;
			if (a.glide.done() && t.n >= a.glide.ticks() + (a.legs && a.glide.ticks() ? settle_step : 0)) {
				begin_body_enter(id, a);
			}
			break;
		case Step::Enter: {
			if (!t.hold.empty() && a.raised < 1) {
				a.raised = t.length ? ease((double(t.n + 1) / t.length - up_from) / up_for) : 1;
			}
			if (!enter(id, t, a.clip)) {
				break;
			}
			a.raised = 1;
			if (a.body.size() > 1) {
				back_to_posture(id, a);
			} else if (t.action->kind != Kind::Stay) {
				go_out(id, a, a.legs ? (t.hold.empty() ? settle_still : settle_step) : 0);
			} else {
				begin_loop(t, a.clip);
				if (t.leave_asked) {
					(void)leave_posture(id, a, true);
				}
			}
			break;
		}
		case Step::Loop:
			++t.n;
			break;
		case Step::Leave:
			leave_step(id, a);
			break;
		default:
			break;
		}
	}

	// ---- What there is to see ----

	InteractionActivity activity(const Activity& t) const
	{
		InteractionActivity out;
		out.object = t.object;
		if (const auto thing = things.find(t.object); thing != things.end()) {
			out.key = thing->second.key;
		}
		out.action = t.action->id;
		out.step = t.step;
		out.ticks = std::uint64_t(std::max(t.n, 0));
		out.leaving = t.leave_asked || t.cancelled || t.gone;
		return out;
	}
	InteractionActor actor(EntityId id, const Actor& a) const
	{
		InteractionActor out;
		out.entity = id;
		out.posture = a.posture;
		if (!a.body.empty()) {
			out.body = activity(a.body.back());
		}
		if (a.hands) {
			out.hands = activity(*a.hands);
		}
		out.last = a.last;
		return out;
	}

	void grips_of(const Actor& a, const Activity& t, InteractionPicture& out) const
	{
		if (t.step != Step::Enter && t.step != Step::Loop) {
			return;
		}
		bool any = false;
		for (std::size_t h = 0; h < 2; ++h) {
			if (t.grips[h].empty()) {
				continue;
			}
			std::optional<std::array<double, 2>> times;
			for (const auto& hand : t.action->hands) {
				if (std::ranges::find(hand.points, t.grips[h]) != hand.points.end()) {
					times = hand.times;
				}
			}
			bool on = true;
			if (times) {
				on = t.step == Step::Enter && t.n >= in_ticks((*times)[0]) && t.n < in_ticks((*times)[1]);
			} else if (t.action->kind != Kind::Stay && t.action->enter_reach) {
				on = t.n >= t.touch - grab_ticks && (t.n <= t.touch + 2 || ticks < t.parts_at);
			}
			const auto p = on ? point(t.object, t.grips[h]) : std::nullopt;
			if (!p) {
				continue;
			}
			any = true;
			out.hands[h] = {true, true, a.grip_serial[h], p->at, p->rotation};
		}
		// The other hand stays at the side: a reaching clip swings it behind the back.
		if (any && t.action->enter_reach) {
			for (std::size_t h = 0; h < 2; ++h) {
				if (!out.hands[h].on) {
					out.hands[h] = {true, false, a.grip_serial[h], {}, std::nullopt};
				}
			}
		}
	}
};

bool Interactions::wanted(const Scene& scene) { return !scene.with<InteractComponent>().empty(); }
Interactions::Interactions(Scene& scene, physics::ScenePhysics& physics, Game* game, InteractionSetup setup)
	: impl_(std::make_unique<Impl>(scene, physics, game, std::move(setup)))
{
}
Interactions::~Interactions() = default;

InteractionAnswer Interactions::use(EntityId actor, EntityId object, std::string_view action) { return impl_->use(actor, object, action); }
bool Interactions::leave(EntityId actor) { return impl_->leave(actor); }
bool Interactions::cancel(EntityId actor) { return impl_->cancel(actor); }
void Interactions::lost(EntityId actor) { impl_->lost(actor); }
void Interactions::tick(const InputFrame& input) { impl_->tick(input); }
void Interactions::after_tick()
{
	if (!impl_->game) {
		return;
	}
	for (const EntityId dead : impl_->game->deaths()) {
		impl_->lost(dead);
	}
}

EntityId Interactions::find(std::string_view key) const
{
	if (key.empty()) {
		return 0;
	}
	const EntityId id = impl_->scene.find_by_key(key);
	return impl_->things.contains(id) ? id : 0;
}
std::vector<EntityId> Interactions::objects() const
{
	std::vector<EntityId> out;
	for (const auto& [id, thing] : impl_->things) {
		if (!thing.data || !thing.data->character) {
			out.push_back(id);
		}
	}
	return out;
}
std::shared_ptr<const ObjectData> Interactions::data(EntityId entity) const
{
	const auto found = impl_->things.find(entity);
	return found == impl_->things.end() ? nullptr : found->second.data;
}
std::optional<std::string> Interactions::state(EntityId entity, std::string_view name) const
{
	const auto* thing = impl_->usable(entity);
	return thing ? Impl::value(*thing, name) : std::nullopt;
}
bool Interactions::set_state(EntityId entity, std::string_view name, std::string_view value)
{
	const auto found = impl_->things.find(entity);
	return found != impl_->things.end() && found->second.data && Impl::put_state(found->second, name, value);
}
std::vector<InteractionActor> Interactions::actors() const
{
	std::vector<InteractionActor> out;
	for (const auto& [id, a] : impl_->actors) {
		if (a.busy() || !a.last) {
			out.push_back(impl_->actor(id, a));
		}
	}
	return out;
}
InteractionActor Interactions::actor(EntityId entity) const
{
	const auto found = impl_->actors.find(entity);
	if (found != impl_->actors.end()) {
		return impl_->actor(entity, found->second);
	}
	InteractionActor nobody;
	nobody.entity = entity;
	return nobody;
}
const std::vector<InteractionReservation>& Interactions::reservations() const noexcept { return impl_->reserved; }
std::vector<std::string> Interactions::take_problems() { return std::exchange(impl_->problems, {}); }

InteractionPicture Interactions::picture(EntityId actor) const
{
	InteractionPicture out;
	const auto found = impl_->actors.find(actor);
	if (found == impl_->actors.end()) {
		return out;
	}
	const auto& a = found->second;
	out.held = a.held;
	out.body = a.clip;
	out.upper = a.upper;
	out.place = a.place;
	out.dip = a.dip;
	out.raised = a.held ? a.raised : 0;
	out.rise = a.rise;
	out.standing = a.posture == "standing";
	for (const auto& t : a.body) {
		impl_->grips_of(a, t, out);
	}
	if (a.hands) {
		impl_->grips_of(a, *a.hands, out);
	}
	if (!a.body.empty() && a.held) {
		for (const auto& t : a.body) {
			if (!t.action->loop.empty() && t.action->kind == Kind::Stay && !(t.step == Step::Leave && t.out == Impl::Out::Settle)) {
				out.seat_clip = t.action->loop;
			}
		}
	}
	return out;
}
CharacterPlace Interactions::place_in(EntityId actor, int ticks) const
{
	const auto found = impl_->actors.find(actor);
	if (found == impl_->actors.end()) {
		return {};
	}
	return found->second.glide.done() ? found->second.place : impl_->gliding(actor, found->second, ticks);
}
std::optional<Interactions::Point> Interactions::point(EntityId object, std::string_view name) const { return impl_->point(object, name); }
std::optional<CharacterPlace> Interactions::stand_place(EntityId object, const ObjectAction& action, std::size_t nth) const
{
	return nth < action.stand.size() ? impl_->on_floor(object, action, action.stand[nth], 0) : std::nullopt;
}

} // namespace engine::gameplay
