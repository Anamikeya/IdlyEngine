#include "engine/gameplay/interactions.h"

#include "engine/gameplay/object_use.h"
#include "interaction_parts.h"
#include "interaction_way.h"

#include <algorithm>
#include <charconv>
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
constexpr int wait_ticks = 120;       // 2 s a part waits for somebody in its way, before it goes back.
constexpr double to_a_side = 0.12;    // m a grip is to the left or right before the hand of that side takes it.
constexpr double level = 0.35;        // m a free place may be above or below the floor somebody came from.
// Taking and putting (slice 3a). The grip is before the shoulder of its hand, at the distance the reaching clips look right.
constexpr double before_shoulder = 0.08, arms_length = 0.54, arms_shortest = 0.40, arms_step = 0.07;
constexpr double takes_from = 0.8;    // m from the feet to a grip, at most, for a standing `take` or `put` that does not say.
constexpr int put_ticks = 48;         // From the start of a `put` to its touch: the hand carries the thing over an edge first.
constexpr double beside_body = 0.35, beside_height = 0.8; // Where the scene has a thing that is held, from the feet.
constexpr double spot_step = 0.05;    // m between the spots a place is searched by.
constexpr std::size_t spots_walked_to = 6; // For so many free spots of a turn a place to stand is looked for.
constexpr double looked_at = 0.65;    // m before the feet is where somebody seen from outside looks.
constexpr double looked_past = 0.75;  // m across the ground a place may be from there.
constexpr double place_reach = 1.9;   // m a place may be from the feet: as far as the chooser looks.
constexpr double put_cone = 0.80;     // The cosine of how far beside a first person's look a place may be.
constexpr double moved_since = 0.03;  // m a thing may have moved while the hand was on its way.
constexpr float chest = 1.25f;        // m above the feet: from there to a grip nothing may be in the way.
constexpr float standing_eyes = 1.55f;

double shorter(double angle) { return std::remainder(angle, whole_turn); }
double flat(PVec3 a, PVec3 b) { return std::hypot(double(a.x) - double(b.x), double(a.z) - double(b.z)); }
PVec3 mix(PVec3 a, PVec3 b, double t)
{
	const auto one = [t](float from, float to) { return float(double(from) + (double(to) - double(from)) * t); };
	return {one(a.x, b.x), one(a.y, b.y), one(a.z, b.z)};
}
int in_ticks(double seconds) { return int(std::lround(seconds * tick_rate)); }
std::string named(std::string_view text) { return '\'' + std::string(text) + '\''; }

// Which way the +Z of a turned thing goes, seen from above.
double facing_of(const Quat4& q) { return std::atan2(2 * (q[0] * q[2] + q[1] * q[3]), 1 - 2 * (q[0] * q[0] + q[1] * q[1])); }

const commands::Context moves_parts{"interactions", 3};
constexpr const char* somebody_there = "Somebody is in the way";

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
const char* to_string(InteractionEvent::What what) noexcept
{
	constexpr std::array names{"begin", "loop", "end", "cancelled", "state"};
	return names[std::size_t(what)];
}
// Parts taken to be elsewhere than they are: all of what moves so many ticks on, or one object's as given.
struct Ahead {
	int ticks = 0;
	EntityId thing = 0;
	const PartPlaces* places = nullptr;
};

struct Interactions::Impl {
	struct Thing {
		std::string key, name;
		AssetRef file;
		std::shared_ptr<const ObjectData> data; // Null: it cannot be read.
		std::vector<std::size_t> values;        // Of data->states: which value each has.
		std::map<std::string, EntityId, std::less<>> parts; // 0: there is no such child.
		std::vector<ObjectLink> links;
		// The parts that poses move.
		struct Placed {
			EntityId entity = 0;
			Transform rest;    // Where it was authored, or where somebody else has put it since.
			Transform written; // Where it was left: found elsewhere, somebody else moved it.
			PartOffset now;    // From rest.
			std::uint64_t moved = 0; // Which of all the parts' moves was its last.
		};
		std::map<std::string, Placed, std::less<>> placed;
		// A state that has changed, while its parts are on their way.
		struct Move {
			std::size_t state = 0, before = 0; // Of data->states, and the value it had.
			struct Part {
				std::string name;
				PartOffset from, to;
				int ticks = 0;
			};
			std::vector<Part> parts;
			int n = 0, length = 0, waited = 0;
			bool back = false;         // It found somebody in its way and goes back.
			bool for_good = false;     // What an `after` changed: it waits as long as it takes, and never goes back.
			EntityId actor = 0;        // Who moves it, with the action that waits for it.
			std::uint64_t request = 0; // 0: nobody waits for it.
		};
		std::vector<Move> moves;
		// As the scene was authored, or somebody made it: what is not remembered.
		std::vector<std::size_t> authored;
		EntityId home = 0; // Its parent.
		Transform home_place;
		ObjectVector scale{1, 1, 1}; // In the world.
		std::uint64_t read = 0;      // When its file was last taken in, among the parts' moves.
	};
	enum class Met : std::uint8_t { No, NotClear, Yes };

	enum class Out : std::uint8_t { Clip, Walk, Settle }; // What Leave is at.

	// A free spot of a place.
	struct Spot {
		EntityId object = 0, part = 0; // The entity of the part.
		std::string place, part_name;
		PartOffset local;    // The thing's place on the part.
		PartOffset world;
	};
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
		std::size_t page = 0;
		std::array<std::string, 2> grips; // By hand: the point it takes, or empty.
		// Leave.
		Out out = Out::Clip;
		std::optional<CharacterPlace> to;
		// Taking and putting.
		std::optional<CharacterPlace> own_stand; // Where one stands for it: found for the grip, not a point of the file.
		std::size_t hand = 0;                    // That takes it or has it.
		int quarter = 0;
		PartOffset grip;     // World: where the palm is to be at the touch.
		std::optional<Spot> spot; // Where it is put.
		bool handed = false; // It has changed hands.
		int lead = 0;        // Ticks before its clip begins.
		// What scripts are told of it.
		EntityId actor = 0;
		bool looped = false, done = false, failed = false; // It got to its Loop; all it does was done; a part found somebody in its way.
	};
	struct Held {
		EntityId actor = 0;
		std::size_t hand = 0;
		int quarter = 0;
		std::uint64_t serial = 0;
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
		std::array<EntityId, 2> holding{}; // By hand.
		CharacterPlace last_seen;          // Where the holder was, for when it is gone.
		[[nodiscard]] bool busy() const { return !body.empty() || hands; }
		[[nodiscard]] bool holds() const { return holding[0] || holding[1]; }
	};

	Scene& scene;
	commands::CommandBus& bus;
	physics::ScenePhysics& physics;
	Game* game;
	InteractionSetup setup;
	WayFinder ways;
	std::map<EntityId, Thing> things;
	std::set<EntityId> moving; // The things with moves.
	std::map<EntityId, Actor> actors;
	std::map<EntityId, Held> held; // By thing; the holder's `holding` says the same.
	std::vector<EntityId> handed;
	std::vector<InteractionReservation> reserved;
	std::vector<InteractionProblem> problems, lasting; // Not yet taken; and how the scene and its files are.
	std::set<std::string> told;
	std::uint64_t requests = 0, serials = 0, structure = 0;
	std::vector<InteractionEvent> events;
	bool keeps_events = false;
	std::set<EntityId> undrawn;
	std::uint64_t undrawn_at = 0;
	bool looks_changed = true;

	Impl(Scene& s, commands::CommandBus& b, physics::ScenePhysics& p, Game* g, InteractionSetup u)
		: scene(s), bus(b), physics(p), game(g), setup(std::move(u)), ways(s, p, setup.bounds)
	{
		look_round();
		look_over();
	}

	void problem(EntityId entity, const std::string& what)
	{
		const auto thing = things.find(entity);
		const std::string name = thing != things.end() ? thing->second.name : "Entity " + std::to_string(entity);
		InteractionProblem found{entity, name, what};
		if (told.insert(found.text()).second) {
			problems.push_back(std::move(found));
		}
	}
	// How the scene or a file is, for as long as it is so: files that change are looked at again (take_in_files).
	void amiss(EntityId entity, const std::string& what)
	{
		const auto thing = things.find(entity);
		InteractionProblem found{entity, thing != things.end() ? thing->second.name : entity ? "Entity " + std::to_string(entity) : std::string(), what, true};
		const std::string text = found.text();
		if (std::ranges::none_of(lasting, [&](const InteractionProblem& p) { return p.text() == text; })) {
			lasting.push_back(found);
		}
		if (told.insert(text).second) {
			problems.push_back(std::move(found));
		}
	}
	// Of no thing in particular.
	void problem(const std::string& what)
	{
		InteractionProblem found{0, {}, what};
		if (told.insert(found.text()).second) {
			problems.push_back(std::move(found));
		}
	}

	void happened(InteractionEvent event)
	{
		if (!keeps_events) {
			return;
		}
		if (events.size() < max_events) {
			events.push_back(std::move(event));
			return;
		}
		problem("more than " + std::to_string(max_events) + " things happened in one tick; scripts are not told of the later ones");
	}
	void happened(InteractionEvent::What what, const Activity& t)
	{
		if (keeps_events) {
			happened({what, t.object, t.actor, t.action->id, {}, {}});
		}
	}
	void state_changed(EntityId id, const assets::ObjectState& state, std::size_t to, std::size_t before)
	{
		if (keeps_events && to != before) {
			happened({InteractionEvent::What::State, id, 0, state.name, state.values[to], state.values[before]});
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
		looks_changed = true;
		// A thing that somebody else has removed, or taken out of the hand by giving it another parent.
		std::vector<EntityId> let_go_of;
		for (const auto& [thing, by] : held) {
			if (!now.contains(thing) || scene.parent_of(thing) != std::optional(by.actor)) {
				let_go_of.push_back(thing);
			}
		}
		for (const EntityId thing : let_go_of) {
			forget_held(thing);
		}
		std::vector<EntityId> made;
		for (const EntityId id : now) {
			const auto view = scene.view(id);
			const auto& interact = *view->get<InteractComponent>();
			auto [entry, is_new] = things.try_emplace(id);
			Thing& thing = entry->second;
			thing.key = interact.key;
			thing.links = interact.links;
			if (is_new) {
				made.push_back(id);
				thing.name = view->name();
				thing.file = interact.object;
				std::string why;
				thing.data = setup.object ? setup.object(interact.object, why) : nullptr;
				if (!thing.data) {
					amiss(id, why.empty() ? "it names no object file" : why);
					continue;
				}
				thing.values.assign(thing.data->states.size(), 0);
				for (const auto& start : interact.states) {
					(void)put_state(thing, start.state, start.value);
				}
			}
			if (thing.data) {
				find_parts(id, thing);
			}
		}
		follow_from_the_start(made);
		// Where the states they start with have their parts, at once; and a part made since, or made again.
		std::vector<commands::Command> batch;
		for (const EntityId id : now) {
			if (Thing& thing = things.at(id); thing.data && !thing.data->poses.empty()) {
				place_new_parts(thing, batch);
			}
		}
		submit(batch);
		for (const EntityId id : made) {
			Thing& thing = things.at(id);
			const auto world = scene.world_transform(id);
			thing.authored = thing.values;
			thing.home = scene.parent_of(id).value_or(0);
			thing.home_place = scene.view(id)->transform();
			for (std::size_t i = 0; world && i < 3; ++i) {
				thing.scale[i] = length_of(world->matrix, i);
			}
		}
	}
	void find_parts(EntityId id, Thing& thing) const
	{
		thing.parts.clear();
		thing.parts.emplace(assets::object_self, id);
		for (const auto& part : thing.data->parts) {
			thing.parts.emplace(part.name, child_named(id, part.child));
		}
	}
	// A state that follows another's starts with that one's value.
	void follow_from_the_start(const std::vector<EntityId>& made)
	{
		bool changed = true;
		for (std::size_t round = 0; changed && round <= made.size(); ++round) {
			changed = false;
			for (const EntityId id : made) {
				Thing& thing = things.at(id);
				for (const ObjectLink& link : thing.data ? thing.links : std::vector<ObjectLink>{}) {
					const Thing* other = usable(scene.find_by_key(link.key));
					const auto to = other ? value(*other, link.other) : std::nullopt;
					changed = (to && value(thing, link.state) != to && put_state(thing, link.state, *to)) || changed;
				}
			}
		}
	}

	// ---- The parts ----

	// Where a part is while a state has a value: as its pose says, else where it was authored.
	static PartOffset place_of(const ObjectData& data, std::string_view part, const assets::ObjectState& state, std::size_t which)
	{
		const auto* pose = pose_of(data, part, state, which);
		return pose ? offset_of(*pose) : PartOffset{};
	}
	static const assets::ObjectPose* pose_of(const ObjectData& data, std::string_view part, const assets::ObjectState& state, std::size_t which)
	{
		const auto found = std::ranges::find_if(data.poses, [&](const assets::ObjectPose& p) { return p.part == part && p.when.state == state.name && p.when.value == state.values[which]; });
		return found == data.poses.end() ? nullptr : &*found;
	}
	// The state that moves a part; the reader allows one.
	static std::size_t mover_of(const ObjectData& data, std::string_view part)
	{
		const auto pose = std::ranges::find(data.poses, part, &assets::ObjectPose::part);
		return std::size_t(std::ranges::find(data.states, pose->when.state, &assets::ObjectState::name) - data.states.begin());
	}
	static std::set<std::string> parts_moved_by(const ObjectData& data, std::string_view state)
	{
		std::set<std::string> out;
		for (const auto& pose : data.poses) {
			if (pose.when.state == state) {
				out.insert(pose.part);
			}
		}
		return out;
	}
	void place_new_parts(Thing& thing, std::vector<commands::Command>& batch)
	{
		for (const auto& pose : thing.data->poses) {
			const auto part = thing.parts.find(pose.part);
			const EntityId entity = part == thing.parts.end() ? 0 : part->second;
			if (const auto known = thing.placed.find(pose.part); known != thing.placed.end() && known->second.entity == entity) {
				continue;
			}
			thing.placed.erase(pose.part);
			if (!entity) {
				continue;
			}
			auto& placed = thing.placed[pose.part];
			placed.entity = entity;
			placed.rest = placed.written = scene.view(entity)->transform();
			const std::size_t state = mover_of(*thing.data, pose.part);
			put_part(placed, place_of(*thing.data, pose.part, thing.data->states[state], thing.values[state]), batch);
			at_once(entity);
		}
	}
	// Its bodies are there, and not swept there with the speed that takes.
	void at_once(EntityId entity)
	{
		for (const EntityId id : under(entity)) {
			(void)physics.place(id);
		}
	}
	std::uint64_t parts_put = 0;
	void put_part(Thing::Placed& part, const PartOffset& to, std::vector<commands::Command>& batch)
	{
		const auto view = scene.view(part.entity);
		if (!view) {
			return;
		}
		if (view->transform() != part.written) {
			part.rest = rest_of(view->transform(), part.now);
		}
		part.now = to;
		part.written = posed(part.rest, to);
		if (part.written != view->transform()) {
			part.moved = ++parts_put;
			batch.push_back(commands::SetTransform{part.entity, part.written});
		}
	}
	void submit(const std::vector<commands::Command>& batch)
	{
		for (std::size_t first = 0; first < batch.size(); first += commands::CommandBus::max_transaction) {
			const std::size_t count = std::min(batch.size() - first, commands::CommandBus::max_transaction);
			if (const auto done = bus.execute(moves_parts, bus.revision(), std::span<const commands::Command>(batch.data() + first, count)); !done) {
				problem("a part could not be moved: " + done.error().message);
			}
		}
	}
	// An entity and all under it.
	std::vector<EntityId> under(EntityId top, bool not_other_things = false) const
	{
		std::vector<EntityId> out{top};
		for (std::size_t i = 0; i < out.size(); ++i) {
			if (const auto* children = scene.children_of(out[i])) {
				for (const EntityId child : *children) {
					if (!not_other_things || !scene.view(child)->get<InteractComponent>()) {
						out.push_back(child);
					}
				}
			}
		}
		return out;
	}
	std::vector<EntityId> all_under(const PartPlaces& parts) const
	{
		std::vector<EntityId> out;
		for (const auto& [part, place] : parts) {
			(void)place;
			const auto all = under(part);
			out.insert(out.end(), all.begin(), all.end());
		}
		return out;
	}
	bool is_under(EntityId entity, EntityId top) const
	{
		for (std::optional<EntityId> at = entity; at && *at; at = scene.parent_of(*at)) {
			if (*at == top) {
				return true;
			}
		}
		return false;
	}

	// The local transforms its parts have `n` ticks into a move.
	static void places_at(const Thing& thing, const Thing::Move& move, int n, PartPlaces& out)
	{
		for (const auto& part : move.parts) {
			if (const auto placed = thing.placed.find(part.name); placed != thing.placed.end()) {
				out.emplace_back(placed->second.entity, posed(placed->second.rest, between(part.from, part.to, part.ticks ? ease(double(n) / part.ticks) : 1)));
			}
		}
	}
	// Where the parts of an object are, some states having other values: `t` of the way there.
	PartPlaces places_with(const Thing& thing, const std::vector<assets::ObjectValue>& to, double t) const
	{
		PartPlaces out;
		for (const auto& value : to) {
			const auto state = std::ranges::find(thing.data->states, value.state, &assets::ObjectState::name);
			if (state == thing.data->states.end()) {
				continue;
			}
			const auto which = std::ranges::find(state->values, value.value);
			for (const std::string& part : parts_moved_by(*thing.data, value.state)) {
				if (const auto placed = thing.placed.find(part); placed != thing.placed.end() && which != state->values.end()) {
					const PartOffset there = place_of(*thing.data, part, *state, std::size_t(which - state->values.begin()));
					out.emplace_back(placed->second.entity, posed(placed->second.rest, between(placed->second.now, there, t)));
				}
			}
		}
		return out;
	}
	static std::vector<assets::ObjectValue> sets_of(const ObjectAction& action)
	{
		std::vector<assets::ObjectValue> out;
		for (const auto& set : action.sets) {
			if (set.of == assets::ObjectSet::Of::Self) {
				out.push_back(set.to);
			}
		}
		return out;
	}

	// A state has another value from here on, and so have those that follow it. Its parts set out, or are there at once.
	void change_to(EntityId id, std::size_t state, std::size_t to, bool now, EntityId actor, std::uint64_t request, bool for_good, bool followed = true)
	{
		Thing& thing = things.at(id);
		const std::size_t before = std::exchange(thing.values[state], to);
		looks_changed = true;
		const auto& values = thing.data->states[state];
		state_changed(id, values, to, before);
		Thing::Move move;
		move.state = state;
		move.before = before;
		move.actor = actor;
		move.request = request;
		move.for_good = for_good;
		std::vector<commands::Command> batch;
		for (const std::string& part : parts_moved_by(*thing.data, values.name)) {
			const auto placed = thing.placed.find(part);
			if (placed == thing.placed.end()) {
				continue;
			}
			const auto *there = pose_of(*thing.data, part, values, to), *here = pose_of(*thing.data, part, values, before);
			const PartOffset place = place_of(*thing.data, part, values, to);
			// A pose that does not say how long takes as long as the one it leaves: a drawer goes in as it came out.
			const int ticks = now ? 0 : in_ticks(there && there->time > 0 ? there->time : here ? here->time : 0);
			if (ticks == 0) {
				put_part(placed->second, place, batch);
				at_once(placed->second.entity);
			} else {
				move.parts.push_back({part, placed->second.now, place, ticks});
				move.length = std::max(move.length, ticks);
			}
		}
		submit(batch);
		std::erase_if(thing.moves, [&](const Thing::Move& m) { return m.state == state; });
		if (!move.parts.empty()) {
			thing.moves.push_back(std::move(move));
			moving.insert(id);
		}
		if (followed) {
			follow(id, state, now, for_good);
		}
	}
	void follow(EntityId id, std::size_t state, bool now, bool for_good)
	{
		const Thing& thing = things.at(id);
		if (thing.key.empty()) {
			return;
		}
		const std::string &name = thing.data->states[state].name, &to = thing.data->states[state].values[thing.values[state]];
		for (auto& [other, follower] : things) {
			for (std::size_t i = 0; follower.data && i < follower.links.size(); ++i) {
				if (follower.links[i].key == thing.key && follower.links[i].other == name) {
					(void)set_value(other, follower.links[i].state, to, now, 0, 0, for_good);
				}
			}
		}
	}
	// False for a state or a value it does not have.
	bool set_value(EntityId id, std::string_view name, std::string_view to, bool now, EntityId actor, std::uint64_t request, bool for_good = false)
	{
		const auto found = things.find(id);
		if (found == things.end() || !found->second.data) {
			return false;
		}
		const auto& states = found->second.data->states;
		const auto state = std::ranges::find(states, name, &assets::ObjectState::name);
		if (state == states.end()) {
			return false;
		}
		const auto which = std::ranges::find(state->values, to);
		if (which == state->values.end()) {
			return false;
		}
		const std::size_t i = std::size_t(state - states.begin()), v = std::size_t(which - state->values.begin());
		if (found->second.values[i] != v) {
			change_to(id, i, v, now, actor, request, for_good);
		} else if (now && std::ranges::any_of(found->second.moves, [&](const Thing::Move& m) { return m.state == i; })) {
			change_to(id, i, v, now, actor, request, for_good); // On its way there: now it is there.
		}
		return true;
	}

	bool on_its_way(std::uint64_t request) const
	{
		return std::ranges::any_of(moving, [&](EntityId id) {
			const auto thing = things.find(id);
			return thing != things.end() && std::ranges::any_of(thing->second.moves, [&](const Thing::Move& m) { return m.request == request; });
		});
	}
	// Whoever is kept at a point of a part that moves goes along with it.
	bool rides(EntityId person, EntityId id, const Thing& thing, const Thing::Move& move) const
	{
		const auto found = actors.find(person);
		if (found == actors.end() || !found->second.held) {
			return false;
		}
		const Activity* t = holder(const_cast<Actor&>(found->second));
		if (!t || (t->hold.empty() ? t->object : t->hold_object) != id || (t->hold.empty() && t->own_stand)) {
			return false;
		}
		const auto* p = thing.data->point(t->hold.empty() ? t->action->stand[t->stand] : t->hold);
		const auto on = p ? thing.parts.find(p->part) : thing.parts.end();
		return on != thing.parts.end() && std::ranges::any_of(move.parts, [&](const auto& part) {
			const auto placed = thing.placed.find(part.name);
			return placed != thing.placed.end() && is_under(on->second, placed->second.entity);
		});
	}
	// Whether the next tick of a move would push a part further into somebody, or whoever goes along with it.
	bool somebody_in_the_way(EntityId id, const Thing& thing, const Thing::Move& move) const
	{
		std::vector<EntityId> others, along;
		for (const EntityId person : game ? game->characters() : std::vector<EntityId>{}) {
			if (rides(person, id, thing, move)) {
				along.push_back(person);
			} else if (!(setup.fallen && setup.fallen(person))) {
				others.push_back(person);
			}
		}
		if (others.empty()) {
			return false;
		}
		PartPlaces next;
		places_at(thing, move, move.n + 1, next);
		for (const auto& part : move.parts) {
			const auto placed = thing.placed.find(part.name);
			for (const EntityId body : placed == thing.placed.end() ? std::vector<EntityId>{} : under(placed->second.entity)) {
				if (scene.view(body)->colliders().empty()) {
					continue;
				}
				const WorldTransform there{world_with(scene, body, next)};
				for (const EntityId person : others) {
					const float deep = physics.depth_in(body, there, person);
					if (deep > 0 && deep > physics.depth_in(body, *scene.world_transform(body), person) + 0.0005f) {
						return true;
					}
				}
			}
		}
		return std::ranges::any_of(along, [&](EntityId person) {
			const Actor& a = actors.at(person);
			const auto to = a.glide.done() ? anchor(person, a, {0, id, &next}) : std::nullopt;
			const auto mine = physics.character_capsule(person);
			return to && mine && std::ranges::any_of(others, [&](EntityId other) {
				const auto status = game->character_status(other);
				const auto theirs = physics.character_capsule(other);
				const double apart = status ? flat(status->place.feet, to->feet) : 0;
				return status && theirs && std::abs(double(status->place.feet.y) - double(to->feet.y)) < 1.5 &&
					apart < double(mine->radius) + double(theirs->radius) - 0.001 && apart < flat(status->place.feet, a.place.feet);
			});
		});
	}
	// Two seconds were enough: the part goes back to where it was and the state with it. It is the one case of that.
	void turn_back(EntityId id, Thing& thing, std::size_t which, std::vector<commands::Command>& batch)
	{
		Thing::Move& move = thing.moves[which];
		move.waited = 0;
		if (move.back || move.for_good) {
			// On the way back too, or a chair whose sitter is up: the state is what it is to be, and the part waits until it has room.
			// Whoever moved it need not wait for that any longer.
			if (move.for_good && actors.contains(move.actor)) {
				tell(move.actor, somebody_there);
			}
			move.request = 0;
			move.actor = 0;
			return;
		}
		move.back = true;
		std::swap(thing.values[move.state], move.before);
		looks_changed = true;
		state_changed(id, thing.data->states[move.state], thing.values[move.state], move.before);
		// What was there at once is back at once: a bolt whose pose has no time.
		for (const std::string& part : parts_moved_by(*thing.data, thing.data->states[move.state].name)) {
			const auto placed = thing.placed.find(part);
			if (placed != thing.placed.end() && std::ranges::find(move.parts, part, &Thing::Move::Part::name) == move.parts.end()) {
				put_part(placed->second, place_of(*thing.data, part, thing.data->states[move.state], thing.values[move.state]), batch);
				at_once(placed->second.entity);
			}
		}
		for (auto& part : move.parts) {
			const auto placed = thing.placed.find(part.name);
			part.from = placed == thing.placed.end() ? part.from : placed->second.now;
			part.to = place_of(*thing.data, part.name, thing.data->states[move.state], thing.values[move.state]);
			part.ticks = std::max(1, std::min(move.n, part.ticks));
		}
		move.length = std::max(1, move.n);
		move.n = 0;
		if (const auto actor = actors.find(move.actor); actor != actors.end()) {
			const auto stop = [&](Activity& t) {
				if (t.request == move.request) {
					t.made.assign(t.made.size(), true); // What was still to change is not changed.
					t.then = nullptr;
					t.failed = true;
					actor->second.last = no(Refusal::Blocked, somebody_there);
					tell(move.actor, somebody_there);
				}
			};
			std::ranges::for_each(actor->second.body, stop);
			if (actor->second.hands) {
				stop(*actor->second.hands);
			}
		}
		follow(id, move.state, false, false);
	}
	// One tick of all that is on its way.
	void move_parts()
	{
		std::vector<commands::Command> batch;
		const std::vector<EntityId> now(moving.begin(), moving.end());
		for (const EntityId id : now) {
			const auto found = things.find(id);
			for (std::size_t i = 0; found != things.end() && i < found->second.moves.size();) {
				Thing& thing = found->second;
				if (somebody_in_the_way(id, thing, thing.moves[i])) {
					if (++thing.moves[i].waited == wait_ticks) {
						turn_back(id, thing, i, batch);
					}
					++i;
					continue;
				}
				auto& move = thing.moves[i];
				move.waited = 0;
				++move.n;
				for (const auto& part : move.parts) {
					if (const auto placed = thing.placed.find(part.name); placed != thing.placed.end()) {
						put_part(placed->second, between(part.from, part.to, ease(double(move.n) / part.ticks)), batch);
					}
				}
				if (move.n >= move.length) {
					thing.moves.erase(thing.moves.begin() + std::ptrdiff_t(i));
				} else {
					++i;
				}
			}
			if (found == things.end() || found->second.moves.empty()) {
				moving.erase(id);
			}
		}
		submit(batch);
	}

	// ---- What is not drawn ----

	bool drawn(EntityId entity)
	{
		if (looks_changed || undrawn_at != scene.structure_revision()) {
			looks_changed = false;
			undrawn_at = scene.structure_revision();
			undrawn.clear();
			for (const auto& [id, thing] : things) {
				(void)id;
				if (!thing.data) {
					continue;
				}
				for (const auto& show : thing.data->shows) {
					const auto part = thing.parts.find(show.part);
					if (part == thing.parts.end() || !part->second || !scene.contains(part->second) || std::ranges::any_of(thing.data->shows, [&, &own = thing](const assets::ObjectShow& s) {
							return s.part == show.part && value(own, s.when.state) == s.when.value;
						})) {
						continue;
					}
					const auto all = under(part->second);
					undrawn.insert(all.begin(), all.end());
				}
			}
		}
		return !undrawn.contains(entity);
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
	// A state an action changes. Its parts are on their way from here on, and the action waits for them.
	void change(EntityId entity, const assets::ObjectValue& to, EntityId actor, std::uint64_t request, bool for_good = false)
	{
		if (usable(entity) && !set_value(entity, to.state, to.value, false, actor, request, for_good)) {
			amiss(entity, "it has no state " + named(to.state) + " that can be " + named(to.value) + ", which an action sets");
		}
	}

	std::optional<Point> point(EntityId object, std::string_view name, const Ahead& ahead = {}) const
	{
		const Thing* thing = usable(object);
		const auto* p = thing ? thing->data->point(name) : nullptr;
		const auto part = p ? thing->parts.find(p->part) : decltype(thing->parts.end()){};
		if (!p || part == thing->parts.end() || !part->second) {
			return std::nullopt;
		}
		auto world = scene.world_transform(part->second);
		if (!world) {
			return std::nullopt;
		}
		if (ahead.places && ahead.thing == object) {
			world->matrix = world_with(scene, part->second, *ahead.places);
		} else if (ahead.ticks > 0 && !thing->moves.empty()) {
			PartPlaces places;
			for (const auto& move : thing->moves) {
				places_at(*thing, move, std::min(move.n + (move.waited ? 0 : ahead.ticks), move.length), places);
			}
			world->matrix = world_with(scene, part->second, places);
		}
		const auto& m = world->matrix;
		const auto along = [&](std::size_t row) { return float(m[row] * p->at[0] + m[4 + row] * p->at[1] + m[8 + row] * p->at[2] + m[12 + row]); };
		Point out{{along(0), along(1), along(2)}, std::nullopt};
		if (p->rotation) {
			out.rotation = turn_of(m) * from_euler(*p->rotation);
		}
		return out;
	}

	// Where an object's parts are when an action can begin.
	PartPlaces places_for(EntityId object, const ObjectAction& action) const
	{
		std::vector<assets::ObjectValue> states;
		for (const auto& c : action.when) {
			if (c.kind == ObjectCondition::Kind::State) {
				states.push_back(c.when);
			}
		}
		const Thing* thing = usable(object);
		return thing ? places_with(*thing, states, 1) : PartPlaces{};
	}

	// The floor under a point; nothing when there is none within three metres.
	std::optional<double> floor_under(PVec3 at, EntityId actor, std::span<const EntityId> beside = {}) const
	{
		physics::RaycastFilter others;
		others.ignore = actor;
		others.beside = beside;
		const auto hit = physics.raycast({at.x, at.y + float(level), at.z}, {0, -1, 0}, 3 + float(level), others);
		return hit && hit->normal.y > 0.5f ? std::optional(double(hit->point.y)) : std::nullopt;
	}
	std::optional<CharacterPlace> on_floor(EntityId object, const ObjectAction& action, std::string_view name, EntityId actor, const Ahead& ahead = {}, std::span<const EntityId> beside = {}) const
	{
		const auto p = point(object, name, ahead);
		const auto floor = p ? floor_under(p->at, actor, beside) : std::nullopt;
		if (!floor) {
			return std::nullopt;
		}
		CharacterPlace place{{p->at.x, float(*floor), p->at.z}, 0};
		if (p->rotation) {
			place.facing = facing_of(*p->rotation);
			return place;
		}
		// A point that does not say faces what is done there.
		auto to = action.hold.empty() ? std::nullopt : point(object, action.hold, ahead);
		if (!to && !action.hands.empty()) {
			to = point(object, action.hands[0].points[0], ahead);
		}
		const auto world = to ? std::nullopt : scene.world_transform(object);
		const PVec3 at = to ? to->at : world ? PVec3{float(world->matrix[12]), 0, float(world->matrix[14])} : place.feet;
		if (flat(at, place.feet) > 1e-3) {
			place.facing = std::atan2(double(at.x) - double(place.feet.x), double(at.z) - double(place.feet.z));
		}
		return place;
	}

	// ---- What is wrong with the scene, looked for once ----

	// `before`: what was wrong before files changed, when the game is no longer at its start.
	void look_over(const std::vector<InteractionProblem>* before = nullptr)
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
				amiss(id, wrong);
			}
			const ObjectData& data = *thing.data;
			const auto follows = [&](const auto& state) { return std::ranges::find(thing.links, state.name, &ObjectLink::state) != thing.links.end(); };
			if (!data.character && interact.key.empty() && (!std::ranges::all_of(data.states, follows) || !data.places.empty())) {
				amiss(id, "it has a state or a place and no key, so nothing about it is remembered");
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
					amiss(id, "its part " + named(part) + " is scaled unevenly, which shears what is under it: put the shape into a child");
				}
				const auto body = scene.view(entity);
				const auto* moves = body->get<RigidBodyComponent>();
				if (std::ranges::any_of(data.poses, here) && !body->colliders().empty() && (!moves || moves->kind != BodyKind::Kinematic)) {
					amiss(id, "its part " + named(part) + " moves and has colliders, but no kinematic body: it would jump through things");
				}
			}
			for (const auto& action : data.actions) {
				for (const EntityId person : people) {
					check_person(id, action, person);
				}
			}
			if (std::ranges::any_of(data.actions, [](const ObjectAction& a) { return a.kind == Kind::Take; })) {
				check_where_it_lies(id);
			}
		}
		// A stay that can be begun as the scene starts and has no way out. Later on only those that had none are looked at again.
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
				const std::string what = "none of the exits of its action " + named(action.id) + " has room for a person";
				if (action.kind != Kind::Stay || action.hands_only) {
					continue;
				}
				if (before ? std::ranges::none_of(*before, [&, object = id](const auto& p) { return p.entity == object && p.what == what; })
						   : meets(action.when, thing, person) == Met::No || (first && meets(first->when, thing, person) == Met::Yes)) {
					continue;
				}
				Activity t;
				t.object = id;
				t.action = &action;
				if (!free_exit(person, t, true)) {
					amiss(id, what);
				}
			}
		}
	}

	// In a drawer, and not a child of it: it would stay in the air when the drawer goes in.
	void check_where_it_lies(EntityId id)
	{
		const auto world = scene.world_transform(id);
		for (const auto& [other, thing] : things) {
			for (const auto& place : thing.data && other != id ? thing.data->places : std::vector<assets::ObjectPlace>{}) {
				const auto part = thing.parts.find(place.part);
				if (part == thing.parts.end() || !part->second || is_under(id, part->second) || std::ranges::none_of(thing.data->poses, [&](const auto& p) { return p.part == place.part; })) {
					continue;
				}
				if (inside(place, scene.world_transform(part->second)->matrix, {world->matrix[12], world->matrix[13], world->matrix[14]})) {
					amiss(id, "it lies in the place " + named(place.name) + " of '" + thing.name + "', which moves, and is not a child of its part " + named(place.part) + ": it would be left behind");
				}
			}
		}
	}

	void check_person(EntityId object, const ObjectAction& action, EntityId person)
	{
		const ObjectCharacter& character = *things.at(person).data->character;
		const std::string whose = " of its action " + named(action.id);
		if (!action.posture.empty() && std::ranges::find(character.postures, action.posture, &ObjectCharacter::Posture::name) == character.postures.end()) {
			amiss(object, "the posture " + named(action.posture) + whose + " is not in the file of the character '" + things.at(person).name + "'");
		}
		for (const std::string* clip : {&action.enter, &action.loop, &action.leave}) {
			if (!clip->empty()) {
				(void)ticks_of(person, *clip, object, action.id);
			}
		}
		if (action.enter_reach && character.reaches.empty()) {
			amiss(object, "'enter reach'" + whose + " needs a reach line in the file of the character '" + things.at(person).name + "'");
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
			amiss(user, "the character '" + (person != things.end() ? person->second.name : std::to_string(actor)) + "' has no clip \"" + clip + "\", which " +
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
		for (const EntityId id : moving) {
			if (const auto thing = things.find(id); thing != things.end()) {
				for (auto& move : thing->second.moves) {
					if (move.request == request) { // A part that is still on its way goes on by itself.
						move.request = 0;
						move.actor = 0;
					}
				}
			}
		}
		const auto over_with = [&](const Activity& t) {
			// What was changed stays changed, also when they were stopped right after it: it was done then.
			const bool changed = !t.made.empty() && std::ranges::all_of(t.made, [](bool made) { return made; });
			const bool did = t.action->kind == Kind::Stay ? t.looped : hands_over(*t.action) ? t.handed : (t.done || changed) && !t.failed;
			happened(did ? InteractionEvent::What::End : InteractionEvent::What::Cancelled, t);
		};
		for (const Activity& t : a.body) {
			if (t.request == request) {
				over_with(t);
			}
		}
		std::erase_if(a.body, [&](const Activity& t) { return t.request == request; });
		if (a.hands && a.hands->request == request) {
			over_with(*a.hands);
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

	// `places`: where the object's parts are taken to be.
	Met meets(const std::vector<ObjectCondition>& when, const Thing& thing, EntityId actor, const PartPlaces& places = {}) const
	{
		using When = ObjectCondition::Kind;
		Met met = Met::Yes;
		for (const ObjectCondition& c : when) {
			bool yes = false;
			switch (c.kind) {
			case When::State:
				yes = value(thing, c.when.state) == c.when.value;
				break;
			case When::Actor: {
				const Thing* person = usable(actor);
				yes = person && value(*person, c.when.state) == c.when.value;
				break;
			}
			case When::SelfFree:
				yes = !held.contains(thing.parts.at(std::string(assets::object_self)));
				break;
			case When::Clear:
				yes = true;
				if (!is_clear(thing, c, actor, places)) {
					met = Met::NotClear;
				}
				break;
			case When::SelfHeld: {
				const auto by = held.find(thing.parts.at(std::string(assets::object_self)));
				yes = by != held.end() && by->second.actor == actor;
				break;
			}
			case When::Holding:
				yes = holds_such(actor, c) != 0;
				break;
			}
			if (!yes) {
				return Met::No;
			}
		}
		return met;
	}
	// Whether nothing solid is in the box but the object itself and the one who asks. What is a thing of its own is not the
	// object, also when it is a child of it.
	bool is_clear(const Thing& thing, const ObjectCondition& c, EntityId actor, const PartPlaces& places) const
	{
		const EntityId self = thing.parts.at(std::string(assets::object_self));
		const Matrix16 m = places.empty() ? scene.world_transform(self)->matrix : world_with(scene, self, places);
		const auto along = [&](std::size_t row) { return float(m[row] * c.at[0] + m[4 + row] * c.at[1] + m[8 + row] * c.at[2] + m[12 + row]); };
		const Quat4 q = turn_of(m);
		const auto half = [&](std::size_t axis) { return float(c.size[axis] * length_of(m, axis) / 2); };
		std::vector<EntityId> beside = under(self, true);
		beside.push_back(actor);
		return physics.box_free(scene, {{along(0), along(1), along(2)}, {float(q[0]), float(q[1]), float(q[2]), float(q[3])}}, {half(0), half(1), half(2)}, beside);
	}

	// What somebody holds that has the tag, and the state if one is named: the left hand's first. 0: nothing.
	EntityId holds_such(EntityId actor, const ObjectCondition& c) const
	{
		const auto found = actors.find(actor);
		for (const EntityId id : found == actors.end() ? std::array<EntityId, 2>{} : found->second.holding) {
			const Thing* thing = usable(id);
			if (thing && std::ranges::find(thing->data->tags, c.tag) != thing->data->tags.end() && (c.when.state.empty() || value(*thing, c.when.state) == c.when.value)) {
				return id;
			}
		}
		return 0;
	}
	// The thing the `set held` lines of an action mean: itself while it is held, else the one its `holding` asks for.
	EntityId held_by(EntityId actor, const Activity& t) const
	{
		if (const auto by = held.find(t.object); by != held.end() && by->second.actor == actor) {
			return t.object;
		}
		for (const ObjectCondition& c : t.action->when) {
			if (c.kind == ObjectCondition::Kind::Holding) {
				return holds_such(actor, c);
			}
		}
		return 0;
	}

	const ObjectCharacter* character(EntityId actor) const
	{
		const Thing* thing = usable(actor);
		return thing && thing->data->character ? &*thing->data->character : nullptr;
	}

	// The point each hand takes, `any` being the hand the reaching clip has if it is free. False when a hand is not free.
	bool choose_hands(EntityId id, const Actor& a, Channel channel, Activity& t, double feet) const
	{
		// A hand that holds something takes no other grip, but may take one of what it holds.
		std::array<bool, 2> used{a.holding[0] && a.holding[0] != t.object, a.holding[1] && a.holding[1] != t.object};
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
		const auto nth = [&](const std::vector<std::string>& points) { return points[points.size() > 1 ? std::min(t.stand, points.size() - 1) : 0]; };
		const auto name_of = [&](const assets::ObjectReachFor& hand) { return nth(hand.points); };
		const auto* reach = t.action->enter_reach && !t.action->hands.empty() ? reach_for(id, t.object, name_of(t.action->hands[0]), feet) : nullptr;
		const std::size_t clips = reach && reach->hand == ObjectHand::Right ? 1 : 0;
		for (const auto& hand : t.action->hands) {
			std::size_t h = hand.hand == ObjectHand::Left ? 0 : hand.hand == ObjectHand::Right ? 1 : side_of(id, t, name_of(hand)).value_or(clips);
			const bool instead = used[h] && !hand.other.empty();
			if (instead || (hand.hand == ObjectHand::Any && used[h])) {
				h = 1 - h;
			}
			if (used[h]) {
				return false;
			}
			used[h] = true;
			t.grips[h] = instead ? nth(hand.other) : name_of(hand);
		}
		t.mirrored = t.action->enter_reach && t.grips[clips].empty() && !t.grips[1 - clips].empty();
		return true;
	}
	// The hand of the side a grip is on, seen from where one stands for it: a door has its handle to the left from one side and to
	// the right from the other. Nothing for one that is before the middle of the body.
	std::optional<std::size_t> side_of(EntityId id, const Activity& t, std::string_view grip) const
	{
		const auto stand = stand_of(id, t);
		const auto p = stand ? point(t.object, grip) : std::nullopt;
		if (!p) {
			return std::nullopt;
		}
		const double left = (double(p->at.x) - double(stand->feet.x)) * std::cos(stand->facing) - (double(p->at.z) - double(stand->feet.z)) * std::sin(stand->facing);
		return std::abs(left) > to_a_side ? std::optional<std::size_t>(left > 0 ? 0 : 1) : std::nullopt;
	}
	const ObjectCharacter::Reach* reach_for(EntityId actor, EntityId object, std::string_view grip, double feet) const
	{
		const ObjectCharacter* person = character(actor);
		const auto p = point(object, grip);
		return person && p ? reach_at(*person, double(p->at.y) - feet) : nullptr;
	}
	static const ObjectCharacter::Reach* reach_at(const ObjectCharacter& of, double height)
	{
		const ObjectCharacter* person = &of;
		const ObjectCharacter::Reach* best = nullptr;
		double nearest = std::numeric_limits<double>::infinity();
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
		bool used = false, far_off = false, room = false, behind = false;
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
			t.stand = i;
			if (const auto hold = t.action->hold.empty() ? std::nullopt : point(t.object, t.action->hold); hold && flat(hold->at, place->feet) > longest_align) {
				far_off = true;
				continue;
			}
			if (!room_along(id, t, *place)) {
				behind = true;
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
		if (behind) {
			return no(Refusal::NoRoom, "There is no room to move with it");
		}
		if (far_off) {
			return no(Refusal::TooFar, "It is too far away");
		}
		return no(Refusal::NoRoom, room ? "There is no way there" : "There is no room to stand there");
	}
	// Whether a body has room all the way that a part takes it which the action moves and one stands on, as before a drawer.
	bool room_along(EntityId id, const Activity& t, const CharacterPlace& from) const
	{
		const Thing* thing = usable(t.object);
		const std::string& stand = t.action->stand[t.stand];
		const auto sets = sets_of(*t.action);
		if (!thing || !t.action->hold.empty() || sets.empty()) {
			return true;
		}
		const auto at = [&](double share) {
			const PartPlaces places = places_with(*thing, sets, share);
			return point(t.object, stand, {0, t.object, &places});
		};
		const auto here = point(t.object, stand), half = at(0.5), there = at(1);
		if (!here || !half || !there || (flat(here->at, half->at) < 0.005 && flat(here->at, there->at) < 0.005)) {
			return true;
		}
		const auto beside = all_under(places_with(*thing, sets, 1));
		constexpr int looks = 12;
		for (int k = 1; k <= looks; ++k) {
			const auto p = at(double(k) / looks);
			if (!p || !game->character_fits(id, {{p->at.x, from.feet.y, p->at.z}, from.facing}, beside)) {
				return false;
			}
		}
		return true;
	}

	InteractionAnswer use(EntityId id, EntityId object, std::string_view name)
	{
		const auto status = game ? game->character_status(id) : std::nullopt;
		if (!status) {
			return no(Refusal::Unavailable, "Entity " + std::to_string(id) + " is no character that can do anything");
		}
		if (scene.structure_revision() != structure) {
			look_round();
		}
		Actor& a = actors[id];
		Activity t;
		a.last = check(id, a, *status, object, name, t);
		if (a.last) {
			begin(id, a, std::move(t));
		}
		return a.last;
	}
	InteractionAnswer can(EntityId id, EntityId object, std::string_view name)
	{
		const auto status = game ? game->character_status(id) : std::nullopt;
		if (!status) {
			return no(Refusal::Unavailable, "Not now");
		}
		if (scene.structure_revision() != structure) {
			look_round();
		}
		const auto found = actors.find(id);
		Activity t;
		return check(id, found == actors.end() ? Actor{} : found->second, *status, object, name, t);
	}
	bool may(EntityId id, EntityId object, std::string_view name) const
	{
		const Thing* thing = usable(object);
		const ObjectAction* action = thing ? thing->data->action(name) : nullptr;
		const auto found = actors.find(id);
		const std::string_view posture = found == actors.end() ? std::string_view("standing") : std::string_view(found->second.posture);
		if (!action || with_another(id, object) || (action->kind == Kind::Take && (held.contains(object) || shut_away(object))) || std::ranges::find(action->from, posture) == action->from.end()) {
			return false;
		}
		// `clear` costs a look at the physics, and says no more here than that there is no room.
		return !action->first.empty() || std::ranges::all_of(action->when, [&](const ObjectCondition& c) { return c.kind == ObjectCondition::Kind::Clear || meets({c}, *thing, id) != Met::No; });
	}
	// What comes first, if it can be done now; then the rest is looked at as it will be after it.
	const ObjectAction* first_now(EntityId id, const Actor& a, const Thing& thing, const ObjectAction& action) const
	{
		const ObjectAction* first = action.first.empty() ? nullptr : thing.data->action(action.first);
		const bool can = first && !action.hands_only && !first->hands_only && a.body.empty() &&
			std::ranges::find(first->from, a.posture) != first->from.end() && meets(first->when, thing, id) == Met::Yes;
		return can ? first : nullptr;
	}
	// A thing with its states as an action leaves them.
	static Thing after(Thing thing, const ObjectAction& action)
	{
		for (const auto& set : action.sets) {
			if (set.of == assets::ObjectSet::Of::Self) {
				(void)put_state(thing, set.to.state, set.to.value);
			}
		}
		return thing;
	}
	// Whether an action can be begun, and what it is then. Changes nothing.
	InteractionAnswer check(EntityId id, const Actor& a, const CharacterStatus& status, EntityId object, std::string_view name, Activity& t) const
	{
		const Thing* thing = usable(object);
		const ObjectAction* action = thing ? thing->data->action(name) : nullptr;
		if (!action) {
			return no(Refusal::Unavailable, thing ? "It has no action " + named(name) : "There is nothing to use");
		}
		if (game->phase() != GamePhase::Playing || (setup.fallen && setup.fallen(id))) {
			return no(Refusal::Unavailable, "Not now");
		}
		if (with_another(id, object)) {
			return no(Refusal::Unavailable, "Somebody else has it");
		}
		if (action->kind == Kind::Take || action->kind == Kind::Put) {
			return check_handing(id, a, status, object, *thing, *action, t);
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
		const ObjectAction* first = first_now(id, a, *thing, *action);
		t.object = object;
		t.data = thing->data;
		t.request = requests + 1;
		for (;;) {
			std::optional<Thing> later;
			PartPlaces places;
			if (first) {
				later = after(*thing, *first);
				places = places_with(*thing, sets_of(*first), 1);
			}
			switch (meets(action->when, later ? *later : *thing, id, places)) {
			case Met::No:
				return no(Refusal::Unavailable, "It cannot be done now");
			case Met::NotClear:
				return no(Refusal::NotClear, "Something is in the way");
			case Met::Yes:
				break;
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
		return {};
	}
	// Why check() has just said no, in more words than a player needs.
	std::string explain(EntityId id, EntityId object, std::string_view name, const InteractionAnswer& answer) const
	{
		const Thing* thing = usable(object);
		const ObjectAction* action = thing ? thing->data->action(name) : nullptr;
		if (answer || !action) {
			return answer.text;
		}
		const auto found = actors.find(id);
		const Actor nobody;
		const Actor& a = found == actors.end() ? nobody : found->second;
		const auto called = [&](EntityId entity) {
			const auto view = scene.view(entity);
			return view ? '\'' + std::string(view->name()) + '\'' : "entity " + std::to_string(entity);
		};
		const std::string why = answer.text + ": ", its = named(name);
		if (answer.refusal == Refusal::InUse) {
			const ObjectAction* first = action->first.empty() ? nullptr : thing->data->action(action->first);
			for (const auto& r : reserved) {
				if (r.object == object && r.actor != id && (mine(r, *thing->data, *action) || (first && mine(r, *thing->data, *first)))) {
					return why + called(r.actor);
				}
			}
			return answer.text;
		}
		if (answer.refusal == Refusal::Busy) {
			const Activity* t = a.hands && (action->hands_only || a.body.empty()) ? &*a.hands : a.body.empty() ? nullptr : &a.body.back();
			return t ? why + called(id) + " does " + named(t->action->id) + " with " + called(t->object) + "; wait for its end, or engine.interact.cancel(actor)" : answer.text;
		}
		if (answer.refusal == Refusal::HandsFull) {
			for (std::size_t h = 0; h < 2; ++h) {
				if (a.holding[h]) {
					return why + "the " + (h ? "right" : "left") + " one has " + called(a.holding[h]);
				}
			}
			return answer.text;
		}
		if (answer.refusal != Refusal::Unavailable) {
			return answer.text;
		}
		if (game && game->phase() != GamePhase::Playing) {
			return why + "the game's phase is " + to_string(game->phase()) + ", not playing";
		}
		if (setup.fallen && setup.fallen(id)) {
			return why + called(id) + " lies as a ragdoll";
		}
		if (const auto by = held.find(object); by != held.end() && by->second.actor != id) {
			return why + called(by->second.actor) + " holds " + called(object);
		}
		if (std::ranges::find(action->from, a.posture) == action->from.end()) {
			std::string from;
			for (const std::string& posture : action->from) {
				from += (from.empty() ? "" : " or ") + posture;
			}
			return why + its + " is done " + from + " ('from' in its file), and " + called(id) + " is " + a.posture;
		}
		// The first condition that does not hold: "lock unlocked, and it is locked". Empty: none, or only one for room.
		const auto lacks = [&](const ObjectAction& of, const Thing& as) -> std::string {
			for (const ObjectCondition& c : of.when) {
				using When = ObjectCondition::Kind;
				if (c.kind == When::Clear || meets({c}, as, id) != Met::No) {
					continue;
				}
				switch (c.kind) {
				case When::State:
					return c.when.state + ' ' + c.when.value + ", and it is " + value(as, c.when.state).value_or("nothing");
				case When::Actor: {
					const Thing* person = usable(id);
					const auto is = person ? value(*person, c.when.state) : std::nullopt;
					return "actor " + c.when.state + ' ' + c.when.value + ", and " + called(id) + (is ? "'s is " + *is : " has no such state");
				}
				case When::SelfFree:
					return "it to be in nobody's hand";
				case When::SelfHeld:
					return "it to be in the hand of " + called(id);
				case When::Holding:
					return called(id) + " to hold a thing with the tag " + c.tag + (c.when.state.empty() ? "" : " and " + c.when.state + ' ' + c.when.value);
				case When::Clear:
					break;
				}
			}
			return {};
		};
		// As check() went: with what its `first` changes, and without that where it cannot be done.
		const ObjectAction* first = hands_over(*action) ? nullptr : first_now(id, a, *thing, *action);
		if (first) {
			if (const std::string lack = lacks(*action, after(*thing, *first)); !lack.empty()) {
				return why + its + " needs " + lack;
			}
		}
		if (const std::string lack = lacks(*action, *thing); !lack.empty()) {
			std::string text = why + its + " needs " + lack;
			const ObjectAction* before = hands_over(*action) || action->first.empty() ? nullptr : thing->data->action(action->first);
			if (first) {
				// It was dropped for want of a place to stand.
				Activity t;
				t.object = object;
				t.data = thing->data;
				t.action = first;
				t.stand = first->stand.size();
				const auto status = game ? game->character_status(id) : std::nullopt;
				const auto place = status ? find_stand(id, t, status->place) : InteractionAnswer{};
				text += "; " + named(first->id) + " comes first, and that cannot be done" + (place ? "" : ": " + place.text);
			} else if (before && !a.body.empty()) {
				text += "; " + named(before->id) + " comes first only for somebody who does nothing else yet, and " + called(id) + " does " + named(a.body.back().action->id);
			} else if (before) {
				const std::string needs = lacks(*before, *thing);
				text += "; " + named(before->id) + " comes first, and " + (needs.empty() ? "that cannot be done now" : "it needs " + needs);
			}
			return text;
		}
		if (action->kind == Kind::Take && shut_away(object)) {
			return why + "it lies in a place that is shut";
		}
		return answer.text;
	}
	// Whether a reservation keeps an action from being begun.
	static bool mine(const InteractionReservation& r, const ObjectData& data, const ObjectAction& action)
	{
		using What = InteractionReservation::What;
		const auto states = states_of(action);
		return r.what == What::State ? states.contains(r.name) : r.what == What::Part ? parts_of(data, states).contains(r.name) || r.name == assets::object_self
			: r.name == action.hold || std::ranges::find(action.stand, r.name) != action.stand.end();
	}
	void begin(EntityId id, Actor& a, Activity t)
	{
		const bool standing = a.body.empty();
		// Who stands takes and puts with the whole body: they step up to it first.
		const Channel channel = t.action->hands_only && !(standing && hands_over(*t.action)) ? Channel::Hands : Channel::Body;
		++requests;
		t.actor = id;
		happened(InteractionEvent::What::Begin, t);
		reserve_all(id, channel, t, *t.action);
		if (hands_over(*t.action)) {
			reserve(id, channel, t, InteractionReservation::What::Part, std::string(assets::object_self));
			// The drawer it lies in, or goes into, is not shut meanwhile. At a table there is room for two.
			const Lies in = t.spot ? Lies{t.spot->object, nullptr, t.spot->part_name} : lies(t.object);
			if (in.object && posed_part(things.at(in.object), in.part_name)) {
				reserve(id, channel, t, InteractionReservation::What::Part, in.part_name, in.object);
			}
		}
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
	}

	bool resume(EntityId id, EntityId object, std::string_view name)
	{
		const auto status = game ? game->character_status(id) : std::nullopt;
		if (!status || game->phase() != GamePhase::Playing || (setup.fallen && setup.fallen(id))) {
			return false;
		}
		if (scene.structure_revision() != structure) {
			look_round();
		}
		const Thing* thing = usable(object);
		const ObjectAction* action = thing ? thing->data->action(name) : nullptr;
		if (!action || action->kind != Kind::Stay || action->hands_only || action->hold.empty() || !point(object, action->hold) || in_use(object, *thing->data, *action, id)) {
			return false;
		}
		Actor& a = actors[id];
		if (a.busy()) {
			return false;
		}
		Activity t;
		t.object = object;
		t.data = thing->data;
		t.action = action;
		t.request = requests + 1;
		t.stand = 0;
		while (t.stand < action->stand.size() && !on_floor(object, *action, action->stand[t.stand], id)) {
			++t.stand;
		}
		a.last = {};
		begin(id, a, std::move(t));
		begin_align(id, a);
		if (!a.held) {
			return false;
		}
		Activity& now = a.body.back();
		for (const auto& set : action->sets) {
			if (set.of != assets::ObjectSet::Of::Held) {
				(void)set_value(set.of == assets::ObjectSet::Of::Self ? object : id, set.to.state, set.to.value, true, 0, 0);
			}
		}
		a.glide = {};
		a.raised = 1;
		a.place = anchor(id, a).value_or(a.place);
		a.posture = action->posture.empty() ? "standing" : action->posture;
		look(id, a);
		begin_loop(now, a.clip);
		a.clip.blend = 0;
		put(id, a);
		return true;
	}

	// ---- Taking, holding and putting down ----

	static bool hands_over(const ObjectAction& action) { return action.kind == Kind::Take || action.kind == Kind::Put; }

	// Where one stands for an action.
	std::optional<CharacterPlace> stand_of(EntityId id, const Activity& t) const
	{
		return t.own_stand ? t.own_stand : t.stand < t.action->stand.size() ? on_floor(t.object, *t.action, t.action->stand[t.stand], id) : std::nullopt;
	}
	bool with_another(EntityId id, EntityId thing) const
	{
		const auto by = held.find(thing);
		return by != held.end() && by->second.actor != id;
	}

	// The object a thing belongs to, up from its parent: the drawer it lies in.
	struct Lies {
		EntityId object = 0;
		const assets::ObjectPlace* place = nullptr; // Null: in none of its places.
		std::string part_name = std::string(assets::object_self);
	};
	Lies lies(EntityId id) const
	{
		const auto parent = scene.parent_of(id);
		for (std::optional<EntityId> at = parent; at && *at; at = scene.parent_of(*at)) {
			const Thing* thing = usable(*at);
			if (!thing) {
				continue;
			}
			Lies out;
			out.object = *at;
			const auto world = scene.world_transform(id);
			for (const auto& place : thing->data->places) {
				const auto part = thing->parts.find(place.part);
				if (part != thing->parts.end() && part->second && is_under(*parent, part->second) &&
					inside(place, scene.world_transform(part->second)->matrix, {world->matrix[12], world->matrix[13], world->matrix[14]})) {
					out.place = &place;
					out.part_name = place.part;
					return out;
				}
			}
			for (const auto& [name, part] : thing->parts) {
				if (part && part != *at && is_under(*parent, part)) {
					out.part_name = name;
				}
			}
			return out;
		}
		return {};
	}
	static PartOffset frame_of(const assets::ObjectPlace& place) { return {place.at, place.rotation ? from_euler(*place.rotation) : Quat4{0, 0, 0, 1}}; }
	// Whether a point of the world is in a place, or not more than 5 cm out of it.
	static bool inside(const assets::ObjectPlace& place, const Matrix16& part, const ObjectVector& at)
	{
		const PartOffset in = undone(frame_of(place)) * out_of_world(part, {at, {0, 0, 0, 1}});
		return std::abs(in.at[0]) <= place.size[0] / 2 + 0.05 && std::abs(in.at[2]) <= place.size[2] / 2 + 0.05 && in.at[1] > -0.05 && in.at[1] < place.size[1] + 0.05;
	}
	// It lies in a drawer that is shut.
	bool shut_away(EntityId id) const
	{
		const Lies in = lies(id);
		return in.place && !in.place->when.empty() && meets(in.place->when, things.at(in.object), 0) != Met::Yes;
	}
	static bool posed_part(const Thing& thing, std::string_view part) { return std::ranges::find(thing.data->poses, part, &assets::ObjectPose::part) != thing.data->poses.end(); }
	// Whether a part of an object is on its way, or somebody else has hold of what moves it.
	bool part_moves(EntityId object, const std::string& part, EntityId but) const
	{
		const Thing& thing = things.at(object);
		if (std::ranges::any_of(thing.moves, [&](const Thing::Move& m) { return std::ranges::find(m.parts, part, &Thing::Move::Part::name) != m.parts.end(); })) {
			return true;
		}
		return posed_part(thing, part) && (taken(object, InteractionReservation::What::Part, part, but) || taken(object, InteractionReservation::What::State, thing.data->states[mover_of(*thing.data, part)].name, but));
	}

	// Half of the room a thing takes, in its own axes, world.
	ObjectVector half_size(EntityId id) const
	{
		const auto& size = usable(id)->data->size;
		const auto world = scene.world_transform(id);
		ObjectVector out{0.05, 0.05, 0.05};
		for (std::size_t i = 0; size && i < 3; ++i) {
			out[i] = (*size)[i] / 2 * length_of(world->matrix, i);
		}
		return out;
	}
	PartOffset place_now(EntityId id) const
	{
		const auto m = scene.world_transform(id)->matrix;
		return {{m[12], m[13], m[14]}, turn_of(m)};
	}
	// Where a thing is in the grip of a hand. The file says it for the left, gripped at the thing's front, its +Z; the right hand's
	// is the mirror image, and a quarter turn further another side is gripped, as deep in from its edge.
	PartOffset in_grip(EntityId id, std::size_t hand, int quarter) const
	{
		const Thing* thing = usable(id);
		const auto* carry = thing ? thing->data->carry(assets::ObjectCarry::Where::Hand) : nullptr;
		if (!carry) {
			return {};
		}
		PartOffset out{carry->at, from_euler(carry->rotation)};
		if (hand == 1) {
			out.at[0] = -out.at[0];
			out.turn[1] = -out.turn[1];
			out.turn[2] = -out.turn[2];
		}
		const ObjectVector half = half_size(id);
		const auto nearer = turned_by(out.turn, {0, 0, quarter % 2 ? half[2] - half[0] : 0});
		for (std::size_t i = 0; i < 3; ++i) {
			out.at[i] += nearer[i];
		}
		out.turn = out.turn * about_up(quarter);
		return out;
	}
	PartOffset before_eyes(EntityId id, std::size_t hand) const
	{
		const auto* carry = usable(id) ? usable(id)->data->carry(assets::ObjectCarry::Where::View) : nullptr;
		PartOffset out{carry ? carry->at : ObjectVector{0.36, -0.36, 0.52}, from_euler(carry ? carry->rotation : ObjectVector{35, 205, 0})};
		if (hand == 1) {
			out.at[0] = -out.at[0];
			out.turn[1] = -out.turn[1];
			out.turn[2] = -out.turn[2];
		}
		return out;
	}
	static Quat4 about_up(int quarter)
	{
		const double half = quarter * std::numbers::pi / 4;
		return {0, std::sin(half), 0, std::cos(half)};
	}
	// Which way the fingers point, seen from above; nothing when it is up or down.
	static std::optional<double> fingers_of(const PartOffset& grip)
	{
		const auto way = turned_by(grip.turn, {0, 0, -1});
		return std::hypot(way[0], way[2]) > 0.3 ? std::optional(std::atan2(way[0], way[2])) : std::nullopt;
	}
	static PVec3 vec(const ObjectVector& v) { return {float(v[0]), float(v[1]), float(v[2])}; }

	// How somebody looks. A look between two ticks is in the scene only once the host has drawn a frame, so in first person it is
	// asked of the game.
	InteractionLook look_of(EntityId id, const CharacterStatus& status) const
	{
		InteractionLook out;
		out.at = status.place.feet;
		out.at.y += standing_eyes;
		if (const auto* person = character(id)) {
			const auto a = actors.find(id);
			const auto now = std::ranges::find(person->postures, a == actors.end() ? std::string("standing") : a->second.posture, &ObjectCharacter::Posture::name);
			if (now != person->postures.end() && now->camera > 0) {
				out.at.y = status.place.feet.y + float(now->camera);
			}
		}
		if (const auto view = game->player_view(); view && game->player() == id) {
			out.yaw = view->yaw;
			out.pitch = view->pitch;
			out.first_person = true;
			return out;
		}
		double x = std::sin(status.place.facing), z = std::cos(status.place.facing); // Which way the body faces.
		if (const auto camera = id == game->controlled() ? scene.world_transform(game->third_person_camera_entity()) : std::nullopt) {
			const auto& m = camera->matrix;
			out.pitch = std::asin(std::clamp(-m[9], -1.0, 1.0));
			if (const double l = std::hypot(m[8], m[10]); l > 1e-6) {
				const double cx = -m[8] / l, cz = -m[10] / l;
				// Halfway while they agree; the further they part the more it is the camera's, and from a right angle on it alone: who
				// stands with their back to a thing and looks round at it means that thing.
				const double body = std::max(0.0, cx * x + cz * z);
				x = cx + body * x;
				z = cz + body * z;
			}
		}
		out.yaw = std::atan2(-x, -z);
		return out;
	}

	// The hand that takes a thing: as the action says, else the one on whose side it is, else the reaching clip's own; the other one
	// where that is not free. Nothing with both full.
	std::optional<std::size_t> taking_hand(const Actor& a, ObjectHand asked, std::optional<double> left, std::size_t clips) const
	{
		std::array<bool, 2> free{!a.holding[0], !a.holding[1]};
		if (!a.body.empty()) {
			for (std::size_t h = 0; h < 2; ++h) {
				free[h] = free[h] && a.body.back().grips[h].empty();
			}
		}
		if (asked != ObjectHand::Any) {
			const std::size_t h = asked == ObjectHand::Left ? 0 : 1;
			return free[h] ? std::optional(h) : std::nullopt;
		}
		const std::size_t first = left && std::abs(*left) > to_a_side ? (*left > 0 ? 0 : 1) : clips;
		return free[first] ? std::optional(first) : free[1 - first] ? std::optional(1 - first) : std::nullopt;
	}
	// How far to somebody's left a point is.
	static double to_the_left(const CharacterPlace& of, PVec3 at)
	{
		return (double(at.x) - double(of.feet.x)) * std::cos(of.facing) - (double(at.z) - double(of.feet.z)) * std::sin(of.facing);
	}

	// Where somebody can stand so that a hand gets to a grip: before it, as its fingers point, else a little to one side of what
	// stands there, a chair at the table, facing the grip.
	std::optional<CharacterPlace> stand_for(EntityId id, const PartOffset& grip, std::size_t hand, double most, float floor_now, std::span<const EntityId> beside) const
	{
		const auto facing = fingers_of(grip);
		if (!facing) {
			return std::nullopt;
		}
		const double side = hand == 0 ? before_shoulder : -before_shoulder;
		std::vector<double> distances;
		for (double d = arms_length; d <= most + 1e-6; d += arms_step) {
			distances.push_back(d);
		}
		for (double d = arms_length - arms_step; d >= arms_shortest - 1e-6; d -= arms_step) {
			distances.push_back(d);
		}
		physics::RaycastFilter others;
		others.ignore = id;
		others.beside = beside;
		for (const double aside : {0.0, 20.0, -20.0, 40.0, -40.0}) {
			const double turned = shorter(*facing + aside * degree), fx = std::sin(turned), fz = std::cos(turned);
			for (const double d : distances) {
				const PVec3 at{float(grip.at[0] - fx * d - fz * side), floor_now, float(grip.at[2] - fz * d + fx * side)};
				const auto floor = floor_under(at, id);
				if (!floor || std::abs(*floor - double(floor_now)) > level) {
					continue;
				}
				const CharacterPlace place{{at.x, float(*floor), at.z}, turned};
				if (!game->character_fits(id, place)) {
					continue;
				}
				// Nothing between the chest and the grip: no wall, no shelf above it.
				const PVec3 from{at.x, float(*floor) + chest, at.z}, way{float(grip.at[0]) - from.x, float(grip.at[1]) + 0.03f - from.y, float(grip.at[2]) - from.z};
				const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
				if (length > 0.05f && physics.raycast(from, {way.x / length, way.y / length, way.z / length}, length - 0.02f, others)) {
					continue;
				}
				return place;
			}
		}
		return std::nullopt;
	}
	// The way to the first of some places that can be walked to in a straight line; else the shortest way round.
	std::optional<std::size_t> way_to(EntityId id, EntityId object, const CharacterPlace& from, const std::vector<CharacterPlace>& places, std::vector<PVec3>& way) const
	{
		for (std::size_t i = 0; i < places.size(); ++i) {
			if (flat(from.feet, places[i].feet) <= longest_way && ways.clear(id, from.feet, places[i].feet)) {
				way = {places[i].feet};
				return i;
			}
		}
		std::optional<std::size_t> best;
		double shortest = longest_way;
		for (std::size_t i = 0; i < places.size(); ++i) {
			auto round = ways.find(id, object, from.feet, places[i].feet);
			double metres = 0;
			for (std::size_t k = 0; round && k < round->size(); ++k) {
				metres += flat(k ? (*round)[k - 1] : from.feet, (*round)[k]);
			}
			if (round && metres < shortest) {
				shortest = metres;
				best = i;
				way = std::move(*round);
			}
		}
		return best;
	}

	// Whether something can be taken, or put down, and how. Changes nothing.
	InteractionAnswer check_handing(EntityId id, const Actor& a, const CharacterStatus& status, EntityId object, const Thing& thing, const ObjectAction& action, Activity& t) const
	{
		if (a.hands || (!a.body.empty() && a.body.back().step != Step::Loop)) {
			return no(Refusal::Busy, "Not while doing something else");
		}
		if (std::ranges::find(action.from, a.posture) == action.from.end()) {
			return no(Refusal::Unavailable, "Not while " + a.posture);
		}
		const bool take = action.kind == Kind::Take, standing = a.body.empty();
		if (take ? held.contains(object) || shut_away(object) : !held.contains(object)) {
			return no(Refusal::Unavailable, "It cannot be done now");
		}
		if (const Met met = meets(action.when, thing, id); met != Met::Yes) {
			return met == Met::No ? no(Refusal::Unavailable, "It cannot be done now") : no(Refusal::NotClear, "Something is in the way");
		}
		if (in_use(object, *thing.data, action, id) || taken(object, InteractionReservation::What::Part, assets::object_self, id)) {
			return no(Refusal::InUse, "Somebody else is using it");
		}
		t.object = object;
		t.data = thing.data;
		t.request = requests + 1;
		t.action = &action;
		t.stand = action.stand.size();
		const double most = action.reach.value_or(standing ? takes_from : hand_reach);
		return take ? check_take(id, a, status, action, standing, most, t) : check_put(id, status, standing, most, t);
	}
	InteractionAnswer check_take(EntityId id, const Actor& a, const CharacterStatus& status, const ObjectAction& action, bool standing, double most, Activity& t) const
	{
		const Lies in = lies(t.object);
		if (in.object && part_moves(in.object, in.part_name, id)) {
			return no(Refusal::InUse, "Somebody else is using it");
		}
		const PartOffset now = place_now(t.object);
		const auto* person = character(id);
		const auto* reach = person && action.enter_reach ? reach_at(*person, now.at[1] - double(status.place.feet.y)) : nullptr;
		const std::size_t clips = reach && reach->hand == ObjectHand::Right ? 1 : 0;
		if (!action.hands.empty()) {
			// The file names the grip. It is in the hand as `carry` has it from the touch on.
			if (standing && !action.stand.empty()) {
				if (const auto found = find_stand(id, t, status.place); !found) {
					return found;
				}
			}
			if (!choose_hands(id, a, standing ? Channel::Body : Channel::Hands, t, double(status.place.feet.y))) {
				return no(Refusal::HandsFull, "The hands are full");
			}
			t.hand = t.grips[0].empty() ? 1 : 0;
			const auto p = point(t.object, t.grips[t.hand]);
			if (!p) {
				return no(Refusal::Unavailable, "It cannot be done now");
			}
			t.grip = {{double(p->at.x), double(p->at.y), double(p->at.z)}, p->rotation.value_or(now.turn)};
			t.grips = {};
			t.mirrored = action.enter_reach && t.hand != clips;
			if (standing && action.stand.empty()) {
				return stand_before(id, status, most, {t.grip}, t);
			}
			return !standing && flat(vec(t.grip.at), status.place.feet) > most ? no(Refusal::TooFar, "It is too far away") : InteractionAnswer{};
		}
		const auto hand = taking_hand(a, action.take->hand, standing ? std::nullopt : std::optional(to_the_left(status.place, vec(now.at))), clips);
		if (!hand) {
			return no(Refusal::HandsFull, "The hands are full");
		}
		t.hand = *hand;
		t.mirrored = action.enter_reach && t.hand != clips;
		std::array<PartOffset, 4> sides;
		for (int quarter = 0; quarter < 4; ++quarter) {
			sides[std::size_t(quarter)] = now * undone(in_grip(t.object, t.hand, quarter));
		}
		if (standing && !action.stand.empty()) {
			if (const auto found = find_stand(id, t, status.place); !found) {
				return found;
			}
		} else if (standing) {
			return stand_before(id, status, most, {sides.begin(), sides.end()}, t);
		}
		// From where one is: the side the arm comes from.
		const auto stand = stand_of(id, t).value_or(status.place);
		const double wanted = towards(stand, vec(now.at));
		double least = std::numeric_limits<double>::infinity();
		for (int quarter = 0; quarter < 4; ++quarter) {
			const auto& grip = sides[std::size_t(quarter)];
			const double off = std::abs(shorter(fingers_of(grip).value_or(wanted) - wanted));
			if (off < least - 1e-6) {
				least = off;
				t.quarter = quarter;
				t.grip = grip;
			}
		}
		if (standing) {
			return {};
		}
		if (flat(vec(t.grip.at), status.place.feet) > most) {
			return no(Refusal::TooFar, "It is too far away");
		}
		return {};
	}
	// The way an arm goes out from a body to a point: straight ahead for what is before it.
	static double towards(const CharacterPlace& from, PVec3 at)
	{
		if (flat(from.feet, at) < 0.05) {
			return from.facing;
		}
		const double there = std::atan2(double(at.x) - double(from.feet.x), double(at.z) - double(from.feet.z));
		return std::abs(shorter(there - from.facing)) > 45 * degree ? there : from.facing;
	}
	// Finds where to stand for one of some grips (their place in the list is the quarter), the nearest first.
	InteractionAnswer stand_before(EntityId id, const CharacterStatus& status, double most, const std::vector<PartOffset>& grips, Activity& t) const
	{
		std::vector<EntityId> beside = under(t.object);
		if (const Lies in = lies(t.object); in.object) {
			const auto its = under(things.at(in.object).parts.at(in.part_name), true);
			beside.insert(beside.end(), its.begin(), its.end());
		}
		std::vector<std::pair<double, std::size_t>> order;
		for (std::size_t i = 0; i < grips.size(); ++i) {
			const double yaw = fingers_of(grips[i]).value_or(0);
			const PVec3 before{float(grips[i].at[0] - std::sin(yaw) * arms_length), 0, float(grips[i].at[2] - std::cos(yaw) * arms_length)};
			order.emplace_back(std::round(flat(before, status.place.feet) * 1000), i);
		}
		std::ranges::sort(order);
		std::vector<CharacterPlace> places;
		std::vector<std::size_t> which;
		for (const auto& [away, i] : order) {
			(void)away;
			if (const auto place = stand_for(id, grips[i], t.hand, most, status.place.feet.y, beside)) {
				places.push_back(*place);
				which.push_back(i);
			}
		}
		if (places.empty()) {
			return no(Refusal::NoRoom, "There is no room to stand there");
		}
		const auto found = way_to(id, t.object, status.place, places, t.way);
		if (!found) {
			return no(Refusal::NoRoom, "There is no way there");
		}
		t.own_stand = places[*found];
		t.quarter = int(which[*found]);
		t.grip = grips[which[*found]];
		return {};
	}

	// ---- Where a thing is put ----

	// Two boxes on one floor, each turned about the vertical, as seen from above.
	static bool overlap(const PartOffset& a, double ax, double az, const PartOffset& b, double bx, double bz)
	{
		const auto axis = [](const PartOffset& p, bool x) {
			const auto v = turned_by(p.turn, x ? ObjectVector{1, 0, 0} : ObjectVector{0, 0, 1});
			const double l = std::max(std::hypot(v[0], v[2]), 1e-9);
			return std::array{v[0] / l, v[2] / l};
		};
		const std::array axes{axis(a, true), axis(a, false), axis(b, true), axis(b, false)};
		const std::array half{ax, az, bx, bz};
		const double x = b.at[0] - a.at[0], z = b.at[2] - a.at[2];
		return std::ranges::all_of(axes, [&](const auto& over) {
			double reach = 0;
			for (std::size_t i = 0; i < 4; ++i) {
				reach += half[i] * std::abs(axes[i][0] * over[0] + axes[i][1] * over[1]);
			}
			return std::abs(x * over[0] + z * over[1]) < reach - 1e-4;
		});
	}
	// Room that is taken though nothing solid need be there: another thing's own box, and the spot somebody else is about to use.
	struct Filled {
		PartOffset at;
		ObjectVector half{};
	};
	// Those that may reach into a circle round a point.
	std::vector<Filled> filled_near(EntityId id, EntityId thing, const ObjectVector& middle, double radius) const
	{
		std::vector<Filled> out;
		const auto near_it = [&](double x, double z, const ObjectVector& half) { return std::hypot(x - middle[0], z - middle[2]) < radius + std::hypot(half[0], half[2]) + half[1]; };
		for (const auto& [other, what] : things) {
			if (other == thing || !what.data || !what.data->size) {
				continue;
			}
			const auto m = scene.world_transform(other)->matrix; // A copy: the transform is a temporary.
			if (const ObjectVector half = half_size(other); near_it(m[12], m[14], half) && !held.contains(other) && !is_under(other, thing)) {
				out.push_back({place_now(other), half});
			}
		}
		for (const auto& [other, a] : actors) {
			const auto add = [&](const Activity& t) {
				if (other != id && t.spot && !t.handed) {
					out.push_back({t.spot->world, half_size(t.object)});
				}
			};
			std::ranges::for_each(a.body, add);
			if (a.hands) {
				add(*a.hands);
			}
		}
		return out;
	}
	// Whether a box that stands somewhere has room there: nothing filled and nothing solid, the furniture it stands on and all that
	// belongs to it included. `without`: what is asked for, and who asks.
	bool room_for(const PartOffset& at, const ObjectVector& half, std::span<const Filled> filled, std::span<const EntityId> without) const
	{
		if (std::ranges::any_of(filled, [&](const Filled& f) { return std::abs(f.at.at[1] - at.at[1]) < half[1] + f.half[1] - 0.002 && overlap(at, half[0], half[2], f.at, f.half[0], f.half[2]); })) {
			return false;
		}
		// It stands on something, which is not in its way: 2 mm over it.
		const auto up = turned_by(at.turn, {0, 1, 0});
		const physics::Pose box{{float(at.at[0] + up[0] * 0.002), float(at.at[1] + up[1] * 0.002), float(at.at[2] + up[2] * 0.002)}, {float(at.turn[0]), float(at.turn[1]), float(at.turn[2]), float(at.turn[3])}};
		return physics.box_free(scene, box, {float(half[0]), float(std::max(half[1] - 0.002, 0.001)), float(half[2])}, without);
	}
	std::vector<EntityId> without_it(EntityId id, EntityId thing) const
	{
		auto out = under(thing);
		out.push_back(id);
		return out;
	}
	bool spot_free(EntityId id, EntityId thing, const Spot& spot) const
	{
		return room_for(spot.world, half_size(thing), filled_near(id, thing, spot.world.at, std::hypot(half_size(thing)[0], half_size(thing)[2])), without_it(id, thing));
	}

	// Where in a place a thing can lie, turned one way or by half a turn from it, which takes the same room: where it is looked at
	// first, then all over the place by `spot_step`, the nearest first and always in the same order.
	struct Spots {
		struct At {
			double off = 0, x = 0, z = 0; // On the place.
			int i = -1, k = -1;           // In the grid; the one looked at is not in it.
			std::int8_t free = -1;        // Not known yet.
		};
		std::vector<At> all;
		int across = 1, along = 1; // Spots of the grid that are asked for together.
		int blocks = 1;            // In a row.
		std::vector<std::int8_t> full; // By block.
	};
	static Spots spots_of(double ax, double az, double rx, double rz, double hx, double hz)
	{
		Spots out;
		const int nx = int(rx / spot_step), nz = int(rz / spot_step);
		out.all.push_back({0, ax, az});
		for (int i = 0; i <= 2 * nx; ++i) {
			for (int k = 0; k <= 2 * nz; ++k) {
				const double x = (i - nx) * spot_step, z = (k - nz) * spot_step;
				out.all.push_back({1 + std::round(std::hypot(x - ax, z - az) * 1000), x, z, i, k});
			}
		}
		std::ranges::stable_sort(out.all, {}, &Spots::At::off);
		out.across = 1 + int(hx / spot_step);
		out.along = 1 + int(hz / spot_step);
		out.blocks = 2 * nx / out.across + 1;
		out.full.assign(std::size_t(out.blocks * (2 * nz / out.along + 1)), -1);
		return out;
	}
	// A thing that lies anywhere in a block of neighbouring spots covers the block's middle: with something there none of them is free.
	// So a full table is not asked about spot by spot.
	template <typename Room> static bool free_at(Spots& spots, Spots::At& s, double rx, double rz, double hx, double hz, const Room& room)
	{
		if (s.free >= 0) {
			return s.free > 0;
		}
		if (s.i >= 0 && spots.across * spots.along > 1) {
			const int bi = s.i / spots.across, bk = s.k / spots.along;
			auto& full = spots.full[std::size_t(bk * spots.blocks + bi)];
			if (full < 0) {
				const double wide = (spots.across - 1) / 2.0, deep = (spots.along - 1) / 2.0;
				full = !room((bi * spots.across + wide - int(rx / spot_step)) * spot_step, (bk * spots.along + deep - int(rz / spot_step)) * spot_step, hx - wide * spot_step, hz - deep * spot_step);
			}
			if (full) {
				s.free = 0;
				return false;
			}
		}
		s.free = room(s.x, s.z, hx, hz);
		return s.free > 0;
	}

	// A place that is looked at, and where: the nearest in it to the look.
	struct Looked {
		EntityId object = 0, part = 0;
		const assets::ObjectPlace* place = nullptr;
		Matrix16 world{};
		PartOffset frame;     // The place on the part.
		ObjectVector scale{}; // Of the part.
		ObjectVector aim{};   // In the place's own axes, world metres.
		double off = 0;
	};
	std::vector<Looked> looked_at_by(EntityId id, const CharacterStatus& status, EntityId thing) const
	{
		const InteractionLook look = look_of(id, status);
		const double lx = -std::sin(look.yaw), lz = -std::cos(look.yaw);
		std::vector<Looked> out;
		for (const auto& [other, what] : things) {
			if (!what.data || what.data->places.empty() || other == thing || held.contains(other) || is_under(other, thing)) {
				continue;
			}
			for (const auto& place : what.data->places) {
				const auto part = what.parts.find(place.part);
				if (part == what.parts.end() || !part->second || (!place.when.empty() && meets(place.when, what, 0) != Met::Yes)) {
					continue;
				}
				Looked p;
				p.object = other;
				p.part = part->second;
				p.place = &place;
				p.world = scene.world_transform(part->second)->matrix;
				p.frame = frame_of(place);
				p.scale = {length_of(p.world, 0), length_of(p.world, 1), length_of(p.world, 2)};
				const PartOffset origin = in_world(p.world, p.frame);
				// Where the look comes down on it.
				double away = looked_at;
				if (look.first_person) {
					const double down = double(look.at.y) - origin.at[1], slope = -std::tan(look.pitch);
					away = down > 0 && slope > 1e-3 ? std::min(down / slope, place_reach) : place_reach;
				}
				const PartOffset aim{{double(status.place.feet.x) + lx * away, origin.at[1], double(status.place.feet.z) + lz * away}, {0, 0, 0, 1}};
				p.aim = (undone(origin) * aim).at;
				const ObjectVector on{std::clamp(p.aim[0], -place.size[0] / 2 * p.scale[0], place.size[0] / 2 * p.scale[0]), 0,
					std::clamp(p.aim[2], -place.size[2] / 2 * p.scale[2], place.size[2] / 2 * p.scale[2])};
				const auto nearest = (origin * PartOffset{on, {0, 0, 0, 1}}).at;
				p.off = std::hypot(nearest[0] - aim.at[0], nearest[2] - aim.at[2]);
				if (flat(vec(nearest), status.place.feet) > place_reach) {
					continue;
				}
				if (look.first_person) {
					const double x = nearest[0] - double(look.at.x), y = nearest[1] - double(look.at.y), z = nearest[2] - double(look.at.z), l = std::max(std::sqrt(x * x + y * y + z * z), 1e-6);
					const double cos = (x * lx * std::cos(look.pitch) + y * std::sin(look.pitch) + z * lz * std::cos(look.pitch)) / l;
					if (cos < put_cone) {
						continue;
					}
					p.off = 1 - cos;
				} else if (p.off > looked_past) {
					continue;
				}
				out.push_back(p);
			}
		}
		// Of two over each other, a drawer drawn out of its chest, the one more straight before the person first.
		std::ranges::stable_sort(out, {}, [](const Looked& p) { return std::round(p.off * 1000); });
		return out;
	}
	InteractionAnswer check_put(EntityId id, const CharacterStatus& status, bool standing, double most, Activity& t) const
	{
		const Held& by = held.at(t.object);
		t.hand = by.hand;
		t.quarter = by.quarter;
		const auto* person = character(id);
		const PartOffset from_grip = undone(in_grip(t.object, t.hand, t.quarter));
		const ObjectVector half = half_size(t.object);
		const auto places = looked_at_by(id, status, t.object);
		const auto without = without_it(id, t.object);
		bool in_reach = false, room = false, busy = false;
		for (const Looked& p : places) {
			if (part_moves(p.object, p.place->part, id)) {
				busy = true;
				continue;
			}
			const PartOffset origin = in_world(p.world, p.frame);
			const double height = origin.at[1] + half[1] - double(status.place.feet.y);
			if (person && t.action->enter_reach && !person->reaches.empty() &&
				std::ranges::none_of(person->reaches, [&](const auto& r) { return height > r.low - 0.05 && height < r.high + 0.05; })) {
				continue; // On top of the wardrobe.
			}
			if (p.place->size[1] * p.scale[1] < 2 * half[1] - 1e-6) {
				continue;
			}
			// The four ways it can lie, the one first that has the gripped side to the person.
			const double wanted = towards(status.place, vec((origin * PartOffset{{p.aim[0], 0, p.aim[2]}, {0, 0, 0, 1}}).at));
			std::array<std::pair<double, int>, 4> turns;
			for (int q = 0; q < 4; ++q) {
				const PartOffset grip = PartOffset{{}, origin.turn * about_up(q)} * from_grip;
				turns[std::size_t(q)] = {std::round(std::abs(shorter(fingers_of(grip).value_or(wanted) - wanted)) * 1000), q};
			}
			std::ranges::sort(turns);
			std::array<std::optional<Spots>, 2> lies_so; // Half a turn takes the same room.
			std::optional<std::vector<Filled>> filled;
			for (const auto& [off, q] : turns) {
				if (!standing && off > 50 * degree * 1000) {
					break; // The wrist does not turn that far.
				}
				const double hx = q % 2 ? half[2] : half[0], hz = q % 2 ? half[0] : half[2];
				const double rx = p.place->size[0] / 2 * p.scale[0] - hx, rz = p.place->size[2] / 2 * p.scale[2] - hz;
				if (rx < -1e-6 || rz < -1e-6) {
					continue;
				}
				auto& spots = lies_so[std::size_t(q % 2)];
				if (!spots) {
					const double wide = std::max(rx, 0.0), deep = std::max(rz, 0.0);
					spots = spots_of(std::clamp(p.aim[0], -wide, wide), std::clamp(p.aim[2], -deep, deep), wide, deep, hx, hz);
				}
				// Its box in its own axes, the place's across being its own along when it lies a quarter turned.
				const auto room_at = [&](double x, double z, double across, double along) {
					return room_for(origin * PartOffset{{x, half[1], z}, about_up(q)}, q % 2 ? ObjectVector{along, half[1], across} : ObjectVector{across, half[1], along}, *filled, without);
				};
				std::size_t walked = 0;
				for (auto& s : spots->all) {
					Spot spot;
					spot.object = p.object;
					spot.part = p.part;
					spot.place = p.place->name;
					spot.part_name = p.place->part;
					spot.world = origin * PartOffset{{s.x, half[1], s.z}, about_up(q)};
					spot.local = out_of_world(p.world, spot.world);
					const PartOffset grip = spot.world * from_grip;
					if (!standing && flat(vec(grip.at), status.place.feet) > most) {
						continue;
					}
					in_reach = true;
					if (!filled) {
						filled = filled_near(id, t.object, origin.at, std::hypot(p.place->size[0] * p.scale[0], p.place->size[2] * p.scale[2]) / 2 + p.place->size[1] * p.scale[1]);
					}
					if (!free_at(*spots, s, std::max(rx, 0.0), std::max(rz, 0.0), hx, hz, room_at)) {
						continue;
					}
					room = true;
					if (!standing) {
						t.grip = grip;
						t.spot = std::move(spot);
						break;
					}
					if (++walked > spots_walked_to) {
						break;
					}
					const auto beside = under(p.part, true);
					const auto place = stand_for(id, grip, t.hand, most, status.place.feet.y, beside);
					if (place && way_to(id, p.object, status.place, {*place}, t.way)) {
						t.own_stand = place;
						t.grip = grip;
						t.spot = std::move(spot);
						break;
					}
				}
				if (t.spot) {
					const auto* reach = person && t.action->enter_reach ? reach_at(*person, t.grip.at[1] - double(status.place.feet.y)) : nullptr;
					t.mirrored = reach && t.hand != (reach->hand == ObjectHand::Right ? 1u : 0u);
					return {};
				}
			}
		}
		if (places.empty()) {
			return no(Refusal::Unavailable, "There is nowhere to put it");
		}
		if (busy) {
			return no(Refusal::InUse, "Somebody else is using it");
		}
		if (!in_reach && !standing) {
			return no(Refusal::TooFar, "It is too far away");
		}
		return no(Refusal::NoRoom, room ? "There is no room to stand there" : "There is no room for it");
	}

	// ---- From place to hand and back ----

	// One transaction: another parent and the place under it, with the size it has.
	bool move_under(EntityId thing, EntityId parent, const PartOffset& world)
	{
		const auto now = scene.world_transform(thing);
		const auto above = parent ? scene.world_transform(parent) : std::nullopt;
		if (!now || (parent && !above)) {
			return false;
		}
		const PartOffset local = above ? out_of_world(above->matrix, world) : world;
		Transform to;
		to.position = {local.at[0], local.at[1], local.at[2]};
		to.rotation = {local.turn[0], local.turn[1], local.turn[2], local.turn[3]};
		return put_under(thing, parent, to);
	}
	// The same with the place as it will stand in the scene, but for the size, which stays what it is.
	bool put_under(EntityId thing, EntityId parent, Transform to)
	{
		const auto now = scene.world_transform(thing);
		const auto above = parent ? scene.world_transform(parent) : std::nullopt;
		if (!now || (parent && !above)) {
			return false;
		}
		const auto size = [&](std::size_t i) {
			// As it was made, unless somebody has changed that: taken and put down a hundred times it is still the same to the bit.
			const double is = length_of(now->matrix, i), was = things.at(thing).scale[i];
			return (std::abs(is - was) < 1e-9 * was ? was : is) / (above ? length_of(above->matrix, i) : 1);
		};
		to.scale = {size(0), size(1), size(2)};
		std::vector<commands::Command> both;
		if (scene.parent_of(thing) != std::optional(parent)) {
			both.push_back(commands::SetParent{thing, parent});
		}
		both.push_back(commands::SetTransform{thing, to});
		if (const auto done = bus.execute(moves_parts, bus.revision(), std::span<const commands::Command>(both)); !done) {
			problem(thing, "it could not be moved: " + done.error().message);
			return false;
		}
		for (const EntityId id : under(thing)) {
			physics.leave_out(id, held.contains(thing));
		}
		handed.push_back(thing);
		return true;
	}
	void forget_held(EntityId thing)
	{
		if (const auto by = held.find(thing); by != held.end()) {
			if (const auto a = actors.find(by->second.actor); a != actors.end()) {
				a->second.holding[by->second.hand] = 0;
			}
			held.erase(by);
		}
		if (scene.contains(thing)) {
			for (const EntityId id : under(thing)) {
				physics.leave_out(id, false);
			}
		}
	}
	bool into_hand(EntityId id, Actor& a, EntityId thing, std::size_t hand, int quarter)
	{
		const auto status = game->character_status(id);
		if (!status) {
			return false;
		}
		const double facing = status->place.facing;
		const PartOffset body{{double(status->place.feet.x), double(status->place.feet.y), double(status->place.feet.z)}, {0, std::sin(facing / 2), 0, std::cos(facing / 2)}};
		held[thing] = {id, hand, quarter, ++serials};
		if (!move_under(thing, id, body * PartOffset{{hand == 0 ? beside_body : -beside_body, beside_height, 0}, {0, 0, 0, 1}})) {
			held.erase(thing);
			return false;
		}
		a.holding[hand] = thing;
		a.last_seen = status->place;
		a.mortal = game->health(id).has_value();
		return true;
	}
	bool hold(EntityId id, EntityId thing, std::size_t hand, int quarter)
	{
		if (scene.structure_revision() != structure) {
			look_round();
		}
		const Thing* what = usable(thing);
		if (hand > 1 || !what || what->data->character || !what->data->carry(assets::ObjectCarry::Where::Hand) || held.contains(thing) || !game || !game->character_status(id) ||
			taken(thing, InteractionReservation::What::Part, assets::object_self, 0) || (setup.fallen && setup.fallen(id))) {
			return false;
		}
		Actor& a = actors[id];
		return !a.holding[hand] && into_hand(id, a, thing, hand, ((quarter % 4) + 4) % 4);
	}

	// The touch of a `take` or a `put`, once it is there; anything else has nothing to do here. A refusal: it went no further.
	InteractionAnswer hand_over(EntityId id, Actor& a, Activity& t)
	{
		if (t.handed || !hands_over(*t.action) || t.n < moment(t, t.action->take ? t.action->take->at : *t.action->put)) {
			return {};
		}
		if (t.action->take) {
			if (held.contains(t.object) || a.holding[t.hand]) {
				return no(Refusal::InUse, "Somebody else has it");
			}
			const PartOffset grip = t.action->hands.empty() ? place_now(t.object) * undone(in_grip(t.object, t.hand, t.quarter)) : t.grip;
			if (shut_away(t.object) || flat(vec(grip.at), vec(t.grip.at)) > moved_since || std::abs(grip.at[1] - t.grip.at[1]) > moved_since) {
				return no(Refusal::Blocked, "It is not there any more");
			}
			if (!into_hand(id, a, t.object, t.hand, t.quarter)) {
				return no(Refusal::Unavailable, "Not now");
			}
			t.handed = true;
			return {};
		}
		// Somebody else has taken it out of the hand, by giving it another parent.
		if (const auto by = held.find(t.object); by == held.end() || by->second.actor != id) {
			return no(Refusal::Blocked, "It is not in the hand any more");
		}
		// The very spot that was found; what came there meanwhile is seen now, and then the thing stays in the hand.
		const Thing* on = usable(t.spot->object);
		const auto place = on ? std::ranges::find(on->data->places, t.spot->place, &assets::ObjectPlace::name) : decltype(on->data->places.end()){};
		const auto part = scene.world_transform(t.spot->part);
		if (!on || !part || place == on->data->places.end() || (!place->when.empty() && meets(place->when, *on, 0) != Met::Yes)) {
			return no(Refusal::Blocked, "It cannot be put there any more");
		}
		t.spot->world = in_world(part->matrix, t.spot->local);
		const PartOffset grip = t.spot->world * undone(in_grip(t.object, t.hand, t.quarter));
		if (flat(vec(grip.at), vec(t.grip.at)) > moved_since || !spot_free(id, t.object, *t.spot)) {
			return no(Refusal::Blocked, "There is no room for it any more");
		}
		out_of_hand(a, t.object, t.spot->part, t.spot->world);
		t.handed = true;
		return {};
	}
	void out_of_hand(Actor& a, EntityId thing, EntityId parent, const PartOffset& world)
	{
		a.holding[held.at(thing).hand] = 0;
		held.erase(thing);
		(void)move_under(thing, parent, world);
	}

	// All somebody holds onto the floor by them. `going`: what is removed with them.
	void lay_down(EntityId id, Actor& a, EntityId going = 0)
	{
		for (const EntityId thing : std::array(a.holding)) {
			if (!thing) {
				continue;
			}
			if (!scene.contains(thing)) {
				forget_held(thing);
				continue;
			}
			out_of_hand(a, thing, 0, floor_spot(id, a, thing, going ? going : id));
		}
	}
	PartOffset floor_spot(EntityId id, const Actor& a, EntityId thing, EntityId going, const std::vector<std::pair<EntityId, PartOffset>>& laid = {}) const
	{
		const auto status = game ? game->character_status(id) : std::nullopt;
		const CharacterPlace at = status ? status->place : a.last_seen;
		const ObjectVector half = half_size(thing);
		const Quat4 turn{0, std::sin(at.facing / 2), 0, std::cos(at.facing / 2)};
		std::vector<EntityId> beside = under(going);
		const auto own = under(thing);
		beside.insert(beside.end(), own.begin(), own.end());
		beside.push_back(id);
		// The floor below where they are; who falls below all floors leaves it where they last stood or passed.
		const auto below = [&](double x, double z) {
			physics::RaycastFilter others;
			others.ignore = id;
			others.beside = beside;
			const auto hit = physics.raycast({float(x), at.feet.y + float(level), float(z)}, {0, -1, 0}, 10, others);
			return hit && hit->normal.y > 0.7f ? std::optional(double(hit->point.y)) : std::nullopt;
		};
		const auto under_them = below(double(at.feet.x), double(at.feet.z));
		const double floor = under_them.value_or(double(at.feet.y));
		physics::RaycastFilter walls;
		walls.ignore = id;
		walls.beside = beside;
		// Beside them, not under them, where there is room for that.
		for (const int ring : {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 3, 4, 16, 17, 18, 19, 20}) {
			for (int k = 0; k < 16; ++k) {
				const double angle = at.facing + (k % 2 ? 1 : -1) * double((k + 1) / 2) * whole_turn / 16, away = 0.1 * ring;
				const double x = double(at.feet.x) + std::sin(angle) * away, z = double(at.feet.z) + std::cos(angle) * away;
				const auto here = below(x, z);
				if (!here || std::abs(*here - floor) > 0.05 ||
					physics.raycast({at.feet.x, float(floor) + 0.2f, at.feet.z}, {float(std::sin(angle)), 0, float(std::cos(angle))}, float(away + std::max(half[0], half[2])), walls)) {
					continue;
				}
				const PartOffset spot{{x, *here + half[1], z}, turn};
				if (std::ranges::any_of(laid, [&](const auto& other) {
						const ObjectVector its = half_size(other.first);
						return overlap(spot, half[0], half[2], other.second, its[0], its[2]);
					})) {
					continue;
				}
				if (physics.box_free(scene, {{float(x), float(spot.at[1] + 0.002), float(z)}, {float(turn[0]), float(turn[1]), float(turn[2]), float(turn[3])}},
						{float(half[0]), float(std::max(half[1] - 0.002, 0.001)), float(half[2])}, beside) &&
					std::ranges::none_of(things, [&](const auto& entry) {
						return entry.first != thing && entry.second.data && entry.second.data->size && !held.contains(entry.first) && !is_under(entry.first, going) &&
							std::abs(place_now(entry.first).at[1] - spot.at[1]) < half[1] + half_size(entry.first)[1] - 0.002 &&
							overlap(spot, half[0], half[2], place_now(entry.first), half_size(entry.first)[0], half_size(entry.first)[2]);
					})) {
					return spot;
				}
			}
		}
		return {{double(at.feet.x), floor + half[1], double(at.feet.z)}, turn};
	}

	// ---- The body ----

	void clip(InteractionPicture::Clip& of, const std::string& name, double blend, bool loop, bool mirrored = false)
	{
		of = {name, ++serials, blend, loop, mirrored, false, 0};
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
			if (!t->hold.empty() || t->own_stand || t->stand < t->action->stand.size()) {
				return &*t;
			}
		}
		return nullptr;
	}
	// Where the action keeps the body now: its point, however it has moved since.
	std::optional<CharacterPlace> anchor(EntityId id, const Actor& a, const Ahead& ahead = {}) const
	{
		const Activity* t = holder(const_cast<Actor&>(a));
		if (!t) {
			return std::nullopt;
		}
		if (t->hold.empty() && t->own_stand) {
			return CharacterPlace{{t->own_stand->feet.x, float(a.floor), t->own_stand->feet.z}, t->own_stand->facing};
		}
		if (t->hold.empty()) {
			const auto p = point(t->object, t->action->stand[t->stand], ahead);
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
		const auto p = point(t->hold_object, t->hold, ahead);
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
		const auto goal = g.outwards && t && t->to ? t->to : anchor(id, a, {later});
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

	CharacterPlace place_in(EntityId id, const Actor& a, int later) const
	{
		if (!a.glide.done()) {
			return gliding(id, a, later);
		}
		const Activity* t = a.body.empty() ? nullptr : &a.body.back();
		if (!a.held || !t || t->step == Step::Leave) {
			return a.place;
		}
		return anchor(id, a, {later}).value_or(a.place);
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
		const auto stand = stand_of(id, t);
		if (!t.action->hold.empty()) {
			t.hold_object = t.object;
			t.hold = t.action->hold;
		}
		if (!a.held) {
			if (const auto done = game->hold_character(id); !done) {
				problem(id, done.error().message);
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
		const auto stand = stand_of(id, t);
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
		t.touch = grab_ticks;
		t.clip.clear();
		t.length = 0;
		const auto status = game->character_status(id);
		const double feet = status ? double(status->place.feet.y) : a.floor;
		if (t.action->enter_reach) {
			const std::string& grip = t.grips[0].empty() ? t.grips[1] : t.grips[0];
			const auto* person = hands_over(*t.action) ? character(id) : nullptr;
			const auto* reach = person ? reach_at(*person, t.grip.at[1] - feet) : grip.empty() ? nullptr : reach_for(id, t.object, grip, feet);
			if (reach) {
				t.clip = reach->clip;
				t.touch = in_ticks(reach->touch);
				t.length = ticks_of(id, reach->clip, id, reach->name);
			} else {
				t.length = in_ticks(missing_clip_seconds);
			}
			t.length = std::max(t.length, t.touch);
			if (t.action->kind == Kind::Put) {
				t.lead = std::max(0, put_ticks - t.touch);
				t.touch += t.lead;
				t.length += t.lead;
			}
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
		if (t.action->take || t.action->put) {
			t.length = std::max(t.length, moment(t, t.action->take ? t.action->take->at : *t.action->put));
		}
		if (!t.clip.empty() && t.lead == 0) {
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
			make_after(id, old);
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
		if (t.lead > 0 && t.n == t.lead && !t.clip.empty()) {
			clip(shown, t.clip, 0.2, false, t.mirrored);
		}
		for (std::size_t i = 0; i < t.action->sets.size(); ++i) {
			const auto& set = t.action->sets[i];
			if (!t.made[i] && moment(t, set.at) <= t.n) {
				t.made[i] = true;
				if (const EntityId of = set.of == assets::ObjectSet::Of::Self ? t.object : set.of == assets::ObjectSet::Of::Actor ? id : held_by(id, t)) {
					change(of, set.to, id, t.request);
				}
			}
		}
		if (!t.said && t.n >= (t.action->enter_reach ? t.touch : 0)) {
			t.said = true;
			tell(id, t.action->say);
		}
		const bool arrived = !on_its_way(t.request);
		shown.stopped = t.action->enter_reach && t.n >= t.touch && !arrived;
		const bool all = arrived && t.said && (t.handed || !hands_over(*t.action)) && std::ranges::all_of(t.made, [](bool made) { return made; });
		if (all && (t.n >= t.length || (t.leave_asked && t.action->kind != Kind::Stay))) {
			t.done = true;
			return true;
		}
		++t.n;
		return false;
	}

	void begin_loop(Activity& t, InteractionPicture::Clip& shown)
	{
		t.step = Step::Loop;
		t.n = 0;
		if (!std::exchange(t.looped, true)) {
			happened(InteractionEvent::What::Loop, t);
		}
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

	// A `stay` that was begun is over, however it ends: its `after`, once.
	void make_after(EntityId id, const Activity& t)
	{
		if (t.action->kind == Kind::Stay && (t.step == Step::Enter || t.step == Step::Loop)) {
			for (const auto& after : t.action->after) {
				change(t.object, after, id, t.request, true);
			}
		}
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
	// `after`: as it will be once that is made: a chair drawn up to a table is back out before its sitter gets up.
	std::optional<CharacterPlace> free_exit(EntityId id, const Activity& t, bool after = false) const
	{
		const Thing* thing = after ? usable(t.object) : nullptr;
		const PartPlaces places = thing ? places_with(*thing, t.action->after, 1) : PartPlaces{};
		const auto beside = all_under(places);
		for (const std::string& name : t.action->exit) {
			if (const auto place = on_floor(t.object, *t.action, name, id, {0, places.empty() ? 0 : t.object, &places}, beside); place && game->character_fits(id, *place, beside)) {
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
			if (const auto stand = stand_of(id, t); stand && fits(id, *stand)) {
				return CharacterPlace{stand->feet, a.place.facing};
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
		const Activity t = a.body.back(); // A copy: release() still asks what it changed.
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
		const Met met = thing ? meets(next.action->when, *thing, id) : Met::No;
		auto answer = met == Met::No ? no(Refusal::Unavailable, "It cannot be done now")
			: met == Met::NotClear ? no(Refusal::NotClear, "Something is in the way")
								   : find_stand(id, next, status->place);
		if (answer && !choose_hands(id, a, Channel::Body, next, double(status->place.feet.y))) {
			answer = no(Refusal::HandsFull, "The hands are full");
		}
		a.last = answer;
		if (!answer) {
			tell(id, answer.text);
			return;
		}
		next.actor = id;
		happened(InteractionEvent::What::Begin, next);
		reserve_all(id, Channel::Body, next, *next.action);
		a.body.push_back(std::move(next));
		a.let_go = let_go_before;
	}

	// Leaves the posture in the way the file says; false when there is no room, and then it stays.
	bool leave_posture(EntityId id, Actor& a, bool with_clip)
	{
		Activity& t = a.body.back();
		const auto exit = free_exit(id, t, true);
		if (!exit) {
			a.last = no(Refusal::NoRoom, "No room to get up");
			tell(id, a.last.text);
			t.leave_asked = false;
			return false;
		}
		make_after(id, t);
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

	// Asked to get up while still sitting down: up again from as low as the body is, with what was not set yet left as it is.
	void up_again(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		const double done = double(t.n) / ticks_of(id, t.action->enter, t.object, t.action->id);
		if (!leave_posture(id, a, true)) {
			t.leave_asked = true; // No exit is free just now: asked again when it sits.
			return;
		}
		const double down = std::clamp((done - up_from) / up_for, 0.0, 1.0);
		if (down < 1) {
			t.n = int(std::lround(t.length * (down_from + down_for * (1 - down))));
			a.clip.start = t.n / tick_rate;
		}
	}

	void leave_step(EntityId id, Actor& a)
	{
		Activity& t = a.body.back();
		switch (t.out) {
		case Out::Clip:
			if (a.glide.done()) {
				a.raised = t.length ? 1 - ease((double(t.n + 1) / t.length - down_from) / down_for) : a.raised;
			}
			if (t.n >= t.length - 1 && !on_its_way(t.request)) {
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
		make_after(id, t);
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
		const bool of_held = t.action->kind == Kind::Stay && std::ranges::any_of(t.action->when, [](const ObjectCondition& c) { return c.kind == ObjectCondition::Kind::SelfHeld; });
		if (const auto by = held.find(t.object); of_held && t.step != Step::Leave && (by == held.end() || by->second.actor != id)) {
			a.last = no(Refusal::Cancelled, "It is not in the hand any more");
			leave_hands(id, a, true);
			return;
		}
		switch (t.step) {
		case Step::Enter:
			if (const auto done = hand_over(id, a, t); !done) {
				a.last = done;
				tell(id, done.text);
				leave_hands(id, a, true);
				return;
			}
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
			if (const auto status = game->character_status(id); status && !of_held && !t.action->hands.empty()) {
				const auto p = point(t.object, t.action->hands[0].points[0]);
				if (p && flat(p->at, status->place.feet) > t.action->reach.value_or(hand_reach) + 0.3) {
					leave_hands(id, a, false);
				}
			}
			break;
		case Step::Leave:
			if (t.n >= t.length && !on_its_way(t.request)) {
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
		if (t.spot && (!usable(t.spot->object) || !scene.contains(t.spot->part))) {
			return false;
		}
		return (t.own_stand || t.stand >= t.action->stand.size() || point(t.object, t.action->stand[t.stand])) &&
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
		make_after(id, t);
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
				any = true;
				if (t.action->kind == Kind::Stay && a.body.size() == 1 && t.stand < t.action->stand.size() && !t.action->enter.empty() && !t.action->leave.empty()) {
					up_again(id, a);
				} else if (t.action->kind != Kind::Stay && (!t.made.empty() || hands_over(*t.action)) && !t.handed && std::ranges::none_of(t.made, [](bool made) { return made; })) {
					broken_off(id, a, Refusal::Cancelled, ""); // The hand is still on its way: nothing was changed, and nothing is.
				} else {
					t.leave_asked = true;
				}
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
				any = true;
				if (hands_over(*t.action) && !t.handed && std::ranges::none_of(t.made, [](bool made) { return made; })) {
					a.last = no(Refusal::Cancelled, "");
					leave_hands(id, a, true);
				} else {
					t.leave_asked = true;
				}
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
		if (found == actors.end() || (!found->second.busy() && !found->second.holds())) {
			return;
		}
		Actor& a = found->second;
		lay_down(id, a);
		if (!a.busy()) {
			return;
		}
		while (!a.body.empty()) {
			make_after(id, a.body.back());
			release(a, a.body.back().request);
		}
		if (a.hands) {
			make_after(id, *a.hands);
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
		if (scene.structure_revision() != structure) {
			look_round();
		}
		if (std::exchange(files_changed, false)) {
			take_in_files();
		}
		move_parts(); // First, so that whoever stands on one goes along in the same tick.
		if (!game) {
			return;
		}
		const EntityId person = game->controlled();
		const double push = std::hypot(input.forward(), input.right());
		std::erase_if(actors, [&](const auto& entry) { return !entry.second.busy() && !scene.contains(entry.first); });
		for (auto& [id, a] : actors) {
			if (!a.busy() && !a.holds()) {
				continue;
			}
			const auto status = scene.contains(id) ? game->character_status(id) : std::nullopt;
			if (status && a.holds()) {
				a.last_seen = status->place;
			}
			if (!status || (setup.fallen && setup.fallen(id)) || dead(id, a) || (a.held && status->control != CharacterControl::Held)) {
				lost(id);
				continue;
			}
			if (!a.busy()) {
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
			if (const auto done = hand_over(id, a, t); !done) {
				broken_off(id, a, done.refusal, done.text);
				break;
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

	// ---- Files that changed while the game runs ----

	bool files_changed = false;

	// Every object whose file reads differently now goes by the new one from this tick on (Milestone 14, slice 5a). Whoever uses one
	// is let go as if it had been removed; states keep their values by name. A file with a mistake changes nothing.
	void take_in_files()
	{
		struct Read {
			std::shared_ptr<const ObjectData> data;
			std::string why;
		};
		std::map<std::pair<std::uint64_t, std::string>, Read> files;
		std::map<EntityId, std::shared_ptr<const ObjectData>> changed;
		std::vector<EntityId> readable; // At last.
		const auto before = std::exchange(lasting, {});
		for (auto& [id, thing] : things) {
			const auto [file, first] = files.try_emplace({thing.file.id, thing.file.path});
			Read& read = file->second;
			if (first) {
				read.data = setup.object ? setup.object(thing.file, read.why) : nullptr;
			}
			if (!read.data) {
				if (first && thing.data) {
					const std::string what = read.why + "; its objects go on as they were";
					told.erase(InteractionProblem{0, {}, what}.text()); // Each time it is tried.
					amiss(0, what);
				}
				if (!thing.data) {
					amiss(id, read.why.empty() ? "it names no object file" : read.why);
				}
			} else if (!thing.data) {
				readable.push_back(id);
			} else if (*thing.data == *read.data) {
				thing.data = read.data; // Only a comment, or nothing.
			} else {
				changed.emplace(id, read.data);
			}
		}
		for (const EntityId id : readable) {
			things.erase(id);
		}
		if (!changed.empty()) {
			take_in(changed);
			let_go_of(changed); // Where they have room is looked for among the parts as they are now.
		}
		if (!readable.empty()) {
			look_round();
		}
		look_over(&before); // Also when all read as before: a model may have the clip now.
		for (const InteractionProblem& p : before) {
			// Mended: said again should it come back.
			if (std::ranges::none_of(lasting, [&](const InteractionProblem& now) { return now.text() == p.text(); })) {
				told.erase(p.text());
			}
		}
	}
	void let_go_of(const std::map<EntityId, std::shared_ptr<const ObjectData>>& changed)
	{
		const InteractionAnswer why = no(Refusal::Cancelled, "Its object file has changed");
		for (auto& [id, a] : actors) {
			const auto concerned = [&, person = id](const Activity& t) {
				return !t.gone && (changed.contains(person) || changed.contains(t.object) || changed.contains(t.hold_object) || (t.spot && changed.contains(t.spot->object)));
			};
			if (a.hands && concerned(*a.hands)) {
				a.hands->gone = true;
				leave_hands(id, a, true);
				a.last = why;
			}
			for (std::size_t i = 0; i < a.body.size(); ++i) {
				if (concerned(a.body[i])) {
					thing_gone(id, a, i);
					a.last = why;
					break;
				}
			}
			for (const EntityId thing : std::array(a.holding)) {
				if (const auto now = changed.find(thing); thing && now != changed.end() && !now->second->carry(assets::ObjectCarry::Where::Hand)) {
					out_of_hand(a, thing, 0, floor_spot(id, a, thing, id));
				}
			}
		}
	}
	void take_in(const std::map<EntityId, std::shared_ptr<const ObjectData>>& changed)
	{
		// Every part to where it was authored: the new poses count from there.
		std::vector<commands::Command> batch;
		for (const auto& [id, now] : changed) {
			(void)now;
			for (auto& [name, part] : things.at(id).placed) {
				(void)name;
				put_part(part, {}, batch);
			}
		}
		submit(batch);
		batch.clear();
		struct Had {
			std::string state, value;
		};
		std::map<EntityId, std::vector<Had>> had;
		std::vector<EntityId> ids;
		for (const auto& [id, now] : changed) {
			Thing& thing = things.at(id);
			ids.push_back(id);
			std::vector<std::string> authored;
			for (std::size_t i = 0; i < thing.data->states.size(); ++i) {
				const auto& state = thing.data->states[i];
				had[id].push_back({state.name, state.values[thing.values[i]]});
				authored.push_back(state.values[thing.authored[i]]);
			}
			thing.data = now;
			thing.moves.clear();
			moving.erase(id);
			thing.placed.clear();
			thing.read = ++parts_put;
			find_parts(id, thing);
			thing.values.assign(now->states.size(), 0);
			for (const auto& start : scene.view(id)->get<InteractComponent>()->states) {
				(void)put_state(thing, start.state, start.value);
			}
			const auto as_the_scene_says = thing.values;
			for (std::size_t i = 0; i < authored.size(); ++i) {
				(void)put_state(thing, had[id][i].state, authored[i]);
			}
			thing.authored = std::exchange(thing.values, as_the_scene_says);
			for (const Had& before : had[id]) {
				(void)put_state(thing, before.state, before.value);
			}
		}
		looks_changed = true;
		follow_from_the_start(ids);
		for (const EntityId id : ids) {
			if (Thing& thing = things.at(id); !thing.data->poses.empty()) {
				place_new_parts(thing, batch);
			}
		}
		submit(batch);
		for (const EntityId id : ids) {
			for (const Had& before : had[id]) {
				const auto now = value(things.at(id), before.state);
				if (now == before.value) {
					continue;
				}
				const std::string what = "its file has changed: " + (now ? "its state " + named(before.state) + " was " + named(before.value) + " and is " + named(*now) + " now"
																		 : "it has no state " + named(before.state) + " any more");
				told.erase(InteractionProblem{id, things.at(id).name, what}.text());
				problem(id, what);
				if (now) {
					happened({InteractionEvent::What::State, id, 0, before.state, *now, before.value});
				}
			}
			for (std::size_t i = 0; i < things.at(id).data->states.size(); ++i) {
				follow(id, i, true, false);
			}
		}
	}

	// ---- What lasts ----

	static std::string text_of(const Transform& t)
	{
		std::string out;
		for (const double v : {t.position.x, t.position.y, t.position.z, t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w}) {
			char number[32]; // The shortest text that is read back as the very same number.
			const auto end = std::to_chars(number, number + sizeof number, v == 0 ? 0.0 : v).ptr;
			out += ' ';
			out.append(number, end);
		}
		return out;
	}
	static std::optional<Transform> read_place(const std::vector<std::string_view>& words, std::size_t first)
	{
		std::array<double, 7> v{};
		if (words.size() != first + v.size()) {
			return std::nullopt;
		}
		for (std::size_t i = 0; i < v.size(); ++i) {
			const std::string_view w = words[first + i];
			const auto [end, failure] = std::from_chars(w.data(), w.data() + w.size(), v[i]);
			if (failure != std::errc{} || end != w.data() + w.size() || !std::isfinite(v[i]) || std::abs(v[i]) > 1e6) {
				return std::nullopt;
			}
		}
		if (std::abs(v[3] * v[3] + v[4] * v[4] + v[5] * v[5] + v[6] * v[6] - 1) > 1e-6) {
			return std::nullopt; // No turn.
		}
		Transform out;
		out.position = {v[0], v[1], v[2]};
		out.rotation = {v[3], v[4], v[5], v[6]};
		return out;
	}
	static Transform transform_of(const PartOffset& p)
	{
		Transform out;
		out.position = {p.at[0], p.at[1], p.at[2]};
		out.rotation = {p.turn[0], p.turn[1], p.turn[2], p.turn[3]};
		return out;
	}
	static bool carried(const Thing& thing) { return thing.data && thing.data->carry(assets::ObjectCarry::Where::Hand); }

	// Where a thing is, for `at`; empty: where it was authored.
	std::string where_is(EntityId id, const Thing& thing, bool leaving, std::vector<std::pair<EntityId, PartOffset>>& laid) const
	{
		if (const auto by = held.find(id); by != held.end()) {
			if (by->second.actor == game->controlled() && !leaving) {
				return std::string(by->second.hand == 0 ? "hand left" : "hand right") + (by->second.quarter ? ' ' + std::to_string(by->second.quarter) : "");
			}
			laid.emplace_back(id, floor_spot(by->second.actor, actors.at(by->second.actor), id, by->second.actor, laid));
			return "floor" + text_of(transform_of(laid.back().second));
		}
		const EntityId parent = scene.parent_of(id).value_or(0);
		const Transform here = scene.view(id)->transform();
		if (parent == thing.home && here.position == thing.home_place.position && here.rotation == thing.home_place.rotation) {
			return {};
		}
		if (const Lies in = lies(id); in.place && !things.at(in.object).key.empty()) {
			const Thing& on = things.at(in.object);
			const EntityId part = on.parts.find(in.part_name)->second;
			return "in " + on.key + '.' + in.place->name + text_of(parent == part ? here : transform_of(out_of_world(scene.world_transform(part)->matrix, place_now(id))));
		}
		return "floor" + text_of(parent ? transform_of(place_now(id)) : here);
	}
	InteractionMemory remember(bool leaving) const
	{
		// The states as they will be once every `stay` is over.
		std::map<EntityId, Thing> later;
		for (const auto& [id, thing] : things) {
			if (thing.data) {
				later[id].values = thing.values;
			}
		}
		const auto set = [&](const auto& self, EntityId id, std::string_view name, std::string_view to) -> void {
			const Thing* thing = usable(id);
			const auto state = thing ? std::ranges::find(thing->data->states, name, &assets::ObjectState::name) : decltype(thing->data->states.end()){};
			if (!thing || state == thing->data->states.end()) {
				return;
			}
			const auto which = std::ranges::find(state->values, to);
			std::size_t& value = later[id].values[std::size_t(state - thing->data->states.begin())];
			const std::size_t v = std::size_t(which - state->values.begin());
			if (which == state->values.end() || std::exchange(value, v) == v || thing->key.empty()) {
				return;
			}
			for (const auto& [other, follower] : things) {
				for (const ObjectLink& link : follower.data ? follower.links : std::vector<ObjectLink>{}) {
					if (link.key == thing->key && link.other == name) {
						self(self, other, link.state, to);
					}
				}
			}
		};
		const auto left = [&](const Activity& t) {
			if (t.action->kind == Kind::Stay && (t.step == Step::Enter || t.step == Step::Loop)) {
				for (const auto& after : t.action->after) {
					set(set, t.object, after.state, after.value);
				}
			}
		};
		for (const auto& [id, a] : actors) {
			std::ranges::for_each(a.body, left);
			if (a.hands) {
				left(*a.hands);
			}
		}

		InteractionMemory out;
		const EntityId person = game ? game->controlled() : 0;
		std::vector<std::pair<EntityId, PartOffset>> laid;
		for (const auto& [id, thing] : things) {
			if (!thing.data || (id != person && thing.key.empty())) {
				continue;
			}
			const std::string whose = id == person ? "actor." : "object." + setup.scene + '.' + thing.key + '.';
			const auto& values = later.at(id).values;
			for (std::size_t i = 0; i < values.size(); ++i) {
				const auto& state = thing.data->states[i];
				if (values[i] != thing.authored[i]) {
					out.values.emplace_back(whose + state.name, state.values[values[i]]);
				} else {
					out.back.push_back(whose + state.name);
				}
			}
			if (carried(thing) && !thing.key.empty()) {
				if (std::string at = where_is(id, thing, leaving, laid); !at.empty()) {
					out.values.emplace_back(whose + "at", std::move(at));
				} else {
					out.back.push_back(whose + "at");
				}
			}
		}
		std::ranges::sort(out.values);
		std::ranges::sort(out.back);
		return out;
	}

	void recall(const std::vector<std::pair<std::string, std::string>>& values)
	{
		if (scene.structure_revision() != structure) {
			look_round();
		}
		const std::size_t before = events.size(); // Nothing happens here that a script is told of.
		std::vector<EntityId> people;
		for (const auto& [id, a] : actors) {
			if (a.busy() || a.holds()) {
				people.push_back(id);
			}
		}
		for (const EntityId id : people) {
			lost(id);
			actors.at(id).last = {};
		}
		const auto gone = [&](const std::string& name, const std::string& value) {
			problem(named(name) + " was remembered as " + named(value) + ", and the scene has no such thing any more: it is left out");
		};
		const EntityId person = game ? game->controlled() : 0;
		const std::string own = "object." + setup.scene + '.';
		std::vector<std::pair<EntityId, const std::pair<std::string, std::string>*>> places; // After all states, which move parts.
		for (const auto& entry : values) {
			const auto& [name, value] = entry;
			std::string_view rest = name;
			EntityId id = 0;
			if (rest.starts_with("actor.")) {
				rest.remove_prefix(6);
				id = person;
				const Thing* thing = usable(id);
				if (!thing || !thing->data->state(rest)) {
					continue; // Another scene's character has it.
				}
			} else {
				if (!rest.starts_with(own)) {
					continue;
				}
				rest.remove_prefix(own.size());
				const auto dot = rest.find('.');
				if (dot == std::string_view::npos || rest.find('.', dot + 1) != std::string_view::npos) {
					continue; // Of a scene whose name goes on with a dot.
				}
				id = scene.find_by_key(rest.substr(0, dot));
				rest.remove_prefix(dot + 1);
				const Thing* thing = usable(id);
				if (thing && rest == "at" && carried(*thing)) {
					places.emplace_back(id, &entry);
					continue;
				}
			}
			const Thing* thing = usable(id);
			const auto state = thing ? std::ranges::find(thing->data->states, rest, &assets::ObjectState::name) : decltype(thing->data->states.end()){};
			if (!thing || state == thing->data->states.end() || !state->has(value)) {
				gone(name, value);
				continue;
			}
			change_to(id, std::size_t(state - thing->data->states.begin()), std::size_t(std::ranges::find(state->values, value) - state->values.begin()), true, 0, 0, false, false);
		}
		// What follows another's state and has no key is in no memory: it goes by what it follows. Nothing follows it in turn.
		for (const auto& [id, thing] : things) {
			if (!thing.data || !thing.key.empty() || id == person) {
				continue;
			}
			for (const ObjectLink& link : thing.links) {
				const Thing* other = usable(scene.find_by_key(link.key));
				const auto to = other ? value(*other, link.other) : std::nullopt;
				if (to) {
					(void)set_value(id, link.state, std::string(*to), true, 0, 0);
				}
			}
		}
		for (const auto& [id, entry] : places) {
			if (!put_back(id, person, entry->second)) {
				gone(entry->first, entry->second);
			}
		}
		events.resize(before);
	}
	bool put_back(EntityId id, EntityId person, std::string_view at)
	{
		std::vector<std::string_view> words;
		while (!at.empty()) {
			const auto end = std::min(at.find(' '), at.size());
			if (end) {
				words.push_back(at.substr(0, end));
			}
			at.remove_prefix(std::min(end + 1, at.size()));
		}
		if (words.empty()) {
			return false;
		}
		if (words[0] == "hand") {
			const bool quarters = words.size() == 3 && words[2].size() == 1 && words[2][0] >= '0' && words[2][0] <= '3';
			return (words.size() == 2 || quarters) && (words[1] == "left" || words[1] == "right") && hold(person, id, words[1] == "left" ? 0 : 1, quarters ? words[2][0] - '0' : 0);
		}
		EntityId parent = 0;
		std::optional<Transform> to;
		if (words[0] == "floor") {
			to = read_place(words, 1);
		} else if (const auto dot = words.size() > 1 ? words[1].find('.') : std::string_view::npos; words[0] == "in" && dot != std::string_view::npos) {
			const Thing* on = usable(scene.find_by_key(words[1].substr(0, dot)));
			const auto* place = on ? on->data->place(words[1].substr(dot + 1)) : nullptr;
			const auto part = place ? on->parts.find(place->part) : decltype(on->parts.end()){};
			to = read_place(words, 2);
			if (!place || part == on->parts.end() || !part->second || !to || is_under(part->second, id)) {
				return false;
			}
			parent = part->second;
			// A place that is smaller now, or elsewhere, does not have it any more.
			const auto world = scene.world_transform(parent)->matrix;
			if (!inside(*place, world, in_world(world, {{to->position.x, to->position.y, to->position.z}, {0, 0, 0, 1}}).at)) {
				return false;
			}
		}
		if (!to || !put_under(id, parent, *to)) {
			return false;
		}
		at_once(id);
		return true;
	}

	// ---- Reading ----

	const Activity* reader(EntityId id) const
	{
		const auto found = actors.find(id);
		if (found == actors.end()) {
			return nullptr;
		}
		const auto reads = [](const Activity& t) { return t.action->read && t.step == Step::Loop && !t.leave_asked; };
		const Actor& a = found->second;
		return a.hands && reads(*a.hands) ? &*a.hands : !a.body.empty() && reads(a.body.back()) ? &a.body.back() : nullptr;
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
		out.then = t.then ? t.then->id : "";
		out.step = t.step;
		out.ticks = std::uint64_t(std::max(t.n, 0));
		out.leaving = t.leave_asked || t.cancelled || t.gone;
		out.changed = t.handed || std::ranges::any_of(t.made, [](bool made) { return made; });
		out.request = t.request;
		return out;
	}
	InteractionActor actor(EntityId id, const Actor& a) const
	{
		InteractionActor out;
		out.entity = id;
		out.posture = a.posture;
		out.holding = a.holding;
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
		if (t.action->hold_at_chest && held.contains(t.object)) {
			const auto* carry = t.data->carry(assets::ObjectCarry::Where::Chest);
			const PartOffset place{carry->at, from_euler(carry->rotation)}, thing = place_now(t.object);
			out.chest.thing = t.object;
			out.chest.place = {place.at, place.turn};
			// The eyes are a quarter of a metre above the shoulders, and a little before them.
			out.chest.view = {{place.at[0], place.at[1] - 0.12, place.at[2] + 0.06}, place.turn};
			for (std::size_t h = 0; h < 2; ++h) {
				if (const auto p = t.grips[h].empty() ? std::nullopt : point(t.object, t.grips[h])) {
					const PartOffset grip = undone(thing) * PartOffset{{double(p->at.x), double(p->at.y), double(p->at.z)}, p->rotation.value_or(thing.turn)};
					out.chest.grips[h] = {grip.at, grip.turn};
				}
			}
			return;
		}
		bool any = false;
		if (hands_over(*t.action) && t.n <= t.touch + 2 && (t.action->kind == Kind::Put || !t.handed)) {
			const bool put = t.action->kind == Kind::Put;
			if (t.n >= (put ? 4 : t.touch - grab_ticks)) {
				any = true;
				auto& hand = out.hands[t.hand];
				hand.on = hand.contact = true;
				hand.serial = a.grip_serial[t.hand];
				hand.point = {float(t.grip.at[0]), float(t.grip.at[1]), float(t.grip.at[2])};
				hand.rotation = t.grip.turn;
				hand.arrives = put && !t.handed ? std::max(t.touch - t.n, 0) : -1;
			}
		}
		for (std::size_t h = 0; h < 2; ++h) {
			if (t.grips[h].empty()) {
				continue;
			}
			std::optional<std::array<double, 2>> times;
			for (const auto& hand : t.action->hands) {
				if (std::ranges::find(hand.points, t.grips[h]) != hand.points.end() || std::ranges::find(hand.other, t.grips[h]) != hand.other.end()) {
					times = hand.times;
				}
			}
			bool on = true;
			if (times) {
				on = t.step == Step::Enter && t.n >= in_ticks((*times)[0]) && t.n < in_ticks((*times)[1]);
			} else if (t.action->kind != Kind::Stay && t.action->enter_reach) {
				on = t.n >= t.touch - grab_ticks && (t.n <= t.touch + 2 || on_its_way(t.request));
			}
			const auto p = on ? point(t.object, t.grips[h]) : std::nullopt;
			if (!p) {
				continue;
			}
			any = true;
			auto& hand = out.hands[h];
			hand.on = hand.contact = true;
			hand.serial = a.grip_serial[h];
			hand.point = p->at;
			hand.rotation = p->rotation;
		}
		// The other hand stays at the side: a reaching clip swings it behind the back.
		if (any && t.action->enter_reach) {
			for (std::size_t h = 0; h < 2; ++h) {
				if (!out.hands[h].on && !out.hands[h].thing) {
					out.hands[h].on = true;
					out.hands[h].serial = a.grip_serial[h];
				}
			}
		}
	}
};

bool Interactions::wanted(const Scene& scene) { return !scene.with<InteractComponent>().empty(); }
Interactions::Interactions(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics, Game* game, InteractionSetup setup)
	: impl_(std::make_unique<Impl>(scene, bus, physics, game, std::move(setup)))
{
}
Interactions::~Interactions() = default;

InteractionAnswer Interactions::use(EntityId actor, EntityId object, std::string_view action) { return impl_->use(actor, object, action); }
InteractionAnswer Interactions::can(EntityId actor, EntityId object, std::string_view action) { return impl_->can(actor, object, action); }
bool Interactions::resume(EntityId actor, EntityId object, std::string_view action) { return impl_->resume(actor, object, action); }
bool Interactions::may(EntityId actor, EntityId object, std::string_view action) const { return impl_->may(actor, object, action); }
bool Interactions::leave(EntityId actor) { return impl_->leave(actor); }
bool Interactions::cancel(EntityId actor) { return impl_->cancel(actor); }
void Interactions::lost(EntityId actor) { impl_->lost(actor); }
bool Interactions::hold(EntityId actor, EntityId thing, std::size_t hand, int quarter) { return impl_->hold(actor, thing, hand, quarter); }
InteractionMemory Interactions::remember(bool leaving) const { return impl_->remember(leaving); }
void Interactions::recall(const std::vector<std::pair<std::string, std::string>>& values) { impl_->recall(values); }
std::optional<InteractionPage> Interactions::reading(EntityId actor) const
{
	const auto* t = impl_->reader(actor);
	if (!t || t->page >= t->data->pages.size()) {
		return std::nullopt;
	}
	const auto& page = t->data->pages[t->page];
	return InteractionPage{t->object, t->data->name, t->page + 1, t->data->pages.size(), page.text, page.image};
}
bool Interactions::turn_page(EntityId actor, int by)
{
	auto* t = const_cast<Impl::Activity*>(impl_->reader(actor));
	const auto to = t ? std::ptrdiff_t(t->page) + by : -1;
	if (to < 0 || to >= std::ssize(t->data->pages)) {
		return false;
	}
	t->page = std::size_t(to);
	return true;
}
void Interactions::removing(EntityId entity)
{
	if (impl_->held.empty()) {
		return;
	}
	for (const EntityId id : impl_->under(entity)) {
		if (const auto a = impl_->actors.find(id); a != impl_->actors.end() && a->second.holds()) {
			impl_->lay_down(id, a->second, entity);
		}
	}
}
void Interactions::tick(const InputFrame& input) { impl_->tick(input); }
void Interactions::after_tick()
{
	if (!impl_->game) {
		return;
	}
	for (const EntityId dead : impl_->game->deaths()) {
		impl_->lost(dead);
	}
	// Removed by a script or the rules: nothing stays reserved for them until the next tick.
	for (const auto& [id, a] : impl_->actors) {
		if ((a.busy() || a.holds()) && !impl_->scene.contains(id)) {
			impl_->lost(id);
		}
	}
}
void Interactions::keep_events() { impl_->keeps_events = true; }
std::vector<InteractionEvent> Interactions::take_events() { return std::exchange(impl_->events, {}); }
void Interactions::refresh()
{
	if (impl_->scene.structure_revision() != impl_->structure) {
		impl_->look_round();
	}
}
std::string Interactions::explain(EntityId actor, EntityId object, std::string_view action, const InteractionAnswer& answer) const { return impl_->explain(actor, object, action, answer); }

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
std::uint64_t Interactions::parts_moved(EntityId entity) const
{
	std::uint64_t last = 0;
	if (const auto* thing = impl_->usable(entity)) {
		last = thing->read;
		for (const auto& [name, part] : thing->placed) {
			last = std::max(last, part.moved);
		}
	}
	return last;
}
std::optional<std::string> Interactions::state(EntityId entity, std::string_view name) const
{
	const auto* thing = impl_->usable(entity);
	return thing ? Impl::value(*thing, name) : std::nullopt;
}
bool Interactions::set_state(EntityId entity, std::string_view name, std::string_view value, bool at_once)
{
	return impl_->set_value(entity, name, value, at_once, 0, 0);
}
std::vector<InteractionActor> Interactions::actors() const
{
	std::vector<InteractionActor> out;
	for (const auto& [id, a] : impl_->actors) {
		if (a.busy() || !a.last || a.holds()) {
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
std::optional<InteractionHeld> Interactions::held(EntityId thing) const
{
	const auto found = impl_->held.find(thing);
	return found == impl_->held.end() ? std::nullopt : std::optional(InteractionHeld{found->second.actor, found->second.hand, found->second.quarter, found->second.serial});
}
std::optional<InteractionLies> Interactions::lies_in(EntityId thing) const
{
	const auto in = impl_->held.contains(thing) ? Impl::Lies{} : impl_->lies(thing);
	return in.object ? std::optional(InteractionLies{in.object, in.place ? in.place->name : ""}) : std::nullopt;
}
std::vector<EntityId> Interactions::take_handed() { return std::exchange(impl_->handed, {}); }
std::optional<InteractionLook> Interactions::look(EntityId actor) const
{
	const auto status = impl_->game ? impl_->game->character_status(actor) : std::nullopt;
	return status ? std::optional(impl_->look_of(actor, *status)) : std::nullopt;
}
std::vector<InteractionProblem> Interactions::take_findings() { return std::exchange(impl_->problems, {}); }
const std::vector<InteractionProblem>& Interactions::lasting_findings() const { return impl_->lasting; }
std::vector<std::string> Interactions::take_problems()
{
	std::vector<std::string> out;
	for (const InteractionProblem& problem : take_findings()) {
		out.push_back(problem.text());
	}
	return out;
}
void Interactions::files_changed() { impl_->files_changed = true; }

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
	for (std::size_t h = 0; h < 2; ++h) {
		if (const auto by = impl_->held.find(a.holding[h]); by != impl_->held.end()) {
			const PartOffset in = impl_->in_grip(a.holding[h], h, by->second.quarter);
			out.hands[h].thing = a.holding[h];
			out.hands[h].at = in.at;
			out.hands[h].turn = in.turn;
			out.hands[h].held_serial = by->second.serial;
			const PartOffset view = impl_->before_eyes(a.holding[h], h);
			out.hands[h].view_at = view.at;
			out.hands[h].view_turn = view.turn;
		}
	}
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
	return impl_->place_in(actor, found->second, ticks);
}
bool Interactions::drawn(EntityId entity) const { return impl_->drawn(entity); }
std::optional<Interactions::Point> Interactions::point(EntityId object, std::string_view name) const { return impl_->point(object, name); }
std::optional<CharacterPlace> Interactions::stand_place(EntityId object, const ObjectAction& action, std::size_t nth) const
{
	const auto places = impl_->places_for(object, action);
	return nth < action.stand.size() ? impl_->on_floor(object, action, action.stand[nth], 0, {0, object, &places}) : std::nullopt;
}
std::optional<Interactions::Point> Interactions::point_for(EntityId object, const ObjectAction& action, std::string_view name) const
{
	const auto places = impl_->places_for(object, action);
	return impl_->point(object, name, {0, object, &places});
}

} // namespace engine::gameplay
