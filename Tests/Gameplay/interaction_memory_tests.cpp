// Reading, and what lasts of a scene (Milestone 14, slice 3b, plan 2.4 and 2.5): pages and their lines, a stay of the hands on a stay
// of the body, and remember() and recall(), which take every state and every carried thing from one run into another.
#include "interaction_room.h"

#include <engine/gameplay/interaction_choice.h>

#include <algorithm>
#include <cstdio>
#include <optional>
#include <utility>

using namespace engine;
using namespace engine::gameplay;
using test::placed;
using test::Room;
using Step = InteractionStep;
using Refusal = InteractionRefusal;
using Values = std::vector<std::pair<std::string, std::string>>;

namespace {

constexpr const char* book_text = R"(ENGINE_OBJECT 1
name "Book"
state pages shut open
size 0.24 0.02 0.32
carry hand at 0 0 -0.13
carry chest at 0 -0.2 0.33 rot 45 180 0
point left_grip at -0.1 -0.02 0
point right_grip at 0.1 -0.02 0
page "The first page."
page "The second page."
page "The last page."
action take "Take the book"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  take any at touch
action read "Read the book"
  kind stay
  when self held
  from standing sitting
  uses hands
  hold_at chest
  hand left left_grip
  hand right right_grip
  set pages open at 0.2
  read
  after pages shut
action put "Put the book down"
  kind put
  when self held
  from standing sitting
  uses hands
  reach 0.8
  enter reach
  put at touch
)";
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
// Pressed with the left hand, or with the right one where that is not free.
constexpr const char* bell_text = R"(ENGINE_OBJECT 1
name "Bell"
state rung no yes
point front at 0 0 0.45 yaw 180
point knob at -0.07 1.0 0.02
point knob_right at 0.07 1.0 0.02
action ring "Ring"
  when rung no
  stand front
  enter reach
  hand left knob or right knob_right
  set rung yes at touch
)";

// A desk with a book on it, a cabinet, a chair, a door, a switch with its lamp, a bell, and somebody.
struct Home : Room {
	EntityId book = 0, letter = 0;
	std::unique_ptr<InteractionChooser> chooser;
	std::shared_ptr<const InputBindings> names = std::make_shared<const InputBindings>(InputBindings::shooter_defaults());

	explicit Home(const std::string& name = "Scenes/room", const std::function<void(Home&)>& change = {})
	{
		scene_name = name;
		files["book.object"] = book_text;
		files["cabinet.object"] = cabinet_text;
		files["desk.object"] = desk_text;
		files["bell.object"] = bell_text;
		if (change) change(*this);
		Components c;
		c.interact = uses("desk.object", "desk");
		c.colliders = {solid({0.7, 0.375, 0.4}, {0, 0.375, 0})};
		add("Desk", placed(0, 0, 4, 10), c);
		c.interact = uses("cabinet.object", "cabinet");
		c.colliders = {solid({0.35, 0.31, 0.21}, {0, 0.31, -0.21})};
		const EntityId cabinet = add("Cabinet", placed(1.6, 0, 4), c);
		Components box;
		box.body = kinematic();
		box.colliders = {solid({0.3, 0.005, 0.19}, {0, -0.075, -0.2}), solid({0.3, 0.08, 0.01}, {0, 0, -0.01}), solid({0.3, 0.08, 0.005}, {0, 0, -0.395})};
		add("Tray", placed(0, 0.75, 0), box, cabinet);
		chair("chair", placed(-0.3, 0, 4.95, 180));
		door("door");
		light_switch("switch", placed(-3, 0, 4));
		lamp("lamp", "switch", placed(-4, 0, 4));
		c = {};
		c.interact = uses("bell.object", "bell");
		add("Bell", placed(3.5, 0, 4), c);
		book = paper("book", placed(0.2, 0.76, 4.2, 30));
		letter = paper("letter", placed(-3, 0.01, 6));
		person("Hero", placed(0.9, 0, 5.1, 180));
		begin();
		chooser = std::make_unique<InteractionChooser>(*acts, scene, *world, *game);
	}
	EntityId paper(const std::string& key, const Transform& t)
	{
		Components c;
		c.interact = uses("book.object", key);
		c.body = kinematic();
		c.colliders = {solid({0.12, 0.01, 0.16})};
		return add(key, t, c);
	}
	// Nothing goes on but a stay.
	[[nodiscard]] bool still() const
	{
		const auto now = who();
		return (!now.hands.object || (now.hands.step == Step::Loop && !now.hands.leaving)) && (!now.body.object || now.body.step == Step::Loop);
	}
	void set(const std::string& key, const std::string& name, const std::string& to) { ENGINE_REQUIRE(acts->set_state(key == "Hero" ? hero : acts->find(key), name, to)); }
	int settled()
	{
		for (int n = 0; n <= 900; ++n) {
			if (still()) return n;
			tick();
		}
		return -1;
	}
	InteractionAnswer use(const std::string& key, const std::string& action) { return acts->use(hero, acts->find(key), action); }
	void done(const std::string& key, const std::string& action)
	{
		const auto answer = use(key, action);
		if (!answer) std::fprintf(stderr, "%s %s refused: %s\n", action.c_str(), key.c_str(), answer.text.c_str());
		ENGINE_REQUIRE(static_cast<bool>(answer));
		ENGINE_REQUIRE(settled() >= 0);
		ENGINE_CHECK(static_cast<bool>(who().last));
	}
	// A tick with presses, as a play session has it.
	InteractionChooser::Taken press(std::initializer_list<std::string_view> pressed, std::optional<TouchedLine> finger = {})
	{
		InputFrame input;
		input.line = std::move(finger);
		input.names = names;
		input.named_held.assign(names->actions.size(), 0);
		input.named_pressed.assign(names->actions.size(), 0);
		for (const auto name : pressed) input.named_held[*names->action_index(name)] = input.named_pressed[*names->action_index(name)] = 1;
		input.fill_fixed();
		input.move_y = float(push);
		game->set_input(input);
		game->pre_physics();
		const auto taken = chooser->tick(input);
		acts->tick(input);
		game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(std::chrono::nanoseconds{16'666'667}, scene, bus, context)));
		game->post_physics();
		acts->after_tick();
		return taken;
	}
	void wait(int ticks)
	{
		for (int i = 0; i < ticks; ++i) (void)press({});
	}
	[[nodiscard]] std::size_t page() const
	{
		const auto now = acts->reading(hero);
		return now ? now->number : 0;
	}
	// All there is to know of every object, to the last bit: its states, and where it and each of its parts are.
	[[nodiscard]] std::vector<std::string> objects() const
	{
		std::vector<std::string> out;
		for (const EntityId id : acts->objects()) {
			std::string line = scene.view(id)->get<InteractComponent>()->key;
			for (const auto& state : acts->data(id)->states) line += " " + state.name + "=" + acts->state(id, state.name).value_or("?");
			const auto by = acts->held(id);
			line += by ? " held by " + std::to_string(by->actor) + " in " + std::to_string(by->hand) : "";
			const auto in = acts->lies_in(id);
			line += in ? " in " + in->place : "";
			std::vector<EntityId> all{id};
			for (std::size_t i = 0; i < all.size() && !by; ++i) {
				char number[40];
				const auto matrix = scene.world_transform(all[i])->matrix;
				for (const double v : matrix) {
					std::snprintf(number, sizeof number, " %.17g", v == 0 ? 0.0 : v);
					line += number;
				}
				if (const auto* children = scene.children_of(all[i])) all.insert(all.end(), children->begin(), children->end());
			}
			out.push_back(line);
		}
		return out;
	}
};

void same(const std::vector<std::string>& a, const std::vector<std::string>& b, const char* when)
{
	ENGINE_REQUIRE(a.size() == b.size());
	for (std::size_t i = 0; i < a.size(); ++i) {
		if (a[i] != b[i]) std::fprintf(stderr, "%s\n  %s\n  %s\n", when, a[i].c_str(), b[i].c_str());
		ENGINE_CHECK(a[i] == b[i]);
	}
}
std::string value(const InteractionMemory& m, const std::string& name)
{
	const auto found = std::ranges::find(m.values, name, &Values::value_type::first);
	return found == m.values.end() ? "" : found->second;
}

} // namespace

// ---- Reading ----

ENGINE_TEST(pages_turn_with_keys_and_buttons_and_the_last_press_stops)
{
	for (const bool buttons : {false, true}) {
		Home r;
		ENGINE_CHECK(!r.acts->reading(r.hero));
		ENGINE_CHECK(!r.acts->turn_page(r.hero, 1));
		r.done("book", "take");
		ENGINE_REQUIRE(static_cast<bool>(r.use("book", "read")));
		ENGINE_CHECK(!r.acts->reading(r.hero)); // Not before the book is there.
		ENGINE_REQUIRE(r.settled() >= 0);
		r.wait(20);
		const auto first = r.acts->reading(r.hero);
		ENGINE_REQUIRE(first.has_value());
		ENGINE_CHECK(first->object == r.book && first->name == "Book" && first->number == 1 && first->count == 3 && first->text == "The first page.");
		ENGINE_CHECK_EQ(r.state("book", "pages"), std::string("open"));

		// Two lines that keep their places, no target, and the way out.
		const auto offer = r.chooser->offer();
		ENGINE_REQUIRE(offer.page.has_value());
		ENGINE_CHECK_EQ(offer.target, EntityId{0});
		ENGINE_REQUIRE(offer.lines.size() == 2);
		ENGINE_CHECK(offer.lines[0].text == "Next page" && offer.lines[0].why.empty() && offer.lines[0].marked);
		ENGINE_CHECK(offer.lines[1].text == "Page back" && offer.lines[1].why == "This is the first page");
		ENGINE_CHECK_EQ(offer.way_out, std::string("Stop reading"));

		const auto next = [&] { return buttons ? r.press({}, TouchedLine{0, "next_page"}) : r.press({"Interact"}); };
		const auto back = [&] { return buttons ? r.press({}, TouchedLine{0, "page_back"}) : r.press({"InteractNext"}); };
		(void)back(); // There is none before the first: it is said, and nothing else happens.
		ENGINE_CHECK_EQ(r.page(), std::size_t{1});
		ENGINE_CHECK_EQ(r.game->hud().last_event, std::string("This is the first page"));
		(void)next();
		ENGINE_CHECK_EQ(r.page(), std::size_t{2});
		(void)next();
		ENGINE_CHECK_EQ(r.page(), std::size_t{3});
		ENGINE_CHECK(r.chooser->offer().lines.size() == 2 && r.chooser->offer().lines[0].why == "This is the last page" && r.chooser->offer().way_out_marked);
		(void)back();
		ENGINE_CHECK_EQ(r.page(), std::size_t{2});
		(void)next();
		if (buttons) {
			(void)next(); // Grey: it only says so.
			ENGINE_CHECK_EQ(r.page(), std::size_t{3});
			(void)r.press({}, TouchedLine{});
		} else {
			const auto taken = next(); // After the last, it stops.
			ENGINE_CHECK(taken.interact);
		}
		ENGINE_CHECK(!r.acts->reading(r.hero));
		ENGINE_REQUIRE(r.settled() >= 0);
		ENGINE_CHECK_EQ(r.state("book", "pages"), std::string("shut"));
		ENGINE_CHECK(r.who().holding[0] == r.book); // Still in the hand.
		// Again from the start.
		r.done("book", "read");
		ENGINE_CHECK_EQ(r.page(), std::size_t{1});
	}
}

ENGINE_TEST(put_down_and_a_push_stop_reading_and_a_double_press_does_nothing_more)
{
	Home r;
	r.done("book", "take");
	r.done("book", "read");
	r.wait(20);
	const auto taken = r.press({"PutDown"});
	ENGINE_CHECK(taken.put_down);
	ENGINE_CHECK(!r.acts->reading(r.hero));
	(void)r.press({"Interact"}); // The second of two in haste.
	ENGINE_REQUIRE(r.settled() >= 0);
	ENGINE_CHECK(!r.who().hands.object);
	ENGINE_CHECK(r.who().holding[0] == r.book);

	r.done("book", "read");
	r.wait(20);
	r.push = 1;
	(void)r.press({});
	ENGINE_CHECK(!r.acts->reading(r.hero));
	r.push = 0;
	ENGINE_REQUIRE(r.settled() >= 0);
	ENGINE_CHECK_EQ(r.state("book", "pages"), std::string("shut"));
}

// The second of two presses in haste was for the page, whichever way it was stopped and whatever that key or button does without it.
ENGINE_TEST(a_second_press_of_any_way_out_does_nothing_behind_the_page)
{
	struct Press {
		const char* name;
		std::vector<std::string_view> keys;
		std::optional<TouchedLine> finger;
	};
	const std::array<Press, 5> ways{{{"Interact", {"Interact"}, {}}, {"InteractNext", {"InteractNext"}, {}}, {"PutDown", {"PutDown"}, {}}, {"the way out's button", {}, TouchedLine{}}, {"a line's button", {}, TouchedLine{0, "put"}}}};
	for (const bool seated : {false, true}) {
		for (const std::size_t first : {std::size_t{2}, std::size_t{3}}) {
			for (const auto& second : ways) {
				for (const int after : {0, 8, 14}) {
					Home r;
					r.done("book", "take");
					if (seated) r.done("chair", "sit");
					r.done("book", "read");
					r.wait(20);
					const auto press = [&](const Press& p) {
						return p.finger ? r.press({}, p.finger) : p.name == std::string("Interact") ? r.press({"Interact"}) : p.name == std::string("InteractNext") ? r.press({"InteractNext"}) : r.press({"PutDown"});
					};
					(void)press(ways[first]);
					ENGINE_CHECK_EQ(r.page(), std::size_t{0});
					r.wait(after);
					const auto taken = press(second);
					ENGINE_CHECK(second.finger || taken.interact || taken.next || taken.put_down); // Nor do scripts see it.
					r.wait(200);
					const bool as_before = r.who().posture == (seated ? "sitting" : "standing") && r.who().holding[0] == r.book && !r.who().hands.object && r.state("book", "pages") == "shut";
					if (!as_before) std::fprintf(stderr, "%s, %s and %s after %d ticks\n", seated ? "seated" : "standing", ways[first].name, second.name, after);
					ENGINE_CHECK(as_before);
				}
			}
			if (!seated) { // Later it is a press as any other: there was something to do behind the page.
				Home r;
				r.done("book", "take");
				r.done("book", "read");
				r.wait(20);
				(void)r.press({"PutDown"});
				r.wait(int(choice_haste));
				(void)r.press({"PutDown"});
				r.wait(200);
				ENGINE_CHECK(!r.who().holding[0]);
			}
		}
	}
	// Stopped on the way to the page, before it is there.
	Home r;
	r.done("book", "take");
	r.done("chair", "sit");
	ENGINE_REQUIRE(static_cast<bool>(r.use("book", "read")));
	r.wait(5);
	ENGINE_CHECK(!r.acts->reading(r.hero));
	(void)r.press({}, TouchedLine{});
	r.wait(8);
	(void)r.press({}, TouchedLine{});
	r.wait(200);
	ENGINE_CHECK_EQ(r.who().posture, std::string("sitting"));
}

// Two stays at once: what was begun later ends first, whichever way out is taken.
ENGINE_TEST(a_reader_on_a_chair_stops_reading_first_and_then_gets_up)
{
	for (const char* way : {"key", "button", "push"}) {
		Home r;
		r.done("book", "take");
		r.done("chair", "sit");
		r.done("book", "read");
		r.wait(20);
		ENGINE_CHECK(r.who().body.step == Step::Loop && r.who().hands.step == Step::Loop);
		ENGINE_CHECK_EQ(r.page(), std::size_t{1});
		const auto out = [&] {
			if (way == std::string("key") && r.page()) (void)r.press({"PutDown"});
			else if (way == std::string("key")) {
				for (int n = 0; n < 8 && !r.chooser->offer().way_out_marked; ++n) { // Past "Lean back" and what the hand can do.
					(void)r.press({"InteractNext"});
					r.wait(1);
				}
				(void)r.press({"Interact"});
			}
			else if (way == std::string("button")) (void)r.press({}, TouchedLine{});
			else {
				r.push = 1;
				(void)r.press({});
				r.push = 0;
			}
		};
		out();
		ENGINE_CHECK_EQ(r.page(), std::size_t{0});
		r.wait(60);
		ENGINE_CHECK(!r.who().hands.object);
		ENGINE_CHECK(r.who().body.step == Step::Loop && r.who().posture == "sitting");
		ENGINE_CHECK_EQ(r.chooser->offer().way_out, std::string("Stand up"));
		out();
		ENGINE_REQUIRE(r.until_idle() >= 0);
		ENGINE_CHECK_EQ(r.who().posture, std::string("standing"));
		ENGINE_CHECK(r.who().holding[0] == r.book);
	}
}

// Every way the body's and the hands' stays can be ended together leaves nobody stuck and both `after`s made.
ENGINE_TEST(two_stays_end_by_every_way_out)
{
	for (int way = 0; way < 5; ++way) {
		Home r;
		r.done("book", "take");
		r.done("chair", "sit");
		r.done("book", "read");
		if (way == 0) r.acts->cancel(r.hero);
		if (way == 1) r.fallen.insert(r.hero);
		if (way == 2) {
			r.acts->removing(r.book);
			ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::DeleteEntity{r.book}))));
		}
		if (way == 3) {
			r.acts->removing(r.acts->find("chair"));
			ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::DeleteEntity{r.acts->find("chair")}))));
		}
		if (way == 4) r.acts->recall({});
		r.tick(5);
		r.fallen.clear();
		r.tick(300);
		ENGINE_CHECK_EQ(r.acts->reading(r.hero).has_value(), way == 3);
		if (way == 2 || way == 3) { // Only one of the two has gone: the other goes on, on the chair or standing.
			ENGINE_CHECK(way == 2 ? r.who().posture == "sitting" && !r.who().hands.object : r.who().posture == "standing" && r.page() == 1);
			r.nudge();
			ENGINE_REQUIRE(r.until_idle() >= 0);
		}
		if (way != 2) ENGINE_CHECK_EQ(r.state("book", "pages"), std::string("shut"));
		const std::string wrong = r.wrong();
		if (!wrong.empty()) std::fprintf(stderr, "way %d: %s\n", way, wrong.c_str());
		ENGINE_CHECK(wrong.empty());
	}
}

// `hand left knob or right knob_right`: with the left hand full the right one does it, at its own point, in as many ticks.
ENGINE_TEST(the_other_hand_does_it_where_the_first_is_full)
{
	std::array<int, 2> ticks{};
	for (const bool full : {false, true}) {
		Home r;
		if (full) r.done("book", "take");
		ENGINE_REQUIRE(static_cast<bool>(r.use("bell", "ring")));
		ENGINE_REQUIRE(r.until(Step::Enter) >= 0);
		for (int n = 0; n < 60 && r.state("bell", "rung") == "no"; ++n) r.tick(); // The touch.
		const auto picture = r.acts->picture(r.hero);
		const auto& hand = picture.hands[full ? 1 : 0];
		ENGINE_REQUIRE(hand.on);
		ENGINE_CHECK_NEAR(double(hand.point.x), 3.5 + (full ? 0.07 : -0.07), 1e-5);
		ticks[full] = r.until_idle();
		ENGINE_CHECK_EQ(r.state("bell", "rung"), std::string("yes"));
	}
	ENGINE_CHECK_EQ(ticks[0], ticks[1]);
	Home r; // Both hands full: neither.
	r.done("book", "take");
	r.acts->recall({{"object.Scenes/room.book.at", "hand left"}, {"object.Scenes/room.letter.at", "hand right"}});
	const auto refused = r.use("bell", "ring");
	ENGINE_CHECK(refused.refusal == Refusal::HandsFull);
}

// ---- What lasts ----

ENGINE_TEST(a_scene_nobody_touched_remembers_nothing)
{
	Home r;
	r.tick(60);
	const auto memory = r.acts->remember();
	for (const auto& [name, to] : memory.values) std::fprintf(stderr, "%s %s\n", name.c_str(), to.c_str());
	ENGINE_CHECK(memory.values.empty());
	ENGINE_CHECK(std::ranges::is_sorted(memory.back));
	ENGINE_CHECK(std::ranges::find(memory.back, "object.Scenes/room.door.door") != memory.back.end());
	ENGINE_CHECK(std::ranges::find(memory.back, "object.Scenes/room.book.at") != memory.back.end());
	ENGINE_CHECK(std::ranges::find(memory.back, "actor.hands") != memory.back.end());
}

// Every state of every object, and the book in each kind of place.
ENGINE_TEST(what_one_run_remembers_another_recalls)
{
	const std::string at = "object.Scenes/room.book.at";
	const std::vector<std::pair<const char*, std::function<void(Home&)>>> stories{
		{"the door", [](Home& r) { r.set("door", "door", "open"); }},
		{"the switch and the lamp that follows it", [](Home& r) { r.done("switch", "on"); }},
		{"the chair pulled out", [](Home& r) { r.done("chair", "pull"); }},
		{"the drawer", [](Home& r) { r.done("cabinet", "open"); }},
		{"the hero", [](Home& r) { r.set("Hero", "hands", "dirty"); }},
		{"in the hand", [](Home& r) { r.done("book", "take"); }},
		{"in the drawer, shut in", [](Home& r) {
			 r.done("book", "take");
			 r.done("cabinet", "open");
			 r.done("book", "put");
			 r.done("cabinet", "close");
		 }},
		{"on the table again", [](Home& r) {
			 r.done("book", "take");
			 r.done("book", "put");
		 }},
		{"on the floor", [](Home& r) {
			 r.done("book", "take");
			 r.fallen.insert(r.hero);
			 r.tick(3);
			 r.fallen.clear();
			 r.tick(3);
		 }},
	};
	for (const auto& [name, story] : stories) {
		Home was;
		story(was);
		was.tick(120); // Every part has arrived.
		const auto memory = was.acts->remember();
		ENGINE_CHECK(!memory.values.empty());
		const std::string there = value(memory, at);
		if (name == std::string("in the hand")) ENGINE_CHECK_EQ(there, std::string("hand left"));
		if (name == std::string("in the drawer, shut in")) ENGINE_CHECK(there.starts_with("in cabinet.inside ") && value(memory, "object.Scenes/room.cabinet.drawer").empty());
		if (name == std::string("on the table again")) ENGINE_CHECK(there.starts_with("in desk.top "));
		if (name == std::string("on the floor")) ENGINE_CHECK(there.starts_with("floor "));

		Home now;
		now.acts->recall(memory.values);
		same(was.objects(), now.objects(), name);
		ENGINE_CHECK(now.acts->take_problems().empty());
		ENGINE_CHECK(now.acts->remember().values == memory.values);
		now.acts->recall(memory.values); // Again: the same.
		same(was.objects(), now.objects(), "recalled twice");
		now.tick(120); // And nothing moves by itself afterwards.
		same(was.objects(), now.objects(), "two seconds later");
		// What is there can be used as before.
		if (there.starts_with("hand")) now.done("book", "put");
		else if (there.starts_with("in cabinet")) {
			ENGINE_CHECK(!now.use("book", "take"));
			now.done("cabinet", "open");
			now.done("book", "take");
		} else if (there.starts_with("in desk")) now.done("book", "take");
	}
}

// A lamp without a key is in no memory: it goes by the switch it follows, or by a lamp that does.
ENGINE_TEST(what_has_no_key_follows_what_is_recalled)
{
	const auto more = [](Home& h) {
		h.lamp("", "switch", placed(-4, 0, 5));
		h.lamp("", "lamp", placed(-4, 0, 6));
	};
	const auto lit = [](const Home& h) {
		int count = 0;
		for (const EntityId id : h.acts->objects()) count += h.scene.view(id)->get<InteractComponent>()->key.empty() && h.acts->state(id, "light") == std::optional<std::string>("on");
		return count;
	};
	Home was("Scenes/room", more);
	was.done("switch", "on");
	ENGINE_CHECK_EQ(lit(was), 2);
	const auto on = was.acts->remember();
	Home now("Scenes/room", more);
	ENGINE_CHECK_EQ(lit(now), 0);
	now.acts->recall(on.values);
	ENGINE_CHECK_EQ(lit(now), 2);
	same(was.objects(), now.objects(), "lamps without a key");
	ENGINE_CHECK(now.acts->remember().values == on.values);
	// The lamp turned off by itself: the one that follows it is off too, the switch's is on.
	was.set("lamp", "light", "off");
	Home later("Scenes/room", more);
	later.acts->recall(was.acts->remember().values);
	ENGINE_CHECK_EQ(lit(later), 1);
	same(was.objects(), later.objects(), "one of two lamps without a key");
}

// At any tick of a day's work the memory goes into a new run and comes out of it the same, and what the reader had open is shut there.
ENGINE_TEST(remembered_in_the_middle_of_anything)
{
	Home was;
	const std::vector<std::pair<const char*, const char*>> day{{"book", "take"}, {"chair", "sit"}, {"book", "read"}, {"", "stop"}, {"", "stop"}, {"cabinet", "open"}, {"book", "put"}, {"cabinet", "close"}, {"door", "open"}, {"switch", "on"}};
	std::set<std::string> seen;
	int compared = 0;
	for (const auto& [key, action] : day) {
		if (*key) ENGINE_REQUIRE(static_cast<bool>(was.use(key, action)));
		else was.acts->leave(was.hero);
		int n = 0;
		for (; n < 900 && (n == 0 || !was.still()); ++n) {
			was.tick();
			if (n % 6) continue;
			const auto memory = was.acts->remember();
			ENGINE_CHECK_EQ(value(memory, "object.Scenes/room.book.pages"), std::string());
			ENGINE_CHECK_EQ(value(memory, "object.Scenes/room.chair.spot"), was.state("chair", "spot") == "tucked" ? std::string() : std::string("out"));
			const std::string there = value(memory, "object.Scenes/room.book.at");
			seen.insert(there.starts_with("in ") ? there.substr(0, there.find(' ', 3)) : there);
			Home now;
			now.acts->recall(memory.values);
			ENGINE_CHECK(now.acts->take_problems().empty());
			const auto again = now.acts->remember();
			if (again.values != memory.values) std::fprintf(stderr, "%s %s, tick %d\n", action, key, n);
			ENGINE_CHECK(again.values == memory.values);
			ENGINE_CHECK(again.back == memory.back);
			ENGINE_CHECK_EQ(now.who().holding[0] == now.book, was.who().holding[0] == was.book);
			++compared;
		}
		ENGINE_REQUIRE(n < 900);
	}
	std::printf("remembered and recalled at %d ticks; the book was at:", compared);
	for (const auto& s : seen) std::printf(" \"%s\"", s.c_str());
	std::printf("\n");
	ENGINE_CHECK(compared >= 100);
	ENGINE_CHECK(seen.contains("") && seen.contains("hand left") && seen.contains("in cabinet.inside"));
}

// Reading on a chair, remembered, is the room as it is once they have stopped and stood up.
ENGINE_TEST(remembered_while_reading_is_as_after_it)
{
	Home was;
	was.done("book", "take");
	was.done("chair", "sit");
	was.done("book", "read");
	ENGINE_REQUIRE(was.acts->turn_page(was.hero, 1));
	const auto memory = was.acts->remember();
	ENGINE_CHECK_EQ(was.page(), std::size_t{2}); // Remembering has changed nothing.
	ENGINE_CHECK_EQ(was.state("book", "pages"), std::string("open"));
	was.acts->leave(was.hero);
	ENGINE_REQUIRE(was.settled() >= 0);
	was.acts->leave(was.hero);
	ENGINE_REQUIRE(was.until_idle() >= 0);
	was.tick(120);
	ENGINE_CHECK(was.acts->remember().values == memory.values);
	Home now;
	now.acts->recall(memory.values);
	same(was.objects(), now.objects(), "after reading");
	ENGINE_CHECK(!now.who().body.object && !now.who().hands.object && !now.acts->reading(now.hero));
	now.done("book", "read");
	ENGINE_CHECK_EQ(now.page(), std::size_t{1});
}

// Leaving for another scene, nothing goes along: it lies at their feet, beside what else they had.
ENGINE_TEST(who_leaves_lays_what_they_hold_at_their_feet)
{
	Home was;
	was.done("book", "take");
	was.acts->recall({{"object.Scenes/room.book.at", "hand left"}, {"object.Scenes/room.letter.at", "hand right 1"}});
	ENGINE_CHECK_EQ(value(was.acts->remember(), "object.Scenes/room.letter.at"), std::string("hand right 1"));
	const auto memory = was.acts->remember(true);
	ENGINE_CHECK(value(memory, "object.Scenes/room.book.at").starts_with("floor ") && value(memory, "object.Scenes/room.letter.at").starts_with("floor "));
	ENGINE_CHECK(was.who().holding[0] == was.book); // Changes nothing here.
	Home now;
	now.acts->recall(memory.values);
	const auto one = now.scene.world_transform(now.book)->matrix, other = now.scene.world_transform(now.letter)->matrix;
	const auto feet = was.status().place.feet;
	ENGINE_CHECK(std::hypot(one[12] - double(feet.x), one[14] - double(feet.z)) < 1.5 && std::hypot(other[12] - double(feet.x), other[14] - double(feet.z)) < 1.5);
	ENGINE_CHECK(std::hypot(one[12] - other[12], one[14] - other[14]) > 0.2);
	ENGINE_CHECK_NEAR(one[13], 0.01, 0.005);
}

// What the scene has no longer is dropped, and said once each; the rest is still recalled.
ENGINE_TEST(names_values_and_places_that_are_gone_are_left_out)
{
	Home r;
	const std::string in = "object.Scenes/room.";
	r.acts->recall({{in + "door.door", "open"}, {in + "door.lock", "locked"}, {in + "switch.light", "purple"}, {in + "piano.lid", "open"}, {in + "book.at", "in piano.lid 0 0 0 0 0 0 1"}, {in + "letter.at", "in desk.top 9 0 0 0 0 0 1"}});
	const auto told = r.acts->take_problems();
	ENGINE_CHECK_EQ(told.size(), std::size_t{5});
	ENGINE_CHECK(std::ranges::any_of(told, [](const std::string& t) { return t.find("piano.lid") != std::string::npos; }));
	ENGINE_CHECK_EQ(r.state("door", "door"), std::string("open"));
	ENGINE_CHECK_EQ(r.state("switch", "light"), std::string("off"));
	ENGINE_CHECK(!r.acts->held(r.book));
	const auto memory = r.acts->remember();
	ENGINE_CHECK_EQ(memory.values.size(), std::size_t{1}); // Both papers are where they were authored.
	r.acts->recall({{in + "piano.lid", "open"}});
	ENGINE_CHECK(r.acts->take_problems().empty());
	for (const char* nonsense : {"", "hand", "hand up", "hand left 7", "floor 1 2 3", "floor 1 2 3 0 0 0 0", "floor nan 0 0 0 0 0 1", "floor 1e300 0 0 0 0 0 1", "floor 1 2 3 0 0 0 1 9", "in desk 0 0 0 0 0 0 1", "in desk.top", "lost"}) {
		Home other;
		other.acts->recall({{in + "book.at", nonsense}});
		ENGINE_CHECK_EQ(other.acts->take_problems().size(), std::size_t{1});
		ENGINE_CHECK(other.acts->remember().values.empty());
	}
}

// A place that has become smaller, or an object without a place any more.
ENGINE_TEST(a_place_that_is_smaller_now_does_not_have_it)
{
	Home was;
	was.done("book", "take");
	was.done("book", "put");
	const auto memory = was.acts->remember();
	Home now("Scenes/room", [](Home& h) { h.files["desk.object"] = "ENGINE_OBJECT 1\nname \"Desk\"\nplace top at 0.6 0.75 0.3 size 0.1 0.4 0.1\n"; });
	now.acts->recall(memory.values);
	ENGINE_CHECK_EQ(now.acts->take_problems().size(), std::size_t{1});
	ENGINE_CHECK(now.acts->remember().values.empty());
}

// The same keys in two scenes, and one keeper of both: each takes its own, and says nothing of the other's.
ENGINE_TEST(two_scenes_with_the_same_keys_keep_apart)
{
	Home room, attic("Scenes/attic");
	room.set("door", "door", "open");
	attic.done("switch", "on");
	Values all = room.acts->remember().values;
	const Values more = attic.acts->remember().values;
	all.insert(all.end(), more.begin(), more.end());
	Home again, above("Scenes/attic"), third("Scenes/room.old");
	for (Home* h : {&again, &above, &third}) {
		h->acts->recall(all);
		ENGINE_CHECK(h->acts->take_problems().empty());
	}
	ENGINE_CHECK(again.state("door", "door") == "open" && again.state("switch", "light") == "off" && again.state("lamp", "light") == "off");
	ENGINE_CHECK(above.state("door", "door") == "closed" && above.state("switch", "light") == "on" && above.state("lamp", "light") == "on");
	ENGINE_CHECK(third.acts->remember().values.empty());
}

// Opened, kept, closed again, kept: the keeper is told to erase it.
ENGINE_TEST(a_drawer_opened_and_closed_again_is_erased)
{
	std::map<std::string, std::string> kept;
	const auto keep = [&](const Home& r) {
		const auto memory = r.acts->remember();
		for (const auto& name : memory.back) kept.erase(name);
		for (const auto& [name, to] : memory.values) kept[name] = to;
	};
	Home r;
	r.done("cabinet", "open");
	keep(r);
	ENGINE_CHECK_EQ(kept["object.Scenes/room.cabinet.drawer"], std::string("open"));
	r.done("cabinet", "close");
	keep(r);
	ENGINE_CHECK(kept.empty());
	// A lamp that was turned on by itself stays so though the switch it follows is off.
	r.set("lamp", "light", "on");
	keep(r);
	ENGINE_CHECK_EQ(kept.size(), std::size_t{1});
	Home now;
	now.acts->recall({kept.begin(), kept.end()});
	ENGINE_CHECK(now.state("lamp", "light") == "on" && now.state("switch", "light") == "off");
}
