// What a hand does with things (Milestone 14, slice 3a, plan 2.5): taking, holding, putting down on a free spot of a place, what lies
// in a drawer, and where a thing ends whose holder falls, dies or is removed.
#include "interaction_room.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <random>

using namespace engine;
using namespace engine::gameplay;
using test::placed;
using test::Room;
using Step = InteractionStep;
using Refusal = InteractionRefusal;

namespace {

constexpr double folder_x = 0.12, folder_y = 0.01, folder_z = 0.16; // Half its size.

constexpr const char* folder_text = R"(ENGINE_OBJECT 1
name "Folder"
tag paper
state pages shut open
size 0.24 0.02 0.32
carry hand at 0 0 -0.13
action take "Take the folder"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  take any at touch
action put "Put the folder down"
  kind put
  when self held
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  put at touch
action leaf "Leaf through it"
  when self held
  from standing sitting
  uses hands
  set held pages open at 0.2
)";
// A tray that is a box with sides, over a solid foot.
constexpr const char* cabinet_text = R"(ENGINE_OBJECT 1
name "Cabinet"
state drawer closed open
part tray "Tray"
pose tray drawer closed at 0 0 0
pose tray drawer open at 0 0 0.32 time 0.4
point front on tray at 0 0 0.62 yaw 180
point grip on tray at 0 0 0.02
place inside on tray at 0 -0.07 -0.20 size 0.56 0.14 0.34 when drawer open
action open "Open"
  when drawer closed
  stand front
  enter reach
  hand any grip
  set drawer open at touch
action close "Close"
  when drawer open
  stand front
  enter reach
  hand any grip
  set drawer closed at touch
)";
constexpr const char* desk_text = R"(ENGINE_OBJECT 1
name "Desk"
place top at 0 0.75 0 size 1.4 0.4 0.8
)";
// Only for somebody with paper in their hand, and it changes that.
constexpr const char* stamp_text = R"(ENGINE_OBJECT 1
name "Stamp"
point front at 0 0 0.5 yaw 180
point pad at 0 0.9 0
action stamp "Stamp the paper"
  when holding paper pages shut
  stand front
  enter reach
  hand any pad
  set held pages open at touch
)";

struct Study : Room {
	EntityId folder = 0, desk = 0, tray = 0;

	explicit Study(bool legs = false) : Room(legs)
	{
		files["folder.object"] = folder_text;
		files["cabinet.object"] = cabinet_text;
		files["desk.object"] = desk_text;
		files["stamp.object"] = stamp_text;
	}
	EntityId paper(const std::string& key, const Transform& t, EntityId parent = 0)
	{
		Components c;
		c.interact = uses("folder.object", key);
		c.body = kinematic();
		c.colliders = {solid({folder_x, folder_y, folder_z})};
		const EntityId id = add(key, t, c, parent);
		folder = folder ? folder : id;
		return id;
	}
	EntityId a_desk(const Transform& t)
	{
		Components c;
		c.interact = uses("desk.object", "desk");
		c.colliders = {solid({0.7, 0.375, 0.4}, {0, 0.375, 0})};
		return desk = add("Desk", t, c);
	}
	EntityId a_cabinet(const Transform& t)
	{
		Components c;
		c.interact = uses("cabinet.object", "cabinet");
		c.colliders = {solid({0.35, 0.31, 0.21}, {0, 0.31, -0.21})};
		const EntityId id = add("Cabinet", t, c);
		Components box;
		box.body = kinematic();
		box.colliders = {solid({0.3, 0.005, 0.19}, {0, -0.075, -0.2}), solid({0.3, 0.08, 0.01}, {0, 0, -0.01}), solid({0.3, 0.08, 0.005}, {0, 0, -0.395}), solid({0.005, 0.08, 0.19}, {0.295, 0, -0.2}),
			solid({0.005, 0.08, 0.19}, {-0.295, 0, -0.2})};
		tray = add("Tray", placed(0, 0.75, 0), box, id);
		return id;
	}
	// A desk, a cabinet beside it, a chair at the desk, and the folder on the desk.
	void furnish(double folder_at_x = 0.2)
	{
		a_desk(placed(0, 0, 0));
		a_cabinet(placed(1.6, 0, 0));
		chair("chair", placed(-0.3, 0, 0.95, 180));
		paper("folder", placed(folder_at_x, 0.76, 0.2));
		person("Hero", placed(0.4, 0, 1.8, 180));
	}
	InteractionAnswer use(const std::string& key, const std::string& action, EntityId actor = 0) { return acts->use(actor ? actor : hero, acts->find(key), action); }
	void done(const std::string& key, const std::string& action, EntityId actor = 0)
	{
		const auto answer = use(key, action, actor);
		if (!answer) std::fprintf(stderr, "%s %s refused: %s, %s\n", action.c_str(), key.c_str(), to_string(answer.refusal), answer.text.c_str());
		ENGINE_REQUIRE(static_cast<bool>(answer));
		ENGINE_REQUIRE(settled(actor) >= 0);
		const auto last = who(actor).last;
		if (!last) std::fprintf(stderr, "%s %s ended: %s, %s\n", action.c_str(), key.c_str(), to_string(last.refusal), last.text.c_str());
		ENGINE_CHECK(static_cast<bool>(last));
	}
	// Until nothing is done but sitting.
	int settled(EntityId id = 0)
	{
		for (int n = 0; n <= 900; ++n) {
			const auto now = who(id);
			if (!now.hands.object && (!now.body.object || now.body.step == Step::Loop)) return n;
			tick();
		}
		return -1;
	}
	void teleport(EntityId id, const Transform& t) { ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::SetTransform{id, t})))); }
	// As a run is put together: the rules tell of who they remove.
	void start()
	{
		begin();
		game->on_removal([this](EntityId id) { acts->removing(id); });
	}
	EntityId part_of(EntityId parent, const Transform& t, Vec3 half)
	{
		Components c;
		c.colliders = {solid(half)};
		return add("Cup", t, c, parent);
	}
	void destroy(EntityId id)
	{
		acts->removing(id);
		ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::DeleteEntity{id}))));
	}
	[[nodiscard]] Vec3 at(EntityId id) const
	{
		const auto m = scene.world_transform(id)->matrix;
		return {m[12], m[13], m[14]};
	}
	[[nodiscard]] std::string lies(EntityId id = 0) const
	{
		const auto in = acts->lies_in(id ? id : folder);
		return in ? scene.view(in->object)->get<InteractComponent>()->key + "/" + in->place : "";
	}
	// Room for it where it is, on something, and a body there again.
	[[nodiscard]] std::string wrong_with(EntityId id) const
	{
		if (!scene.contains(id)) return "it is gone";
		if (acts->held(id)) return "it is still held";
		const auto m = scene.world_transform(id)->matrix;
		if (std::abs(m[5] - 1) > 1e-6) return "it does not lie flat";
		const double yaw = std::atan2(m[8], m[10]);
		const physics::Quat turn{0, float(std::sin(yaw / 2)), 0, float(std::cos(yaw / 2))};
		const physics::Vec3 middle{float(m[12]), float(m[13]), float(m[14])};
		if (!world->box_free(scene, {{middle.x, middle.y + 0.002f, middle.z}, turn}, {float(folder_x), float(folder_y - 0.002), float(folder_z)}, std::array{id})) return "it is inside something";
		if (world->box_free(scene, {{middle.x, middle.y - 0.012f, middle.z}, turn}, {float(folder_x), 0.004f, float(folder_z)}, std::array{id})) return "nothing is under it";
		physics::RaycastFilter none;
		const auto hit = world->raycast({middle.x, middle.y + 0.3f, middle.z}, {0, -1, 0}, 1, none);
		if (!hit || hit->entity != id) return "it has no body there";
		return {};
	}
	void lies_well(EntityId id = 0)
	{
		tick();
		const std::string wrong = wrong_with(id ? id : folder);
		if (!wrong.empty()) std::fprintf(stderr, "the folder: %s, at %.3f %.3f %.3f\n", wrong.c_str(), at(id ? id : folder).x, at(id ? id : folder).y, at(id ? id : folder).z);
		ENGINE_CHECK(wrong.empty());
	}
	void well(EntityId id = 0)
	{
		const std::string trouble = wrong(id);
		if (!trouble.empty()) std::fprintf(stderr, "%s\n", trouble.c_str());
		ENGINE_CHECK(trouble.empty());
	}
	[[nodiscard]] bool has_it(EntityId id = 0, EntityId thing = 0) const
	{
		const auto by = acts->held(thing ? thing : folder);
		return by && by->actor == (id ? id : hero) && acts->actor(by->actor).holding[by->hand] == (thing ? thing : folder);
	}
};
double apart(const Vec3& a, const Vec3& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

} // namespace

// The row's own words, standing.
ENGINE_TEST(the_folder_goes_from_table_to_drawer_to_hand_to_table_standing)
{
	for (const bool legs : {false, true}) {
		Study room(legs);
		room.furnish();
		room.begin();
		room.tick();
		ENGINE_CHECK(static_cast<bool>(room.wrong_with(room.folder).empty()));
		room.done("folder", "take");
		ENGINE_CHECK(room.has_it());
		ENGINE_CHECK_EQ(room.lies(), std::string());
		ENGINE_CHECK(room.scene.parent_of(room.folder) == std::optional(room.hero));
		room.well();
		// A drawer with it in the hand: the other hand opens.
		room.done("cabinet", "open");
		ENGINE_CHECK(room.has_it());
		ENGINE_CHECK_EQ(room.state("cabinet", "drawer"), std::string("open"));
		room.done("folder", "put");
		ENGINE_CHECK_EQ(room.lies(), std::string("cabinet/inside"));
		ENGINE_CHECK(room.scene.parent_of(room.folder) == std::optional(room.tray));
		ENGINE_CHECK_NEAR(room.at(room.folder).y, 0.69, 1e-6);
		room.lies_well();
		room.well();
		// Shut in it, it goes along to the millimetre and is not to be had.
		const auto apart_now = [&] { return apart(room.at(room.folder), room.at(room.tray)); };
		const double before = apart_now();
		double most = 0;
		ENGINE_REQUIRE(static_cast<bool>(room.use("cabinet", "close")));
		for (int n = 0; n < 900 && !room.idle(); ++n) {
			room.tick();
			most = std::max(most, std::abs(apart_now() - before));
		}
		std::printf("shut in its drawer the folder was at most %.4f mm from its place in it\n", most * 1000);
		ENGINE_CHECK(most < 0.001);
		ENGINE_CHECK(!room.acts->may(room.hero, room.folder, "take"));
		const auto shut = room.use("folder", "take");
		ENGINE_CHECK(shut.refusal == Refusal::Unavailable);
		// And out again, with the drawer.
		room.done("cabinet", "open");
		room.done("folder", "take");
		ENGINE_CHECK(room.has_it());
		room.teleport(room.hero, placed(0.4, 0, 1.6, 180));
		room.tick(2);
		room.done("folder", "put");
		ENGINE_CHECK_EQ(room.lies(), std::string("desk/top"));
		ENGINE_CHECK_NEAR(room.at(room.folder).y, 0.76, 1e-6);
		room.lies_well();
		room.well();
	}
}

ENGINE_TEST(the_folder_is_taken_and_put_while_seated)
{
	for (const bool legs : {false, true}) {
		Study room(legs);
		room.furnish(-0.1);
		room.begin();
		room.tick();
		ENGINE_REQUIRE(static_cast<bool>(room.use("chair", "sit")));
		while (!(room.who().body.action == "sit" && room.step() == Step::Loop)) room.tick();
		const auto seat = room.status().place;
		room.done("folder", "take");
		ENGINE_CHECK(room.has_it());
		ENGINE_CHECK(room.who().posture == "sitting");
		room.done("folder", "put");
		ENGINE_CHECK_EQ(room.lies(), std::string("desk/top"));
		room.lies_well();
		ENGINE_CHECK(std::hypot(room.status().place.feet.x - seat.feet.x, room.status().place.feet.z - seat.feet.z) < 1e-6f); // The hands did it alone.
		// Up with it in the hand.
		room.done("folder", "take");
		ENGINE_CHECK(room.acts->leave(room.hero));
		ENGINE_REQUIRE(room.until_idle() >= 0);
		ENGINE_CHECK(room.has_it());
		room.well();
	}
}

// The row's words seated: from the table into an open drawer, to the hand and back to the table, with the hands alone.
ENGINE_TEST(the_folder_goes_from_table_to_drawer_to_hand_to_table_seated)
{
	for (const bool legs : {false, true}) {
		Study room(legs);
		room.a_cabinet(placed(0, 0, -0.1)); // Before the chair, and the desk to the right of who sits there.
		room.a_desk(placed(1.05, 0, 0.45));
		room.chair("chair", placed(0, 0, 0.95, 180));
		room.paper("folder", placed(0.55, 0.76, 0.35));
		room.person("Hero", placed(-0.6, 0, 1.9, 180));
		room.begin();
		room.tick();
		const EntityId cabinet = room.acts->find("cabinet");
		ENGINE_REQUIRE(room.acts->set_state(cabinet, "drawer", "open"));
		ENGINE_REQUIRE(static_cast<bool>(room.use("chair", "sit")));
		while (!(room.who().body.action == "sit" && room.step() == Step::Loop)) room.tick();
		const auto seat = room.status().place;
		room.done("folder", "take");
		ENGINE_CHECK(room.has_it());
		room.done("folder", "put");
		ENGINE_CHECK_EQ(room.lies(), std::string("cabinet/inside"));
		room.lies_well();
		// Shut away by somebody else it is not to be had from the seat either.
		ENGINE_REQUIRE(room.acts->set_state(cabinet, "drawer", "closed"));
		room.tick();
		ENGINE_CHECK(room.use("folder", "take").refusal == Refusal::Unavailable);
		ENGINE_REQUIRE(room.acts->set_state(cabinet, "drawer", "open"));
		room.tick();
		room.done("folder", "take");
		ENGINE_CHECK(room.has_it());
		ENGINE_REQUIRE(room.acts->set_state(cabinet, "drawer", "closed"));
		room.tick();
		room.done("folder", "put");
		ENGINE_CHECK_EQ(room.lies(), std::string("desk/top"));
		room.lies_well();
		ENGINE_CHECK(room.who().posture == "sitting");
		ENGINE_CHECK(std::hypot(room.status().place.feet.x - seat.feet.x, room.status().place.feet.z - seat.feet.z) < 1e-6f);
		ENGINE_CHECK(room.acts->leave(room.hero));
		ENGINE_REQUIRE(room.until_idle() >= 0);
		room.well();
	}
}

// ---- What holding means ----

ENGINE_TEST(a_held_thing_has_no_body_and_its_own_afterwards)
{
	Study room;
	room.furnish();
	room.begin();
	room.tick();
	const auto over = [&] {
		const auto hit = room.world->raycast({0.2f, 1.2f, 0.2f}, {0, -1, 0}, 1, {});
		return hit ? hit->entity : 0;
	};
	ENGINE_CHECK_EQ(over(), room.folder);
	const auto components = room.scene.inspect(room.folder)->components;
	room.done("folder", "take");
	room.tick();
	ENGINE_CHECK_EQ(over(), room.desk);
	ENGINE_CHECK((room.scene.inspect(room.folder)->components.colliders == components.colliders)); // The scene's stay as they are.
	ENGINE_CHECK(room.scene.inspect(room.folder)->components.body.has_value());
	// It goes where its holder goes, upright beside them, and has its size.
	room.push = 1;
	room.tick(60);
	room.push = 0;
	room.tick(30);
	const auto place = room.status().place;
	const auto folder = room.at(room.folder);
	ENGINE_CHECK_NEAR(std::hypot(folder.x - double(place.feet.x), folder.z - double(place.feet.z)), 0.35, 1e-3);
	const auto world = *room.scene.world_transform(room.folder);
	ENGINE_CHECK_NEAR(std::hypot(world.matrix[0], world.matrix[1], world.matrix[2]), 1.0, 1e-6);
}

ENGINE_TEST(a_hand_that_holds_takes_no_other_grip_and_with_both_full_nothing_more)
{
	Study room;
	room.furnish();
	const EntityId second = room.paper("second", placed(-0.35, 0.76, 0.2));
	const EntityId third = room.paper("third", placed(0.2, 0.76, -0.2));
	room.begin();
	room.tick();
	room.done("folder", "take");
	const std::size_t first = room.acts->held(room.folder)->hand;
	// The cabinet is opened with the other hand.
	ENGINE_REQUIRE(static_cast<bool>(room.use("cabinet", "open")));
	ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
	bool gripped = false;
	while (!room.idle()) {
		const auto picture = room.acts->picture(room.hero);
		ENGINE_CHECK(picture.hands[first].thing == room.folder);
		ENGINE_CHECK(!picture.hands[first].on);
		gripped = gripped || picture.hands[1 - first].contact;
		room.tick();
	}
	ENGINE_CHECK(gripped);
	room.done("second", "take");
	ENGINE_CHECK(room.has_it(0, second));
	ENGINE_CHECK(room.acts->held(second)->hand == 1 - first);
	const auto full = room.use("cabinet", "close");
	ENGINE_CHECK(full.refusal == Refusal::HandsFull);
	const auto more = room.use("third", "take");
	ENGINE_CHECK(more.refusal == Refusal::HandsFull);
	ENGINE_CHECK(!room.acts->held(third));
	// One down, one hand free again. The other thing stays where it is.
	room.teleport(room.hero, placed(0.2, 0, 1.2, 180));
	room.tick(2);
	room.done("folder", "put");
	ENGINE_CHECK(room.has_it(0, second));
	room.lies_well();
	ENGINE_CHECK(static_cast<bool>(room.acts->can(room.hero, room.acts->find("cabinet"), "close")));
	// What is in one's own hand is no thing to take, nor in somebody else's.
	ENGINE_CHECK(room.use("second", "take").refusal == Refusal::Unavailable);
}

ENGINE_TEST(what_is_in_the_hand_counts_for_holding_and_set_held)
{
	Study room;
	room.furnish();
	Components c;
	c.interact = room.uses("stamp.object", "stamp");
	room.add("Stamp", placed(-2, 0, 0), c);
	room.begin();
	room.tick();
	ENGINE_CHECK(room.use("stamp", "stamp").refusal == Refusal::Unavailable);
	ENGINE_CHECK(!room.acts->may(room.hero, room.acts->find("stamp"), "stamp"));
	ENGINE_CHECK(room.use("folder", "leaf").refusal == Refusal::Unavailable); // Not from the desk.
	room.done("folder", "take");
	ENGINE_CHECK_EQ(room.state("folder", "pages"), std::string("shut"));
	room.done("stamp", "stamp");
	ENGINE_CHECK_EQ(room.state("folder", "pages"), std::string("open"));
	ENGINE_CHECK(room.use("stamp", "stamp").refusal == Refusal::Unavailable); // `pages shut` is asked for.
	ENGINE_REQUIRE(room.acts->set_state(room.folder, "pages", "shut"));
	room.done("folder", "leaf"); // With its own `self held`.
	ENGINE_CHECK_EQ(room.state("folder", "pages"), std::string("open"));
	ENGINE_CHECK(room.has_it());
}

// ---- Where a thing is put ----

ENGINE_TEST(a_put_finds_room_beside_what_stands_there_and_none_on_a_full_table)
{
	Study room;
	room.furnish();
	// A vase nobody ever carried, where the look comes down.
	room.box("Vase", placed(0.4, 0.90, 0.24), {0.05, 0.15, 0.05});
	room.begin();
	room.tick();
	room.done("folder", "take");
	room.teleport(room.hero, placed(0.4, 0, 1.0, 180));
	room.tick(2);
	room.done("folder", "put");
	room.lies_well();
	const auto first = room.at(room.folder);
	std::printf("put down at %.3f %.3f %.3f beside a vase at 0.4 0.24\n", first.x, first.y, first.z);
	ENGINE_CHECK(std::abs(first.x - 0.4) >= 0.17 - 1e-6 || std::abs(first.z - 0.24) >= 0.21 - 1e-6);
	// The same again gives the same spot to the bit.
	room.done("folder", "take");
	room.teleport(room.hero, placed(0.4, 0, 1.0, 180));
	room.tick(2);
	room.done("folder", "put");
	const auto again = room.at(room.folder);
	ENGINE_CHECK_NEAR(again.x, first.x, 1e-6);
	ENGINE_CHECK_NEAR(again.z, first.z, 1e-6);
	// Nothing free: refused, and it stays in the hand.
	room.done("folder", "take");
	for (int x = 0; x < 7; ++x) {
		for (int z = 0; z < 4; ++z) room.box("Cup", placed(-0.6 + 0.2 * x, 0.80, -0.3 + 0.2 * z), {0.04, 0.05, 0.04});
	}
	room.teleport(room.hero, placed(0.4, 0, 1.0, 180));
	room.tick(2);
	const auto none = room.use("folder", "put");
	ENGINE_CHECK(none.refusal == Refusal::NoRoom);
	ENGINE_CHECK_EQ(none.text, std::string("There is no room for it"));
	ENGINE_CHECK(room.has_it());
	// And with no place near at all there is nothing to offer.
	room.teleport(room.hero, placed(-3, 0, 4, 0));
	room.tick(2);
	ENGINE_CHECK(room.use("folder", "put").refusal == Refusal::Unavailable);
}

// What belongs to the furniture is as much in the way as what only stands there: a cup that is a child of the table, one that lies in
// the drawer and goes along with it, one deeper down, and a drawer's own sides.
ENGINE_TEST(a_put_finds_room_beside_what_is_part_of_the_furniture)
{
	for (const int where : {0, 1, 2, 3}) {
		Study room;
		room.furnish();
		EntityId cup = 0;
		if (where == 0) cup = room.part_of(room.desk, placed(0.4, 0.80, 0.24), {0.05, 0.05, 0.05});
		if (where == 1) cup = room.part_of(room.tray, placed(-0.15, -0.03, -0.2), {0.04, 0.04, 0.04});
		if (where == 2) cup = room.part_of(room.add("Insert", placed(0, 0, 0), {}, room.tray), placed(-0.15, -0.03, -0.2), {0.04, 0.04, 0.04});
		if (where == 3) cup = room.part_of(room.tray, placed(0, -0.03, -0.2), {0.2, 0.04, 0.16}); // So much that nothing goes beside it.
		room.begin();
		room.tick();
		room.done("folder", "take");
		if (where == 0) {
			room.teleport(room.hero, placed(0.4, 0, 1.0, 180));
			room.tick(2);
		} else {
			room.done("cabinet", "open");
		}
		if (where == 3) {
			const auto none = room.use("folder", "put");
			ENGINE_CHECK(none.refusal == Refusal::NoRoom);
			ENGINE_CHECK(room.has_it());
			continue;
		}
		room.done("folder", "put");
		ENGINE_CHECK_EQ(room.lies(), std::string(where == 0 ? "desk/top" : "cabinet/inside"));
		room.lies_well();
		const auto folder = room.at(room.folder), there = room.at(cup);
		std::printf("put down at %.3f %.3f %.3f, the cup at %.3f %.3f %.3f\n", folder.x, folder.y, folder.z, there.x, there.y, there.z);
	}
}

ENGINE_TEST(things_put_one_after_another_lie_beside_each_other)
{
	Study room;
	room.furnish();
	std::vector<EntityId> all{room.folder};
	for (int i = 0; i < 5; ++i) all.push_back(room.paper("paper" + std::to_string(i), placed(-4 + 0.5 * i, 0.01, 4)));
	room.begin();
	room.tick();
	int lying = 0;
	for (const EntityId id : all) {
		if (id != room.folder) ENGINE_REQUIRE(room.acts->hold(room.hero, id, std::size_t(lying % 2)));
		if (id == room.folder) room.done("folder", "take");
		room.teleport(room.hero, placed(0.1, 0, 1.0, 180));
		room.tick(2);
		const std::string key = room.scene.view(id)->get<InteractComponent>()->key;
		room.done(key, "put");
		for (const EntityId other : all) {
			if (room.lies(other) == "desk/top") room.lies_well(other);
		}
		++lying;
	}
	ENGINE_CHECK_EQ(lying, 6);
}

// Something comes to the spot, or the drawer is shut by a script, while the hand is on its way: it stays in the hand.
ENGINE_TEST(what_changes_while_the_hand_is_on_its_way_is_seen_at_the_touch)
{
	for (const int which : {0, 1, 4, 5, 2, 3}) {
		Study room;
		room.furnish();
		room.begin();
		room.tick();
		room.done("folder", "take");
		if (which < 2 || which > 3) {
			if (which == 1) room.done("cabinet", "open");
			else room.teleport(room.hero, placed(0.4, 0, 1.0, 180));
			room.tick(2);
			ENGINE_REQUIRE(static_cast<bool>(room.use("folder", "put")));
			ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
			room.tick(10);
			if (which == 0) room.box("Vase", placed(0.4, 0.90, 0.2), {0.3, 0.15, 0.3});
			if (which == 1) ENGINE_REQUIRE(room.acts->set_state(room.acts->find("cabinet"), "drawer", "closed"));
			if (which == 4) room.part_of(room.desk, placed(0.4, 0.90, 0.2), {0.3, 0.15, 0.3}); // The same as a part of the desk.
			if (which == 5) { // Taken out of the hand, by a host that gives it another parent.
				ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetParent{room.folder, 0}))));
				ENGINE_REQUIRE(room.until_idle() >= 0);
				ENGINE_CHECK(!room.acts->held(room.folder));
				ENGINE_CHECK((room.who().holding == std::array<EntityId, 2>{}));
				ENGINE_CHECK(room.who().last.refusal == Refusal::Blocked);
				ENGINE_CHECK_EQ(room.lies(), std::string());
				room.well();
				continue;
			}
			ENGINE_REQUIRE(room.until_idle() >= 0);
			ENGINE_CHECK(room.has_it());
			ENGINE_CHECK(room.who().last.refusal == Refusal::Blocked);
			room.well();
			continue;
		}
		// Taking: it is carried off, or shut away, before the hand is there.
		room.teleport(room.hero, placed(0.4, 0, 1.0, 180));
		room.tick(2);
		room.done("folder", "put");
		ENGINE_REQUIRE(static_cast<bool>(room.use("folder", "take")));
		ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
		room.tick(3);
		if (which == 2) {
			const auto was = room.at(room.folder);
			ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{room.folder, placed(was.x - 0.3, 0.01, was.z)}))));
		} else {
			room.destroy(room.folder);
		}
		ENGINE_REQUIRE(room.until_idle() >= 0);
		ENGINE_CHECK(!room.acts->held(room.folder));
		ENGINE_CHECK((room.who().holding == std::array<EntityId, 2>{}));
		ENGINE_CHECK(room.who().last.refusal == (which == 2 ? Refusal::Blocked : Refusal::Cancelled));
		room.well();
	}
}

// ---- The table of interruptions, for a hand ----

namespace {

enum class Break { Push, Cancel, Dies, Falls, Removed, ThingRemoved, PlaceRemoved, SecondRequest };
constexpr const char* break_names[] = {"a push", "a script's cancel", "death", "a fall", "the holder removed", "the thing removed", "the place removed", "a second request"};

} // namespace

ENGINE_TEST(every_way_a_take_and_a_put_can_end_leaves_the_thing_somewhere_sensible)
{
	int cells = 0;
	for (const bool seated : {false, true}) {
		for (const bool put : {false, true}) {
			for (const Break how : {Break::Push, Break::Cancel, Break::Dies, Break::Falls, Break::Removed, Break::ThingRemoved, Break::PlaceRemoved, Break::SecondRequest}) {
				for (int when = how == Break::Push ? 1 : 0; when < 100; when += 7) { // A push counts from the tick after the request.
					Study room;
					room.health = how == Break::Dies ? 50 : 0;
					room.furnish(-0.1);
					room.start();
					room.tick();
					const EntityId folder = room.folder;
					if (seated) {
						ENGINE_REQUIRE(static_cast<bool>(room.use("chair", "sit")));
						while (!(room.who().body.action == "sit" && room.step() == Step::Loop)) room.tick();
					}
					if (put) room.done("folder", "take");
					if (put && !seated) {
						room.teleport(room.hero, placed(0.3, 0, 1.2, 180));
						room.tick(2);
					}
					const auto lay = room.at(folder);
					ENGINE_REQUIRE(static_cast<bool>(room.use("folder", put ? "put" : "take")));
					for (int n = 0; n < when; ++n) room.tick();
					const auto now = room.who();
					const bool busy = now.hands.object || (now.body.object && now.body.step != Step::Loop);
					if (!busy) break; // Done before that.
					++cells;
					const bool changed = seated ? now.hands.changed : now.body.changed, before = room.has_it();
					switch (how) {
					case Break::Push: room.nudge(); break;
					case Break::Cancel: ENGINE_CHECK(room.acts->cancel(room.hero)); break;
					case Break::Dies: room.game->damage(room.hero, 100, {}); break; // The rules remove them at the end of the tick.
					case Break::Falls: room.fallen.insert(room.hero); break;
					case Break::Removed: room.destroy(room.hero); break;
					case Break::ThingRemoved: room.destroy(folder); break;
					case Break::PlaceRemoved: room.destroy(room.desk); break;
					case Break::SecondRequest: ENGINE_CHECK(room.use("folder", "take").refusal != Refusal::None); break;
					}
					room.tick(how == Break::Removed || how == Break::Dies ? 5 : 400);
					const auto complain = [&](const std::string& what) {
						if (what.empty()) return;
						std::fprintf(stderr, "%s, %s, %s at tick %d: %s\n", seated ? "seated" : "standing", put ? "put" : "take", break_names[int(how)], when, what.c_str());
						ENGINE_CHECK(what.empty());
					};
					if (how == Break::ThingRemoved) {
						complain(room.scene.contains(folder) ? "it is still there" : room.who().holding != std::array<EntityId, 2>{} ? "a hand still holds it" : "");
					} else if (how == Break::Dies || how == Break::Falls || how == Break::Removed) {
						complain(room.wrong_with(folder));
						if (how == Break::Dies) complain(room.scene.contains(room.hero) ? "they are still there" : "");
						// The tick of the killing shot is still theirs.
						const bool put_yet = how == Break::Dies && put && room.lies() == "desk/top", taken_yet = how == Break::Dies && !put;
						const auto there = room.at(folder);
						if (before) complain(there.y > 0.02 && !put_yet ? "it is not on the floor" : "");
						else if (!changed && !put) complain(apart(there, lay) > 1e-6 && !(taken_yet && there.y < 0.02) ? "it is not where it lay" : "");
					} else {
						const bool holds = room.has_it();
						const bool as_asked = put ? !holds : holds;
						if (how == Break::SecondRequest) complain(!as_asked ? "it was not done" : "");
						// Before the touch nothing has changed; after it, it is done.
						else if (how != Break::PlaceRemoved) complain(as_asked != changed ? "it is half done" : "");
						if (!holds && how != Break::PlaceRemoved) complain(room.wrong_with(folder));
						if (!put && !holds) complain(apart(room.at(folder), lay) > 1e-6 && how != Break::PlaceRemoved ? "it is not where it lay" : "");
					}
					if (how != Break::Removed && how != Break::Dies && how != Break::Falls) {
						(void)room.acts->cancel(room.hero);
						ENGINE_CHECK(room.until_idle() >= 0);
						complain(room.wrong());
					}
					complain(room.held_by(room.hero) ? "something is still reserved" : "");
				}
			}
		}
	}
	std::printf("%d cells\n", cells);
	ENGINE_CHECK(cells > 300);
}

// Whoever only holds it, and does nothing.
ENGINE_TEST(a_holder_who_dies_falls_or_is_removed_lays_it_on_the_floor)
{
	for (const int where : {0, 1, 2, 3}) {
		// Killed and removed by the rules, killed and lying there, fallen, and removed by somebody else.
		for (const int how : {0, 1, 2, 3}) {
			Study room;
			room.health = how < 2 ? 50 : 0;
			room.stays_dead = how == 1;
			room.furnish();
			// In the open, in a corner between two walls, in a passage a little wider than they are, and jumping.
			room.box("Wall", placed(3.0, 1, 3), {0.1, 1, 2});
			room.box("Wall", placed(1.6, 1, 4.6), {1.5, 1, 0.1});
			room.box("Wall", placed(2.05, 1, 3), {0.1, 1, 1});
			room.start();
			room.tick();
			ENGINE_REQUIRE(room.acts->hold(room.hero, room.folder, 1));
			ENGINE_CHECK(room.has_it());
			room.teleport(room.hero, where == 0 ? placed(-3, 0, 3, 40) : where == 1 ? placed(2.58, 0, 4.18, 30) : where == 2 ? placed(2.52, 0, 3, 0) : placed(-3, 0.5, 3));
			room.tick(where == 3 ? 1 : 3);
			const auto place = room.status().place;
			if (how < 2) {
				room.game->damage(room.hero, 20, {}); // Hurt, they keep it.
				room.tick();
				ENGINE_CHECK(room.has_it());
				room.game->damage(room.hero, 100, {});
				room.tick();
				ENGINE_CHECK_EQ(room.scene.contains(room.hero), how == 1);
				ENGINE_CHECK(!room.acts->held(room.folder)); // In that very tick.
			} else if (how == 2) {
				room.fallen.insert(room.hero);
				room.tick();
			} else {
				room.destroy(room.hero);
			}
			room.lies_well();
			const auto there = room.at(room.folder);
			ENGINE_CHECK_NEAR(there.y, 0.01, 1e-4);
			const double away = std::hypot(there.x - double(place.feet.x), there.z - double(place.feet.z));
			ENGINE_CHECK(away < 1.6);
			// On this side of the walls.
			if (where == 1 || where == 2) ENGINE_CHECK(there.x < 2.9 && there.z < 4.5 && there.x > 2.15);
			ENGINE_CHECK((room.who().holding == std::array<EntityId, 2>{}));
		}
	}
}

ENGINE_TEST(two_who_want_the_same_thing_the_same_spot_and_the_same_drawer)
{
	Study room;
	room.furnish();
	const EntityId other = room.person("Other", placed(-0.6, 0, 1.6, 180));
	const EntityId second = room.paper("second", placed(-3, 0.01, 3));
	room.begin();
	room.tick();
	ENGINE_REQUIRE(static_cast<bool>(room.use("folder", "take")));
	ENGINE_CHECK(room.use("folder", "take", other).refusal == Refusal::InUse);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK(room.use("folder", "take", other).refusal == Refusal::Unavailable);
	ENGINE_CHECK(room.use("folder", "put", other).refusal == Refusal::Unavailable);
	ENGINE_CHECK(room.use("folder", "leaf", other).refusal == Refusal::Unavailable);
	// Both put theirs on the desk at once.
	ENGINE_REQUIRE(room.acts->hold(other, second, 0));
	room.teleport(room.hero, placed(0.35, 0, 1.0, 180));
	room.teleport(other, placed(-0.35, 0, 1.0, 180));
	room.tick(2);
	room.destroy(room.acts->find("chair"));
	room.tick();
	ENGINE_REQUIRE(static_cast<bool>(room.use("folder", "put")));
	ENGINE_REQUIRE(static_cast<bool>(room.use("second", "put", other)));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_REQUIRE(room.until_idle(900, other) >= 0);
	room.lies_well();
	room.lies_well(second);
	// Nobody shuts the drawer on a hand.
	room.done("cabinet", "open");
	room.done("folder", "take");
	room.teleport(room.hero, placed(1.6, 0, 1.3, 180));
	room.tick(2);
	ENGINE_REQUIRE(static_cast<bool>(room.use("folder", "put")));
	ENGINE_CHECK(room.use("cabinet", "close", other).refusal == Refusal::InUse);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK_EQ(room.lies(), std::string("cabinet/inside"));
	room.well();
	room.well(other);
}

// A drawer opens with the folder in either hand, a door too, and sitting down and getting up are as without it.
ENGINE_TEST(what_is_done_with_the_folder_in_the_hand_takes_as_long_as_without)
{
	for (const std::size_t hand : {std::size_t(0), std::size_t(1)}) {
		std::array<int, 3> ticks[2]{};
		for (const bool with : {false, true}) {
			Study room;
			room.a_cabinet(placed(3, 0, 1));
			room.chair("chair", placed(-3, 0, 1));
			room.door("door");
			room.paper("folder", placed(3, 0.01, 3));
			room.person("Hero", placed(0.5, 0, 1.6, 180));
			room.begin();
			room.tick();
			if (with) ENGINE_REQUIRE(room.acts->hold(room.hero, room.folder, hand));
			for (std::size_t i = 0; i < 3; ++i) {
				const char* const what[3][2]{{"door", "open"}, {"cabinet", "open"}, {"chair", "sit"}};
				room.teleport(room.hero, i == 0 ? placed(0.5, 0, 1.6, 180) : i == 1 ? placed(3, 0, 2.6, 180) : placed(-3, 0, 2.6, 180));
				room.tick(2);
				ENGINE_REQUIRE(static_cast<bool>(room.use(what[i][0], what[i][1])));
				while (room.who().body.object && !(room.step() == Step::Loop)) {
					room.tick();
					ENGINE_REQUIRE(++ticks[with][i] < 2000);
				}
				ENGINE_CHECK_EQ(room.has_it(), with);
			}
			ENGINE_CHECK_EQ(room.state("door", "door"), std::string("open"));
			ENGINE_CHECK_EQ(room.state("cabinet", "drawer"), std::string("open"));
			ENGINE_CHECK(room.acts->leave(room.hero));
			ENGINE_REQUIRE(room.until_idle() >= 0);
			room.well();
		}
		ENGINE_CHECK((ticks[0] == ticks[1]));
	}
}

ENGINE_TEST(the_first_person_player_puts_it_where_they_look)
{
	std::vector<double> xs;
	for (const double yaw : {0.0, 25.0, -25.0}) {
		Study room;
		room.first_person = true;
		room.a_desk(placed(0, 0, 0));
		room.paper("folder", placed(0, 0.76, 0.2));
		room.person("Hero", placed(0, 0, 1.0));
		room.begin();
		room.tick();
		room.done("folder", "take");
		ENGINE_CHECK(room.has_it());
		// Where they look up there is no place, only the wall.
		constexpr double mouse = 3.14159265358979323846 / 180 / 0.0022;
		room.game->look(0, -30 * mouse);
		ENGINE_CHECK(room.use("folder", "put").refusal == Refusal::Unavailable);
		room.game->look(yaw * mouse, 75 * mouse);
		const auto view = room.game->player_view();
		ENGINE_REQUIRE(view.has_value());
		ENGINE_CHECK(view->pitch < -0.7);
		room.done("folder", "put");
		room.lies_well();
		const auto there = room.at(room.folder);
		std::printf("looking %.2f, %.2f: put at %.3f %.3f\n", view->yaw, view->pitch, there.x, there.z);
		xs.push_back(there.x);
	}
	ENGINE_CHECK(xs[1] - xs[0] > 0.15 && xs[0] - xs[2] > 0.15);
}

ENGINE_TEST(a_thing_in_a_drawers_place_that_is_not_its_child_is_told_of)
{
	Study room;
	room.furnish();
	room.paper("stray", placed(1.6, 0.69, -0.2));
	room.begin();
	const auto problems = room.acts->take_problems();
	ENGINE_CHECK_EQ(std::ranges::count_if(problems, [](const std::string& p) { return p.find("not a child of its part") != std::string::npos; }), 1);
	for (const auto& p : problems) std::printf("%s\n", p.c_str());
}
