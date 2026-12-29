// Scripts and interactive things (Milestone 14, slice 4, plan 2.7): engine.interact, Entity:object_state and the two callbacks, in a
// running world ticked in the order a play session ticks it. A request acts in its tick; whatever a script does inside a callback, an
// error, a stop of the debugger, removing the thing or the character, nobody stays held and nothing stays reserved.
#include "../Gameplay/interaction_room.h"
#include "script_world_fixture.h"

#include <engine/gameplay/interaction_choice.h>
#include <engine/scripting/script_debugger.h>

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::gameplay;
using engine::scripting::DebugStop;
using engine::scripting::Resume;
using engine::scripting::ScriptDebugger;
using engine::scripting::ScriptWorld;
using engine::test::placed;
using engine::test::Room;
using Step = InteractionStep;

namespace {

struct Scripted : Room {
	script_test::Sources sources;
	scripting::RuntimeLimits limits;
	std::unique_ptr<InteractionChooser> chooser;
	std::unique_ptr<ScriptWorld> scripts;
	std::vector<std::string> errors_seen, issues_seen; // Of the scripts, and of what they changed.

	// Runs a script on an entity: before start().
	void script(EntityId on, const std::string& text)
	{
		const std::string name = "S" + std::to_string(on);
		sources["/Game/Scripts/" + name] = text;
		ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::SetScript{on, script_test::World::scripted(name).script}))));
	}
	// One that writes down what it is told, as "sit begin Hero" and "spot tucked>out".
	void listen(EntityId on, const std::string& more = {})
	{
		script(on, "local S = { heard = '' }\n"
				   "local function add(self, text) self.heard = self.heard .. (self.heard == '' and '' or '; ') .. text end\n"
				   "function S:on_interact(action, phase, actor) add(self, action .. ' ' .. phase .. ' ' .. (actor.valid and actor.name or 'gone')) end\n"
				   "function S:on_object_state(name, value, before) add(self, name .. ' ' .. before .. '>' .. value) end\n" + more + "\nreturn S\n");
	}
	void start(ScriptDebugger* debugger = nullptr)
	{
		begin();
		if (game) chooser = std::make_unique<InteractionChooser>(*acts, scene, *world, *game);
		ScriptWorld::Setup setup;
		setup.loader = scripting::memory_loader(sources);
		setup.names = [](const AssetRef& ref) { return "/Game/" + ref.path.substr(0, ref.path.size() - 4); };
		setup.limits = limits;
		setup.interactions = acts.get();
		setup.chooser = chooser.get();
		setup.removing = [this](EntityId id) { acts->removing(id); };
		scripts = ScriptWorld::create(scene, bus, *world, game.get(), std::chrono::nanoseconds{16'666'667}, std::move(setup));
		ENGINE_REQUIRE(scripts != nullptr);
		if (debugger) debugger->attach(&scripts->runtime());
	}
	void play(int count = 1)
	{
		for (int i = 0; i < count; ++i) {
			InputFrame input;
			input.move_y = float(push);
			if (game) game->set_input(input);
			scripts->set_input(input);
			if (game) game->pre_physics();
			if (chooser) (void)chooser->tick(input);
			scripts->pre_physics();
			acts->tick(input);
			if (game) game->move_characters();
			ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(std::chrono::nanoseconds{16'666'667}, scene, bus, context)));
			if (game) game->post_physics();
			scripts->post_physics({});
			acts->after_tick();
			for (const auto& error : scripts->runtime().take_errors()) errors_seen.push_back(error.located());
			for (auto& issue : scripts->take_issues()) issues_seen.push_back(std::move(issue));
		}
	}
	int play_until(const std::function<bool()>& met, int most = 900)
	{
		for (int n = 0; n <= most; ++n) {
			if (met()) return n;
			play();
		}
		return -1;
	}
	std::string text(EntityId id, const char* field)
	{
		const auto value = scripts->runtime().field(id, field);
		return value && std::holds_alternative<std::string>(*value) ? std::get<std::string>(*value) : std::string("<none>");
	}
	std::string errors()
	{
		std::string out;
		for (const auto& error : std::exchange(errors_seen, {})) out += (out.empty() ? "" : "\n") + error;
		return out;
	}
	// What is left of anybody's doings: empty when nobody is held and nothing is reserved.
	std::string left_over()
	{
		if (!acts->reservations().empty()) return "still reserved: " + acts->reservations().front().name;
		for (const auto& actor : acts->actors())
			if (actor.body.object || actor.hands.object) return "somebody still does " + actor.body.action + actor.hands.action;
		for (const EntityId person : game->characters())
			if (status(person).control != CharacterControl::Free) return "somebody is still held";
		return {};
	}
};

} // namespace

ENGINE_TEST(a_scripts_request_acts_in_its_tick)
{
	Scripted r;
	const EntityId desk = r.drawer("desk", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 2));
	r.listen(desk, "function S:tick()\n"
				   "\tlocal me = engine.game.controlled()\n"
				   "\tif engine.ticks() == 5 then\n"
				   "\t\tself.could = engine.interact.can(me, self.entity, 'open')\n"
				   "\t\tself.did, self.why, self.text = engine.interact.use(me, self.entity, 'open')\n"
				   "\t\tself.step = engine.interact.current(me).step\n"
				   "\tend\nend\n"
				   "function S:late_tick() if engine.ticks() == 5 then self.late = engine.interact.current(engine.game.controlled()).action end end");
	r.start();
	r.play(4);
	ENGINE_CHECK(r.idle());
	const float before = r.status().place.feet.z;
	r.play();
	ENGINE_CHECK(r.step() == Step::Approach);
	ENGINE_CHECK(r.status().place.feet.z < before); // The first step of the walk is of this very tick.
	ENGINE_CHECK_EQ(r.text(desk, "heard"), std::string("open begin Hero")); // And so is what is told of it.
	ENGINE_CHECK_EQ(r.text(desk, "step"), std::string("approach"));
	ENGINE_CHECK_EQ(r.text(desk, "late"), std::string("open"));
	for (const char* yes : {"could", "did"}) {
		const auto value = r.scripts->runtime().field(desk, yes);
		ENGINE_CHECK(value && *value == scripting::Value{true});
	}
	ENGINE_CHECK_EQ(r.text(desk, "why") + r.text(desk, "text"), std::string("<none><none>"));
	ENGINE_REQUIRE(r.play_until([&] { return r.idle(); }) >= 0);
	r.play();
	ENGINE_CHECK_EQ(r.text(desk, "heard"), std::string("open begin Hero; drawer closed>open; open end Hero"));
	ENGINE_CHECK_EQ(r.errors(), std::string());
	ENGINE_CHECK_EQ(r.left_over(), std::string());
}

ENGINE_TEST(what_a_script_asks_is_answered_in_every_step)
{
	Scripted r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0)), plaque = r.plaque("plaque", placed(0, 0, 0.5));
	r.person("Hero", placed(0, 0, -2));
	r.script(chair, "local S = { seen = '' }\n"
					"function S:start() self.me = engine.game.controlled() assert(engine.interact.find('chair') == self.entity and engine.interact.find('chiar') == nil and engine.interact.find('') == nil)\n"
					"\tassert(engine.interact.current(self.me) == nil and engine.interact.cancel(self.me) == false) engine.interact.use(self.me, self.entity, 'sit') end\n"
					"function S:late_tick()\n"
					"\tlocal now = engine.interact.current(self.me)\n"
					"\tlocal text = now and now.action .. '/' .. now.step .. '/' .. now.posture .. (now.leaving and '/leaving' or '') or 'nothing'\n"
					"\tif text ~= self.last then self.last = text self.seen = self.seen .. text .. ' ' end\n"
					"\tassert(not now or now.object == self.entity or now.object == engine.find('plaque'))\n"
					"end\n"
					"function S:on_interact(action, phase)\n"
					"\tif action == 'sit' and phase == 'loop' then assert(engine.interact.use(self.me, engine.find('plaque'), 'read'))\n"
					"\t\tself.body, self.hands = engine.interact.current(self.me, 'body').action, engine.interact.current(self.me, 'hands').action end\nend\n"
					"return S\n");
	r.listen(plaque, "function S:tick() if self.heard:find('read loop') and not self.done then self.done = engine.interact.cancel(engine.game.controlled()) end end");
	r.start();
	ENGINE_REQUIRE(r.play_until([&] { return r.text(plaque, "heard").ends_with("read end Hero"); }) >= 0);
	ENGINE_REQUIRE(r.play_until([&] { return r.idle(); }) >= 0);
	r.play(2);
	ENGINE_CHECK_EQ(r.errors(), std::string());
	ENGINE_CHECK_EQ(r.text(chair, "seen"),
		std::string("pull/approach/standing pull/align/standing pull/enter/standing sit/approach/standing sit/align/standing sit/enter/sitting "
					"read/enter/sitting read/loop/sitting read/leave/sitting/leaving sit/leave/sitting/leaving sit/leave/standing/leaving nothing "));
	ENGINE_CHECK_EQ(r.text(chair, "body") + ' ' + r.text(chair, "hands"), std::string("sit read"));
	ENGINE_CHECK_EQ(r.text(plaque, "heard"), std::string("read begin Hero; shown no>yes; read loop Hero; shown yes>no; read end Hero"));
	ENGINE_CHECK_EQ(r.left_over(), std::string());
}

ENGINE_TEST(refusals_are_answers_and_mistakes_say_what_would_work)
{
	Scripted r;
	const EntityId desk = r.drawer("desk", placed(0, 0, 0), true);
	r.sofa("sofa", placed(-4, 0, 0));
	r.box("Crate", placed(5, 0.5, 5), {0.5, 0.5, 0.5});
	Components unread;
	unread.interact = Room::uses("gone.object", "ghost");
	r.add("Ghost", placed(6, 0, 0), unread);
	r.person("Hero", placed(0, 0, 2));
	r.script(desk, "local S = {}\n"
				   "function S:tick()\n"
				   "\tif engine.ticks() ~= 2 then return end\n"
				   "\tlocal me, crate, i = engine.find('Hero'), engine.find('Crate'), engine.interact\n"
				   "\tlocal _, reason, text = i.use(me, self.entity, 'open')\n"
				   "\tself.refused = reason .. ': ' .. text\n"
				   "\tlocal function why(f, ...) local ok, message = pcall(f, ...) assert(not ok, 'no error') return (message:gsub('^.-%d+: ', '')) end\n"
				   "\tself.e1 = why(i.use, me, self.entity, 'opne')\n"
				   "\tself.e2 = why(i.can, me, crate, 'open')\n"
				   "\tself.e3 = why(i.use, crate, self.entity, 'open')\n"
				   "\tself.e4 = why(i.can, me, engine.find('Ghost'), 'open')\n"
				   "\tself.e5 = why(self.entity.object_state, self.entity, 'dor')\n"
				   "\tself.e6 = why(self.entity.set_object_state, self.entity, 'drawer', 'opened')\n"
				   "\tself.e7 = why(crate.object_state, crate, 'door')\n"
				   "\tself.e8 = why(i.current, me, 'feet')\n"
				   "\tself.e9 = why(i.held, me, 'middle')\n"
				   "\tself.e10 = why(i.suspend, '')\n"
				   "\tself.e11 = why(engine.find('sofa').object_state, engine.find('sofa'), 'x')\n"
				   "\tself.e12 = why(i.cancel, crate)\n"
				   "\tself.e13 = why(i.use, me, i.find('no such key'), 'open')\n"
				   "\tself.e14 = why(i.can, 'Hero', self.entity, 'open')\n"
				   "\tself.e15 = why(i.current)\n"
				   "end\nreturn S\n");
	r.start();
	r.play(3);
	ENGINE_CHECK_EQ(r.errors(), std::string());
	const auto is = [&](const char* field, const std::string& wanted) { ENGINE_CHECK_EQ(r.text(desk, field), wanted); };
	is("refused", "unavailable: It cannot be done now: 'open' needs lock unlocked, and it is locked");
	is("e1", "'desk' has no action 'opne'; its actions are open, close and try");
	is("e2", "'Crate' is not an interactive object: its entity needs an INTERACT record that names an .object file (docs/INTERACTIONS.md in the engine's folder, or the MCP guide's topic interactions)");
	is("e3", "'Crate' is no character that can do anything: give it a character_mover or player behavior, or pass engine.game.controlled()");
	is("e4", "the object file of 'Ghost' could not be read: the run's problems say why");
	is("e5", "'desk' has no state 'dor'; its states are drawer and lock");
	is("e6", "the state 'drawer' of 'desk' is never 'opened': it is closed or open");
	is("e7", "'Crate' is not an interactive object: its entity needs an INTERACT record that names an .object file (docs/INTERACTIONS.md in the engine's folder, or the MCP guide's topic interactions)");
	is("e8", "engine.interact.current takes \"body\" or \"hands\", or neither for what was begun last: 'feet' is not one");
	is("e9", "engine.interact.held takes \"left\" or \"right\", or neither for what was taken last: 'middle' is not one");
	is("e10", "engine.interact.suspend needs a reason, such as \"talking\": resume takes the same one back");
	is("e11", "'sofa' has no state 'x': its file has none");
	is("e13", "the object must be an entity, not nil: nothing has the name or the key it was looked up by, or it was left out");
	is("e14", "the actor must be an entity, not a string");
	is("e15", "the actor must be an entity, not nil: nothing has the name or the key it was looked up by, or it was left out");
	is("e12", "'Crate' is no character that can do anything: give it a character_mover or player behavior, or pass engine.game.controlled()");
	ENGINE_CHECK_EQ(r.left_over(), std::string());
}

ENGINE_TEST(a_script_sets_states_and_hears_of_every_change)
{
	Scripted r;
	const EntityId light = r.light_switch("switch", placed(0, 0, 0)), lamp = r.lamp("lamp", "switch", placed(2, 0, 0));
	const EntityId desk = r.drawer("desk", placed(-3, 0, 0), true);
	r.person("Hero", placed(0, 0, 3));
	r.listen(light, "function S:start() self.entity:set_object_state('light', 'on') self.now = self.entity:object_state('light') .. engine.find('lamp'):object_state('light') end");
	r.listen(lamp);
	r.listen(desk, "function S:start() self.entity:set_object_state('lock', 'unlocked', true) self.entity:set_object_state('lock', 'unlocked') end\n"
				   "function S:tick() if engine.ticks() == 3 then self.entity:set_object_state('drawer', 'open') end if engine.ticks() == 6 then self.entity:set_object_state('drawer', 'closed', true) end end");
	r.listen(r.hero, "function S:start() self.entity:set_object_state('hands', 'dirty') end");
	r.start();
	const EntityId tray = r.scene.children_of(desk)->front();
	r.play();
	ENGINE_CHECK_EQ(r.text(light, "now"), std::string("onon"));
	ENGINE_CHECK_EQ(r.text(light, "heard"), std::string("light off>on")); // In the tick it was made in.
	ENGINE_CHECK_EQ(r.text(lamp, "heard"), std::string("light off>on"));
	ENGINE_CHECK_EQ(r.text(desk, "heard"), std::string("lock locked>unlocked"));
	ENGINE_CHECK_EQ(r.text(r.hero, "heard"), std::string("hands clean>dirty"));
	const double shut = r.scene.view(tray)->transform().position.z;
	r.play(4);
	const double going = r.scene.view(tray)->transform().position.z;
	ENGINE_CHECK(going > shut && going < shut + 0.05); // It is on its way.
	r.play();
	ENGINE_CHECK_NEAR(r.scene.view(tray)->transform().position.z, shut, 1e-9); // At once.
	ENGINE_CHECK_EQ(r.text(desk, "heard"), std::string("lock locked>unlocked; drawer closed>open; drawer open>closed"));
	ENGINE_CHECK_EQ(r.errors(), std::string());
}

// Two that set each other for ever: one change each a tick, and the tick ends.
ENGINE_TEST(what_a_callback_changes_is_told_in_the_next_tick)
{
	Scripted r;
	const EntityId light = r.light_switch("switch", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 3));
	r.script(light, "local S = { n = 0 }\nfunction S:start() self.entity:set_object_state('light', 'on') end\n"
					"function S:on_object_state(name, value) self.n = self.n + 1 self.entity:set_object_state(name, value == 'on' and 'off' or 'on') end\nreturn S\n");
	r.start();
	r.play(10);
	const auto n = r.scripts->runtime().field(light, "n");
	ENGINE_CHECK(n && *n == scripting::Value{10.0});
	ENGINE_CHECK_EQ(r.errors(), std::string());
}

namespace {

// Somebody does something with a thing whose script does `deed` in the callback `when` ("sit begin"). Then everything is looked at.
void deed_in(const std::string& when, const std::string& deed, bool actor_stays, bool fails, bool chair_stays = true)
{
	Scripted r;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 4));
	const EntityId ann = r.person("Ann", placed(0, 0, -2));
	// Both are made of several entities, as in a real scene.
	const EntityId cushion = r.add("Button", placed(0, 0, 0), {}, r.add("Cushion", placed(0, 0.46, 0), {}, chair)), hat = r.add("Hat", placed(0, 1.7, 0), {}, ann);
	const EntityId mark = r.box("Mark", placed(9, 0.5, -9), {0.5, 0.5, 0.5}); // Goes up when the deed is done.
	r.script(chair, "local S = {}\n"
					"local function deed(self, actor) engine.find('Mark').position = Vec3(9, 3, -9) " + deed + " end\n"
					"function S:start() assert(engine.interact.use(engine.find('Ann'), self.entity, 'sit')) end\n"
					"function S:on_interact(action, phase, actor) if action .. ' ' .. phase == '" + when + "' then deed(self, actor) end end\n"
					"function S:on_object_state(name, value) if name .. ' ' .. value == '" + when + "' then deed(self, engine.find('Ann')) end end\n"
					"return S\n");
	// An instance that has failed is not run again, so somebody else asks her to get up.
	r.script(r.box("Keeper", placed(9, 0.5, 9), {0.5, 0.5, 0.5}), "local S = {}\nfunction S:tick() local ann = engine.find('Ann') if engine.ticks() == 400 and ann then engine.interact.cancel(ann) end end\nreturn S\n");
	r.start();
	r.play(800);
	const std::string errors = r.errors(), left = r.left_over();
	const auto wrong = [&](const std::string& what) { engine::test::report_failure(__FILE__, __LINE__, "'" + deed + "' in " + when + ": " + what); };
	if (errors.empty() == fails) wrong(fails ? "no error" : errors);
	if (!left.empty()) wrong(left);
	if (r.scene.view(mark)->transform().position.y != 3) wrong("it never came to that");
	if (r.scene.contains(ann) != actor_stays || r.scene.contains(hat) != actor_stays) wrong("Ann");
	if (r.scene.contains(chair) != chair_stays || r.scene.contains(cushion) != chair_stays) wrong("the chair");
	for (const auto& issue : r.issues_seen) wrong(issue);
	if (actor_stays && !r.wrong(ann).empty()) wrong(r.wrong(ann));
	// And whoever comes next can use what is there.
	if (r.scene.contains(chair)) {
		if (r.acts->state(chair, "spot") == "near") wrong("the chair stayed drawn up");
		if (const auto next = r.acts->can(r.hero, chair, "sit"); !next && next.refusal != InteractionRefusal::NoRoom) wrong("the next one: " + next.text);
	}
}
constexpr const char* moments[] = {"pull begin", "spot out", "pull end", "sit begin", "spot near", "sit loop", "sit end"};

} // namespace

ENGINE_TEST(a_script_that_errors_in_a_callback_leaves_nobody_held)
{
	for (const char* when : moments) deed_in(when, "error('on purpose')", true, true);
}
ENGINE_TEST(a_thing_destroyed_by_its_own_callback_leaves_nobody_held)
{
	for (const char* when : moments) deed_in(when, "self.entity:destroy()", true, false, false);
}
ENGINE_TEST(a_character_destroyed_in_a_callback_leaves_nothing_reserved)
{
	for (const char* when : moments) deed_in(when, "if actor then actor:destroy() end", false, false);
}
ENGINE_TEST(a_callback_that_cancels_or_asks_again_leaves_nobody_held)
{
	for (const char* when : moments) {
		deed_in(when, "engine.interact.cancel(actor)", true, false);
		deed_in(when, "if engine.ticks() < 300 then engine.interact.use(actor, self.entity, 'push') engine.interact.use(actor, self.entity, 'sit') end", true, false);
		deed_in(when, "engine.find('Ann'):destroy() self.entity:destroy()", false, false, false);
	}
}

// What is destroyed in tick() has gone before the flow looks at it; the character is let go in that same tick or steps to where it can be.
ENGINE_TEST(what_is_destroyed_in_tick_is_let_go)
{
	for (const bool person : {false, true})
		for (const int at : {5, 40, 90, 150, 250, 350}) {
			Scripted r;
			const EntityId chair = r.chair("chair", placed(0, 0, 0));
			const EntityId keeper = r.box("Keeper", placed(9, 0.5, 9), {0.5, 0.5, 0.5});
			r.person("Hero", placed(0, 0, 4));
			const EntityId ann = r.person("Ann", placed(0, 0, -2));
			r.add("Cushion", placed(0, 0.46, 0), {}, chair);
			r.add("Hat", placed(0, 1.7, 0), {}, ann);
			r.script(keeper, "local S = {}\nfunction S:tick()\n"
							 "\tif engine.ticks() == 1 then engine.interact.use(engine.find('Ann'), engine.find('chair'), 'sit') end\n"
							 "\tif engine.ticks() == " + std::to_string(at) + " then engine.find('" + (person ? "Ann" : "chair") + "'):destroy()\n"
							 "\t\tassert(engine.interact.find('chair') == nil or " + (person ? "true" : "false") + ") end\n"
							 "end\nreturn S\n");
			r.start();
			r.play(at);
			if (person) ENGINE_CHECK_EQ(r.left_over(), std::string()); // At the end of the very tick.
			r.play(200);
			ENGINE_CHECK_EQ(r.left_over(), std::string());
			ENGINE_CHECK_EQ(r.errors(), std::string());
			ENGINE_CHECK(r.issues_seen.empty());
			ENGINE_CHECK(r.scene.contains(person ? chair : ann));
			ENGINE_CHECK(!r.scene.contains(person ? ann : chair));
		}
}

// What somebody carries is a child of theirs, and yet not part of them: it is laid down, unless it is destroyed too.
ENGINE_TEST(what_a_destroyed_character_carried_is_laid_down)
{
	for (const bool both : {false, true}) {
		Scripted r;
		r.files["cup.object"] = "ENGINE_OBJECT 1\nname \"Cup\"\nsize 0.08 0.1 0.08\ncarry hand at 0 0 0\naction take \"Take\"\n  kind take\n  when self free\n  uses hands\n  enter reach\n  take any at touch\n";
		Components c;
		c.interact = Room::uses("cup.object", "cup");
		const EntityId cup = r.add("Cup", placed(0, 0.9, -1.2), c);
		r.person("Hero", placed(0, 0, 4));
		const EntityId ann = r.person("Ann", placed(0, 0, -2)), hat = r.add("Hat", placed(0, 1.7, 0), {}, ann);
		const EntityId keeper = r.box("Keeper", placed(9, 0.5, 9), {0.5, 0.5, 0.5});
		r.script(keeper, std::string("local S = {}\nfunction S:tick() if engine.ticks() == 3 then local cup = engine.find('Cup') engine.find('Ann'):destroy() ") +
						 (both ? "cup:destroy() " : "") + "self.now = tostring(cup.valid) end end\nreturn S\n");
		r.start();
		r.play();
		ENGINE_REQUIRE(r.acts->hold(ann, cup, 0));
		ENGINE_CHECK(r.scene.parent_of(cup) == ann);
		r.play(5);
		ENGINE_CHECK_EQ(r.errors(), std::string());
		ENGINE_CHECK(r.issues_seen.empty());
		ENGINE_CHECK_EQ(r.text(keeper, "now"), std::string(both ? "false" : "true"));
		ENGINE_CHECK(!r.scene.contains(ann) && !r.scene.contains(hat));
		ENGINE_CHECK_EQ(r.scene.contains(cup), !both);
		if (!both) {
			ENGINE_CHECK(r.scene.parent_of(cup) == EntityId{0});
			ENGINE_CHECK(r.scene.view(cup)->transform().position.y < 0.2);
			ENGINE_CHECK(static_cast<bool>(r.acts->can(r.hero, cup, "take")));
		}
		ENGINE_CHECK_EQ(r.left_over(), std::string());
	}
}

// Stopped in the callback, and the tick given up there, as Stop does it: the rest of the run goes on without anybody held.
ENGINE_TEST(a_script_stopped_in_a_callback_leaves_nobody_held)
{
	for (const bool give_up : {false, true}) {
		Scripted r;
		const EntityId chair = r.chair("chair", placed(0, 0, 0));
		r.person("Hero", placed(0, 0, -2));
		r.script(chair, "local S = { n = 0 }\n"
						"function S:start() engine.interact.use(engine.game.controlled(), self.entity, 'sit') end\n"
						"function S:on_interact(action, phase, actor)\n"
						"\tself.n = self.n + 1\n"
						"\tif action == 'sit' and phase == 'loop' then engine.interact.cancel(actor) end\n"
						"end\nreturn S\n");
		int stops = 0;
		bool held_then = false;
		ScriptDebugger* at = nullptr;
		ScriptDebugger debugger([&](const DebugStop&) {
			++stops;
			const auto action = at->value(0, "action"), phase = at->value(0, "phase"); // They can be read.
			ENGINE_CHECK(static_cast<bool>(action) && static_cast<bool>(phase));
			held_then = held_then || !r.acts->reservations().empty();
			if (give_up && stops == 4) r.scripts->runtime().abort_calls(); // At "sit loop": the cancel is not reached.
			at->resume(Resume::Continue);
		});
		at = &debugger;
		debugger.set_breakpoints("/Game/Scripts/S" + std::to_string(chair), {4});
		r.start(&debugger);
		r.play_until([&] { return stops == 4; });
		ENGINE_CHECK(held_then);
		if (give_up) {
			r.scripts->stop(); // Ends the run cleanly, from an aborted tick.
			ENGINE_CHECK(r.acts->cancel(r.hero));
			for (int n = 0; n < 400; ++n) r.tick();
		} else {
			r.play(400);
			ENGINE_CHECK_EQ(stops, 5); // pull begin and end, sit begin, loop and end.
		}
		ENGINE_CHECK_EQ(r.left_over(), std::string());
		ENGINE_CHECK_EQ(r.errors(), std::string());
		debugger.attach(nullptr);
	}
}

ENGINE_TEST(a_tick_over_its_budget_tells_later_and_loses_nothing)
{
	Scripted r;
	r.limits.instructions_per_tick = 60'000;
	r.limits.instructions_per_call = 50'000;
	const EntityId chair = r.chair("chair", placed(0, 0, 0));
	const EntityId hog = r.box("Hog", placed(9, 0.5, 9), {0.5, 0.5, 0.5});
	r.person("Hero", placed(0, 0, -2));
	r.listen(chair, "function S:start() engine.interact.use(engine.game.controlled(), self.entity, 'sit') end");
	r.script(hog, "local S = {}\nfunction S:tick() if engine.ticks() % 2 == 0 then for i = 1, 1e9 do end end end\nfunction S:late_tick() end\nreturn S\n");
	r.limits.instructions_per_tick = 45'000; // Its call alone spends it.
	r.start();
	r.play(400);
	ENGINE_CHECK_EQ(r.text(chair, "heard"), std::string("pull begin Hero; spot tucked>out; pull end Hero; sit begin Hero; spot out>near; sit loop Hero"));
}

ENGINE_TEST(the_choice_is_read_and_suspended_by_scripts)
{
	Scripted r;
	const EntityId desk = r.drawer("desk", placed(0, 0, 0));
	r.person("Hero", placed(0, 0, 0.9, 180));
	r.script(desk, "local S = {}\nfunction S:tick()\n"
				   "\tlocal t, i = engine.ticks(), engine.interact\n"
				   "\tif t == 30 then self.first = i.target() and i.target().name or 'none' i.suspend('talking') i.suspend('menu')\n"
				   "\telseif t == 32 then self.off = i.target() and i.target().name or 'none' i.resume('talking')\n"
				   "\telseif t == 34 then self.still = i.target() and i.target().name or 'none' i.resume('menu') i.resume('menu')\n"
				   "\telseif t == 60 then self.back = i.target() and i.target().name or 'none' end\n"
				   "end\nreturn S\n");
	r.start();
	r.play(60);
	ENGINE_CHECK_EQ(r.errors(), std::string());
	ENGINE_CHECK_EQ(r.text(desk, "first") + ' ' + r.text(desk, "off") + ' ' + r.text(desk, "still") + ' ' + r.text(desk, "back"), std::string("desk none none desk"));
}

ENGINE_TEST(what_is_in_a_hand_can_be_asked)
{
	Scripted r;
	r.files["cup.object"] = "ENGINE_OBJECT 1\nname \"Cup\"\nsize 0.08 0.1 0.08\ncarry hand at 0 0 0\naction take \"Take\"\n  kind take\n  when self free\n  uses hands\n  enter reach\n  take any at touch\n";
	Components cup;
	cup.interact = Room::uses("cup.object", "red");
	const EntityId red = r.add("Red", placed(0, 0.9, 1.2), cup);
	cup.interact = Room::uses("cup.object", "blue");
	const EntityId blue = r.add("Blue", placed(0.2, 0.9, 1.2), cup);
	r.person("Hero", placed(0, 0, 2, 180));
	r.script(red, "local S = {}\nfunction S:tick()\n\tlocal me, i = engine.game.controlled(), engine.interact\n"
				  "\tlocal function n(e) return e and e.name or '-' end\n"
				  "\tself.now = n(i.held(me)) .. n(i.held(me, 'left')) .. n(i.held(me, 'right'))\n"
				  "\tif engine.ticks() == 3 then self.entity:destroy() self.gone = n(i.held(me)) .. n(i.held(me, 'left')) end\nend\nreturn S\n");
	r.start();
	r.play();
	ENGINE_CHECK_EQ(r.text(red, "now"), std::string("---"));
	ENGINE_REQUIRE(r.acts->hold(r.hero, blue, 1));
	ENGINE_REQUIRE(r.acts->hold(r.hero, red, 0));
	r.play();
	ENGINE_CHECK_EQ(r.text(red, "now"), std::string("RedRedBlue"));
	r.play();
	ENGINE_CHECK_EQ(r.errors(), std::string());
	ENGINE_CHECK(!r.scene.contains(red));
	const auto holding = r.who().holding;
	ENGINE_CHECK_EQ(holding[0], EntityId{0});
	ENGINE_CHECK_EQ(holding[1], blue);
}

ENGINE_TEST(a_scene_without_things_answers_with_nothing)
{
	script_test::World w;
	w.floor();
	w.rules();
	Components hero;
	hero.body = Room::kinematic();
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.3;
	capsule.half_height = 0.6;
	capsule.center = {0, 0.9, 0};
	hero.colliders = {capsule};
	hero.behaviors = {{"character_mover", {}}};
	w.script("Hero", "local S = {}\nfunction S:start()\n\tlocal me, i = self.entity, engine.interact\n"
					 "\ti.suspend('x') i.resume('x')\n"
					 "\tassert(i.target() == nil and i.find('chair') == nil and i.held(me) == nil and i.current(me) == nil and i.cancel(me) == false)\n"
					 "\tlocal ok, why = pcall(i.use, me, me, 'sit')\n\tself.why = why\n\tself.fine = true\nend\nreturn S\n");
	const EntityId id = w.add("Hero", placed(0, 0, 0), script_test::World::scripted("Hero", {}, hero));
	w.begin();
	w.tick();
	const auto errors = w.errors();
	ENGINE_CHECK(errors.empty());
	if (!errors.empty()) std::fprintf(stderr, "%s\n", errors[0].located().c_str());
	ENGINE_CHECK(w.flag(id, "fine"));
	ENGINE_CHECK(w.text(id, "why").find("'Hero' is not an interactive object") != std::string::npos);
}

// Made and used in the same tick, and one that was moved in it stands where it was put.
ENGINE_TEST(what_a_script_makes_can_be_used_in_that_tick)
{
	Scripted r;
	const EntityId desk = r.drawer("desk", placed(9, 0, 9));
	r.person("Hero", placed(0, 0, 2));
	r.script(desk, "local S = {}\nfunction S:tick()\n\tif engine.ticks() ~= 3 then return end\n"
				   "\tlocal copy = engine.spawn(self.entity, Vec3(0, 0, 0), Quat())\n"
				   "\tself.state = copy:object_state('drawer')\n"
				   "\tself.ok, self.why, self.text = engine.interact.use(engine.game.controlled(), copy, 'open')\n"
				   "\tself.found = engine.interact.find('desk') == self.entity and engine.interact.find('desk_1') == nil\n"
				   "\tself.copy = copy\nend\nreturn S\n");
	r.start();
	r.play(4);
	ENGINE_CHECK_EQ(r.errors(), std::string());
	ENGINE_CHECK_EQ(r.text(desk, "state"), std::string("closed"));
	ENGINE_CHECK_EQ(r.text(desk, "text"), std::string("<none>"));
	ENGINE_CHECK_EQ(r.who().body.action, std::string("open"));
	ENGINE_REQUIRE(r.play_until([&] { return r.idle(); }) >= 0);
}

// What this tick's scripts have moved and removed already counts for what they ask then.
ENGINE_TEST(what_a_script_asks_goes_by_what_it_has_just_changed)
{
	Scripted r;
	const EntityId desk = r.drawer("desk", placed(0, 0, 0));
	r.box("Crate", placed(5, 0.5, 5), {0.5, 0.5, 0.5});
	r.chair("chair", placed(-3, 0, 0));
	r.person("Hero", placed(0, 0, 3));
	r.script(desk, "local S = {}\nfunction S:tick()\n\tif engine.ticks() ~= 3 then return end\n"
				   "\tlocal me, i = engine.game.controlled(), engine.interact\n"
				   "\tself.before = tostring((i.can(me, self.entity, 'open')))\n"
				   "\tengine.find('Crate').position = Vec3(0, 0.5, 0.8)\n" // Where one stands to open it.
				   "\tself.after = tostring((i.can(me, self.entity, 'open')))\n"
				   "\tlocal chair = engine.find('chair')\n\tchair:destroy()\n"
				   "\tself.gone = tostring(i.find('chair')) .. tostring((pcall(i.use, me, chair, 'sit')))\n"
				   "end\nreturn S\n");
	r.start();
	r.play(4);
	ENGINE_CHECK_EQ(r.errors(), std::string());
	ENGINE_CHECK_EQ(r.text(desk, "before") + ' ' + r.text(desk, "after"), std::string("true false"));
	ENGINE_CHECK_EQ(r.text(desk, "gone"), std::string("nilfalse"));
}

// The same scripts and requests give the same run, tick by tick.
ENGINE_TEST(scripted_interactions_repeat)
{
	const auto run = [] {
		Scripted r;
		const EntityId chair = r.chair("chair", placed(0, 0, 0)), desk = r.drawer("desk", placed(3, 0, 0));
		r.person("Hero", placed(0, 0, 4));
		r.person("Ann", placed(0, 0, -2));
		const char* wander = "function S:tick()\n\tif engine.ticks() % 97 == 1 then\n\t\tlocal who = engine.find(math.random(2) == 1 and 'Hero' or 'Ann')\n"
							 "\t\tif math.random(4) == 1 then engine.interact.cancel(who) else engine.interact.use(who, self.entity, self.acts[math.random(2)]) end\n\tend\nend\nS.acts = ";
		r.listen(chair, wander + std::string("{'sit', 'push'}"));
		r.listen(desk, wander + std::string("{'open', 'close'}"));
		r.start();
		r.play(3000);
		std::string out = r.errors() + r.text(chair, "heard") + '|' + r.text(desk, "heard");
		for (const EntityId who : r.game->characters()) {
			const auto feet = r.status(who).place.feet;
			char place[96];
			std::snprintf(place, sizeof place, "|%a %a %a", double(feet.x), double(feet.y), double(feet.z));
			out += place;
		}
		return out;
	};
	const std::string first = run();
	ENGINE_CHECK_EQ(run(), first);
	ENGINE_CHECK(first.find("sit loop") != std::string::npos && first.find("open end") != std::string::npos);
}
