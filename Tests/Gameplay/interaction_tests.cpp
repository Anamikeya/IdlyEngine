// The flow of an interaction (Milestone 14, slice 2b, plan 2.2) on the real scene, game and physics: every cell of the plan's table
// of interruptions, for the body and the hands; what is refused and why; who gets the one chair; and runs of random input.
#include "interaction_room.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>

using namespace engine;
using namespace engine::gameplay;
using test::placed;
using test::Room;
using Step = InteractionStep;
using Refusal = InteractionRefusal;

namespace {

// A hero two metres in front of a chair or a chest, whose front is towards them.
void with_chair(Room& room)
{
	room.chair("chair", placed(0, 0, 0));
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	room.begin();
}
void with_drawer(Room& room, bool locked = false)
{
	room.drawer("drawer", placed(0, 0, 0), locked);
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	room.begin();
}
InteractionAnswer use(Room& room, const std::string& key, const std::string& action, EntityId actor = 0)
{
	return room.acts->use(actor ? actor : room.hero, room.acts->find(key), action);
}
void begun(const InteractionAnswer& answer)
{
	if (!answer) {
		std::fprintf(stderr, "refused: %s, %s\n", to_string(answer.refusal), answer.text.c_str());
	}
	ENGINE_REQUIRE(static_cast<bool>(answer));
}
void sit(Room& room)
{
	begun(use(room, "chair", "sit"));
	while (!room.idle() && room.who().body.action != "sit") {
		room.tick();
	}
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
}
void all_is_well(const Room& room, EntityId id = 0)
{
	const std::string wrong = room.wrong(id);
	if (!wrong.empty()) {
		std::fprintf(stderr, "%s\n", wrong.c_str());
	}
	ENGINE_CHECK(wrong.empty());
}
double apart(const CharacterPlace& a, double x, double z) { return std::hypot(double(a.feet.x) - x, double(a.feet.z) - z); }
void destroy(Room& room, EntityId id)
{
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::DeleteEntity{id}))));
}

} // namespace

// ---- The six steps ----

ENGINE_TEST(a_drawer_is_opened_step_by_step)
{
	Room room;
	with_drawer(room);
	begun(use(room, "drawer", "open"));
	// Reserved at once, before anybody has moved: the state, the part and the point to stand on.
	ENGINE_CHECK_EQ(room.held_by(room.hero), std::size_t{3});
	std::vector<Step> steps;
	int changed_at = -1, entered_at = -1;
	for (int n = 0; n < 600 && !room.idle(); ++n) {
		const Step now = room.step();
		if (steps.empty() || steps.back() != now) steps.push_back(now);
		if (now == Step::Enter && entered_at < 0) entered_at = n;
		if (changed_at < 0 && room.state("drawer", "drawer") == "open") changed_at = n;
		room.tick();
	}
	ENGINE_CHECK((steps == std::vector<Step>{Step::Approach, Step::Align, Step::Enter, Step::Leave} || steps == std::vector<Step>{Step::Approach, Step::Align, Step::Enter}));
	ENGINE_CHECK_EQ(changed_at - entered_at, 18); // The clip touches at 0.28 s: the hand is on the grip after 17 ticks, and the next one opens it.
	ENGINE_CHECK_NEAR(apart(room.status().place, 0, 0.72 + 0.30), 0.0, 0.02); // Stepped back with the tray.
	ENGINE_CHECK_NEAR(std::abs(room.status().place.facing), 3.14159, 0.02);
	all_is_well(room);
	begun(use(room, "drawer", "close"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	const std::string state = room.state("drawer", "drawer");
	ENGINE_CHECK_EQ(state, std::string("closed"));
	all_is_well(room);
}

ENGINE_TEST(sitting_pulls_the_chair_out_first_and_getting_up_leaves_it_out)
{
	Room room;
	with_chair(room);
	begun(use(room, "chair", "sit"));
	const auto first = room.who();
	ENGINE_CHECK_EQ(first.body.action, std::string("pull"));
	while (!room.idle() && room.who().body.action != "sit") {
		room.tick();
	}
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
	ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
	const std::string sat = room.state("chair", "spot");
	ENGINE_CHECK_EQ(sat, std::string("near"));
	ENGINE_CHECK_NEAR(apart(room.status().place, 0, 0.33 - 0.15), 0.0, 1e-3); // The chair took them along as it was drawn up.
	ENGINE_CHECK(room.status().control == CharacterControl::Held);
	// Nobody may push the chair in meanwhile: its place is the sitter's.
	room.tick(120);
	ENGINE_CHECK(room.step() == Step::Loop);
	room.nudge();
	ENGINE_CHECK(room.step() == Step::Leave);
	const std::string left = room.state("chair", "spot");
	ENGINE_CHECK_EQ(left, std::string("out"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK_NEAR(apart(room.status().place, 0, 0.62 - 0.65), 0.0, 0.02); // In front of where it is now.
	all_is_well(room);
}

ENGINE_TEST(somebody_behind_the_chair_walks_round_it)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.person("Hero", placed(0.05, 0, -1.6));
	room.begin();
	ENGINE_REQUIRE(room.acts->set_state(room.acts->find("chair"), "spot", "out"));
	begun(use(room, "chair", "sit"));
	double nearest = 10;
	for (int n = 0; n < 900 && room.step() != Step::Align; ++n) {
		nearest = std::min(nearest, std::hypot(std::max(std::abs(double(room.status().place.feet.x)) - 0.22, 0.0), std::max(std::abs(double(room.status().place.feet.z)) - 0.22, 0.0)));
		room.tick();
	}
	ENGINE_CHECK(room.step() == Step::Align);
	ENGINE_CHECK(nearest > 0.29);
	ENGINE_CHECK(room.until(Step::Loop) >= 0);
}

ENGINE_TEST(points_reached_straight_come_first_and_then_the_shortest_way_round)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.box("Table", placed(0, 0.375, 0.75), {0.3, 0.375, 0.5}); // Before the chair's front.
	room.person("Hero", placed(-0.75, 0, -0.3, 0));
	room.begin();
	ENGINE_REQUIRE(room.acts->set_state(room.acts->find("chair"), "spot", "out"));
	begun(use(room, "chair", "sit")); // `left` is named before `right`, and on the other side.
	ENGINE_REQUIRE(room.until(Step::Align) >= 0);
	ENGINE_CHECK(double(room.status().place.feet.x) < -0.3);
}

ENGINE_TEST(a_held_body_steps_at_most_a_metre_a_second_and_turns_at_most_360_degrees)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.person("Hero", placed(0.62, 0, 0.6, 180));
	room.begin();
	(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
	room.tick(); // Its bodies are there from the next tick on.
	begun(use(room, "chair", "sit"));
	auto last = room.status().place;
	double fastest = 0, quickest = 0;
	for (int n = 0; n < 900 && room.step() != Step::Loop; ++n) {
		const bool held = room.status().control == CharacterControl::Held;
		room.tick();
		const auto now = room.status().place;
		if (held) {
			fastest = std::max(fastest, 60 * std::hypot(double(now.feet.x) - double(last.feet.x), double(now.feet.z) - double(last.feet.z)));
			quickest = std::max(quickest, 60 * std::abs(std::remainder(now.facing - last.facing, 2 * 3.14159265358979)) * 180 / 3.14159265358979);
		}
		last = now;
	}
	std::printf("held: %.2f m/s, %.0f degrees a second\n", fastest, quickest);
	ENGINE_CHECK(fastest > 0.1 && fastest <= 1.0);
	ENGINE_CHECK(quickest > 90 && quickest <= 360);
}

// Plan 2.6: the same flow for the first-person player, slower to turn, and nobody to draw.
ENGINE_TEST(the_first_person_player_sits_gets_up_and_opens_a_drawer)
{
	Room room;
	room.first_person = true;
	room.chair("chair", placed(0, 0, 0));
	room.drawer("drawer", placed(3, 0, 0));
	const EntityId hero = room.person("Hero", placed(0.62, 0, 1.2, 180));
	room.begin();
	ENGINE_CHECK_EQ(room.game->player(), hero);
	ENGINE_CHECK(room.acts->take_problems().empty());
	begun(use(room, "chair", "sit"));
	auto last = room.status().place;
	double quickest = 0;
	for (int n = 0; n < 1200 && room.step() != Step::Loop; ++n) {
		const bool held = room.status().control == CharacterControl::Held;
		room.tick();
		const auto now = room.status().place;
		if (held) quickest = std::max(quickest, 60 * std::abs(std::remainder(now.facing - last.facing, 2 * 3.14159265358979)) * 180 / 3.14159265358979);
		last = now;
	}
	std::printf("first person: %.0f degrees a second\n", quickest);
	ENGINE_CHECK(room.step() == Step::Loop);
	ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
	ENGINE_CHECK(quickest <= 180);
	const auto seat = room.acts->point(room.acts->find("chair"), "seat");
	ENGINE_REQUIRE(seat.has_value());
	ENGINE_CHECK(apart(room.status().place, double(seat->at.x), double(seat->at.z)) < 0.001);
	room.tick(60);
	room.nudge();
	ENGINE_CHECK(room.until_idle() >= 0);
	all_is_well(room);
	begun(use(room, "drawer", "open"));
	ENGINE_CHECK(room.until_idle() >= 0);
	ENGINE_CHECK_EQ(room.state("drawer", "drawer"), std::string("open"));
	all_is_well(room);
}

ENGINE_TEST(what_a_locked_drawer_says_is_on_the_screen)
{
	Room room;
	with_drawer(room, true);
	ENGINE_CHECK(use(room, "drawer", "open").refusal == Refusal::Unavailable);
	begun(use(room, "drawer", "try"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	const std::string said = room.game->hud().last_event;
	ENGINE_CHECK_EQ(said, std::string("It is locked."));
	const std::string state = room.state("drawer", "drawer");
	ENGINE_CHECK_EQ(state, std::string("closed"));
	all_is_well(room);
}

// ---- The table of interruptions: the body ----

// For a new push and for the way-out press alike.
ENGINE_TEST(a_push_in_approach_or_align_frees_at_once)
{
	for (const bool legs : {false, true}) {
		for (const bool stick : {true, false}) {
			for (const Step when : {Step::Approach, Step::Align}) {
				Room room(legs);
				with_drawer(room);
				begun(use(room, "drawer", "open"));
				ENGINE_REQUIRE(room.until(when) >= 0);
				room.tick(3);
				ENGINE_REQUIRE(room.step() == when);
				if (stick) room.nudge();
				else ENGINE_CHECK(room.acts->leave(room.hero));
				const int took = room.until_idle();
				ENGINE_CHECK(took >= 0 && took <= (legs ? 9 : 1)); // The knees straight again first: 2 cm at 2.5 mm a tick. // One tick for the knees.
				const std::string state = room.state("drawer", "drawer");
				ENGINE_CHECK_EQ(state, std::string("closed"));
				all_is_well(room);
			}
		}
	}
}

// Until the hand is there nothing has changed, so nobody has to wait for anything.
ENGINE_TEST(a_push_before_the_hand_is_there_frees_at_once_and_changes_nothing)
{
	for (const bool legs : {false, true}) {
		for (const bool stick : {true, false}) {
			for (const int at : {1, 4, 10, 15}) {
				Room room(legs);
				with_drawer(room);
				begun(use(room, "drawer", "open"));
				ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
				room.tick(at);
				if (stick) room.nudge();
				else ENGINE_CHECK(room.acts->leave(room.hero));
				const int took = room.until_idle();
				ENGINE_CHECK(took >= 0 && took <= 9);
				room.tick(60);
				const std::string after = room.state("drawer", "drawer");
				ENGINE_CHECK_EQ(after, std::string("closed"));
				ENGINE_CHECK_NEAR(room.scene.inspect(room.scene.children_of(room.acts->find("drawer"))->front())->transform.position.z, 0.0, 1e-9);
				all_is_well(room);
			}
		}
	}
}

ENGINE_TEST(a_push_in_the_enter_of_a_once_waits_for_the_parts_once_the_change_is_made)
{
	for (const bool legs : {false, true}) {
		for (const bool stick : {true, false}) {
			Room room(legs);
			with_drawer(room);
			begun(use(room, "drawer", "open"));
			ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
			room.tick(20);
			if (stick) room.nudge();
			else ENGINE_CHECK(room.acts->leave(room.hero));
			const std::string before = room.state("drawer", "drawer");
			ENGINE_CHECK_EQ(before, std::string("open")); // Made, and the tray is on its way.
			int took = 0;
			while (!room.idle() && took < 300) {
				room.tick();
				++took;
			}
			const std::string after = room.state("drawer", "drawer");
			ENGINE_CHECK_EQ(after, std::string("open"));
			// The touch at tick 17, 0.4 s for the tray: sooner than the whole clip and the standing still after it.
			ENGINE_CHECK(took >= 18 && took <= 29);
			all_is_well(room);
		}
	}
}

ENGINE_TEST(a_push_in_the_enter_of_a_stay_goes_up_again_from_there)
{
	for (const bool legs : {false, true}) {
		for (const bool stick : {true, false}) {
			Room room(legs);
			with_chair(room);
			(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
			room.tick(); // Its bodies are there from the next tick on.
			begun(use(room, "chair", "sit"));
			ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
			room.tick(10);
			if (stick) room.nudge();
			else ENGINE_CHECK(room.acts->leave(room.hero));
			ENGINE_CHECK(room.step() == Step::Leave);
			const int took = room.until_idle();
			ENGINE_CHECK(took >= 0 && took <= 90); // Not down first and then up: that was 78 ticks more.
			const std::string state = room.state("chair", "spot");
			ENGINE_CHECK_EQ(state, std::string("out"));
			all_is_well(room);
		}
	}
}

// Somebody passes the only exit just when the way out is asked for: the wish is kept until it sits, and done then.
ENGINE_TEST(a_push_while_sitting_down_is_kept_when_the_exit_is_blocked_for_a_moment)
{
	for (const bool stick : {true, false}) {
		for (const bool stays : {false, true}) {
			Room room;
			room.table("table", placed(0, 0, 0));
			const EntityId passer = room.box("Passer", placed(5, 0.9, 5), {0.25, 0.9, 0.25});
			room.person("Hero", placed(0.4, 0, 1.8, 180));
			room.begin();
			room.tick();
			const auto put = [&](double x, double z) {
				ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{passer, placed(x, 0.9, z)}))));
				room.tick();
			};
			begun(use(room, "table", "sit"));
			ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
			room.tick(30);
			put(0.4, 1.1);
			if (stick) room.nudge();
			else ENGINE_CHECK(room.acts->leave(room.hero));
			ENGINE_CHECK(room.step() == Step::Enter && room.who().body.leaving);
			if (!stays) put(5, 5);
			if (stays) { // Still there when it sits: it stays, and can ask again.
				ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
				room.tick(30);
				ENGINE_CHECK(room.step() == Step::Loop && !room.who().body.leaving);
				put(5, 5);
				ENGINE_CHECK(room.acts->leave(room.hero));
			}
			ENGINE_CHECK(room.until_idle() >= 0);
			all_is_well(room);
		}
	}
}

ENGINE_TEST(a_push_in_the_loop_leaves_and_one_in_leave_is_ignored)
{
	for (const bool legs : {false, true}) {
		for (const bool stick : {true, false}) {
			Room room(legs);
			with_chair(room);
			sit(room);
			if (stick) room.nudge();
			else ENGINE_CHECK(room.acts->leave(room.hero));
			ENGINE_CHECK(room.step() == Step::Leave);
			room.tick(10);
			if (stick) room.nudge();
			else ENGINE_CHECK(!room.acts->leave(room.hero));
			ENGINE_CHECK(room.step() == Step::Leave);
			const int took = room.until_idle();
			ENGINE_CHECK(took > 40); // The clip that gets up is not cut short.
			all_is_well(room);
		}
	}
}

ENGINE_TEST(only_a_new_push_counts)
{
	Room room;
	with_chair(room);
	(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
	room.push = 1; // E while running.
	room.tick(5);
	begun(use(room, "chair", "sit"));
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
	room.tick(60);
	ENGINE_CHECK(room.step() == Step::Loop); // The thumb rests on the stick, and nobody gets up.
	room.push = 0;
	room.tick();
	room.push = 1;
	room.tick();
	ENGINE_CHECK(room.step() == Step::Leave);
	ENGINE_REQUIRE(room.until_idle() >= 0);
}

ENGINE_TEST(a_script_that_cancels_in_each_step)
{
	for (const bool legs : {false, true}) {
		for (const Step when : {Step::Approach, Step::Align, Step::Enter, Step::Loop, Step::Leave}) {
			Room room(legs);
			with_chair(room);
			(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
			room.tick(); // Its bodies are there from the next tick on.
			begun(use(room, "chair", "sit"));
			if (when == Step::Leave) {
				ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
				ENGINE_REQUIRE(room.acts->leave(room.hero));
			}
			ENGINE_REQUIRE(room.until(when) >= 0);
			room.tick(3);
			ENGINE_REQUIRE(room.step() == when);
			ENGINE_CHECK(room.acts->cancel(room.hero));
			ENGINE_CHECK(room.who().last.refusal == (when == Step::Leave ? Refusal::None : Refusal::Cancelled)); // One that ends anyway was not broken off.
			if (when == Step::Enter) {
				ENGINE_CHECK(room.step() == Step::Leave); // Without its clip.
			}
			const int took = room.until_idle();
			ENGINE_REQUIRE(took >= 0);
			if (when == Step::Approach || when == Step::Align) ENGINE_CHECK(took <= (legs ? 9 : 1));
			if (when == Step::Enter) ENGINE_CHECK(took < 62);
			if (when == Step::Loop) ENGINE_CHECK(took >= 62); // With it.
			const std::string state = room.state("chair", "spot");
			ENGINE_CHECK_EQ(state, std::string("out"));
			all_is_well(room);
			ENGINE_CHECK(!room.acts->cancel(room.hero)); // There is nothing left to cancel.
		}
	}
}

ENGINE_TEST(a_change_made_before_a_script_cancels_stands_and_one_not_made_is_not_made)
{
	for (const bool legs : {false, true}) {
		for (const int later : {5, 25}) {
			Room room(legs);
			with_drawer(room);
			begun(use(room, "drawer", "open"));
			ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
			room.tick(later);
			(void)room.acts->cancel(room.hero);
			room.tick(60);
			const std::string state = room.state("drawer", "drawer");
			ENGINE_CHECK_EQ(state, std::string(later == 5 ? "closed" : "open"));
			all_is_well(room);
		}
	}
}

ENGINE_TEST(the_thing_is_destroyed_in_each_step)
{
	for (const bool legs : {false, true}) {
		for (const bool drawer : {false, true}) {
			for (const Step when : {Step::Approach, Step::Align, Step::Enter, Step::Loop, Step::Leave}) {
				if (drawer && (when == Step::Loop || when == Step::Leave)) continue;
				Room room(legs);
				if (drawer) with_drawer(room);
				else with_chair(room);
				const std::string key = drawer ? "drawer" : "chair";
				if (!drawer) (void)room.acts->set_state(room.acts->find(key), "spot", "out");
				begun(use(room, key, drawer ? "open" : "sit"));
				if (when == Step::Leave) {
					ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
					ENGINE_REQUIRE(room.acts->leave(room.hero));
				}
				ENGINE_REQUIRE(room.until(when) >= 0);
				room.tick(3);
				ENGINE_REQUIRE(room.step() == when);
				const auto before = room.status().place;
				destroy(room, room.acts->find(key));
				const int took = room.until_idle();
				ENGINE_REQUIRE(took >= 0);
				ENGINE_CHECK(took <= (legs ? 75 : 40)); // With legs also until both feet are down.
				// To the nearest place with room, which without the thing is close by.
				ENGINE_CHECK(apart(room.status().place, double(before.feet.x), double(before.feet.z)) < 0.5);
				all_is_well(room);
			}
		}
	}
}

ENGINE_TEST(where_the_thing_stood_there_is_no_room_and_the_body_goes_to_the_nearest_place_with_some)
{
	Room room;
	with_chair(room);
	(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
	room.tick(); // Its bodies are there from the next tick on.
	begun(use(room, "chair", "sit"));
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
	// Something else stands over the seat: the held body is in it.
	room.box("Crate", placed(0, 0.5, 0.33), {0.3, 0.5, 0.3});
	room.tick();
	destroy(room, room.acts->find("chair"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	const double away = apart(room.status().place, 0, 0.33);
	ENGINE_CHECK(away > 0.55 && away < 1.0);
	all_is_well(room);
}

ENGINE_TEST(a_part_is_destroyed_with_its_point)
{
	for (const bool legs : {false, true}) {
		Room room(legs);
		with_drawer(room);
		begun(use(room, "drawer", "open"));
		ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
		EntityId tray = 0;
		room.scene.for_each([&](const EntityView& e) {
			if (e.name() == "Tray") tray = e.id();
		});
		destroy(room, tray);
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
		ENGINE_CHECK(use(room, "drawer", "open").refusal == Refusal::NoRoom);
	}
}

ENGINE_TEST(the_character_falls_dies_or_goes_in_each_step)
{
	for (const bool legs : {false, true}) {
		enum class End { Ragdoll, Told, Destroyed };
		for (const End end : {End::Ragdoll, End::Told, End::Destroyed}) {
			for (const Step when : {Step::Approach, Step::Align, Step::Enter, Step::Loop, Step::Leave}) {
				Room room(legs);
				with_chair(room);
				(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
				room.tick(); // Its bodies are there from the next tick on.
				begun(use(room, "chair", "sit"));
				if (when == Step::Leave) {
					ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
					ENGINE_REQUIRE(room.acts->leave(room.hero));
				}
				ENGINE_REQUIRE(room.until(when) >= 0);
				room.tick(3);
				const auto before = room.status().place;
				const std::string spot = room.state("chair", "spot");
				if (end == End::Ragdoll) room.fallen.insert(room.hero);
				else if (end == End::Told) room.acts->lost(room.hero);
				else destroy(room, room.hero);
				if (end != End::Told) room.tick();
				ENGINE_CHECK(room.idle());
				ENGINE_CHECK(room.acts->reservations().empty());
				// Nothing is put anywhere, and what was changed stands. Whoever sat has left the chair all the same, so it is as `after` has it.
				const std::string after = room.state("chair", "spot");
				ENGINE_CHECK_EQ(after, when == Step::Loop ? std::string("out") : spot);
				if (end != End::Destroyed) {
					ENGINE_CHECK(room.status().control == CharacterControl::Free);
					// A tick later the mover has pushed it out of the seat, as it does with any body.
					ENGINE_CHECK(apart(room.status().place, double(before.feet.x), double(before.feet.z)) < (end == End::Told ? 0.001 : 0.5));
				}
				if (end == End::Ragdoll) ENGINE_CHECK(use(room, "chair", "sit").refusal == Refusal::Unavailable);
				room.tick(5);
			}
		}
	}
}

ENGINE_TEST(the_run_ends_in_each_step)
{
	for (const Step when : {Step::Approach, Step::Align, Step::Enter, Step::Loop, Step::Leave}) {
		Room room;
		with_chair(room);
		(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
		room.tick(); // Its bodies are there from the next tick on.
		begun(use(room, "chair", "sit"));
		if (when == Step::Leave) {
			ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
			ENGINE_REQUIRE(room.acts->leave(room.hero));
		}
		ENGINE_REQUIRE(room.until(when) >= 0);
		room.acts.reset(); // Everything goes with it; the next run makes its own.
		room.game.reset();
	}
}

// ---- first, and posture to posture ----

ENGINE_TEST(during_first_a_way_out_ends_both_and_what_it_changed_stands)
{
	for (const bool legs : {false, true}) {
		for (const bool script : {false, true}) {
			for (const Step when : {Step::Approach, Step::Align, Step::Enter}) {
				for (const int later : {3, 25}) {
					if (later == 25 && when != Step::Enter) continue;
					Room room(legs);
					with_chair(room);
					begun(use(room, "chair", "sit"));
					ENGINE_REQUIRE(room.until(when) >= 0);
					room.tick(later);
					const auto now = room.who();
					ENGINE_CHECK_EQ(now.body.action, std::string("pull"));
					if (script) (void)room.acts->cancel(room.hero);
					else (void)room.acts->leave(room.hero);
					ENGINE_REQUIRE(room.until_idle() >= 0);
					// Whoever ends it, no change is made that was not made.
					const bool out = when == Step::Enter && later == 25;
					const std::string state = room.state("chair", "spot");
					ENGINE_CHECK_EQ(state, std::string(out ? "out" : "tucked"));
					all_is_well(room);
					room.tick(30);
					ENGINE_CHECK(room.idle()); // And nobody sits down after all.
				}
			}
		}
	}
}

// The chair is out and its puller stands still for a moment: that is the Leave of `first`, and still not the time to sit down.
ENGINE_TEST(a_way_out_in_the_leave_of_first_ends_both)
{
	enum class How { Push, Held, Leave, Script };
	for (const How how : {How::Push, How::Held, How::Leave, How::Script}) {
		int tried = 0;
		for (int later = 0; later < 40; ++later) {
			Room room(true);
			with_chair(room);
			begun(use(room, "chair", "sit"));
			ENGINE_REQUIRE(room.until(Step::Leave) >= 0);
			ENGINE_REQUIRE(room.who().body.action == "pull");
			room.tick(later);
			if (room.step() != Step::Leave || room.who().body.action != "pull") break; // It sits down by now.
			++tried;
			if (how == How::Push) room.nudge();
			if (how == How::Held) {
				room.push = 1;
				room.tick();
			}
			if (how == How::Leave) {
				ENGINE_CHECK(room.acts->leave(room.hero));
				ENGINE_CHECK(room.who().body.leaving);
				ENGINE_CHECK(!room.acts->leave(room.hero)); // Once is enough.
			}
			if (how == How::Script) ENGINE_CHECK(room.acts->cancel(room.hero));
			for (int n = 0; n < 60 && !room.idle(); ++n) {
				ENGINE_CHECK_EQ(room.who().body.action, std::string("pull"));
				room.tick();
			}
			room.push = 0;
			all_is_well(room);
			ENGINE_CHECK(room.who().last.refusal == Refusal::Cancelled); // They never sat.
			ENGINE_CHECK_EQ(room.state("chair", "spot"), std::string("out"));
			room.tick(120);
			ENGINE_CHECK(room.idle());
		}
		ENGINE_CHECK(tried >= 3);
	}
	// A stick that was never let go says nothing: the feet come down as they would, and then the person sits.
	int stood[2]{};
	for (const bool resting : {false, true}) {
		Room room(true);
		with_chair(room);
		room.push = resting ? 1 : 0;
		room.tick();
		begun(use(room, "chair", "sit"));
		for (; room.who().body.action == "pull"; room.tick()) stood[resting] += room.step() == Step::Leave;
		ENGINE_CHECK_EQ(room.who().body.action, std::string("sit"));
		ENGINE_CHECK(room.until(Step::Loop) >= 0);
	}
	ENGINE_CHECK_EQ(stood[0], stood[1]);
}

// The seat is on a part, and only that goes: the bench is still there, with nobody on it.
ENGINE_TEST(what_comes_after_a_stay_is_made_when_its_place_is_gone)
{
	for (const Step when : {Step::Align, Step::Enter, Step::Loop, Step::Leave}) {
		Room room;
		room.files["bench.object"] = "ENGINE_OBJECT 1\nname \"Bench\"\nstate used no yes was\npart board \"Board\"\npoint front at 0 0 0.7 yaw 0\npoint seat on board at 0 0 0 yaw 0\n"
			"action sit \"Sit\"\n  kind stay\n  stand front\n  hold seat\n  posture sitting\n  enter \"Sitting_Enter\"\n  set used yes at 0\n  loop \"Sitting_Idle_Loop\"\n"
			"  after used was\n  leave \"Sitting_Exit\"\n  exit front\n";
		Components c;
		c.interact = Room::uses("bench.object", "bench");
		const EntityId bench = room.add("Bench", placed(0, 0, 0), c);
		const EntityId board = room.add("Board", placed(0, 0, 0.2), {}, bench);
		room.person("Hero", placed(0.3, 0, 2.4, 180));
		room.begin();
		begun(use(room, "bench", "sit"));
		if (when == Step::Leave) {
			ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
			ENGINE_REQUIRE(room.acts->leave(room.hero));
		}
		ENGINE_REQUIRE(room.until(when) >= 0);
		room.tick(2);
		ENGINE_REQUIRE(room.step() == when);
		destroy(room, board);
		room.tick(2);
		ENGINE_CHECK_EQ(room.state("bench", "used"), std::string(when == Step::Align ? "no" : "was"));
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
	}
}

// A walk takes as long as it takes: what was accepted is reached, at the proof's 1.5 m/s too.
ENGINE_TEST(a_long_walk_over_an_empty_floor_gets_there)
{
	for (const double speed : {0.6, 1.5, 4.5}) {
		for (const double away : {5.0, 6.0, 7.0, 8.0, 9.5}) {
			Room room;
			room.speed = speed;
			room.chair("chair", placed(0, 0, 0));
			room.person("Hero", placed(0.3, 0, away, 180));
			room.begin();
			(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
			room.tick(); // Its bodies are there from the next tick on.
			begun(use(room, "chair", "sit"));
			const int took = room.until(Step::Align, 1800);
			if (took < 0) std::fprintf(stderr, "%.1f m at %.1f m/s: %s\n", away, speed, room.who().last.text.c_str());
			ENGINE_REQUIRE(took >= 0);
			ENGINE_CHECK(took < 60 * (away / speed + 1));
			ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
		}
	}
	// Round a wall, each leg longer than four seconds.
	Room room;
	room.speed = 0.8;
	room.chair("chair", placed(0, 0, 0));
	room.box("Wall", placed(0, 1, 2.5), {3, 1, 0.1});
	room.person("Hero", placed(0, 0, 3.4, 180));
	room.begin();
	(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
	room.tick(); // Its bodies are there from the next tick on.
	begun(use(room, "chair", "sit"));
	ENGINE_REQUIRE(room.until(Step::Align, 1800) >= 0);
	// And a wall that comes later, on a long way, is still found out about in half a second.
	Room late;
	late.speed = 1.5;
	late.chair("chair", placed(0, 0, 0));
	late.person("Hero", placed(0, 0, 9, 180));
	late.begin();
	begun(use(late, "chair", "sit"));
	late.tick(280);
	ENGINE_REQUIRE(late.step() == Step::Approach);
	late.box("Wall", placed(0, 1, double(late.status().place.feet.z) - 0.6), {3, 1, 0.1});
	ENGINE_REQUIRE(late.until_idle(90) >= 0);
	ENGINE_CHECK(late.who().last.refusal == Refusal::Blocked);
	all_is_well(late);
}

ENGINE_TEST(from_sitting_to_lying_without_getting_up_between)
{
	for (const bool legs : {false, true}) {
		Room room(legs);
		room.sofa("sofa", placed(0, 0, 0));
		room.person("Hero", placed(0.45, 0, 2, 180));
		room.begin();
		begun(use(room, "sofa", "sit_left"));
		ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
		ENGINE_CHECK(use(room, "sofa", "sit_right").refusal == Refusal::Unavailable); // Only from standing.
		begun(use(room, "sofa", "lie"));
		// The new place is reserved before the old one is given back.
		const auto has = [&](const char* point) { return std::ranges::any_of(room.acts->reservations(), [&](const auto& r) { return r.name == point; }); };
		ENGINE_CHECK(has("left_seat") && has("pillow"));
		while (room.step() == Step::Align) {
			ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
			room.tick();
		}
		ENGINE_CHECK_EQ(room.who().posture, std::string("lying"));
		ENGINE_CHECK(!has("left_seat") && has("pillow"));
		ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
		ENGINE_CHECK_NEAR(apart(room.status().place, 0, 0.40), 0.0, 1e-3);
		room.tick(30);
		// And back again, still without a Leave.
		begun(use(room, "sofa", "sit_left"));
		ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
		ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
		room.nudge();
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
	}
}

ENGINE_TEST(a_way_out_on_the_way_to_the_next_posture_goes_back_to_the_last)
{
	for (const bool legs : {false, true}) {
		Room room(legs);
		room.sofa("sofa", placed(0, 0, 0));
		room.person("Hero", placed(0.45, 0, 2, 180));
		room.begin();
		begun(use(room, "sofa", "sit_left"));
		ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
		room.tick(5);
		begun(use(room, "sofa", "lie"));
		room.tick(10);
		ENGINE_REQUIRE(room.step() == Step::Align);
		ENGINE_CHECK(room.acts->leave(room.hero));
		ENGINE_CHECK(room.step() == Step::Loop);
		ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
		ENGINE_CHECK_EQ(room.held_by(room.hero), std::size_t{1});
		room.tick(60);
		ENGINE_CHECK_NEAR(apart(room.status().place, 0.45, 0.40), 0.0, 1e-3);
		room.nudge();
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
	}
}

ENGINE_TEST(something_done_while_sitting_ends_and_the_person_still_sits)
{
	for (const bool legs : {false, true}) {
		Room room(legs);
		with_chair(room);
		sit(room);
		begun(use(room, "chair", "rest"));
		ENGINE_CHECK_EQ(room.who().body.action, std::string("rest"));
		room.tick(120);
		ENGINE_CHECK_EQ(room.who().body.action, std::string("sit"));
		ENGINE_CHECK(room.step() == Step::Loop);
		// Interrupted by a person it ends and they sit on; by a script both end.
		begun(use(room, "chair", "rest"));
		room.tick(3);
		room.nudge();
		room.tick(2);
		ENGINE_CHECK_EQ(room.who().body.action, std::string("sit"));
		ENGINE_CHECK(room.step() == Step::Loop);
		begun(use(room, "chair", "rest"));
		room.tick(3);
		(void)room.acts->cancel(room.hero);
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
	}
}

// ---- The hands ----

ENGINE_TEST(the_hands_have_the_same_table)
{
	for (const bool legs : {false, true}) {
		enum class How { Push, Script, Gone, Lost };
		for (const std::string action : {"read", "light"}) {
			for (const How how : {How::Push, How::Script, How::Gone, How::Lost}) {
				for (const Step when : {Step::Enter, Step::Loop, Step::Leave}) {
					if (action == "light" && when != Step::Enter) continue;
					Room room(legs);
					room.plaque("plaque", placed(0, 0, 0));
					room.person("Hero", placed(0, 0, 0.7, 180));
					room.begin();
					begun(use(room, "plaque", action));
					ENGINE_CHECK(room.status().control == CharacterControl::Free); // The hands do not hold the body.
					const auto reach = [&](Step wanted) {
						for (int n = 0; n < 300 && room.who().hands.step != wanted; ++n) room.tick();
					};
					if (when != Step::Enter) reach(Step::Loop);
					if (when == Step::Leave) ENGINE_REQUIRE(room.acts->leave(room.hero));
					room.tick(2);
					ENGINE_REQUIRE(room.who().hands.step == when);
					if (how == How::Push) (void)room.acts->leave(room.hero);
					if (how == How::Script) (void)room.acts->cancel(room.hero);
					if (how == How::Gone) destroy(room, room.acts->find("plaque"));
					if (how == How::Lost) room.acts->lost(room.hero);
					const std::string shown = how == How::Gone ? "" : room.state("plaque", "shown");
					const int took = room.until_idle(300);
					ENGINE_REQUIRE(took >= 0);
					if (how == How::Lost) {
							ENGINE_CHECK_EQ(took, 0);
							ENGINE_CHECK_EQ(room.state("plaque", "shown"), std::string("no")); // Nobody reads it any more.
						}
					if (how == How::Gone) ENGINE_CHECK(took <= 1);
					if (when == Step::Loop && (how == How::Push || how == How::Script)) ENGINE_CHECK(took >= 24); // Its own clip.
					if (how == How::Push || how == How::Script) {
						const std::string after = room.state("plaque", "shown");
						ENGINE_CHECK_EQ(after, std::string("no"));
						const std::string lamp = room.state("plaque", "lamp");
						ENGINE_CHECK_EQ(lamp, std::string(action == "light" && how == How::Push ? "lit" : "dark"));
					}
					all_is_well(room);
				}
			}
		}
	}
}

ENGINE_TEST(who_reads_on_a_chair_first_stops_reading_and_then_gets_up)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.plaque("plaque", placed(0.5, 0, 0.8));
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	room.begin();
	sit(room);
	begun(use(room, "plaque", "read"));
	room.tick(90);
	ENGINE_CHECK(room.who().hands.step == Step::Loop && room.step() == Step::Loop);
	room.nudge();
	ENGINE_CHECK(room.who().hands.step == Step::Leave && room.step() == Step::Loop);
	room.nudge(); // Not let go of the stick between? It was: but the newest is already on its way out.
	ENGINE_CHECK(room.step() == Step::Loop);
	room.tick(40);
	ENGINE_CHECK(!room.who().hands.object);
	ENGINE_CHECK(room.step() == Step::Loop);
	room.nudge();
	ENGINE_CHECK(room.step() == Step::Leave);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	all_is_well(room);
}

ENGINE_TEST(who_reads_standing_stops_when_they_walk)
{
	Room room;
	room.plaque("plaque", placed(0, 0, 0));
	room.person("Hero", placed(0, 0, 0.7, 180));
	room.begin();
	begun(use(room, "plaque", "read"));
	room.tick(90);
	ENGINE_REQUIRE(room.who().hands.step == Step::Loop);
	room.push = 1;
	room.tick();
	ENGINE_CHECK(room.who().hands.step == Step::Leave);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	all_is_well(room);
}

ENGINE_TEST(a_hand_that_is_busy_is_not_used_twice)
{
	Room room;
	room.plaque("plaque", placed(0.2, 0, 0.6));
	room.drawer("drawer", placed(0, 0, 0));
	room.person("Hero", placed(0, 0, 1.2, 180));
	room.files["plaque.object"] = std::string(test::plaque_text) + "action hug \"Hug\"\n  kind stay\n  uses hands\n  reach 3\n  hand left knob\n  hand right knob\n";
	room.begin();
	begun(use(room, "plaque", "read")); // With the left hand.
	ENGINE_CHECK(use(room, "plaque", "light").refusal == Refusal::Busy);
	begun(use(room, "drawer", "open")); // `any` takes the other one, and the clip is mirrored.
	ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
	room.tick(16);
	const auto picture = room.acts->picture(room.hero);
	ENGINE_CHECK(picture.body.mirrored);
	ENGINE_CHECK(picture.hands[1].on && picture.hands[1].contact);
	(void)room.acts->cancel(room.hero);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	begun(use(room, "plaque", "hug"));
	const std::string state = room.state("drawer", "drawer");
	ENGINE_CHECK(use(room, "drawer", state == "open" ? "close" : "open").refusal == Refusal::HandsFull);
}

// ---- Who may, and who may not ----

ENGINE_TEST(two_characters_and_one_chair)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	const EntityId other = room.person("Other", placed(-1.5, 0, 2.0, 180));
	room.begin();
	begun(use(room, "chair", "sit"));
	const auto refused = use(room, "chair", "sit", other);
	ENGINE_CHECK(refused.refusal == Refusal::InUse);
	ENGINE_CHECK(use(room, "chair", "pull", other).refusal == Refusal::InUse);
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0 || room.who().body.action == "pull");
	while (room.who().body.action != "sit" || room.step() != Step::Loop) room.tick();
	ENGINE_CHECK(use(room, "chair", "sit", other).refusal == Refusal::InUse);
	ENGINE_CHECK(room.idle(other));
	ENGINE_CHECK_EQ(room.held_by(other), std::size_t{0});
	(void)room.acts->leave(room.hero);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	room.push = -1; // Out of the way.
	room.tick(30);
	room.push = 0;
	begun(use(room, "chair", "sit", other));
	ENGINE_REQUIRE(room.until(Step::Loop, 900, other) >= 0);
	(void)room.acts->leave(other);
	ENGINE_REQUIRE(room.until_idle(900, other) >= 0);
	all_is_well(room);
	all_is_well(room, other);
}

ENGINE_TEST(a_sofa_seats_two)
{
	Room room;
	room.sofa("sofa", placed(0, 0, 0));
	room.person("Hero", placed(0.6, 0, 2.4, 180));
	const EntityId other = room.person("Other", placed(-0.6, 0, 2.4, 180));
	room.begin();
	begun(use(room, "sofa", "sit_left"));
	begun(use(room, "sofa", "sit_right", other));
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
	ENGINE_REQUIRE(room.until(Step::Loop, 900, other) >= 0);
	ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
	ENGINE_CHECK_EQ(room.who(other).posture, std::string("sitting"));
	(void)room.acts->leave(room.hero);
	(void)room.acts->leave(other);
	ENGINE_REQUIRE(room.until_idle() >= 0 && room.until_idle(900, other) >= 0);
	all_is_well(room);
	all_is_well(room, other);
}

ENGINE_TEST(each_refusal_says_why_and_changes_nothing)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.drawer("drawer", placed(4, 0, 0));
	room.drawer("shut_in", placed(-4, 0, 0));
	room.box("Crate", placed(-4, 0.5, 0.9), {0.6, 0.5, 0.5});
	room.drawer("distant", placed(0, 0, -13));
	room.plaque("plaque", placed(4, 0, 4));
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	room.begin();
	const auto refused = [&](const std::string& key, const std::string& action, Refusal why) {
		const auto answer = use(room, key, action);
		if (answer.refusal != why) std::fprintf(stderr, "%s %s: %s, %s\n", key.c_str(), action.c_str(), to_string(answer.refusal), answer.text.c_str());
		ENGINE_CHECK(answer.refusal == why && !answer.text.empty());
		ENGINE_CHECK(room.idle() && room.acts->reservations().empty());
		ENGINE_CHECK(room.who().last.refusal == why);
	};
	refused("nothing", "open", Refusal::Unavailable);
	refused("drawer", "fly", Refusal::Unavailable);
	refused("drawer", "close", Refusal::Unavailable); // It is.
	refused("chair", "rest", Refusal::Unavailable);   // Only from sitting.
	refused("shut_in", "open", Refusal::NoRoom);
	refused("distant", "open", Refusal::TooFar);
	refused("plaque", "read", Refusal::TooFar);
	begun(use(room, "drawer", "open"));
	const auto busy = use(room, "chair", "sit");
	ENGINE_CHECK(busy.refusal == Refusal::Busy);
	ENGINE_REQUIRE(room.until_idle() >= 0);
	all_is_well(room);
	room.game->pause();
	refused("drawer", "close", Refusal::Unavailable);
}

ENGINE_TEST(a_condition_on_the_one_who_acts_and_a_change_of_them)
{
	Room room;
	room.files["basin.object"] = "ENGINE_OBJECT 1\nname \"Basin\"\npoint front at 0 0 0.6 yaw 180\naction wash \"Wash\"\n  when actor hands dirty\n  stand front\n  enter \"Wash\"\n  set actor hands clean at 0.3\n";
	Components c;
	c.interact = Room::uses("basin.object", "basin");
	room.add("Basin", placed(0, 0, 0), c);
	room.person("Hero", placed(0, 0, 1.5, 180));
	room.begin();
	ENGINE_CHECK(use(room, "basin", "wash").refusal == Refusal::Unavailable);
	ENGINE_REQUIRE(room.acts->set_state(room.hero, "hands", "dirty"));
	ENGINE_CHECK(!room.acts->set_state(room.hero, "hands", "wet"));
	begun(use(room, "basin", "wash"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	const std::string hands = room.acts->state(room.hero, "hands").value_or("");
	ENGINE_CHECK_EQ(hands, std::string("clean"));
	// Its clip is on nobody: half a second, and it was said.
	const auto problems = room.acts->take_problems();
	ENGINE_CHECK_EQ(std::ranges::count_if(problems, [](const std::string& p) { return p.find("no clip \"Wash\"") != std::string::npos; }), 1);
}

// ---- Awkward rooms ----

ENGINE_TEST(with_every_exit_blocked_the_person_stays_seated_and_can_try_again)
{
	Room room;
	with_chair(room);
	sit(room);
	std::vector<EntityId> crates;
	// Where the exits are once the chair is back out, which it is before they get up.
	for (const auto& [x, z] : {std::pair{0.0, 0.95 - 0.65}, {0.62, 0.05 - 0.65}, {-0.62, 0.05 - 0.65}}) {
		crates.push_back(room.box("Crate", placed(x, 0.5, z), {0.25, 0.5, 0.25}));
	}
	room.tick();
	room.nudge();
	ENGINE_CHECK(room.step() == Step::Loop);
	ENGINE_CHECK_EQ(room.who().posture, std::string("sitting"));
	const std::string said = room.game->hud().last_event;
	ENGINE_CHECK_EQ(said, std::string("No room to get up"));
	const std::string spot = room.state("chair", "spot");
	ENGINE_CHECK_EQ(spot, std::string("near")); // Not left, so nothing that comes with leaving.
	ENGINE_CHECK(room.who().last.refusal == Refusal::NoRoom);
	room.tick(200);
	(void)room.acts->cancel(room.hero); // A script does not get them out either.
	ENGINE_CHECK(room.step() == Step::Loop);
	destroy(room, crates[1]);
	room.tick();
	room.nudge();
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK_NEAR(apart(room.status().place, 0.62, 0.05 - 0.65), 0.0, 0.02); // The one that is free now.
	all_is_well(room);
}

ENGINE_TEST(an_exit_that_is_taken_while_getting_up_is_changed_for_another)
{
	Room room;
	with_chair(room);
	sit(room);
	room.nudge();
	room.tick(20);
	room.box("Crate", placed(0, 0.5, 0.95), {0.25, 0.5, 0.25});
	const int took = room.until_idle();
	ENGINE_REQUIRE(took >= 0);
	all_is_well(room);
}

ENGINE_TEST(a_cancel_beside_the_seat_steps_to_where_there_is_room)
{
	// All through the step from the point to stand on into the chair.
	for (int later = 1; later < 90; later += 4) {
		Room room;
		with_chair(room);
		(void)room.acts->set_state(room.acts->find("chair"), "spot", "out");
		room.tick(); // Its bodies are there from the next tick on.
		begun(use(room, "chair", "sit"));
		ENGINE_REQUIRE(room.until(Step::Align) >= 0);
		room.tick(later);
		(void)room.acts->cancel(room.hero);
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
	}
}

ENGINE_TEST(something_comes_in_the_way_of_the_walk)
{
	Room room;
	with_drawer(room);
	begun(use(room, "drawer", "open"));
	room.tick(5);
	room.box("Wall", placed(0, 1, 1.5), {3, 1, 0.1});
	const int took = room.until_idle();
	ENGINE_REQUIRE(took >= 0);
	ENGINE_CHECK(took <= 4 * 60 + 30);
	ENGINE_CHECK(room.who().last.refusal == Refusal::Blocked);
	const std::string said = room.game->hud().last_event;
	ENGINE_CHECK_EQ(said, std::string("Something is in the way"));
	all_is_well(room);
}

ENGINE_TEST(what_is_wrong_with_the_scene_is_said_once)
{
	Room room;
	const EntityId bad = room.chair("Keyless", placed(0, 0, 0));
	(void)room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetInteract{bad, Room::uses("chair.object", "")}));
	room.files["chair.object"] = std::string(test::chair_text) + "action kneel \"Kneel\"\n  kind stay\n  stand front\n  posture kneeling\n  exit front\n";
	const EntityId drawer = room.drawer("drawer", placed(3, 0, 0));
	Transform uneven = placed(6, 0, 0);
	uneven.scale = {1, 2, 1};
	Components c;
	c.interact = Room::uses("sofa.object", "sofa");
	room.add("Sofa", uneven, c);
	c.interact = Room::uses("missing.object", "ghost");
	room.add("Ghost", placed(9, 0, 0), c);
	Components part;
	part.colliders = {Room::solid({0.1, 0.1, 0.1})};
	c.interact = Room::uses("drawer.object", "stiff");
	const EntityId stiff = room.add("Stiff", placed(-3, 0, 0), c);
	room.add("Tray", placed(0, 0.7, 0), part, stiff);
	c.interact = Room::uses("drawer.object", "empty");
	room.add("Empty", placed(-6, 0, 0), c);
	room.chair("shut_in", placed(0, 0, 6));
	(void)room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetInteract{room.scene.find_by_key("shut_in"), [] {
		auto i = Room::uses("chair.object", "shut_in");
		i.states = {{"spot", "out"}};
		return i;
	}()}));
	room.box("Crate", placed(0, 0.5, 6), {1.5, 0.5, 1.5});
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	room.clips.erase("Sitting_Exit");
	room.begin();
	auto problems = room.acts->take_problems();
	const auto told = [&](const std::string& of, const std::string& what) {
		const auto n = std::ranges::count_if(problems, [&](const std::string& p) { return p.find('\'' + of + '\'') != std::string::npos && p.find(what) != std::string::npos; });
		if (n != 1) {
			std::fprintf(stderr, "%d times: %s: %s\n", int(n), of.c_str(), what.c_str());
			for (const auto& p : problems) std::fprintf(stderr, "  %s\n", p.c_str());
		}
		ENGINE_CHECK_EQ(n, 1);
	};
	told("Keyless", "no key");
	told("Sofa", "scaled unevenly");
	told("Ghost", "there is no missing.object");
	told("Stiff", "no kinematic body");
	told("Empty", "there is none of that name under it");
	told("shut_in", "none of the exits of its action 'sit'");
	told("shut_in", "the posture 'kneeling'");
	told("shut_in", "no clip \"Sitting_Exit\"");
	ENGINE_CHECK(std::ranges::none_of(problems, [](const std::string& p) { return p.find("'drawer'") != std::string::npos; })); // Not one word about the good one.
	(void)drawer;
	room.tick(10);
	ENGINE_CHECK(room.acts->take_problems().empty());
}

ENGINE_TEST(a_scene_with_things_and_nobody_to_use_them)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.begin();
	ENGINE_CHECK(room.game == nullptr);
	const std::string state = room.state("chair", "spot");
	ENGINE_CHECK_EQ(state, std::string("tucked"));
	ENGINE_CHECK(room.acts->use(1, room.acts->find("chair"), "sit").refusal == Refusal::Unavailable);
	room.acts->tick({});
	room.acts->after_tick();
}

ENGINE_TEST(what_is_made_during_the_run_can_be_used)
{
	Room room;
	with_chair(room);
	room.drawer("late", placed(3, 0, 0));
	room.tick();
	begun(use(room, "late", "open"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	const std::string state = room.state("late", "drawer");
	ENGINE_CHECK_EQ(state, std::string("open"));
}

// ---- Random input ----

namespace {

// Where a part is and where its state has it, for every one that moves.
void parts_are_where_their_states_say(Room& room, bool door)
{
	const auto z_of = [&](EntityId id) { return room.scene.inspect(id)->transform.position.z; };
	const EntityId chair = room.acts->find("chair"), chest = room.acts->find("drawer");
	const std::string spot = room.state("chair", "spot"), tray = room.state("drawer", "drawer");
	ENGINE_CHECK(spot != "near"); // Nobody sits there.
	ENGINE_CHECK_NEAR(z_of(chair), spot == "out" ? -2.65 : -2.0, 1e-6);
	ENGINE_CHECK_NEAR(z_of(room.scene.children_of(chest)->front()), tray == "open" ? 0.30 : 0.0, 1e-6);
	if (door) {
		const bool open = room.state("door", "door") == "open";
		ENGINE_CHECK_NEAR(room.turned_by(), open ? 90.0 : 0.0, 1e-3);
		ENGINE_CHECK_NEAR(z_of(room.latch), open ? 0.5 : 0.0, 1e-9);
		ENGINE_CHECK_EQ(room.state("lamp", "light"), room.state("switch", "light"));
	}
}

// `door`: with a wall across the room and slice 2c's things: a door in it with a latch that is there at once, a switch with its lamp,
// and a table that is only sat on while nothing is on it.
void random_runs(bool door)
{
	for (const bool legs : {false, true}) {
		std::uint64_t begun_all = 0, broken_all = 0, turned = 0, opened = 0, steps_into = 0;
		for (std::uint32_t seed = 1; seed <= 24; ++seed) {
			Room room(legs);
			room.chair("chair", placed(-2, 0, -2));
			room.drawer("drawer", placed(2, 0, -3.5));
			room.sofa("sofa", placed(2.5, 0, 1.5, -90));
			room.plaque("plaque", placed(-1.5, 0, -1));
			if (door) {
				room.latched_door("door", seed % 2 ? "open" : "closed");
				room.light_switch("switch", placed(-2, 0, 0.06));
				room.lamp("lamp", "switch", placed(0, 2.2, 3));
				room.table("table", placed(-2, 0, 3.3, 180));
			} else {
				room.box("Table", placed(-2, 0.375, -3.0), {0.7, 0.375, 0.5});
			}
			for (const auto& [x, z, hx, hz] : {std::array{0.0, -4.1, 4.2, 0.1}, {0.0, 4.1, 4.2, 0.1}, {-4.1, 0.0, 0.1, 4.2}, {4.1, 0.0, 0.1, 4.2}}) {
				room.box("Wall", placed(x, 1.25, z), {hx, 1.25, hz});
			}
			room.person("Hero", placed(0, 0, 2, 180));
			const EntityId other = room.person("Other", placed(-1, 0, 2, 180));
			room.begin();
			std::mt19937 random(seed);
			const auto draw = [&](std::uint32_t most) { return random() % most; };
			std::vector<std::pair<const char*, const char*>> deeds{{"chair", "sit"}, {"chair", "pull"}, {"chair", "push"}, {"chair", "rest"}, {"drawer", "open"},
				{"drawer", "close"}, {"sofa", "sit_left"}, {"sofa", "sit_right"}, {"sofa", "lie"}, {"plaque", "read"}, {"plaque", "light"}};
			if (door) deeds.insert(deeds.end(), {{"door", "open"}, {"door", "close"}, {"door", "open"}, {"door", "close"}, {"door", "open"}, {"door", "close"}, {"switch", "on"}, {"switch", "off"}, {"table", "sit"}});
			// What swings or comes out by itself, and the tick in which somebody was last found in one of them.
			std::vector<EntityId> movers{room.acts->find("chair"), room.scene.children_of(room.acts->find("drawer"))->front()};
			if (door) movers.push_back(room.leaf);
			std::map<EntityId, int> met_part;
			std::string trouble, was = door ? room.state("door", "door") : "";
			for (int tick = 0; tick < 3600 && trouble.empty(); ++tick) {
				if (const auto what = draw(60); what < 4) {
					const auto& [key, action] = deeds[draw(std::uint32_t(deeds.size()))];
					const EntityId who = draw(3) ? room.hero : other;
					begun_all += bool(use(room, key, action, who));
				} else if (what == 4) {
					room.push = room.push != 0 ? 0 : draw(2) ? 1 : -1;
				} else if (what == 5) {
					(void)room.acts->leave(draw(2) ? room.hero : other);
				} else if (what == 6 && draw(3) == 0) {
					broken_all += room.acts->cancel(draw(2) ? room.hero : other);
				} else if (what == 7) {
					// The camera turns, and with it where the stick goes.
					if (auto* view = room.game->third_person_camera()) view->look(double(draw(1200)) - 600, 0);
				}
				std::vector<WorldTransform> stood;
				for (const EntityId part : movers) stood.push_back(*room.scene.world_transform(part));
				room.tick();
				if (door) {
					const std::string now = room.state("door", "door");
					opened += now != was;
					turned += now != was && room.turned_by() > 0.5 && room.turned_by() < 89.5; // Changed on its way: it went back.
					was = now;
				}
				for (const EntityId id : {room.hero, other}) {
					const auto now = room.who(id);
					const auto status = room.status(id);
					if (room.idle(id)) {
						trouble = room.held_by(id) ? "something is reserved for nobody" : status.control != CharacterControl::Free ? "held by nothing" : now.posture != "standing" ? "sits on nothing" : "";
					}
					// Two who walk into each other in one tick are a step into each other until the next one, as they were before there
					// was anything to use: only what stands still is never inside anybody.
					const auto beside = room.status(id == other ? room.hero : other).place;
					const double between = apart(status.place, double(beside.feet.x), double(beside.feet.z));
					// So is a step into a part that moves towards whoever walks, a leaf or a chair that comes out: both went by where the other
					// was. The part waits from the next tick on and the mover backs off, so it is one tick and less than 5 cm, in every seed
					// (a_part_and_somebody_walking_at_it_overlap_for_one_tick_at_most). Into one that stands still nobody ever is.
					float in_part = 0;
					for (std::size_t i = 0; i < movers.size(); ++i) {
						const auto there = *room.scene.world_transform(movers[i]);
						if (there.matrix != stood[i].matrix) in_part = std::max(in_part, room.world->depth_in(movers[i], there, id));
					}
					if (in_part <= 0) met_part[id] = -9;
					const bool one_step = in_part > 0 && in_part < 0.05f && std::exchange(met_part[id], tick) != tick - 1;
					steps_into += one_step && status.control != CharacterControl::Held && !room.game->character_fits(id, status.place);
					if (status.control != CharacterControl::Held && !room.game->character_fits(id, status.place) && !one_step && (between < 0.5 || between > 0.61)) trouble = "free or walking where there is no room";
					if (std::max(std::abs(double(status.place.feet.x)), std::abs(double(status.place.feet.z))) > 3.75 || double(status.place.feet.y) < -0.1) trouble = "out of the room";
					// One owner to a thing.
					for (const auto& r : room.acts->reservations()) {
						for (const auto& s : room.acts->reservations()) {
							if (r.object == s.object && r.what == s.what && r.name == s.name && r.actor != s.actor) trouble = "two have " + r.name;
						}
					}
					if (!trouble.empty()) {
						std::fprintf(stderr, "seed %u, tick %d, %llu at %.2f %.2f %.2f, %s %s %s: %s\n", seed, tick, static_cast<unsigned long long>(id), double(status.place.feet.x), double(status.place.feet.y),
							double(status.place.feet.z), now.body.key.c_str(), now.body.action.c_str(), to_string(now.body.step), trouble.c_str());
						break;
					}
				}
			}
			ENGINE_CHECK(trouble.empty());
			// And at the end, asked to leave, everybody is free again.
			room.push = 0;
			for (int n = 0; n < 8; ++n) {
				(void)room.acts->cancel(room.hero);
				(void)room.acts->cancel(other);
				room.tick(200);
			}
			all_is_well(room);
			all_is_well(room, other);
			// With nobody in the way, one on each side of the wall, every part comes to where its state has it, and nothing is of no more use.
			for (const auto& [id, to] : {std::pair{room.hero, placed(1.2, 0, 3.3)}, {other, placed(0.8, 0, -1.6)}}) {
				ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{id, to}))));
			}
			room.tick(300);
			parts_are_where_their_states_say(room, door);
			std::set<std::string> keys;
			for (const auto& deed : deeds) keys.insert(deed.first);
			for (const std::string& key : keys) {
				const bool any = std::ranges::any_of(deeds, [&](const auto& deed) {
					return key == deed.first && (room.acts->can(room.hero, room.acts->find(key), deed.second) || room.acts->can(other, room.acts->find(key), deed.second));
				});
				if (!any) std::fprintf(stderr, "seed %u: nothing can be done with the %s any more\n", seed, key.c_str());
				ENGINE_CHECK(any);
			}
		}
		std::printf("24 runs of 3,600 ticks%s: %llu actions begun, %llu cancelled by a script\n", door ? " with a door" : "", static_cast<unsigned long long>(begun_all), static_cast<unsigned long long>(broken_all));
		ENGINE_CHECK(begun_all > 400);
		if (door) {
			std::printf("the door changed %llu times, %llu of them in the middle of its way; walked into a moving part for one tick: %llu\n", static_cast<unsigned long long>(opened), static_cast<unsigned long long>(turned), static_cast<unsigned long long>(steps_into));
			ENGINE_CHECK(opened > 40 && turned > 0);
		}
	}
}

} // namespace

// The puller is stopped by a script while the chair comes out, and walks at it from every side while it still moves.
ENGINE_TEST(a_part_and_somebody_walking_at_it_overlap_for_one_tick_at_most)
{
	int met = 0;
	float deepest = 0;
	for (const bool legs : {false, true}) {
		for (int turn = 0; turn < 12; ++turn) {
			for (const int at : {18, 25, 35, 50}) {
				Room room(legs);
				with_chair(room);
				begun(use(room, "chair", "pull"));
				ENGINE_REQUIRE(room.until(Step::Enter) >= 0);
				room.tick(at);
				ENGINE_CHECK(room.acts->cancel(room.hero));
				room.game->third_person_camera()->look(turn * 30 * 3.14159265358979 / 180 / 0.0022, 0);
				room.push = 1;
				const EntityId chair = room.acts->find("chair");
				int in_a_row = 0;
				for (int n = 0; n < 200; ++n) {
					room.tick();
					if (room.status().control == CharacterControl::Held) continue;
					const float deep = room.world->depth_in(chair, *room.scene.world_transform(chair), room.hero);
					// Leaning on it is 5 mm by this measure and has room.
					in_a_row = deep > 0 && !room.game->character_fits(room.hero, room.status().place) ? in_a_row + 1 : 0;
					met += in_a_row == 1;
					if (in_a_row) deepest = std::max(deepest, deep);
					ENGINE_CHECK(in_a_row <= 1);
				}
				room.push = 0;
				ENGINE_CHECK(room.until_idle() >= 0);
				room.tick(60);
				all_is_well(room);
			}
		}
	}
	std::printf("walking at a chair that comes out: %d times in it for one tick, %.1f mm at most\n", met, double(deepest) * 1000);
	ENGINE_CHECK(met > 0 && deepest < 0.05f);
}

ENGINE_TEST(random_runs_leave_nobody_stuck_or_in_a_wall) { random_runs(false); }
ENGINE_TEST(random_runs_with_a_door_leave_every_part_where_its_state_is) { random_runs(true); }

// ---- Slice 2c: parts, doors, links, show and clear ----

namespace {

// Opens or shuts it, and looks at every tick on the way: the one at the handle goes with the leaf, and nobody is in it.
struct Swing {
	int ticks = 0;
	double off_point = 0, off_facing = 0, from_handle = 0, fastest = 0;
};
Swing swing(Room& room, const std::string& action, bool near_side)
{
	begun(use(room, "door", action));
	Swing out;
	const double z = near_side ? 0.42 : -0.42, before = room.turned_by();
	auto last = room.status().place;
	while (!room.idle() && out.ticks < 900) {
		room.tick();
		++out.ticks;
		const auto now = room.status().place;
		if (room.step() == Step::Enter) {
			const Vec3 point = room.on_leaf(0.42, z), handle = room.on_leaf(0.88, near_side ? 0.06 : -0.06);
			out.off_point = std::max(out.off_point, apart(now, point.x, point.z));
			out.from_handle = std::max(out.from_handle, std::abs(apart(now, handle.x, handle.z) - std::hypot(0.46, 0.36)));
			const double faces = (near_side ? 180.0 : 0.0) - room.turned_by();
			out.off_facing = std::max(out.off_facing, std::abs(std::remainder(now.facing * 180 / 3.14159265358979323846 - faces, 360.0)));
			out.fastest = std::max(out.fastest, 60 * apart(now, double(last.feet.x), double(last.feet.z)));
		}
		last = now;
	}
	ENGINE_CHECK(room.idle());
	ENGINE_CHECK_NEAR(std::abs(room.turned_by() - before), 90.0, 1e-3);
	return out;
}
void at_a_door(Room& room, double z, double facing, const std::string& start = {})
{
	room.door("door", start);
	room.person("Hero", placed(0.5, 0, z, facing));
	room.begin();
	room.tick();
}

} // namespace

ENGINE_TEST(a_door_is_opened_and_shut_from_both_sides)
{
	for (const bool legs : {false, true}) {
		for (const bool near_side : {true, false}) {
			Room room(legs);
			at_a_door(room, near_side ? 1.6 : -1.6, near_side ? 180 : 0);
			const Transform shut = room.scene.inspect(room.leaf)->transform;
			const std::set<std::string> held_for{"door", "leaf", near_side ? "near" : "far"};
			begun(use(room, "door", "open"));
			std::set<std::string> held;
			for (const auto& r : room.acts->reservations()) held.insert(r.name);
			ENGINE_CHECK((held == held_for));
			ENGINE_CHECK(room.acts->cancel(room.hero));
			ENGINE_REQUIRE(room.until_idle() >= 0);
			const Swing opened = swing(room, "open", near_side);
			ENGINE_CHECK_NEAR(room.turned_by(), 90.0, 1e-3);
			all_is_well(room);
			// The opening is free: from one side of the wall to the other.
			ENGINE_CHECK(room.game->character_fits(room.hero, {{0.55f, 0, 0}, 0}));
			const Swing closed = swing(room, "close", near_side);
			ENGINE_CHECK_EQ(room.state("door", "door"), std::string("closed"));
			all_is_well(room);
			ENGINE_CHECK((room.scene.inspect(room.leaf)->transform == shut)); // To the bit.
			ENGINE_CHECK(!room.game->character_fits(room.hero, {{0.55f, 0, 0}, 0}));
			for (const Swing& way : {opened, closed}) {
				std::printf("door from the %s side%s: %d ticks; at most %.1f mm and %.2f degrees off their place at the leaf, %.1f mm nearer to or further from the handle, %.2f m/s\n", near_side ? "near" : "far",
					legs ? ", with legs" : "", way.ticks, way.off_point * 1000, way.off_facing, way.from_handle * 1000, way.fastest);
				ENGINE_CHECK(way.off_point < 0.001 && way.off_facing < 0.1 && way.from_handle < 0.001);
				ENGINE_CHECK(way.fastest > 0.3 && way.fastest <= 1.0);
			}
		}
	}
}

ENGINE_TEST(a_door_waits_for_somebody_and_after_two_seconds_it_goes_back)
{
	for (const bool near_side : {true, false}) {
		Room room;
		room.door("door");
		Components twin; // Another door far away, which is as this one is.
		twin.interact = room.uses("door.object", "twin");
		twin.interact->links = {{"door", "door", "door"}};
		room.add("Leaf", placed(0, 0, 0), {}, room.add("twin", placed(0, 0, 9), twin));
		room.person("Hero", placed(0.5, 0, near_side ? 1.6 : -1.6, near_side ? 180 : 0));
		// In the leaf's way, and not in that of whoever goes with it.
		const EntityId other = room.person("Other", near_side ? placed(0.87, 0, 0.87) : placed(0.35, 0, 1.18));
		room.begin();
		room.tick();
		begun(use(room, "door", "open"));
		int waited = 0, changed = 0, opened_for = 0;
		double most = 0, deepest = 0;
		std::string state = "closed";
		for (int n = 0; n < 1200 && !room.idle(); ++n) {
			const double was = room.turned_by();
			room.tick();
			const std::string now = room.state("door", "door");
			changed += now != state;
			state = now;
			opened_for += now == "open";
			ENGINE_REQUIRE(room.state("twin", "door") == now); // Also when it goes back.
			waited += now == "open" && was == room.turned_by() && was > 0;
			most = std::max(most, room.turned_by());
			deepest = std::max(deepest, double(room.world->depth_in(room.leaf, *room.scene.world_transform(room.leaf), other)));
		}
		std::printf("door from the %s side with somebody behind it: turned %.0f degrees, waited %d ticks, was open for %d, never more than %.1f mm into them\n", near_side ? "near" : "far", most, waited, opened_for, deepest * 1000);
		ENGINE_CHECK(room.idle());
		ENGINE_CHECK_EQ(state, std::string("closed"));
		ENGINE_CHECK_EQ(changed, 2); // Open, and back: each a change like any other.
		ENGINE_CHECK(most > 5 && most < 85);
		ENGINE_CHECK(waited >= 118 && waited <= 121);
		ENGINE_CHECK(deepest <= 0.001);
		ENGINE_CHECK_NEAR(room.turned_by(), 0.0, 1e-6);
		ENGINE_CHECK(room.who().last.refusal == Refusal::Blocked);
		const std::string said = room.game->hud().last_event;
		ENGINE_CHECK_EQ(said, std::string("Somebody is in the way"));
		all_is_well(room);
		ENGINE_CHECK_NEAR(apart(room.status(other).place, near_side ? 0.87 : 0.35, near_side ? 0.87 : 1.18), 0.0, 0.002); // Not pushed.
	}
	// Who goes away in time is only waited for.
	Room room;
	room.door("door");
	room.person("Hero", placed(0.5, 0, -1.6));
	const EntityId other = room.person("Other", placed(0.35, 0, 1.18));
	room.begin();
	room.tick();
	begun(use(room, "door", "open"));
	while (!room.idle() && room.turned_by() <= 0) room.tick();
	room.tick(100);
	ENGINE_CHECK(room.step() == Step::Enter);
	for (int n = 0; n < 120; ++n) {
		(void)room.game->character_move(other, 0, 1.5);
		room.tick();
	}
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK_NEAR(room.turned_by(), 90.0, 1e-3);
	ENGINE_CHECK_EQ(room.state("door", "door"), std::string("open"));
	ENGINE_CHECK(static_cast<bool>(room.who().last));
	all_is_well(room);
}

// A latch whose pose has no time is there at once, and goes back at once with the leaf that could not open.
ENGINE_TEST(what_moves_at_once_goes_back_with_the_door)
{
	Room room;
	room.latched_door("door");
	room.person("Hero", placed(0.5, 0, -1.6));
	(void)room.person("Other", placed(0.35, 0, 1.18));
	room.begin();
	room.tick();
	const auto latch = [&] { return room.scene.inspect(room.latch)->transform.position.z; };
	begun(use(room, "door", "open"));
	bool opened = false;
	for (int n = 0; n < 900 && !room.idle(); ++n) {
		room.tick();
		const bool open = room.state("door", "door") == "open";
		opened = opened || open;
		ENGINE_REQUIRE(std::abs(latch() - (open ? 0.5 : 0.0)) < 1e-9); // In the tick in which the state changes, both ways.
	}
	ENGINE_CHECK(opened);
	ENGINE_CHECK_EQ(room.state("door", "door"), std::string("closed"));
	ENGINE_CHECK_NEAR(room.turned_by(), 0.0, 1e-6);
	all_is_well(room);
}

// What `after` changes is made however the seat is left: with somebody behind it the chair waits, and is not drawn up again with
// nobody on it, where nothing could be done with it any more.
ENGINE_TEST(a_chair_that_cannot_go_back_yet_waits_and_can_be_used_again)
{
	for (const bool killed : {false, true}) {
		Room room;
		room.chair("chair", placed(0, 0, 0));
		room.person("Hero", placed(0.3, 0, 2.4, 180));
		const EntityId other = room.person("Other", placed(3, 0, -3));
		room.begin();
		room.tick();
		sit(room);
		ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{other, placed(0, 0, -0.80)}))));
		room.tick();
		const auto chair_at = [&] { return room.scene.inspect(room.acts->find("chair"))->transform.position.z; };
		ENGINE_CHECK_EQ(room.state("chair", "spot"), std::string("near"));
		ENGINE_CHECK_NEAR(chair_at(), -0.15, 1e-6);
		if (killed) room.acts->lost(room.hero);
		else ENGINE_REQUIRE(room.acts->leave(room.hero));
		int free = -1;
		for (int n = 0; n < 600; ++n) {
			room.tick();
			if (free < 0 && room.idle()) free = n + 1;
			ENGINE_REQUIRE(room.state("chair", "spot") == "out");
		}
		std::printf("somebody behind the chair, %s: free after %d ticks, the chair at %.2f m of 0.65\n", killed ? "the sitter dies" : "the sitter gets up", free, -chair_at());
		ENGINE_CHECK(free >= 0 && free < 240);
		ENGINE_CHECK(chair_at() > -0.40 && chair_at() < -0.15); // At a touch.
		all_is_well(room);
		for (int n = 0; n < 120; ++n) {
			(void)room.game->character_move(other, 0, -1.5);
			room.tick();
		}
		room.tick(90);
		ENGINE_CHECK_NEAR(chair_at(), -0.65, 1e-6);
		begun(use(room, "chair", "push"));
		ENGINE_REQUIRE(room.until_idle() >= 0);
		ENGINE_CHECK_EQ(room.state("chair", "spot"), std::string("tucked"));
		sit(room);
		ENGINE_CHECK(room.acts->leave(room.hero));
		ENGINE_REQUIRE(room.until_idle() >= 0);
		all_is_well(room);
	}
}

// In the middle of a swing, what ends an action: whoever opens it falls, dies, is gone or pushes the stick, and the door or its leaf is
// gone. Whoever is left is free where there is room, and the leaf ends where its state is.
ENGINE_TEST(what_ends_an_action_while_the_door_swings)
{
	enum class End { Ragdoll, Told, Gone, Push, NoDoor, NoLeaf };
	for (const bool legs : {false, true}) {
		for (const bool near_side : {true, false}) {
			for (const End end : {End::Ragdoll, End::Told, End::Gone, End::Push, End::NoDoor, End::NoLeaf}) {
				Room room(legs);
				at_a_door(room, near_side ? 1.6 : -1.6, near_side ? 180 : 0);
				begun(use(room, "door", "open"));
				while (!room.idle() && room.turned_by() < 40) room.tick();
				ENGINE_REQUIRE(room.step() == Step::Enter);
				const bool nobody = end == End::Ragdoll || end == End::Told || end == End::Gone;
				if (end == End::Ragdoll) room.fallen.insert(room.hero);
				else if (end == End::Told) room.acts->lost(room.hero);
				else if (end == End::Gone) destroy(room, room.hero);
				else if (end == End::Push) room.nudge();
				else destroy(room, end == End::NoDoor ? room.acts->find("door") : room.leaf);
				if (nobody) {
					room.tick();
					ENGINE_CHECK(room.idle());
				}
				ENGINE_REQUIRE(room.until_idle(300) >= 0);
				ENGINE_CHECK(room.acts->reservations().empty());
				if (end != End::Gone) all_is_well(room);
				if (end == End::NoDoor || end == End::NoLeaf) continue;
				room.tick(400);
				const bool open = room.state("door", "door") == "open";
				ENGINE_CHECK_NEAR(room.turned_by(), open ? 90.0 : 0.0, 1e-3);
				ENGINE_CHECK(open || (near_side && end == End::Told)); // Let go of in front of the leaf, one stands in its way.
			}
		}
	}
}

ENGINE_TEST(a_door_with_somebody_in_its_way_for_ever_keeps_nobody)
{
	Room room;
	room.door("door");
	room.person("Hero", placed(0.5, 0, -1.6));
	(void)room.person("Other", placed(0.35, 0, 1.18));
	const EntityId third = room.person("Third", placed(3, 0, -3));
	room.begin();
	room.tick();
	for (int n = 0; n < 3; ++n) {
		begun(use(room, "door", "open"));
		ENGINE_REQUIRE(room.until_idle(600) >= 0);
		ENGINE_CHECK_EQ(room.state("door", "door"), std::string("closed"));
		all_is_well(room);
	}
	// And on its way back somebody stands there too: then the one at the handle is let go of, and the leaf waits by itself.
	begun(use(room, "door", "open"));
	while (!room.idle() && room.state("door", "door") == "closed") room.tick();
	while (!room.idle() && room.state("door", "door") == "open") room.tick();
	ENGINE_REQUIRE(!room.idle());
	const double there = room.turned_by();
	ENGINE_CHECK(there > 5);
	const Transform in_the_way = placed(0.66, 0, -0.24); // In the opening itself.
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{third, in_the_way}))));
	const int free_after = room.until_idle(600);
	std::printf("somebody before it and somebody behind it: free after %d ticks, the leaf at %.0f degrees\n", free_after, room.turned_by());
	ENGINE_CHECK(free_after >= 0 && free_after < 200);
	ENGINE_CHECK(room.turned_by() > 0.5);
	ENGINE_CHECK_EQ(room.state("door", "door"), std::string("closed"));
	all_is_well(room);
	room.tick(600);
	ENGINE_CHECK(room.turned_by() > 0.5); // As long as they stand there.
	// Both walk off, and it shuts.
	for (int n = 0; n < 120; ++n) {
		(void)room.game->character_move(third, 0, -1.5);
		room.push = 1; // The camera looks along -Z.
		room.tick();
	}
	room.push = 0;
	room.tick(150);
	ENGINE_CHECK_NEAR(room.turned_by(), 0.0, 1e-6);
}

ENGINE_TEST(no_room_behind_whoever_steps_back_is_known_before_anything_moves)
{
	// The near side goes backwards along the wall to the left. A crate there is not in the way of the leaf, but of the person.
	Room room;
	room.door("door");
	room.box("Crate", placed(-0.55, 0.5, 0.62), {0.2, 0.5, 0.2});
	room.person("Hero", placed(0.5, 0, 1.6, 180));
	room.begin();
	room.tick();
	const auto answer = use(room, "door", "open");
	ENGINE_CHECK(answer.refusal == Refusal::NoRoom);
	ENGINE_CHECK(room.acts->can(room.hero, room.acts->find("door"), "open").refusal == Refusal::NoRoom);
	ENGINE_CHECK_EQ(room.held_by(room.hero), std::size_t{0});
	ENGINE_CHECK_EQ(room.state("door", "door"), std::string("closed"));
	// The other side needs none there.
	Room far_side;
	far_side.door("door");
	far_side.box("Crate", placed(-0.55, 0.5, 0.62), {0.2, 0.5, 0.2});
	far_side.person("Hero", placed(0.5, 0, -1.6));
	far_side.begin();
	far_side.tick();
	(void)swing(far_side, "open", false);
	all_is_well(far_side);
	// A chair that cannot come out: `pull` is refused, and one sits without it.
	Room chair;
	chair.chair("chair", placed(0, 0, 0));
	chair.box("Wall", placed(0, 1, -1.10), {3, 1, 0.1});
	chair.person("Hero", placed(1.2, 0, -0.62, -90));
	chair.begin();
	chair.tick();
	ENGINE_CHECK(use(chair, "chair", "pull").refusal == Refusal::NoRoom);
	begun(use(chair, "chair", "sit"));
	const std::string action = chair.who().body.action;
	ENGINE_CHECK_EQ(action, std::string("sit"));
	ENGINE_REQUIRE(chair.until(Step::Loop) >= 0);
}

ENGINE_TEST(a_switch_works_its_lamp_and_whatever_follows_that)
{
	Room room;
	room.light_switch("switch", placed(0, 0, 0));
	const EntityId lamp = room.lamp("lamp", "switch", placed(0, 2, 2));
	const EntityId second = room.lamp("second", "lamp", placed(1, 2, 2));
	const EntityId alone = room.lamp("alone", "", placed(2, 2, 2));
	room.person("Hero", placed(0, 0, 1.5, 180));
	room.begin();
	const auto under = [&](EntityId top, const char* name) {
		for (const EntityId child : *room.scene.children_of(top)) {
			if (room.scene.view(child)->name() == name) return child;
		}
		return EntityId{0};
	};
	const auto lit = [&](EntityId of) {
		const EntityId glow = under(of, "Glow");
		const bool on = room.acts->drawn(glow);
		ENGINE_CHECK_EQ(room.acts->drawn(under(of, "Dark")), !on);
		ENGINE_CHECK_EQ(room.acts->drawn(under(glow, "Bulb")), on); // And all under it.
		ENGINE_CHECK(room.acts->drawn(of));
		return on;
	};
	ENGINE_CHECK(!lit(lamp) && !lit(second) && !lit(alone));
	begun(use(room, "switch", "on"));
	int at = -1, lit_at = -1;
	for (int n = 0; n < 400 && !room.idle(); ++n) {
		room.tick();
		if (at < 0 && room.state("switch", "light") == "on") at = n;
		if (lit_at < 0 && lit(lamp) && lit(second)) lit_at = n;
	}
	ENGINE_CHECK(at > 0);
	ENGINE_CHECK_EQ(lit_at, at); // In the same tick.
	ENGINE_CHECK(!lit(alone));
	all_is_well(room);
	ENGINE_CHECK_EQ(room.state("lamp", "light"), std::string("on"));
	// One that follows may be switched by itself, until the other changes again.
	ENGINE_CHECK(room.acts->set_state(lamp, "light", "off"));
	ENGINE_CHECK(!lit(lamp) && !lit(second));
	ENGINE_CHECK_EQ(room.state("switch", "light"), std::string("on"));
	begun(use(room, "switch", "off"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK(!lit(lamp));
	begun(use(room, "switch", "on"));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	ENGINE_CHECK(lit(lamp) && lit(second));
}

ENGINE_TEST(a_lamp_starts_as_the_switch_it_follows)
{
	Room room;
	// Made before what they follow, and following one another.
	room.lamp("second", "lamp", placed(1, 2, 2));
	room.lamp("lamp", "switch", placed(0, 2, 2));
	const EntityId button = room.light_switch("switch", placed(0, 0, 0));
	room.person("Hero", placed(0, 0, 1.5, 180));
	auto changed = *room.scene.inspect(button)->components.interact;
	changed.states = {{"light", "on"}};
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetInteract{button, changed}))));
	room.begin();
	ENGINE_CHECK_EQ(room.state("lamp", "light"), std::string("on"));
	ENGINE_CHECK_EQ(room.state("second", "light"), std::string("on"));
	// A lamp made while the game runs, too.
	room.lamp("third", "second", placed(2, 2, 2));
	room.tick();
	ENGINE_CHECK_EQ(room.state("third", "light"), std::string("on"));
}

ENGINE_TEST(nobody_sits_on_a_cup)
{
	Room room;
	const EntityId table = room.table("table", placed(0, 0, 0, 30));
	const auto at = [&](double x, double y, double z) { // In the table's own space.
		const double c = std::cos(3.14159265358979 / 6), s = std::sin(3.14159265358979 / 6);
		return placed(x * c + z * s, y, z * c - x * s);
	};
	const EntityId cup = room.box("Cup", at(0.4, 0.80, 0.2), {0.04, 0.05, 0.04});
	room.box("Vase", at(-0.4, 0.85, 0), {0.05, 0.1, 0.05}); // Where nobody would sit.
	room.person("Hero", placed(1.0, 0, 1.6, 210));
	room.begin();
	room.tick();
	const auto answer = use(room, "table", "sit");
	ENGINE_CHECK(answer.refusal == Refusal::NotClear);
	ENGINE_CHECK_EQ(answer.text, std::string("Something is in the way"));
	ENGINE_CHECK_EQ(room.held_by(room.hero), std::size_t{0});
	const auto move = [&](const Transform& to) {
		ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{cup, to}))));
	};
	// Moved away, it still counts in that tick where it was, and is gone from there in the next.
	move(at(-0.2, 0.80, 0.2));
	ENGINE_CHECK(use(room, "table", "sit").refusal == Refusal::NotClear);
	room.tick();
	ENGINE_CHECK(static_cast<bool>(room.acts->can(room.hero, table, "sit")));
	move(at(0.4, 0.80, 0.2));
	ENGINE_CHECK(use(room, "table", "sit").refusal == Refusal::NotClear); // Put there in this tick.
	room.tick();
	move(at(0.4, 0.80, -0.06)); // Behind the box by a centimetre.
	room.tick();
	begun(use(room, "table", "sit"));
	ENGINE_REQUIRE(room.until(Step::Loop) >= 0);
	ENGINE_CHECK_NEAR(double(room.status().place.feet.y), 0.30, 0.01);
	// Who sits there is not in their own way, but in everybody else's.
	ENGINE_CHECK(static_cast<bool>(room.acts->leave(room.hero)));
	ENGINE_REQUIRE(room.until_idle() >= 0);
	all_is_well(room);
}

ENGINE_TEST(parts_start_where_their_states_have_them_and_follow_what_carries_them)
{
	Room room;
	room.door("door", "open");
	const EntityId chest = room.drawer("drawer", placed(4, 0, 3, 90));
	const EntityId tray = room.scene.children_of(chest)->front();
	room.person("Hero", placed(0.5, 0, 2.5, 180));
	room.begin();
	ENGINE_CHECK_NEAR(room.turned_by(), 90.0, 1e-6);
	// Its body is there from the first tick on, and was not swept there: a ball in between lies still.
	ENGINE_CHECK(!room.game->character_fits(room.hero, {{0.05f, 0, 0.6f}, 0}));
	// At once, by a script.
	ENGINE_CHECK(room.acts->set_state(chest, "drawer", "open"));
	const Transform open = room.scene.inspect(tray)->transform;
	ENGINE_CHECK_NEAR(open.position.z, 0.30, 1e-9);
	ENGINE_CHECK_NEAR(room.scene.world_transform(tray)->matrix[12], 4.30, 1e-9); // The chest faces +X.
	// Somebody pushes the whole chest along, and somebody else the tray in it: poses go from there.
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{chest, placed(4, 0, 4, 90)}))));
	Transform lifted = open;
	lifted.position.y += 0.1;
	ENGINE_REQUIRE(static_cast<bool>(room.bus.execute(room.context, room.bus.revision(), commands::Command(commands::SetTransform{tray, lifted}))));
	ENGINE_CHECK(room.acts->set_state(chest, "drawer", "closed"));
	const Transform shut = room.scene.inspect(tray)->transform;
	ENGINE_CHECK_NEAR(shut.position.z, 0.0, 1e-9);
	ENGINE_CHECK_NEAR(shut.position.y, 0.85, 1e-9);
	ENGINE_CHECK(!room.acts->set_state(chest, "drawer", "ajar"));
	ENGINE_CHECK(!room.acts->set_state(chest, "lid", "open"));
}

ENGINE_TEST(a_door_pushes_what_lies_about)
{
	Room room;
	room.door("door");
	Components ball;
	ball.body = RigidBodyComponent{};
	ball.colliders = {Room::solid({0.1, 0.1, 0.1})};
	const EntityId crate = room.add("Crate", placed(0.52, 0.1, 0.90), ball);
	room.person("Hero", placed(0.5, 0, -1.6));
	room.begin();
	room.tick(30);
	(void)swing(room, "open", false);
	const Vec3 now = room.scene.inspect(crate)->transform.position;
	std::printf("a box in the door's way: pushed from 0.52 0.90 to %.2f %.2f\n", now.x, now.z);
	ENGINE_CHECK(std::hypot(now.x, now.z) > 1.05); // It lay where the leaf goes, which reaches 0.99 m from its hinge.
	all_is_well(room);
}

ENGINE_TEST(an_action_broken_off_leaves_the_part_to_arrive_by_itself)
{
	Room room;
	at_a_door(room, 1.6, 180);
	begun(use(room, "door", "open"));
	while (!room.idle() && room.turned_by() < 30) room.tick();
	ENGINE_REQUIRE(room.step() == Step::Enter);
	(void)room.acts->cancel(room.hero);
	ENGINE_REQUIRE(room.until_idle(120) >= 0);
	ENGINE_CHECK_EQ(room.state("door", "door"), std::string("open"));
	all_is_well(room);
	room.push = -1; // Out of its way, should they be in it.
	room.tick(200);
	ENGINE_CHECK_NEAR(room.turned_by(), 90.0, 1e-3);
}

ENGINE_TEST(the_first_person_player_opens_a_door_and_goes_with_it)
{
	for (const bool near_side : {true, false}) {
		Room room;
		room.first_person = true;
		at_a_door(room, near_side ? 1.6 : -1.6, near_side ? 0 : 180); // Its yaw 0 looks along -Z.
		const Swing way = swing(room, "open", near_side);
		std::printf("first person, door from the %s side: %.1f mm and %.2f degrees off at most, %.2f m/s\n", near_side ? "near" : "far", way.off_point * 1000, way.off_facing, way.fastest);
		ENGINE_CHECK(way.off_point < 0.001 && way.off_facing < 0.1);
		all_is_well(room);
	}
}

ENGINE_TEST(three_hundred_things_cost_less_than_a_fifth_of_a_millisecond_a_tick)
{
	Room room;
	for (int i = 0; i < 300; ++i) {
		const double x = -13.5 + 1.8 * (i % 16), z = -13.5 + 1.4 * (i / 16);
		if (std::hypot(x, z - 1) < 3) {
			room.plaque("thing_" + std::to_string(i), placed(x, 3, z));
		} else if (i % 3) {
			room.drawer("thing_" + std::to_string(i), placed(x, 0, z));
		} else {
			room.chair("thing_" + std::to_string(i), placed(x, 0, z));
		}
	}
	room.chair("chair", placed(0, 0, 0));
	room.person("Hero", placed(0.3, 0, 2.4, 180));
	room.begin();
	using Clock = std::chrono::steady_clock;
	double most = 0, all = 0, asked = 0;
	int ticks = 0;
	const auto started = Clock::now();
	const auto answer = use(room, "chair", "sit");
	asked = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
	begun(answer);
	for (; ticks < 900; ++ticks) {
		if (ticks == 600) (void)room.acts->leave(room.hero);
		gameplay::InputFrame input;
		room.game->set_input(input);
		room.game->pre_physics();
		const auto before = Clock::now();
		room.acts->tick(input);
		room.acts->after_tick();
		const double took = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
		most = std::max(most, took);
		all += took;
		room.game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(room.world->fixed_update(std::chrono::nanoseconds{16'666'667}, room.scene, room.bus, room.context)));
		room.game->post_physics();
	}
	std::printf("301 things, one used: %.4f ms a tick, %.4f at most; asking for it %.3f ms\n", all / ticks, most, asked);
	ENGINE_CHECK(all / ticks < 0.2);
	// Asked from behind the chair, with a table on either side: a way round corners has to be found.
	Room behind;
	for (int i = 0; i < 300; ++i) behind.plaque("thing_" + std::to_string(i), placed(-13.5 + 1.8 * (i % 16), 3, -13.5 + 1.4 * (i / 16)));
	behind.chair("chair", placed(0, 0, 0));
	behind.box("Table", placed(1.0, 0.4, -0.2), {0.6, 0.4, 0.3});
	behind.box("Table", placed(-1.0, 0.4, -0.2), {0.6, 0.4, 0.3});
	behind.person("Hero", placed(0.05, 0, -1.6));
	behind.begin();
	ENGINE_REQUIRE(behind.acts->set_state(behind.acts->find("chair"), "spot", "out"));
	behind.tick();
	const auto again = Clock::now();
	const auto round = use(behind, "chair", "sit");
	const double searched = std::chrono::duration<double, std::milli>(Clock::now() - again).count();
	begun(round);
	std::printf("asking for a seat with a way round a chair and two tables: %.3f ms\n", searched);
	ENGINE_CHECK(behind.until(Step::Loop) >= 0);
}

// A host that goes on elsewhere, as a saved game would: whoever sat sits again at once, and gets up as from any chair.
ENGINE_TEST(who_sat_is_put_back_on_their_chair)
{
	Room room;
	room.chair("chair", placed(0, 0, 0));
	room.person("Hero", placed(0, 0, 1.5, 180));
	room.begin();
	room.tick();
	auto& acts = *room.acts;
	const EntityId chair = acts.find("chair");
	ENGINE_CHECK(!acts.resume(room.hero, chair, "no_such_action"));
	ENGINE_CHECK(!acts.resume(room.hero, 0, "sit"));
	ENGINE_CHECK_EQ(room.held_by(room.hero), std::size_t{0});
	ENGINE_REQUIRE(acts.resume(room.hero, chair, "sit"));
	const auto now = acts.actor(room.hero);
	ENGINE_CHECK_EQ(now.posture, std::string("sitting"));
	ENGINE_CHECK(now.body.step == Step::Loop);
	ENGINE_CHECK_EQ(room.state("chair", "spot"), std::string("near"));
	ENGINE_CHECK(!acts.resume(room.hero, chair, "sit")); // Not twice.
	room.tick(60);
	ENGINE_CHECK(acts.actor(room.hero).body.step == Step::Loop);
	ENGINE_REQUIRE(acts.leave(room.hero));
	for (int i = 0; i < 600 && acts.actor(room.hero).body.object; ++i) room.tick();
	const auto free = acts.actor(room.hero);
	ENGINE_CHECK_EQ(free.posture, std::string("standing"));
	ENGINE_CHECK(!free.body.object);
	ENGINE_CHECK_EQ(room.state("chair", "spot"), std::string("out"));
	ENGINE_CHECK_EQ(room.held_by(room.hero), std::size_t{0});
}
