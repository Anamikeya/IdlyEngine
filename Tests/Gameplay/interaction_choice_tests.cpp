// The chooser (Milestone 14, slice 2d, plan 2.3): which thing a press is for, what the list says, and that a press does one thing.
#include "interaction_room.h"

#include <engine/gameplay/interaction_choice.h>

#include <chrono>
#include <cstdio>
#include <numbers>
#include <optional>
#include <utility>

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

// Something for the hand, and somewhere to put it (slice 3a).
constexpr const char* note_text = R"(ENGINE_OBJECT 1
name "Note"
size 0.2 0.02 0.2
carry hand at 0 0 -0.08
point focus at 0 0.3 0
action take "Take the note"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  take any at touch
action put "Put the note down"
  kind put
  when self held
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  put at touch
action read "Look at it"
  when self held
  from standing sitting
  uses hands
  enter "Read"
)";
constexpr const char* stand_text = R"(ENGINE_OBJECT 1
name "Stand"
place top at 0 0.75 0 size 1.0 0.4 0.6
)";

struct Chosen : Room {
	std::unique_ptr<InteractionChooser> chooser;
	std::shared_ptr<const InputBindings> names = std::make_shared<const InputBindings>(InputBindings::shooter_defaults());
	InteractionChooser::Taken taken;

	Chosen()
	{
		files["radio.object"] = radio_text;
		files["note.object"] = note_text;
		files["stand.object"] = stand_text;
		auto& button = files["switch.object"]; // It has no mesh to have a middle.
		button.insert(button.find("action on"), "point focus at 0 1.0 0.02\n");
	}
	EntityId radio(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("radio.object", key);
		return add(key, t, c);
	}
	EntityId note(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("note.object", key);
		c.body = kinematic();
		c.colliders = {solid({0.1, 0.01, 0.1})};
		return add(key, t, c);
	}
	EntityId a_stand(const Transform& t)
	{
		Components c;
		c.interact = uses("stand.object", "stand");
		c.colliders = {solid({0.5, 0.375, 0.3}, {0, 0.375, 0})};
		return add("Stand", t, c);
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
	std::optional<TouchedLine> finger; // For the next tick, as a screen gives them.
	std::optional<ScreenPoint> tap;
	void play(std::initializer_list<std::string_view> pressed = {})
	{
		InputFrame input;
		input.line = std::exchange(finger, {});
		input.tap = std::exchange(tap, {});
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
	// Where a point of the world is in the picture, by the camera as it stands in the scene.
	[[nodiscard]] ScreenPoint seen_at(Vec3 p) const
	{
		const auto id = first_person ? game->camera() : game->third_person_camera_entity();
		const auto m = scene.world_transform(id)->matrix;
		const double half = std::tan(scene.view(id)->get<CameraComponent>()->vertical_fov_degrees * std::numbers::pi / 360);
		const double x = p.x - m[12], y = p.y - m[13], z = p.z - m[14], depth = -(x * m[8] + y * m[9] + z * m[10]);
		ENGINE_REQUIRE(depth > 0);
		return {(x * m[0] + y * m[1] + z * m[2]) / depth / half, (x * m[4] + y * m[5] + z * m[6]) / depth / half};
	}
	void tap_on(Vec3 p)
	{
		tap = seen_at(p);
		play();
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

// ---- Slice 2e: a screen's buttons and taps ----

ENGINE_TEST(a_lines_button_does_that_line_whatever_is_marked)
{
	Chosen room;
	const EntityId chair = room.chair("chair", placed(0, 0, 0));
	room.start(0, -1.4, 0);
	room.look_to(180);
	ENGINE_REQUIRE(room.target() == "chair");
	ENGINE_REQUIRE(room.marked() == "sit" && room.offer().lines.size() > 1);
	room.finger = TouchedLine{chair, "pull"};
	room.play();
	ENGINE_CHECK_EQ(room.who().body.action, std::string("pull"));
	ENGINE_CHECK(room.until_idle() >= 0);
	for (int n = 0; n < 20; ++n) room.play();
	// Two fingers in a hurry begin one thing, and nothing is said about the second.
	room.finger = TouchedLine{chair, "sit"};
	room.play();
	const auto request = room.who().body.object;
	room.finger = TouchedLine{chair, "push"};
	room.play();
	ENGINE_CHECK_EQ(room.who().body.object, request);
	ENGINE_CHECK_EQ(room.who().body.action, std::string("sit"));
	const std::string said = room.game->hud().last_event;
	ENGINE_CHECK_EQ(said, std::string());
	// The way out has its own button, so it works at once, on the way there and seated.
	room.finger = TouchedLine{};
	room.play();
	ENGINE_CHECK(room.until_idle(120) >= 0);
	ENGINE_CHECK_EQ(room.state("chair", "spot"), std::string("out"));
	for (int n = 0; n < 20; ++n) room.play();
	room.finger = TouchedLine{chair, "sit"};
	room.play();
	room.until_seated();
	room.finger = TouchedLine{};
	room.play();
	ENGINE_CHECK(room.step() == Step::Leave);
	ENGINE_CHECK(room.until_idle() >= 0);
	// With nothing to leave it does nothing.
	room.finger = TouchedLine{};
	room.play();
	ENGINE_CHECK(room.idle());
}

ENGINE_TEST(a_tap_on_a_thing_with_one_line_does_it_from_across_the_room)
{
	Chosen room;
	room.drawer("drawer", placed(1.5, 0, -4));
	room.start(0, 2);
	ENGINE_CHECK_EQ(room.target(), std::string()); // Too far for a key.
	room.tap_on({1.5, 0.75, -4});
	ENGINE_CHECK_EQ(room.who().body.key, std::string("drawer"));
	ENGINE_CHECK_EQ(room.who().body.action, std::string("open"));
	ENGINE_CHECK(room.until_idle(1500) >= 0);
	ENGINE_CHECK_EQ(room.state("drawer", "drawer"), std::string("open"));
	// A tap in the middle of something does nothing: the way out has its button.
	for (std::uint64_t n = 0; n <= choice_haste; ++n) room.play(); // The chooser has not ticked meanwhile.
	room.tap_on({1.5, 0.75, -4});
	ENGINE_REQUIRE(room.who().body.action == "close");
	room.tap_on({1.5, 0.75, -4});
	ENGINE_CHECK(room.who().body.action == "close" && !room.who().body.leaving);
}

ENGINE_TEST(a_tap_on_a_thing_with_several_lines_shows_their_buttons)
{
	Chosen room;
	const EntityId chair = room.chair("chair", placed(0, 0, -3));
	room.plaque("plaque", placed(0.5, 0.2, 1.2));
	room.start(0, 2);
	ENGINE_REQUIRE(room.target() == "plaque");
	room.tap_on({0, 0.7, -3.2});
	ENGINE_CHECK(room.idle());
	ENGINE_CHECK_EQ(room.target(), std::string("chair")); // Though the plaque is nearer.
	ENGINE_CHECK_EQ(room.offer().lines.size(), std::size_t{2});
	for (int n = 0; n < 300; ++n) room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("chair"));
	room.finger = TouchedLine{chair, "pull"};
	room.play();
	ENGINE_CHECK_EQ(room.who().body.action, std::string("pull"));
	ENGINE_CHECK(room.until_idle(1500) >= 0);

	// It is let go of by walking away from it, by a tap on nothing, by turning away and in the end by itself.
	for (int how = 0; how < 4; ++how) {
		Chosen again;
		again.chair("chair", placed(0, 0, -3));
		again.plaque("plaque", placed(0.5, 0.2, 1.2));
		again.start(0, 2);
		again.tap_on({0, 0.7, -3.2});
		ENGINE_REQUIRE(again.target() == "chair");
		if (how == 0) {
			for (std::uint64_t n = 0; n <= tap_settles; ++n) again.play();
			ENGINE_REQUIRE(again.target() == "chair");
			again.push = -1;
			for (int n = 0; n < 20; ++n) again.play();
			again.push = 0;
			again.play();
		} else if (how == 1) {
			again.tap = ScreenPoint{-1.5, 0.95};
			again.play();
		} else if (how == 2) {
			again.look_to(180);
		} else {
			for (std::uint64_t n = 0; n <= tap_keeps + 1; ++n) again.play();
		}
		const std::string target = again.target();
		if (target == "chair") std::fprintf(stderr, "still the chair, way %d\n", how);
		ENGINE_CHECK(target != "chair" && again.idle());
	}
}

// A thumb walks while another finger taps, as one plays on a phone: the buttons stay long enough to be pressed.
ENGINE_TEST(what_was_tapped_while_walking_keeps_its_buttons)
{
	for (const double side : {-1.2, 1.2}) {
		Chosen room;
		const EntityId chair = room.chair("chair", placed(side, 0, -2));
		room.plaque("plaque", placed(-side * 0.4, 0.2, -1.5));
		room.start(0, 2);
		room.push = 0.6;
		for (int n = 0; n < 10; ++n) room.play();
		ENGINE_REQUIRE(room.target() != "chair");
		room.tap_on({side, 0.7, -2.2});
		for (int n = 0; n < 60; ++n) {
			ENGINE_REQUIRE(room.target() == "chair" && room.idle());
			ENGINE_REQUIRE(room.offer().lines.size() == 2);
			room.play();
		}
		room.finger = TouchedLine{chair, "pull"};
		room.play();
		ENGINE_CHECK_EQ(room.who().body.action, std::string("pull"));
	}
}

// The second tap of a hasty hand was for the button that has gone, whatever is behind it.
ENGINE_TEST(a_tap_right_after_the_way_out_begins_nothing)
{
	Chosen room;
	room.light_switch("switch", placed(1, 0, -4));
	room.drawer("drawer", placed(-1.5, 0, -4));
	room.start(0, 2);
	for (const bool hasty : {true, false}) {
		room.tap_on({1, 1.0, -3.98});
		ENGINE_REQUIRE(room.who().body.key == "switch");
		for (int n = 0; n < 5; ++n) room.play();
		room.finger = TouchedLine{};
		room.play();
		ENGINE_REQUIRE(room.idle());
		for (std::uint64_t n = 1; n < (hasty ? choice_haste : choice_haste + 1); ++n) room.play();
		room.tap_on({-1.5, 0.75, -4});
		ENGINE_CHECK_EQ(room.idle(), hasty);
		for (std::uint64_t n = 0; n <= choice_haste; ++n) room.play();
	}
}

// A finger takes a moment to lift, and the picture it was put on has moved by then.
ENGINE_TEST(a_tap_goes_out_from_the_camera_the_finger_came_down_to)
{
	for (const bool told : {true, false}) {
		Chosen room;
		room.light_switch("switch", placed(0.6, 0, -2));
		room.start(0, 1);
		auto aimed = room.seen_at({0.6, 1.0, -1.98});
		for (int n = 0; n < 9; ++n) room.look(20); // A finger that turns the view.
		const auto now = room.seen_at({0.6, 1.0, -1.98});
		ENGINE_REQUIRE(std::abs(now.right - aimed.right) > 2 * tap_width);
		if (told) aimed.ago = 9.0 / 60;
		room.tap = aimed;
		room.play();
		ENGINE_CHECK_EQ(room.idle(), !told);
	}
	// However long ago it says, there is a camera.
	Chosen room;
	room.light_switch("switch", placed(0.6, 0, -2));
	room.start(0, 1);
	auto aimed = room.seen_at({0.6, 1.0, -1.98});
	aimed.ago = 1e9;
	room.tap = aimed;
	room.play();
	ENGINE_CHECK_EQ(room.who().body.key, std::string("switch"));
}

ENGINE_TEST(a_tap_goes_to_what_is_seen_there_and_says_why_not)
{
	// Beside the thing by a finger's width still means it; further off is nothing.
	Chosen room;
	room.light_switch("switch", placed(1, 0, -2));
	room.start(0, 1);
	const auto at = room.seen_at({1, 1.0, -1.98});
	for (const auto& [off, hit] : {std::pair{tap_width * 0.9, true}, {tap_width * 1.3, false}}) {
		room.tap = ScreenPoint{at.right + off, at.up};
		room.play();
		ENGINE_CHECK_EQ(room.idle(), !hit);
		(void)room.acts->cancel(room.hero);
		ENGINE_REQUIRE(room.until_idle() >= 0);
	}

	// Behind a wall there is nothing to tap on.
	Chosen walled;
	walled.light_switch("switch", placed(0.6, 0, -3));
	walled.box("Wall", placed(0.6, 1.5, -2), {1, 1.5, 0.05});
	walled.start(0, 1);
	walled.tap_on({0.6, 1.0, -2.98});
	ENGINE_CHECK(walled.idle() && walled.offer().target == 0);

	// What is in the way is said, once, and stays to be read on its button.
	Chosen laid;
	laid.table("table", placed(0, 0, -2));
	laid.box("Vase", placed(0.4, 0.9, -1.8), {0.1, 0.14, 0.1});
	laid.start(0, 2);
	laid.tap_on({0.4, 0.7, -1.62});
	ENGINE_CHECK(laid.idle());
	const std::string said = laid.game->hud().last_event;
	ENGINE_CHECK_EQ(said, std::string("Something is in the way"));
	ENGINE_CHECK_EQ(laid.target(), std::string("table"));

	// Too far to walk.
	Chosen away;
	away.light_switch("switch", placed(0.6, 0, -9));
	away.start(0, 2.5);
	away.tap_on({0.6, 1.0, -8.98});
	const std::string far_said = away.game->hud().last_event;
	ENGINE_CHECK_EQ(far_said, std::string("It is too far away"));
	ENGINE_CHECK(away.idle());

	// While somebody else has the word a tap is nobody's.
	Chosen talked;
	talked.light_switch("switch", placed(0.6, 0, -1));
	talked.start(0, 1);
	talked.chooser->suspend("talk");
	talked.tap_on({0.6, 1.0, -0.98});
	ENGINE_CHECK(talked.idle());
}

ENGINE_TEST(in_first_person_a_tap_goes_where_the_person_looks_now)
{
	Chosen room;
	room.first_person = true;
	room.plaque("read", placed(-0.6, 0.6, -1.5));
	room.light_switch("switch", placed(0.6, 0.5, -1.5));
	room.start(0, 0, 0);
	room.game->update_view();
	const Transform back = room.scene.inspect(room.game->camera())->transform;
	// The person has turned, and no frame has drawn it: the tap is where the thing is after the turn.
	room.game->look(150, -40);
	const auto view = room.game->player_view();
	ENGINE_REQUIRE(view.has_value());
	const auto before = room.scene.world_transform(room.game->camera())->matrix;
	room.game->update_view();
	const auto turned = room.seen_at({0.6, 1.5, -1.48});
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{room.game->camera(), back}))));
	const auto now = room.scene.world_transform(room.game->camera())->matrix;
	ENGINE_REQUIRE(std::abs(now[8] - before[8]) < 1e-6); // As the last frame but one left it.
	room.tap = turned;
	room.play();
	ENGINE_CHECK_EQ(room.who().body.key, std::string("switch"));
}

// What the hands hold: its lines come after the target's, it is no target itself, and PutDown puts it down whatever is marked.
ENGINE_TEST(what_is_in_the_hand_has_its_lines_after_the_targets)
{
	Chosen room;
	room.a_stand(placed(0, 0, -1.0));
	const EntityId note = room.note("note", placed(3, 0.01, 3));
	const EntityId plaque = room.plaque("plaque", placed(1.2, 0.2, 0));
	const EntityId radio = room.radio("radio", placed(-1.2, 0, 0));
	room.start();
	room.play({"PutDown"}); // With empty hands it is nobody's.
	ENGINE_CHECK(!room.taken.put_down && room.idle());
	ENGINE_REQUIRE(room.acts->hold(room.hero, note, 1)); // The plaque and the radio are for the left.
	room.play();
	// Nothing before them but where to put it: the lines are the note's.
	ENGINE_CHECK_EQ(room.offer().target, EntityId{0});
	ENGINE_REQUIRE(room.offer().lines.size() == 2);
	ENGINE_CHECK(room.offer().lines[0].object == note && room.offer().lines[0].action == "put" && room.offer().lines[0].puts_down);
	ENGINE_CHECK(room.offer().lines[1].object == note && !room.offer().lines[1].puts_down);
	ENGINE_CHECK_EQ(room.marked(), std::string("put"));
	ENGINE_CHECK_EQ(room.marks(), 1);
	// A thing before them comes first, and is what the press is for.
	room.look_to(-90);
	room.tick(20);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("plaque"));
	ENGINE_REQUIRE(room.offer().lines.size() >= 2);
	ENGINE_CHECK_EQ(room.offer().lines[0].object, plaque);
	ENGINE_CHECK_EQ(room.offer().lines.back().object, note);
	ENGINE_CHECK_EQ(room.marks(), 1);
	ENGINE_CHECK(room.offer().lines[0].marked);
	// The next line may be the note's, and stays marked.
	const auto of_note = [&](const InteractionLine& line) { return line.marked && line.object == note; };
	for (int n = 0; n < 4 && std::ranges::none_of(room.offer().lines, of_note); ++n) {
		room.play({"InteractNext"});
		ENGINE_CHECK(room.taken.next);
		room.play();
	}
	room.tick(20);
	room.play();
	ENGINE_CHECK_EQ(room.target(), std::string("plaque"));
	ENGINE_CHECK(std::ranges::any_of(room.offer().lines, of_note));
	// Never more than four; what has no line is still put down by its key.
	room.look_to(90);
	room.tick(20);
	room.play();
	ENGINE_CHECK_EQ(room.offer().target, radio);
	ENGINE_CHECK_EQ(room.offer().lines.size(), choice_lines);
	room.play({"PutDown"});
	ENGINE_CHECK(room.taken.put_down);
	ENGINE_CHECK_EQ(room.who().body.action, std::string("put"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK(!room.acts->held(note).has_value());
	const auto in = room.acts->lies_in(note);
	ENGINE_REQUIRE(in.has_value());
	ENGINE_CHECK_EQ(in->place, std::string("top"));
}

// On a chair with something in the hand the press is for standing up, not for dropping it.
ENGINE_TEST(seated_with_something_in_the_hand_the_press_stands_up)
{
	Chosen room;
	room.a_stand(placed(0, 0, -1.0));
	const EntityId note = room.note("note", placed(3, 0.01, 3));
	room.chair("chair", placed(0, 0, -0.2, 180));
	room.start(0, 0.9);
	ENGINE_REQUIRE(static_cast<bool>(room.acts->use(room.hero, room.acts->find("chair"), "sit")));
	room.until_seated();
	ENGINE_REQUIRE(room.acts->hold(room.hero, note, 0));
	room.play();
	ENGINE_CHECK_EQ(room.marks(), 1);
	ENGINE_CHECK(std::ranges::any_of(room.offer().lines, [&](const auto& line) { return line.object == note; }));
	ENGINE_CHECK(std::ranges::none_of(room.offer().lines, [&](const auto& line) { return line.object == note && line.marked; }));
	room.finger = TouchedLine{}; // The way out's button.
	room.play();
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK_EQ(room.who().posture, std::string("standing"));
	ENGINE_CHECK(room.acts->held(note).has_value());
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
	room.a_stand(placed(0, 0, -1.3));
	const EntityId note = room.note("note", placed(0, 0.76, -1.3));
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
	// A tap beside everything looks at each of them once: one tick of it.
	double tapped = 0;
	for (int n = 0; n < 100; ++n) {
		room.look(4);
		input.tap = ScreenPoint{0.01 * n, 0.9};
		const auto before = Clock::now();
		(void)room.chooser->tick(input);
		tapped += std::chrono::duration<double, std::milli>(Clock::now() - before).count();
		(void)room.acts->cancel(room.hero);
		for (int k = 0; k < 200 && !room.idle(); ++k) room.play();
	}
	std::printf("a tick with a tap that hits nothing among 300 things: %.4f ms\n", tapped / 100);
	ENGINE_CHECK(tapped / 100 < 0.4);
	// Taps on things across the room: one that begins a way there, one that only shows its buttons, and the ticks with these shown.
	double began = 0, showed = 0, kept = 0, slowest = 0, slowest_kept = 0;
	int begins = 0, shows = 0;
	for (int i = 20; i < 300; ++i) {
		const Vec3 at{-13.5 + 1.8 * (i % 16), 0.7, -13.5 + 1.4 * (i / 16)};
		if (std::hypot(at.x, at.z) < 3 || std::hypot(at.x, at.z) > 9) continue;
		for (std::uint64_t n = 0; n <= choice_haste; ++n) room.play();
		room.look_to(std::atan2(-at.x, -at.z) * 180 / std::numbers::pi);
		input.tap = room.seen_at(at);
		auto before = Clock::now();
		(void)room.chooser->tick(input);
		const double took = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
		input.tap.reset();
		slowest = std::max(slowest, took);
		if (!room.idle()) {
			began += took;
			++begins;
			(void)room.acts->cancel(room.hero);
			for (int k = 0; k < 200 && !room.idle(); ++k) room.play();
		} else if (room.offer().lines.size() > 1) {
			showed += took;
			++shows;
			for (int n = 0; n < 60; ++n) {
				before = Clock::now();
				(void)room.chooser->tick(input);
				const double one = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
				kept += one;
				slowest_kept = std::max(slowest_kept, one);
			}
		}
	}
	ENGINE_REQUIRE(begins >= 5 && shows >= 10);
	std::printf("a tick with a tap on a thing 3 to 9 m off: %.4f ms that begins the way there (%d), %.4f that shows its buttons (%d), %.4f at most\n", began / begins, begins, showed / shows, shows, slowest);
	std::printf("a tick with a tapped thing's buttons kept: %.4f ms, %.4f at most\n", kept / (60 * shows), slowest_kept);
	ENGINE_CHECK(began / begins < 1 && showed / shows < 1);
	ENGINE_CHECK(kept / (60 * shows) < 0.2);
	// And with something in the hand that could be put on what stands there.
	ENGINE_REQUIRE(room.acts->hold(room.hero, note, 0));
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{room.hero, placed(0, 0, 0, 180)}))));
	for (std::uint64_t n = 0; n <= 60; ++n) room.play();
	all = most = 0;
	bool could = false;
	for (int n = 0; n < ticks; ++n) {
		room.look(4);
		const auto before = Clock::now();
		(void)room.chooser->tick(input);
		const double took = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
		all += took;
		most = std::max(most, took);
		could = could || std::ranges::any_of(room.offer().lines, &InteractionLine::puts_down);
	}
	std::printf("the same with something in the hand: %.4f ms a tick, %.4f at most\n", all / ticks, most);
	ENGINE_CHECK(could);
	ENGINE_CHECK(all / ticks < 0.2);
}

// "There is no room for it" is not asked anew every tick: room that comes is offered soon after, and to a press at once.
ENGINE_TEST(room_that_comes_for_what_is_held_is_offered_within_a_moment)
{
	for (const bool press : {false, true}) {
		Chosen room;
		const EntityId stand = room.a_stand(placed(0, 0, -1.0));
		const EntityId note = room.note("note", placed(3, 0.01, 3));
		Components full;
		full.colliders = {room.solid({0.5, 0.1, 0.3})};
		const EntityId pile = room.add("Pile", placed(0, 0.85, 0), full, stand); // A part of it: that counts too.
		room.start();
		ENGINE_REQUIRE(room.acts->hold(room.hero, note, 1));
		const auto why = [&] {
			const auto line = std::ranges::find_if(room.offer().lines, [&](const auto& l) { return l.object == note && l.action == "put"; });
			return line == room.offer().lines.end() ? std::string("no line") : line->why;
		};
		room.play();
		ENGINE_CHECK_EQ(why(), std::string("There is no room for it"));
		for (std::uint64_t n = 0; n < 3 * room_asks; ++n) {
			room.play();
			ENGINE_CHECK_EQ(why(), std::string("There is no room for it"));
		}
		ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::DeleteEntity{pile}))));
		room.tick();
		if (press) {
			room.play({"PutDown"});
			ENGINE_CHECK_EQ(room.who().body.action, std::string("put"));
			continue;
		}
		std::uint64_t waited = 0;
		for (room.play(); !why().empty() && waited < 60; ++waited) room.play();
		ENGINE_CHECK_EQ(why(), std::string());
		ENGINE_CHECK(waited <= room_asks);
	}
}

// The other way round (slice 8a): that there is room is not asked anew every tick either. What takes it is seen soon after, and a press
// in between puts nothing down where there is no room, and the line then says so.
ENGINE_TEST(room_that_goes_for_what_is_held_is_noticed_within_a_moment)
{
	for (const bool press : {false, true}) {
		Chosen room;
		const EntityId stand = room.a_stand(placed(0, 0, -1.0));
		const EntityId note = room.note("note", placed(3, 0.01, 3));
		room.start();
		ENGINE_REQUIRE(room.acts->hold(room.hero, note, 1));
		const auto why = [&] {
			const auto line = std::ranges::find_if(room.offer().lines, [&](const auto& l) { return l.object == note && l.action == "put"; });
			return line == room.offer().lines.end() ? std::string("no line") : line->why;
		};
		for (std::uint64_t n = 0; n < 3 * room_asks; ++n) {
			room.play();
			ENGINE_CHECK_EQ(why(), std::string());
		}
		room.play(); // It was asked in the first of these ticks and every room_asks after it: in this one too.
		ENGINE_CHECK_EQ(why(), std::string());
		Components full;
		full.colliders = {room.solid({0.5, 0.1, 0.3})};
		(void)room.add("Pile", placed(0, 0.85, 0), full, stand);
		room.tick();
		for (std::uint64_t n = 0; n < room_asks - 2; ++n) {
			room.play();
			ENGINE_CHECK_EQ(why(), std::string()); // Still the old answer.
		}
		if (press) { // On the oldest answer there can be.
			room.play({"PutDown"});
			ENGINE_CHECK(room.taken.put_down);
			ENGINE_CHECK_EQ(room.who().body.action, std::string());
			ENGINE_CHECK(room.acts->held(note).has_value());
		} else {
			room.play();
			ENGINE_CHECK_EQ(why(), std::string());
			room.play();
		}
		ENGINE_CHECK_EQ(why(), std::string("There is no room for it"));
	}
}

// Something in the hand before a table that has no room for it, or none to stand at: asked every tick for as long as one stays there.
ENGINE_TEST(no_room_for_what_is_held_costs_less_than_a_fifth_of_a_millisecond_a_tick)
{
	struct Case {
		const char* name;
		double size;      // Of the thing, across.
		double apart;     // Between the cups on the table; 0: none.
		bool fenced;
		const char* why;
	};
	for (const Case& c : {Case{"a full table", 0.3, 0.2, false, "There is no room for it"}, Case{"a full table and a small thing", 0.06, 0.1, false, "There is no room for it"},
			 Case{"a free table nobody gets to", 0.3, 0, true, "There is no room to stand there"}}) {
		Chosen room;
		char text[600];
		std::snprintf(text, sizeof text, "ENGINE_OBJECT 1\nname \"Tray\"\nsize %g 0.02 %g\ncarry hand at 0 0 %g\naction put \"Put it down\"\n  kind put\n  when self held\n  uses hands\n  enter reach\n  put at touch\n", c.size, c.size * 0.8, -0.3 * c.size);
		room.files["tray.object"] = text;
		room.files["wide.object"] = "ENGINE_OBJECT 1\nname \"Table\"\nplace top at 0 0.75 0 size 1.4 0.4 0.8\n";
		for (int i = 0; i < 300; ++i) {
			const double x = -13.5 + 1.8 * (i % 16), z = -13.5 + 1.4 * (i / 16);
			if (std::hypot(x, z) < 4) continue;
			if (i % 2) room.note("thing_" + std::to_string(i), placed(x, 0.01, z));
			else room.chair("thing_" + std::to_string(i), placed(x, 0, z));
		}
		Components table;
		table.interact = room.uses("wide.object", "table");
		table.colliders = {room.solid({0.7, 0.375, 0.4}, {0, 0.375, 0})};
		room.add("Table", placed(0, 0, -1.2), table);
		for (double x = -0.65; c.apart > 0 && x < 0.7; x += c.apart) {
			for (double z = -0.35; z < 0.4; z += c.apart) room.box("Cup", placed(x, 0.8, -1.2 + z), {0.03, 0.05, 0.03});
		}
		if (c.fenced) {
			for (const double side : {-1.0, 1.0}) {
				room.box("Fence", placed(0, 0.3, -1.2 + side * 0.65), {1.2, 0.3, 0.2});
				room.box("Fence", placed(side * 0.95, 0.3, -1.2), {0.2, 0.3, 0.8});
			}
		}
		Components tray;
		tray.interact = room.uses("tray.object", "tray");
		tray.body = room.kinematic();
		tray.colliders = {room.solid({c.size / 2, 0.01, c.size * 0.4})};
		const EntityId held = room.add("Tray", placed(3, 0.01, 3), tray);
		room.start(0, c.fenced ? 0.05 : -0.35);
		for (const auto& problem : room.acts->take_problems()) std::fprintf(stderr, "%s\n", problem.c_str());
		ENGINE_REQUIRE(room.acts->hold(room.hero, held, 0));
		room.play();
		using Clock = std::chrono::steady_clock;
		double all = 0, most = 0;
		int told = 0;
		constexpr int ticks = 600;
		InputFrame input;
		for (int n = 0; n < ticks; ++n) {
			const auto before = Clock::now();
			(void)room.chooser->tick(input);
			const double took = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
			all += took;
			most = std::max(most, took);
			told += int(std::ranges::count_if(room.offer().lines, [&](const auto& line) { return line.object == held && line.why == c.why; }));
		}
		std::printf("something in the hand before %s: %.4f ms a tick, %.4f at most\n", c.name, all / ticks, most);
		ENGINE_CHECK_EQ(told, ticks);
		ENGINE_CHECK(all / ticks < 0.2);
	}
}
