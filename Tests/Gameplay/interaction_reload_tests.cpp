// Object files that change while the game runs (Milestone 14, slice 5a, plan 2.9): the next tick goes by the new text, who used such
// an object is let go, states keep their values by name, and a file with a mistake changes nothing.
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

namespace {

constexpr const char* folder_text = R"(ENGINE_OBJECT 1
name "Folder"
size 0.24 0.02 0.32
state pages shut open
carry hand at 0 0 -0.13
action take "Take the folder"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  take any at touch
action read "Read"
  kind stay
  when self held
  from standing sitting
  uses hands
  set held pages open at 0.2
  loop "Read"
  after pages shut
)";

struct Changing : Room {
	explicit Changing(bool legs = false) : Room(legs) { files["folder.object"] = folder_text; }
	EntityId folder(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("folder.object", key);
		c.body = kinematic();
		c.colliders = {solid({0.12, 0.01, 0.16})};
		return add(key, t, c);
	}
	// As somebody who saves the file in another program.
	void write(const std::string& name, const std::string& text)
	{
		files[name] = text;
		read.erase(name);
		acts->files_changed();
	}
	[[nodiscard]] std::string with(const std::string& name, const std::string& from, const std::string& to) const
	{
		std::string text = files.at(name);
		const auto at = text.find(from);
		ENGINE_REQUIRE(at != std::string::npos);
		text.replace(at, from.size(), to);
		return text;
	}
	[[nodiscard]] double z(EntityId id) const { return scene.world_transform(id)->matrix[14]; }
};

bool has(const std::vector<std::string>& texts, std::string_view part)
{
	return std::ranges::any_of(texts, [&](const std::string& t) { return t.find(part) != std::string::npos; });
}

} // namespace

// At every step of sitting down, sitting and getting up, the file changes: they are let go where they have room, with nothing kept.
ENGINE_TEST(a_file_changes_while_somebody_sits)
{
	std::set<Step> at;
	for (int when = 1; when < 620; when += 23) {
		Changing r(when % 2 != 0);
		const EntityId chair = r.chair("chair", placed(0, 0, 0));
		r.person("Hero", placed(0.2, 0, -2));
		r.begin();
		ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
		for (int n = 0; n < when; ++n) {
			if (n == 420) r.nudge();
			else r.tick();
		}
		const bool busy = !r.idle();
		at.insert(r.step());
		r.write("chair.object", r.with("chair.object", "point seat at 0 0 0.33", "point seat at 0 0 0.40"));
		const std::string spot = r.state("chair", "spot");
		r.tick();
		ENGINE_CHECK(r.acts->data(chair)->point("seat")->at[2] == 0.40);
		if (busy) {
			ENGINE_CHECK_EQ(r.who().last.text, std::string("Its object file has changed"));
			ENGINE_CHECK(r.who().body.step == Step::None || r.who().body.step == Step::Leave);
		}
		ENGINE_CHECK(r.until_idle() >= 0);
		if (const auto wrong = r.wrong(); !wrong.empty()) {
			std::fprintf(stderr, "after %d ticks, at %s: %s\n", when, to_string(r.step()), wrong.c_str());
			ENGINE_CHECK(false);
		}
		// Who sat down has left: the chair is out. Else as it was.
		ENGINE_CHECK_EQ(r.state("chair", "spot"), spot == "near" ? std::string("out") : r.state("chair", "spot"));
		r.tick(90);
		ENGINE_CHECK_NEAR(r.z(chair), r.state("chair", "spot") == "tucked" ? 0.0 : -0.65, 1e-6);
		// And it can be used again, with the new text.
		ENGINE_CHECK(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
		ENGINE_CHECK(r.until(Step::Loop) >= 0);
		ENGINE_CHECK_NEAR(double(r.status().place.feet.z), r.z(chair) + 0.40, 0.02);
	}
	for (const Step step : {Step::Approach, Step::Align, Step::Enter, Step::Loop, Step::Leave}) {
		if (!at.contains(step)) std::fprintf(stderr, "never changed at %s\n", to_string(step));
		ENGINE_CHECK(at.contains(step));
	}
}

// States keep their values by name, whatever their order; one whose value is gone goes to its default, and is told of.
ENGINE_TEST(states_keep_what_is_still_there)
{
	Changing r;
	const EntityId desk = r.drawer("desk", placed(0, 0, 0), true);
	const EntityId tray = r.scene.children_of(desk)->front();
	r.person("Hero", placed(0, 0, 3));
	r.begin();
	ENGINE_REQUIRE(r.acts->set_state(desk, "drawer", "open"));
	r.tick();
	ENGINE_CHECK_NEAR(r.z(tray), 0.30, 1e-9);
	r.acts->keep_events();
	(void)r.acts->take_problems();
	// Another order, a new state, and a pose further out: the tray is there at once.
	std::string text = r.with("drawer.object", "state drawer closed open\nstate lock unlocked locked\n", "state dust none some\nstate lock unlocked stuck locked\nstate drawer closed ajar open\n");
	r.files["drawer.object"] = text;
	text = r.with("drawer.object", "open at 0 0 0.30", "open at 0 0 0.42");
	r.write("drawer.object", text);
	r.tick();
	ENGINE_CHECK_EQ(r.state("desk", "drawer"), std::string("open"));
	ENGINE_CHECK_EQ(r.state("desk", "lock"), std::string("locked"));
	ENGINE_CHECK_EQ(r.state("desk", "dust"), std::string("none"));
	ENGINE_CHECK_NEAR(r.z(tray), 0.42, 1e-9);
	ENGINE_CHECK(r.acts->take_problems().empty());
	ENGINE_CHECK(r.acts->take_events().empty());
	ENGINE_CHECK_EQ(r.acts->remember().values.size(), std::size_t{1}); // The lock is as authored still.
	// "open" is no more: it is closed, where it was authored, and everybody who listens hears of it.
	std::string without = r.files["drawer.object"];
	for (const auto& [from, to] : {std::pair<std::string, std::string>{"closed ajar open", "closed ajar"}, {"pose tray drawer open", "pose tray drawer ajar"}, {"when drawer open", "when drawer ajar"}, {"set drawer open", "set drawer ajar"}}) {
		without.replace(without.find(from), from.size(), to);
	}
	r.write("drawer.object", without);
	r.tick();
	ENGINE_CHECK_EQ(r.state("desk", "drawer"), std::string("closed"));
	ENGINE_CHECK_NEAR(r.z(tray), 0.0, 1e-9);
	const auto told = r.acts->take_findings();
	ENGINE_REQUIRE(told.size() == 1);
	ENGINE_CHECK_EQ(told[0].entity, desk);
	ENGINE_CHECK_EQ(told[0].what, std::string("its file has changed: its state 'drawer' was 'open' and is 'closed' now"));
	const auto events = r.acts->take_events();
	ENGINE_REQUIRE(events.size() == 1);
	ENGINE_CHECK(events[0].what == InteractionEvent::What::State && events[0].name == "drawer" && events[0].before == "open" && events[0].value == "closed");
}

ENGINE_TEST(a_file_with_a_mistake_changes_nothing)
{
	Changing r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.begin();
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
	ENGINE_REQUIRE(r.until(Step::Loop) >= 0);
	(void)r.acts->take_problems();
	const std::string good = r.files["chair.object"];
	const auto data = r.acts->data(chair);
	for (int times = 0; times < 2; ++times) { // Each time it is saved so, it is said.
		r.write("chair.object", r.with("chair.object", "hold seat", "hold saet"));
		r.tick();
		const auto told = r.acts->take_problems();
		ENGINE_REQUIRE(told.size() == 1);
		ENGINE_CHECK(has(told, "unknown point 'saet'") && has(told, "go on as they were"));
		ENGINE_CHECK(r.acts->data(chair) == data && r.step() == Step::Loop);
		r.files["chair.object"] = good;
	}
	// A comment, or the same again, lets nobody go either.
	r.write("chair.object", good + "# a thought\n");
	r.tick(5);
	ENGINE_CHECK(r.step() == Step::Loop && r.acts->take_problems().empty());
	// A file that could not be read at the start, mended.
	Changing late;
	late.files["chair.object"] = "ENGINE_OBJECT 1\nnmae \"Chair\"\n";
	const EntityId other = late.chair("chair", placed(0, 0, 0));
	late.person("Hero", placed(0, 0, 2));
	late.begin();
	ENGINE_CHECK(!late.acts->use(late.hero, other, "sit"));
	late.write("chair.object", good);
	late.tick();
	ENGINE_CHECK(static_cast<bool>(late.acts->use(late.hero, other, "sit")));
	ENGINE_CHECK(late.until(Step::Loop) >= 0);
}

// What a file mends is no longer among what is wrong now, and is told again should it come back.
ENGINE_TEST(what_is_mended_is_no_longer_wrong)
{
	Changing r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	Components unnamed; // Without a key: that is the scene's, and no file mends it.
	unnamed.interact = Changing::uses("chair.object", "");
	r.add("Other", placed(4, 0, 0), unnamed);
	r.person("Hero", placed(0, 0, 2));
	r.begin();
	r.tick();
	const std::string good = r.files["chair.object"];
	const auto lasting = [&](std::string_view part) { return std::ranges::count_if(r.acts->lasting_findings(), [&](const InteractionProblem& p) { return p.what.find(part) != std::string::npos; }); };
	const auto told = [&](std::string_view part) { return has(r.acts->take_problems(), part); };
	const std::size_t at_first = r.acts->lasting_findings().size();
	ENGINE_CHECK_EQ(lasting("no key"), 1);
	(void)r.acts->take_problems();
	for (int times = 0; times < 2; ++times) {
		r.write("chair.object", r.with("chair.object", "hold seat", "hold saet"));
		r.tick();
		ENGINE_CHECK(told("go on as they were"));
		ENGINE_CHECK_EQ(lasting("go on as they were"), 1);
		r.write("chair.object", good); // As it was: nothing else tells of it.
		r.tick();
		ENGINE_CHECK_EQ(r.acts->lasting_findings().size(), at_first);
		ENGINE_CHECK(r.acts->take_problems().empty()); // The key is still missing, and that is known.
		r.write("chair.object", r.with("chair.object", "posture sitting", "posture floating"));
		r.tick();
		ENGINE_CHECK(told("'floating'"));
		ENGINE_CHECK(lasting("'floating'") > 0);
		r.write("chair.object", good);
		r.tick();
		ENGINE_CHECK_EQ(lasting("'floating'"), 0);
		ENGINE_CHECK_EQ(lasting("no key"), 1);
	}
	ENGINE_CHECK(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
	// One that has never been read, with one mistake and then another.
	Changing late;
	late.files["chair.object"] = "ENGINE_OBJECT 1\nnmae \"Chair\"\n";
	late.chair("chair", placed(0, 0, 0));
	late.person("Hero", placed(0, 0, 2));
	late.begin();
	ENGINE_CHECK(std::ranges::any_of(late.acts->lasting_findings(), [](const auto& p) { return p.what.find("nmae") != std::string::npos; }));
	late.write("chair.object", "ENGINE_OBJECT 1\nnaem \"Chair\"\n");
	late.tick();
	ENGINE_CHECK(std::ranges::none_of(late.acts->lasting_findings(), [](const auto& p) { return p.what.find("nmae") != std::string::npos; }));
	ENGINE_CHECK(std::ranges::any_of(late.acts->lasting_findings(), [](const auto& p) { return p.what.find("naem") != std::string::npos; }));
	late.write("chair.object", good);
	late.tick();
	ENGINE_CHECK(late.acts->lasting_findings().empty());
}

// A chair shut in on all sides stays wrong while its file says so, and is not when the exit is put where there is room.
ENGINE_TEST(an_exit_without_room_is_looked_at_again)
{
	Changing r;
	r.files["chair.object"] = "ENGINE_OBJECT 1\nname \"Chair\"\npoint seat at 0 0 0.33 yaw 0\npoint out at 0 0 3 yaw 0\naction sit \"Sit\"\n  kind stay\n  hold seat\n  exit out\n  stand seat\n";
	r.chair("chair", placed(0, 0, 0));
	r.box("Block", placed(0, 1, 3), {0.5, 1, 0.5});
	r.person("Hero", placed(0, 0, -2));
	r.begin();
	const auto none = [&] { return std::ranges::any_of(r.acts->lasting_findings(), [](const auto& p) { return p.what == "none of the exits of its action 'sit' has room for a person"; }); };
	ENGINE_REQUIRE(none());
	r.write("chair.object", r.files["chair.object"] + "# a thought\n");
	r.tick();
	ENGINE_CHECK(none());
	r.write("chair.object", r.with("chair.object", "point out at 0 0 3", "point out at 0 0 1"));
	r.tick();
	ENGINE_CHECK(!none());
}

// What is held stays held while it can be carried, and what follows another's state still does.
ENGINE_TEST(what_is_held_and_what_follows_when_a_file_changes)
{
	Changing r;
	const EntityId folder = r.folder("folder", placed(0, 0.8, 0.5));
	const EntityId chair = r.chair("chair", placed(-2, 0, 0));
	const EntityId light = r.light_switch("switch", placed(3, 0, 0)), lamp = r.lamp("lamp", "switch", placed(4, 0, 0));
	r.person("Hero", placed(0, 0, 1.1, 180));
	r.begin();
	ENGINE_REQUIRE(r.acts->hold(r.hero, folder, 0));
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, folder, "read")));
	r.tick(60);
	ENGINE_CHECK_EQ(r.state("folder", "pages"), std::string("open"));
	r.write("folder.object", r.with("folder.object", "carry hand at 0 0 -0.13", "carry hand at 0 0 -0.10"));
	r.tick();
	ENGINE_CHECK(r.idle() && r.acts->held(folder).has_value());
	ENGINE_CHECK_EQ(r.state("folder", "pages"), std::string("shut")); // Its `after`.
	ENGINE_CHECK(static_cast<bool>(r.acts->use(r.hero, folder, "read")));
	r.write("folder.object", "ENGINE_OBJECT 1\nname \"Folder\"\nsize 0.24 0.02 0.32\nstate pages shut open\n");
	r.tick();
	ENGINE_CHECK(r.idle() && !r.acts->held(folder));
	ENGINE_CHECK(*r.scene.parent_of(folder) == EntityId{0});
	ENGINE_CHECK_NEAR(r.scene.world_transform(folder)->matrix[13], 0.01, 0.005);
	// The lamp goes by the switch, whichever's file is written.
	ENGINE_REQUIRE(r.acts->set_state(light, "light", "on"));
	r.write("lamp.object", r.with("lamp.object", "name \"Lamp\"", "name \"Lamp\"\ntag bright"));
	r.write("switch.object", r.with("switch.object", "0.45 yaw 180", "0.50 yaw 180"));
	r.tick();
	ENGINE_CHECK_EQ(r.state("lamp", "light"), std::string("on"));
	ENGINE_REQUIRE(r.acts->set_state(light, "light", "off"));
	ENGINE_CHECK_EQ(r.state("lamp", "light"), std::string("off"));
	ENGINE_CHECK(!r.acts->drawn(r.scene.children_of(lamp)->front()));
	// The character's own file: they stand up from what they do.
	ENGINE_REQUIRE(static_cast<bool>(r.acts->use(r.hero, chair, "sit")));
	ENGINE_REQUIRE(r.until(Step::Loop) >= 0);
	r.write("hero.object", r.with("hero.object", "camera 1.15", "camera 1.05"));
	r.tick();
	ENGINE_CHECK(r.until_idle() >= 0);
	ENGINE_CHECK_EQ(r.wrong(), std::string());
}

// Somebody rests on a part, moves another, or sits where another object's file changes: any time, any file, all come free.
ENGINE_TEST(files_that_change_at_any_time)
{
	for (unsigned seed = 1; seed <= 12; ++seed) {
		std::mt19937 random(seed);
		Changing r;
		const std::vector<std::pair<EntityId, std::vector<std::string>>> things{
			{r.chair("chair", placed(0, 0, 0)), {"sit", "rest", "pull", "push"}},
			{r.drawer("desk", placed(3, 0, 0)), {"open", "close"}},
			{r.sofa("sofa", placed(-3, 0, 0)), {"sit_left", "sit_right", "lie"}},
			{r.plaque("plaque", placed(0, 0, 0.5)), {"read", "light"}},
			{r.folder("folder", placed(1.2, 0.02, 1.5)), {"take", "read"}}};
		r.person("Hero", placed(0, 0, 2));
		const EntityId ann = r.person("Ann", placed(1, 0, 2));
		r.begin();
		const std::vector<std::string> names{"chair.object", "drawer.object", "sofa.object", "plaque.object", "folder.object", "hero.object"};
		for (int n = 0; n < 120; ++n) {
			const EntityId who = random() % 2 ? r.hero : ann;
			const auto& [thing, actions] = things[random() % things.size()];
			(void)r.acts->use(who, thing, actions[random() % actions.size()]);
			r.tick(1 + int(random() % 90));
			const std::string& name = names[random() % names.size()];
			// Another state each time, on the third line.
			std::string text = r.files[name];
			const std::size_t third = text.find('\n', text.find('\n') + 1) + 1;
			if (text.compare(third, 10, "state tick") == 0) text.erase(third, text.find('\n', third) + 1 - third);
			r.write(name, text.insert(third, "state tick" + std::to_string(n) + " a b\n"));
			r.tick();
			const EntityId of = name == "hero.object" ? ann : things[std::size_t(std::ranges::find(names, name) - names.begin())].first;
			ENGINE_REQUIRE(r.acts->state(of, "tick" + std::to_string(n)).has_value());
		}
		for (const EntityId who : {r.hero, ann}) {
			r.acts->cancel(who);
			ENGINE_CHECK(r.until_idle(900, who) >= 0);
			const auto wrong = r.wrong(who);
			if (!wrong.empty()) std::fprintf(stderr, "seed %u: %s\n", seed, wrong.c_str());
			ENGINE_CHECK(wrong.empty());
		}
	}
}
