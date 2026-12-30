// What the flow of interactions tells scripts (Milestone 14, slice 4, plan 2.7): each thing that began has one end, states tell of
// every change and of nothing else, and why something was refused in words that say what is missing.
#include "interaction_room.h"

#include <cstdio>
#include <map>
#include <random>
#include <utility>

using namespace engine;
using namespace engine::gameplay;
using test::placed;
using test::Room;
using What = InteractionEvent::What;
using Step = InteractionStep;

namespace {

struct Told : Room {
	using Room::Room;
	std::vector<InteractionEvent> all;
	void start()
	{
		begin();
		acts->keep_events();
	}
	void hear()
	{
		for (auto& event : acts->take_events()) {
			all.push_back(std::move(event));
		}
	}
	// "sit begin; spot tucked>out; ..." of one thing, or of everything, since the last call.
	std::string said(EntityId of = 0)
	{
		hear();
		std::string out;
		for (const auto& e : all) {
			if (of && e.object != of) {
				continue;
			}
			out += (out.empty() ? "" : "; ") + e.name + ' ' + (e.what == What::State ? e.before + '>' + e.value : std::string(to_string(e.what)));
		}
		all.clear();
		return out;
	}
};

// Every begin with one end or cancelled after it, of the same action by the same character; loops only between them.
std::string unpaired(const std::vector<InteractionEvent>& events, bool all_over)
{
	std::map<std::pair<EntityId, std::string>, int> open;
	for (const auto& e : events) {
		if (e.what == What::State) {
			if (e.value == e.before) return e.name + " changed to what it was";
			continue;
		}
		int& count = open[{e.actor, std::to_string(e.object) + e.name}];
		if (e.what == What::Begin) {
			if (count++) return e.name + " began twice";
		} else if (count != 1) {
			return e.name + ' ' + to_string(e.what) + " without a begin";
		} else if (e.what != What::Loop) {
			count = 0;
		}
	}
	for (const auto& [what, count] : open) {
		if (all_over && count) return what.second + " never ended";
	}
	return {};
}

} // namespace

ENGINE_TEST(a_once_tells_begin_its_change_and_end)
{
	Told r;
	const EntityId drawer = r.drawer("desk", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.start();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, drawer, "open")));
	ENGINE_CHECK_EQ(r.said(), std::string("open begin"));
	ENGINE_REQUIRE(r.until_idle() >= 0);
	r.hear();
	ENGINE_REQUIRE(r.all.size() == 2);
	ENGINE_CHECK_EQ(r.all[1].actor, r.hero);
	ENGINE_CHECK_EQ(r.all[1].object, drawer);
	ENGINE_CHECK_EQ(r.said(), std::string("drawer closed>open; open end"));
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, drawer, "close")));
	r.tick(3);
	ENGINE_CHECK(r.acts->cancel(r.hero));
	ENGINE_REQUIRE(r.until_idle() >= 0);
	ENGINE_CHECK_EQ(r.said(), std::string("close begin; close cancelled"));
}

// Broken off after its change it was done: the door is open, the cup in the hand. Before it, it was not.
ENGINE_TEST(what_was_changed_before_it_was_broken_off_was_done)
{
	for (const int way : {0, 1, 2}) { // Cancelled, dead, removed.
		const auto break_off = [&](Told& r) {
			if (way == 0) ENGINE_CHECK(r.acts->cancel(r.hero));
			if (way == 1) r.acts->lost(r.hero);
			if (way == 2) {
				ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::DeleteEntity{r.hero}))));
				r.acts->after_tick();
			}
		};
		for (const bool changed : {false, true}) {
			Told r;
			const EntityId drawer = r.drawer("desk", placed(0, 0, 0));
			r.person("Hero", placed(0, 0, 2));
			r.start();
			ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, drawer, "open")));
			ENGINE_REQUIRE(r.until(Step::Enter) >= 0);
			for (int n = 0; changed && n < 200 && r.state("desk", "drawer") == "closed"; ++n) r.tick();
			break_off(r);
			if (way == 0) ENGINE_REQUIRE(r.until_idle() >= 0);
			ENGINE_CHECK_EQ(r.said(drawer), std::string(changed ? "open begin; drawer closed>open; open end" : "open begin; open cancelled"));
			r.tick(60);
			ENGINE_CHECK_EQ(r.state("desk", "drawer"), std::string(changed ? "open" : "closed"));
		}
		for (const bool changed : {false, true}) {
			Told r;
			r.files["cup.object"] = "ENGINE_OBJECT 1\nname \"Cup\"\nsize 0.08 0.1 0.08\ncarry hand at 0 0 0\naction take \"Take\"\n  kind take\n  when self free\n  uses hands\n  enter reach\n  take any at touch\n";
			Components c;
			c.interact = Room::uses("cup.object", "cup");
			const EntityId cup = r.add("Cup", placed(0, 0.9, 1.2), c);
			r.person("Hero", placed(0, 0, 2, 180));
			r.start();
			r.tick();
			ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, cup, "take")));
			const auto has_it = [&] { return r.who().holding[0] == cup || r.who().holding[1] == cup; };
			for (int n = 0; changed && n < 400 && !has_it(); ++n) r.tick();
			ENGINE_CHECK_EQ(has_it(), changed);
			ENGINE_CHECK(!r.idle());
			break_off(r);
			if (way == 0) ENGINE_REQUIRE(r.until_idle() >= 0);
			ENGINE_CHECK_EQ(r.said(cup), std::string(changed ? "take begin; take end" : "take begin; take cancelled"));
			if (way == 0) ENGINE_CHECK_EQ(has_it(), changed);
		}
	}
}

ENGINE_TEST(a_stay_tells_of_its_first_its_loop_and_its_end)
{
	Told r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, -2));
	r.start();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
	ENGINE_REQUIRE(r.until(Step::Loop) >= 0);
	ENGINE_CHECK_EQ(r.said(), std::string("pull begin; spot tucked>out; pull end; sit begin; spot out>near; sit loop"));
	r.tick(30);
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "rest"))); // On top of it.
	r.tick(200);
	ENGINE_CHECK_EQ(r.said(), std::string("rest begin; rest end"));
	ENGINE_CHECK(r.acts->leave(r.hero));
	ENGINE_REQUIRE(r.until_idle() >= 0);
	ENGINE_CHECK_EQ(r.said(), std::string("spot near>out; sit end"));
	// Up again before they sat.
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
	ENGINE_REQUIRE(r.until(Step::Enter) >= 0);
	r.tick(5);
	ENGINE_CHECK(r.acts->leave(r.hero));
	ENGINE_REQUIRE(r.until_idle() >= 0);
	ENGINE_CHECK_EQ(r.said(), std::string("sit begin; sit cancelled"));
}

ENGINE_TEST(from_one_posture_to_the_next_the_first_ends)
{
	Told r;
	const EntityId sofa = r.sofa("sofa", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.start();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, sofa, "sit_left")));
	ENGINE_REQUIRE(r.until(Step::Loop) >= 0);
	r.said();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, sofa, "lie")));
	r.tick(300);
	ENGINE_CHECK_EQ(r.who().posture, std::string("lying"));
	ENGINE_CHECK_EQ(r.said(), std::string("lie begin; sit_left end; lie loop"));
}

ENGINE_TEST(a_door_that_goes_back_tells_of_it_and_the_action_was_not_done)
{
	Told r;
	const EntityId door = r.door("door");
	r.person("Hero", placed(0.5, 0, 1.6, 180));
	r.person("Ann", placed(0.87, 0, 0.87)); // Where the leaf goes, and not whoever goes with it.
	r.start();
	r.tick();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, door, "open")));
	ENGINE_REQUIRE(r.until_idle() >= 0);
	r.tick(200);
	ENGINE_CHECK_EQ(r.state("door", "door"), std::string("closed"));
	ENGINE_CHECK_EQ(r.said(), std::string("open begin; door closed>open; door open>closed; open cancelled"));
}

ENGINE_TEST(states_that_follow_tell_too_and_what_changes_nothing_does_not)
{
	Told r;
	const EntityId light = r.light_switch("switch", placed(0, 0, 0)), lamp = r.lamp("lamp", "switch", placed(2, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.start();
	r.tick(5);
	ENGINE_CHECK_EQ(r.said(), std::string());
	ENGINE_CHECK(r.acts->set_state(light, "light", "off"));
	ENGINE_CHECK_EQ(r.said(), std::string());
	ENGINE_CHECK(r.acts->set_state(light, "light", "on"));
	r.hear();
	ENGINE_REQUIRE(r.all.size() == 2);
	ENGINE_CHECK_EQ(r.all[0].object, light);
	ENGINE_CHECK_EQ(r.all[1].object, lamp);
	ENGINE_CHECK_EQ(r.said(), std::string("light off>on; light off>on"));
	ENGINE_CHECK(!r.acts->set_state(light, "light", "purple"));
	ENGINE_CHECK_EQ(r.said(), std::string());
}

ENGINE_TEST(what_is_put_back_from_memory_tells_nobody)
{
	Told r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	r.drawer("desk", placed(3, 0, 0));
	r.person("Hero", placed(0, 0, -2));
	r.start();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
	ENGINE_REQUIRE(r.until(Step::Loop) >= 0);
	r.said();
	r.acts->recall({{"object.Scenes/room.desk.drawer", "open"}});
	ENGINE_CHECK_EQ(r.state("desk", "drawer"), std::string("open"));
	ENGINE_CHECK(r.idle());
	ENGINE_CHECK_EQ(r.said(), std::string());
}

// A state set at once has its part there in the same call; one that is not lets it take its time.
ENGINE_TEST(a_state_is_set_at_once_or_in_its_time)
{
	Told r;
	const EntityId chest = r.drawer("desk", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 4));
	r.start();
	const EntityId tray = r.scene.children_of(chest)->front();
	const auto out = [&] { return r.scene.view(tray)->transform().position.z; };
	const double shut = out();
	ENGINE_CHECK(r.acts->set_state(chest, "drawer", "open", false));
	ENGINE_CHECK_EQ(r.state("desk", "drawer"), std::string("open"));
	ENGINE_CHECK_NEAR(out(), shut, 1e-9);
	r.tick(12); // Half of its 0.4 s.
	ENGINE_CHECK_NEAR(out(), shut + 0.15, 1e-6);
	r.tick(12);
	ENGINE_CHECK_NEAR(out(), shut + 0.30, 1e-6);
	ENGINE_CHECK(r.acts->set_state(chest, "drawer", "closed"));
	ENGINE_CHECK_NEAR(out(), shut, 1e-6);
}

ENGINE_TEST(a_character_who_is_removed_keeps_nothing_after_that_tick)
{
	Told r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 3));
	const EntityId ann = r.person("Ann", placed(0, 0, -2));
	r.start();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(ann, chair, "sit")));
	ENGINE_REQUIRE(r.until(Step::Loop, 900, ann) >= 0);
	r.said();
	ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::DeleteEntity{ann}))));
	r.acts->after_tick(); // The end of the very tick it went in.
	ENGINE_CHECK(r.acts->reservations().empty());
	ENGINE_CHECK_EQ(r.said(), std::string("spot near>out; sit end"));
	r.tick(100);
	ENGINE_CHECK(static_cast<bool>(r.acts->can(r.hero, chair, "sit")));
}

ENGINE_TEST(random_requests_ways_out_and_ends_leave_no_begin_without_an_end)
{
	for (unsigned seed = 1; seed <= 6; ++seed) {
		Told r;
		std::mt19937 random(seed);
		const std::vector<std::pair<EntityId, std::vector<std::string>>> things{
			{r.chair("chair", placed(0, 0, 0)), {"sit", "rest", "pull", "push"}},
			{r.drawer("desk", placed(3, 0, 0)), {"open", "close"}},
			{r.sofa("sofa", placed(-3, 0, 0)), {"sit_left", "sit_right", "lie"}},
			{r.plaque("plaque", placed(0, 0, 0.5)), {"read", "light"}}};
		r.person("Hero", placed(0, 0, 2));
		const EntityId ann = r.person("Ann", placed(1, 0, 2));
		r.start();
		std::size_t begun = 0;
		std::vector<InteractionEvent> events;
		const auto hear = [&] {
			r.hear();
			for (auto& e : r.all) {
				begun += e.what == What::Begin;
				events.push_back(std::move(e));
			}
			r.all.clear();
		};
		for (int n = 0; n < 200; ++n) {
			const EntityId who = random() % 2 ? r.hero : ann;
			const auto& [thing, actions] = things[random() % things.size()];
			switch (random() % 6) {
			case 0: r.acts->cancel(who); break;
			case 1: r.acts->leave(who); break;
			case 2: r.acts->lost(who); break;
			default: (void)r.acts->use(who, thing, actions[random() % actions.size()]); break;
			}
			r.tick(1 + int(random() % 90));
			hear();
		}
		for (const EntityId who : {r.hero, ann}) {
			r.acts->cancel(who);
			ENGINE_CHECK(r.until_idle(900, who) >= 0);
		}
		hear();
		const std::string wrong = unpaired(events, true);
		if (!wrong.empty()) std::fprintf(stderr, "seed %u: %s\n", seed, wrong.c_str());
		ENGINE_CHECK(wrong.empty());
		if (begun < 25) std::fprintf(stderr, "seed %u: %zu begun\n", seed, begun);
		ENGINE_CHECK(begun >= 25);
	}
}

ENGINE_TEST(too_many_events_are_dropped_and_said_once)
{
	Told r;
	const EntityId light = r.light_switch("switch", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.start();
	(void)r.acts->take_problems();
	for (std::size_t i = 0; i < Interactions::max_events + 10; ++i) {
		(void)r.acts->set_state(light, "light", i % 2 ? "off" : "on");
	}
	const auto events = r.acts->take_events();
	ENGINE_CHECK_EQ(events.size(), Interactions::max_events);
	const auto problems = r.acts->take_problems();
	ENGINE_REQUIRE(problems.size() == 1);
	ENGINE_CHECK(problems[0].find("4096 things happened in one tick") != std::string::npos);
}

ENGINE_TEST(nothing_is_kept_until_somebody_asks)
{
	Told r;
	const EntityId light = r.light_switch("switch", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.begin();
	ENGINE_CHECK(r.acts->set_state(light, "light", "on"));
	ENGINE_CHECK_EQ(r.said(), std::string());
}

ENGINE_TEST(a_refusal_is_explained)
{
	Told r;
	const EntityId chest = r.drawer("desk", placed(0, 0, 0), true), chair = r.chair("chair", placed(3, 0, 0)), sofa = r.sofa("sofa", placed(-3, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	const EntityId ann = r.person("Ann", placed(3, 0, -2));
	r.start();
	const auto why = [&](EntityId who, EntityId thing, const char* action) {
		const auto answer = r.acts->can(who, thing, action);
		ENGINE_CHECK(!answer);
		return r.acts->explain(who, thing, action, answer);
	};
	ENGINE_CHECK_EQ(why(r.hero, chest, "open"), std::string("It cannot be done now: 'open' needs lock unlocked, and it is locked"));
	ENGINE_CHECK_EQ(why(r.hero, chest, "close"), std::string("It cannot be done now: 'close' needs drawer open, and it is closed"));
	ENGINE_CHECK_EQ(why(r.hero, sofa, "lie"), std::string("Not while standing: 'lie' is done sitting ('from' in its file), and 'Hero' is standing"));
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(ann, chair, "sit")));
	ENGINE_CHECK_EQ(why(r.hero, chair, "sit"), std::string("Somebody else is using it: 'Ann'"));
	ENGINE_CHECK_EQ(why(ann, sofa, "sit_left"), std::string("Not while doing something else: 'Ann' does 'pull' with 'chair'; wait for its end, or engine.interact.cancel(actor)"));
	// What comes `first` cannot be done: then that is why the rest cannot.
	std::string text = test::chair_text;
	text.insert(text.find("  first pull\n"), "  when spot out\n");
	r.files["pulled.object"] = text;
	Components c = r.scene.inspect(chair)->components;
	c.interact = Room::uses("pulled.object", "walled");
	const EntityId walled = r.add("walled", placed(0, 0, -5), c);
	r.box("Crate", placed(0, 0.5, -5.75), {0.6, 0.5, 0.45}); // Behind it, where one stands to pull it.
	r.tick();
	ENGINE_CHECK_EQ(why(r.hero, walled, "sit"), std::string("It cannot be done now: 'sit' needs spot out, and it is tucked; 'pull' comes first, and that cannot be done: There is no room to stand there"));
	ENGINE_REQUIRE(r.acts->set_state(walled, "spot", "near"));
	ENGINE_CHECK_EQ(why(r.hero, walled, "sit"), std::string("It cannot be done now: 'sit' needs spot out, and it is near; 'pull' comes first, and it needs spot tucked, and it is near"));
	r.game->win();
	ENGINE_CHECK_EQ(why(r.hero, sofa, "sit_left"), std::string("Not now: the game's phase is won, not playing"));
}
