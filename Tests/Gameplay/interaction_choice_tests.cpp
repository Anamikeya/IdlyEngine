// The chooser (Milestone 14, slice 2d, plan 2.3): which thing a press is for, what the list says, and that a press does one thing.
#include "interaction_room.h"

#include <engine/gameplay/interaction_choice.h>

#include <chrono>
#include <cstdio>
#include <numbers>

using namespace engine;
using namespace engine::gameplay;
using test::placed;
using test::Room;
using Step = InteractionStep;

namespace {

// Six things that hands can do, standing and sitting: more than the list has lines.
constexpr const char* radio_text = R"(ENGINE_OBJECT 1
name "Radio"
state sound off low high
point knob at 0 0.9 0
action low "Play it softly"
  from standing sitting
  uses hands
  reach 3
  enter "Read"
  hand left knob
  set sound low at 0.2
action high "Play it loud"
  from standing sitting
  uses hands
  reach 3
  enter "Read"
  hand left knob
  set sound high at 0.2
action a "Turn it round"
  from standing sitting
  uses hands
  reach 3
  enter "Read"
  hand left knob
action b "Dust it"
  from standing sitting
  uses hands
  reach 3
  enter "Read"
  hand left knob
action c "Knock on it"
  from standing sitting
  uses hands
  reach 3
  enter "Read"
  hand left knob
action d "Listen closely"
  from standing sitting
  uses hands
  reach 3
  enter "Read"
  hand left knob
)";

struct Chosen : Room {
	std::unique_ptr<InteractionChooser> chooser;
	std::shared_ptr<const InputBindings> names = std::make_shared<const InputBindings>(InputBindings::shooter_defaults());
	InteractionChooser::Taken taken;

	Chosen() { files["radio.object"] = radio_text; }
	EntityId radio(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("radio.object", key);
		return add(key, t, c);
	}
	void start(double x = 0, double z = 0, double turn = 180)
	{
		person("Hero", placed(x, 0, z, turn));
		begin();
		chooser = std::make_unique<InteractionChooser>(*acts, scene, *world, *game);
		tick(30); // The camera has come to its place.
		play();
	}
	// A tick as a play session has it, with presses of these actions.
	void play(std::initializer_list<std::string_view> pressed = {})
	{
		InputFrame input;
		input.names = names;
		input.named_held.assign(names->actions.size(), 0);
		input.named_pressed.assign(names->actions.size(), 0);
		for (const auto name : pressed) input.named_held[*names->action_index(name)] = input.named_pressed[*names->action_index(name)] = 1;
		input.fill_fixed();
		input.move_y = float(push);
		game->set_input(input);
		game->pre_physics();
		taken = chooser->tick(input);
		acts->tick(input);
		game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(std::chrono::nanoseconds{16'666'667}, scene, bus, context)));
		game->post_physics();
		acts->after_tick();
	}
	void look(double across)
	{
		game->third_person_camera()->look(across, 0);
		play();
	}
	// Until the camera looks that way, in degrees from -Z, counter-clockwise.
	void look_to(double degrees)
	{
		for (int n = 0; n < 2000; ++n) {
			const auto m = scene.world_transform(game->third_person_camera_entity())->matrix;
			const double left = std::remainder(degrees * std::numbers::pi / 180 - std::atan2(m[8], m[10]), 2 * std::numbers::pi);
			if (std::abs(left) < 0.002) return;
			look(-std::clamp(left, -0.05, 0.05) / 0.0022);
		}
		ENGINE_CHECK(false);
	}
	[[nodiscard]] const InteractionOffer& offer() const { return chooser->offer(); }
	[[nodiscard]] std::string target() const { return chooser->offer().key; }
	[[nodiscard]] std::string marked() const
	{
		for (const auto& line : offer().lines) {
			if (line.marked) return line.action;
		}
		return offer().way_out_marked ? "way out" : "";
	}
	[[nodiscard]] int marks() const { return int(std::ranges::count(offer().lines, true, &InteractionLine::marked)) + offer().way_out_marked; }
	void until_seated()
	{
		for (int n = 0; n < 900 && !(who().posture == "sitting" && step() == Step::Loop); ++n) play();
		ENGINE_REQUIRE(who().posture == "sitting");
		play();
	}
};

// Twenty things within reach, all round.
void ring(Chosen& room, double radius = 1.2)
{
	for (int i = 0; i < 20; ++i) {
		const double a = 2 * std::numbers::pi * i / 20;
		room.plaque("thing_" + std::to_string(i), placed(-radius * std::sin(a), 0.2, -radius * std::cos(a)));
	}
}

} // namespace

ENGINE_TEST(twenty_things_one_target_and_one_press_does_one_thing)
{
	Chosen room;
	ring(room);
	room.start();
	int pressed = 0;
	for (double way = 0; way < 360; way += 40) {
		room.look_to(way);
		const auto offer = room.offer();
		ENGINE_REQUIRE(offer.target != 0);
		ENGINE_CHECK(offer.lines.size() <= choice_lines);
		ENGINE_CHECK_EQ(room.marks(), 1);
		const std::string wanted = room.marked(), key = room.target();
		room.play({"Interact"});
		ENGINE_CHECK(room.taken.interact);
		const auto now = room.who();
		// One activity in all, and it is the marked line of the target.
		ENGINE_CHECK(!now.body.object);
		ENGINE_CHECK_EQ(now.hands.key, key);
		ENGINE_CHECK_EQ(now.hands.action, wanted);
		std::set<std::uint64_t> requests;
		for (const auto& r : room.acts->reservations()) requests.insert(r.object);
		ENGINE_CHECK(requests.size() <= 1);
		++pressed;
		(void)room.acts->cancel(room.hero);
		for (int n = 0; n < 120 && !room.idle(); ++n) room.play();
		ENGINE_REQUIRE(room.idle());
	}
	ENGINE_CHECK_EQ(pressed, 9);
}

ENGINE_TEST(along_a_slow_turn_the_target_changes_once_from_each_to_the_next)
{
	for (const double step : {2.0, -2.0}) { // A quarter of a degree a tick.
		Chosen room;
		ring(room);
		room.start();
		std::vector<std::string> seen{room.target()};
		for (int n = 0; n < 1440; ++n) {
			room.look(step);
			if (room.target() != seen.back()) seen.push_back(room.target());
		}
		// Each comes once, and none is gone back to: only when the turn is whole do the first ones come again, in the same order.
		const std::set<std::string> all(seen.begin(), seen.end());
		std::printf("a slow turn: %zu changes, %zu different things\n", seen.size() - 1, all.size());
		ENGINE_CHECK_EQ(all.size(), std::size_t(20));
		ENGINE_REQUIRE(seen.size() >= 20 && seen.size() <= 22);
		ENGINE_CHECK_EQ(std::set<std::string>(seen.begin(), seen.begin() + 20).size(), std::size_t(20));
		for (std::size_t i = 20; i < seen.size(); ++i) ENGINE_CHECK_EQ(seen[i], seen[i - 20]);
		ENGINE_CHECK(!all.contains(""));
	}
	// Two things, from one to the other and with a hand that trembles all the way.
	Chosen room;
	room.plaque("left", placed(-0.5, 0.2, -1.2));
	room.plaque("right", placed(0.5, 0.2, -1.2));
	room.start();
	room.look_to(30);
	ENGINE_CHECK_EQ(room.target(), std::string("left"));
	int changes = 0;
	std::string was = room.target();
	for (int n = 0; n < 300; ++n) {
		room.look(n % 2 ? 16.0 : -12.0); // To and fro by two degrees, slowly to the right.
		changes += room.target() != was;
		was = room.target();
	}
	ENGINE_CHECK_EQ(changes, 1);
	ENGINE_CHECK_EQ(was, std::string("right"));
}

ENGINE_TEST(of_two_alike_the_lower_id_wins_and_the_present_one_is_kept)
{
	Chosen room;
	const EntityId first = room.plaque("one", placed(0, 0.2, -1));
	const EntityId second = room.plaque("two", placed(0, 0.2, -1));
	room.start();
	ENGINE_CHECK(first < second);
	const EntityId target = room.offer().target;
	ENGINE_CHECK_EQ(target, first);
	// A little nearer is not enough to take over; much nearer is.
	const auto put = [&](double z) { ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{second, placed(0, 0.2, z)})))); };
	put(-0.92);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("one"));
	put(-0.6);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("two"));
	put(-0.92);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("two"));
}

ENGINE_TEST(what_cannot_be_seen_is_not_the_target)
{
	Chosen room;
	room.plaque("hidden", placed(0, 0.2, -1.1));
	room.plaque("seen", placed(0.9, 0.2, -1.0));
	room.box("Wall", placed(0, 1.25, -0.8), {0.4, 1.25, 0.05});
	room.start();
	ENGINE_CHECK_EQ(room.target(), std::string("seen"));
	// And far away or behind the back there is none.
	Chosen away;
	away.plaque("far_off", placed(0, 0.2, -2.2));
	away.plaque("behind", placed(0, 0.2, 1.4));
	away.start();
	ENGINE_CHECK_EQ(away.offer().target, EntityId{0});
	ENGINE_CHECK(away.offer().empty());
	away.play({"Interact", "InteractNext"});
	ENGINE_CHECK(!away.taken.interact && !away.taken.next);
}

ENGINE_TEST(the_next_line_is_marked_and_stays_marked)
{
	Chosen room;
	room.radio("radio", placed(0, 0, -1));
	room.start();
	ENGINE_CHECK_EQ(room.offer().lines.size(), choice_lines);
	ENGINE_CHECK_EQ(room.marked(), std::string("low"));
	std::string order;
	for (int i = 0; i < 4; ++i) {
		room.play({"InteractNext"});
		ENGINE_CHECK(room.taken.next && !room.taken.interact);
		order += room.marked() + " ";
		room.play();
	}
	ENGINE_CHECK_EQ(order, std::string("high a b low "));
	room.play({"InteractNext"});
	for (int n = 0; n < 40; ++n) room.play();
	ENGINE_CHECK_EQ(room.marked(), std::string("high"));
	room.play({"Interact"});
	ENGINE_CHECK_EQ(room.who().hands.action, std::string("high"));
}

ENGINE_TEST(stand_up_is_always_in_the_list_and_never_one_of_the_four)
{
	Chosen room;
	room.chair("chair", placed(0, 0, 0));
	room.radio("radio", placed(0.5, 0, 1.0));
	room.start(0.3, 2.0);
	ENGINE_REQUIRE(static_cast<bool>(room.acts->use(room.hero, room.acts->find("chair"), "sit")));
	room.until_seated();
	int seated = 0;
	std::size_t most = 0;
	for (double way = 0; way <= 360; way += 3) {
		room.look_to(way);
		++seated;
		ENGINE_CHECK_EQ(room.offer().way_out, std::string("Stand up"));
		ENGINE_CHECK_EQ(room.marks(), 1);
		for (const auto& line : room.offer().lines) ENGINE_CHECK(line.text != "Stand up");
		most = std::max(most, room.offer().lines.size());
	}
	ENGINE_CHECK_EQ(most, choice_lines);
	ENGINE_CHECK(seated > 100);
	// The mark comes to it after the four, and the press there gets up.
	for (int n = 0; n < 12 && room.target() != "radio"; ++n) room.look_to(180 + 30 * n);
	ENGINE_REQUIRE(room.target() == "radio");
	for (int n = 0; n < 4; ++n) room.play({"InteractNext"});
	ENGINE_CHECK(room.offer().way_out_marked);
	room.play({"Interact"});
	ENGINE_CHECK(room.step() == Step::Leave);
	ENGINE_CHECK(room.until_idle() >= 0);
	// With nothing else near, the same key alone does it.
	Chosen alone;
	alone.table("table", placed(0, 0, 0));
	alone.start(0.4, 1.8);
	alone.play({"Interact"});
	alone.until_seated();
	ENGINE_CHECK_EQ(alone.offer().target, EntityId{0});
	ENGINE_CHECK(alone.offer().way_out_marked);
	alone.play({"Interact"});
	ENGINE_CHECK(alone.step() == Step::Leave);
	ENGINE_CHECK_EQ(alone.offer().doing, std::string("Getting up"));
}

ENGINE_TEST(what_is_in_the_way_is_said_and_the_press_changes_nothing)
{
	Chosen room;
	room.table("table", placed(0, 0, 0));
	room.box("Vase", placed(0.4, 0.9, 0.2), {0.1, 0.14, 0.1});
	room.start(0.4, 1.4);
	ENGINE_REQUIRE(room.offer().lines.size() == 1);
	const auto line = room.offer().lines.front();
	ENGINE_CHECK_EQ(line.text, std::string("Sit on the table"));
	ENGINE_CHECK_EQ(line.why, std::string("Something is in the way"));
	ENGINE_CHECK_EQ(room.marks(), 0); // No press does it, so nothing is marked; the press only says why.
	ENGINE_CHECK(!line.marked);
	room.play({"InteractNext"});
	ENGINE_CHECK(!room.taken.next && room.marks() == 0);
	room.play({"Interact"});
	ENGINE_CHECK(room.taken.interact);
	ENGINE_CHECK(room.idle());
	const std::string said = room.game->hud().last_event;
	ENGINE_CHECK_EQ(said, std::string("Something is in the way"));
}

ENGINE_TEST(a_second_press_in_haste_stops_nothing_and_a_later_one_does)
{
	Chosen room;
	room.chair("chair", placed(0, 0, 0));
	room.start(0.3, 1.6);
	room.play({"Interact"});
	ENGINE_REQUIRE(room.who().body.object);
	for (int n = 0; n < 5; ++n) room.play();
	room.play({"Interact"});
	ENGINE_CHECK(room.taken.interact);
	ENGINE_CHECK(room.who().body.object != 0 && !room.who().body.leaving);
	while (room.who().body.object && room.step() == Step::Approach && room.who().body.ticks < 20) room.play();
	ENGINE_CHECK_EQ(room.offer().way_out, std::string("Stop"));
	room.play({"Interact"});
	ENGINE_CHECK(room.taken.interact);
	ENGINE_CHECK(room.until_idle() >= 0);
	const std::string chair = room.state("chair", "spot");
	ENGINE_CHECK_EQ(chair, std::string("tucked"));
}

ENGINE_TEST(presses_there_is_no_use_for_are_left_to_scripts)
{
	Chosen room;
	room.table("table", placed(0, 0, 0));
	room.start(0.4, 1.8);
	ENGINE_REQUIRE(room.offer().lines.size() == 1);
	room.play({"InteractNext"}); // One line: nothing to choose between.
	ENGINE_CHECK(!room.taken.next);
	room.play({"Interact"});
	room.until_seated();
	room.play({"InteractNext"});
	ENGINE_CHECK(!room.taken.next);
	room.play({"Interact"});
	ENGINE_REQUIRE(room.step() == Step::Leave);
	ENGINE_CHECK_EQ(room.offer().doing, std::string("Getting up"));
	// The second of two in haste is still the list's; later nothing is left to do with one.
	room.play({"Interact"});
	ENGINE_CHECK(room.taken.interact);
	for (std::uint64_t n = 0; n < choice_haste; ++n) room.play();
	ENGINE_REQUIRE(room.step() == Step::Leave);
	room.play({"Interact"});
	ENGINE_CHECK(!room.taken.interact);
	ENGINE_CHECK(room.until_idle() >= 0);
}

// Furniture that is no thing itself, or another one, with the thing's middle inside it and no `focus` in the file.
ENGINE_TEST(a_thing_inside_furniture_is_chosen_by_its_handle)
{
	for (const std::string kind : {"plain", "a thing too", "a body beside it"}) {
		Chosen room;
		Components desk, body;
		body.colliders = {Room::solid({0.4, 0.45, 0.25}, {0, 0.45, -0.25})};
		if (kind == "a thing too") desk.interact = Room::uses("lamp.object", "desk");
		if (kind != "a body beside it") desk.colliders = body.colliders;
		const EntityId whole = room.add("Desk", placed(0, 0, 0), desk);
		if (kind == "a body beside it") room.add("Body", placed(0, 0, 0), body, whole);
		Components holder, tray;
		holder.interact = Room::uses("drawer.object", "drawer");
		const EntityId drawer = room.add("Drawer", placed(0, 0, 0), holder, whole);
		tray.body = Room::kinematic();
		tray.colliders = {Room::solid({0.3, 0.08, 0.2}, {0, 0, -0.21})};
		room.add("Tray", placed(0, 0.75, 0), tray, drawer);
		room.start(0, 1.2);
		for (const char* wanted : {"open", "close"}) {
			ENGINE_CHECK_EQ(room.target(), std::string("drawer"));
			ENGINE_CHECK_EQ(room.marked(), std::string(wanted));
			room.play({"Interact"});
			for (int n = 0; n < 600 && !room.idle(); ++n) room.play();
			ENGINE_REQUIRE(room.idle());
			room.play();
		}
	}
	// One with no handles: where one would stand for it.
	Chosen room;
	Components frame, cushions;
	frame.colliders = {Room::solid({0.95, 0.22, 0.40}, {0, 0.22, 0})};
	cushions.interact = Room::uses("sofa.object", "sofa");
	room.add("Cushions", placed(0, 0.05, 0), cushions, room.add("Frame", placed(0, 0, 0), frame));
	room.start(0, 1.5);
	ENGINE_CHECK_EQ(room.target(), std::string("sofa"));
	// And from behind a wall neither the middle nor the handle.
	Chosen shut;
	shut.drawer("drawer", placed(0, 0, 0));
	shut.box("Wall", placed(0, 1.25, 0.5), {2, 1.25, 0.05});
	shut.start(0, 1.2);
	ENGINE_CHECK_EQ(shut.offer().target, EntityId{0});
}

// A door without a `focus`: its list is where the leaf is now, not where it was first seen.
ENGINE_TEST(the_middle_of_a_thing_goes_along_with_its_parts)
{
	const auto focus = [](Chosen& room) {
		ENGINE_REQUIRE(room.target() == "door");
		return room.offer().focus;
	};
	Chosen room;
	room.door("door");
	room.start(0.6, 1.4);
	const auto shut = focus(room);
	ENGINE_CHECK_NEAR(double(shut.x), 0.5, 0.01);
	ENGINE_CHECK_NEAR(double(shut.z), 0.0, 0.01);
	ENGINE_REQUIRE(room.acts->set_state(room.acts->find("door"), "door", "open"));
	room.play();
	const auto open = focus(room);
	ENGINE_CHECK_NEAR(double(open.x), 0.0, 0.03);
	ENGINE_CHECK_NEAR(double(open.z), 0.5, 0.03);
	Chosen other; // The same as one that was entered with it open.
	other.door("door", "open");
	other.start(0.6, 1.4);
	const auto there = focus(other);
	ENGINE_CHECK_NEAR(double(there.x), double(open.x), 1e-4);
	ENGINE_CHECK_NEAR(double(there.z), double(open.z), 1e-4);
	ENGINE_REQUIRE(room.acts->set_state(room.acts->find("door"), "door", "closed"));
	room.play();
	const auto again = focus(room);
	ENGINE_CHECK_NEAR(double(again.z), double(shut.z), 1e-4);
}

ENGINE_TEST(suspended_until_every_reason_is_gone)
{
	Chosen room;
	room.plaque("plaque", placed(0, 0.2, -1));
	room.start();
	ENGINE_CHECK_EQ(room.target(), std::string("plaque"));
	ENGINE_CHECK(room.chooser->highlighted(room.offer().target));
	const EntityId plaque = room.offer().target;
	room.chooser->suspend("talk");
	room.chooser->suspend("menu");
	room.chooser->suspend("menu");
	room.play({"Interact"});
	ENGINE_CHECK(!room.taken.interact); // Somebody else's press now.
	ENGINE_CHECK(room.idle() && room.offer().empty() && !room.chooser->highlighted(plaque));
	room.chooser->resume("talk");
	room.play({"Interact"});
	ENGINE_CHECK(room.idle() && room.chooser->suspended());
	room.chooser->resume("menu");
	room.chooser->resume("nothing");
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("plaque"));
	room.play({"Interact"});
	ENGINE_CHECK(room.taken.interact && !room.idle());
}

ENGINE_TEST(in_first_person_what_is_looked_at_is_chosen)
{
	Chosen room;
	room.first_person = true;
	room.plaque("high", placed(0, 1.1, -1.0));
	room.plaque("low", placed(0, 0.1, -1.0));
	room.start(0, 0, 0);
	room.game->look(0, -120);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("high"));
	room.game->look(0, 600);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("low"));
}

ENGINE_TEST(choosing_among_three_hundred_things_costs_less_than_a_fifth_of_a_millisecond)
{
	Chosen room;
	for (int i = 0; i < 300; ++i) {
		// The first twenty within reach, as in the ring; the others all over the floor.
		const double a = 2 * std::numbers::pi * i / 20;
		if (i < 20) room.plaque("thing_" + std::to_string(i), placed(-1.2 * std::sin(a), 0.2, -1.2 * std::cos(a)));
		else {
			const double x = -13.5 + 1.8 * (i % 16), z = -13.5 + 1.4 * (i / 16);
			if (std::hypot(x, z) < 3) room.plaque("thing_" + std::to_string(i), placed(x, 3, z));
			else if (i % 3) room.drawer("thing_" + std::to_string(i), placed(x, 0, z));
			else room.chair("thing_" + std::to_string(i), placed(x, 0, z));
		}
	}
	room.start();
	using Clock = std::chrono::steady_clock;
	double all = 0, most = 0;
	constexpr int ticks = 900;
	InputFrame input;
	for (int n = 0; n < ticks; ++n) {
		room.look(4);
		const auto before = Clock::now();
		(void)room.chooser->tick(input);
		const double took = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
		all += took;
		most = std::max(most, took);
	}
	std::printf("choosing among 300 things, 20 within reach: %.4f ms a tick, %.4f at most\n", all / ticks, most);
	ENGINE_CHECK(all / ticks < 0.2);
}
