// Stopping a run in a script, without a window (Milestone 13, slice 3c; docs/MILESTONE_13_PLAN.md, 2.3): the tick on its own
// stack, what a stopped editor allows and what it refuses, what comes after the tick, how a stopped run ends, and
// breakpoints judged by the text that runs. Real EditorSession, scenes, Box3D, Lua, MCP tools; the last cases start the real
// editor with --hidden, whose window is never shown.
#include "engine/test/test.h"

#include "child_process.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RemoteTools.hpp>
#include <engine/editor/ScriptDebugView.hpp>
#include <engine/editor/TickFiber.hpp>
#include <engine/player/headless.h>
#include <engine/remote/pipe.h>
#include <engine/scripting/script_world.h>

#include <xmmintrin.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

using namespace engine;
using namespace engine::editor;
using namespace std::chrono_literals;
using remote::Json;
using scripting::Resume;
using scripting::StopReason;
using Went = EditorSession::ScriptWent;
namespace fs = std::filesystem;

namespace {

const fs::path sample = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter";
const fs::path third_person = fs::path(GAMEENGINE_TEST_SAMPLES_DIR).parent_path() / "Templates" / "ThirdPerson" / "Project";

bool mentions(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

std::string read_file(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

void write_file(const fs::path& file, const std::string& text)
{
	std::error_code none;
	const auto before = fs::last_write_time(file, none);
	{
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << text;
	}
	if (!none && fs::last_write_time(file) == before) fs::last_write_time(file, before + 1s);
}

// A project of its own in the temporary folder, gone when it ends.
struct Folder {
	fs::path path;
	Folder()
	{
		static int made = 0;
		path = fs::temp_directory_path() / ("editor_debug_tests_" + std::to_string(remote::current_process_id()) + "_" + std::to_string(++made));
		fs::remove_all(path);
		fs::create_directories(path / "Assets" / "Scripts");
	}
	~Folder()
	{
		std::error_code ignored;
		fs::remove_all(path, ignored);
	}
};

// The script most cases run: line 5 is in every tick.
const std::string counter = R"lua(local S = { properties = { hp = 7 } }
function S:start() self.count = 0 end
function S:tick(dt)
	local before = self.count
	self.count = self.count + 1
	self.hp = before
end
function S:late_tick() self.late = (self.late or 0) + 1 end
function S:on_stop() print('stopped at ' .. self.count) end
return S
)lua";

struct Game {
	Folder folder;
	EditorSession s;
	explicit Game(const std::map<std::string, std::string>& scripts = {{"S", counter}})
	{
		for (const auto& [name, text] : scripts) write_file(file(name), text);
		ENGINE_REQUIRE(s.open_project(folder.path));
	}
	fs::path file(const std::string& name) const { return folder.path / "Assets" / "Scripts" / (name + ".lua"); }
	assets::AssetId script(const std::string& name) const
	{
		for (const auto& meta : s.assets())
			if (meta.path == "Scripts/" + name + ".lua") return meta.id;
		ENGINE_REQUIRE(false);
		return {};
	}
	EntityId add(const std::string& name, const std::string& script_name = "S", Components components = {})
	{
		const auto made = s.execute(commands::CreateEntity{name, {}, 0, 0, std::move(components)});
		ENGINE_REQUIRE(made);
		const auto id = made.value().created.front();
		ENGINE_REQUIRE(s.assign_script(id, script(script_name)));
		return id;
	}
	void at(int line, const std::string& name = "S", std::string condition = {})
	{
		ENGINE_REQUIRE(s.set_script_breakpoints("/Game/Scripts/" + name, {{line, std::move(condition)}}));
	}
	void no_breakpoints() { s.clear_script_breakpoints(); }
	void tick(int count = 1)
	{
		for (int i = 0; i < count; ++i) s.update(EditorSession::fixed_step);
	}
	// Plays until a script stops.
	void play_to_stop()
	{
		ENGINE_REQUIRE(s.play());
		for (int i = 0; i < 10 && !s.script_stop(); ++i) tick();
		ENGINE_REQUIRE(s.script_stop() != nullptr);
	}
	Went go_on(Resume how = Resume::Continue)
	{
		const auto went = s.continue_script(how);
		ENGINE_REQUIRE(went);
		return went.value();
	}
	double number(EntityId id, const char* field) const
	{
		const auto value = s.script_field(id, field);
		ENGINE_REQUIRE(value && std::holds_alternative<double>(*value));
		return std::get<double>(*value);
	}
	std::string output()
	{
		std::string all;
		for (const auto& line : s.take_script_output()) all += line.text + "\n";
		return all;
	}
	std::string errors()
	{
		std::string all;
		for (const auto& error : s.take_script_errors()) all += error.message + "\n";
		return all;
	}
};

std::string state_of(const EditorSession& s)
{
	remote::JsonWriter w;
	player::StateSource source;
	source.tick = s.runtime_ticks();
	const auto scene = s.play_scene();
	source.scene = scene;
	source.screen = "playing";
	source.run = s.play_session();
	source.script_error_count = s.script_errors_since_play();
	source.recent_script_errors = &s.recent_script_errors();
	const std::set<std::string> problems(s.asset_problems().begin(), s.asset_problems().end());
	source.content_problems = &problems;
	source.field = [&](EntityId id, std::string_view name) { return s.script_field(id, name); };
	player::write_state(w, source);
	return std::string(w.text());
}

struct FakeHost final : RemoteHost {
	std::string said; // To the Message Log, a line each.
	int stops_logged = 0;
	const CommandRegistry* commands = nullptr;
	const MessageLog* messages() const override { return nullptr; }
	const CommandRegistry* registry() const override { return commands; }
	bool busy() const override { return false; }
	void log(Severity, std::string text, LogLink) override { said += text + "\n"; }
	void document_changed(const fs::path&) override {}
	void stop_logged() override { ++stops_logged; }
};

struct Tools {
	FakeHost host;
	RemoteTools tools;
	explicit Tools(EditorSession& s) : tools(s, host) {}
	// The answer's text, marked when it is an error.
	std::string call(std::string_view tool, std::string_view arguments = "{}")
	{
		const auto args = remote::parse_json(arguments);
		ENGINE_REQUIRE(args);
		const auto result = tools.call(tool, args.value());
		ENGINE_REQUIRE(!result.content.empty());
		return (result.is_error ? "! " : "") + result.content[0].text;
	}
	// The same, which must be no error, read.
	Json json(std::string_view tool, std::string_view arguments = "{}")
	{
		const auto text = call(tool, arguments);
		if (text.starts_with("! ")) test::report_failure(__FILE__, __LINE__, std::string(tool) + ": " + text);
		auto value = remote::parse_json(text);
		ENGINE_REQUIRE(value);
		return value.value();
	}
};

// A member by its keys, a number being a place in a list: at(answer, "scripts", 0, "breakpoints"). Null when it is not there.
Json at(const Json& value) { return value; }
template <class Key, class... Rest>
Json at(const Json& value, Key key, Rest... rest)
{
	if constexpr (std::is_integral_v<Key>) return std::size_t(key) < value.size() ? at(value[std::size_t(key)], rest...) : Json();
	else {
		const Json* found = value.find(key);
		return found ? at(*found, rest...) : Json();
	}
}
// A copy: ENGINE_CHECK_EQ only holds a reference, and at() gives a temporary.
std::string str(const Json& value) { return value.as_string(); }
// The value of that name in a page.
Json named(const Json& values, std::string_view name)
{
	for (const auto& value : values.items())
		if (value.find("name")->as_string() == name) return value;
	return {};
}

} // namespace

// ---- The stack a tick runs on ----

ENGINE_TEST(work_stops_half_way_and_goes_on)
{
	TickFiber fiber;
	ENGINE_REQUIRE(fiber.prepare());
	ENGINE_REQUIRE(fiber.prepare()); // Once is enough.
	std::vector<int> seen;
	ENGINE_CHECK(!fiber.run([&] {
		ENGINE_CHECK(fiber.inside());
		seen.push_back(1);
		fiber.stop();
		seen.push_back(3);
		fiber.stop();
		seen.push_back(5);
	}));
	ENGINE_CHECK(fiber.stopped() && !fiber.inside());
	seen.push_back(2);
	ENGINE_CHECK(!fiber.go_on());
	seen.push_back(4);
	ENGINE_CHECK(fiber.go_on());
	ENGINE_CHECK(!fiber.stopped() && !fiber.inside());
	ENGINE_CHECK((seen == std::vector<int>{1, 2, 3, 4, 5}));
	// Again on the same stack, ended without a stop.
	ENGINE_CHECK(fiber.run([&] { seen.clear(); }));
	ENGINE_CHECK(seen.empty());
}

ENGINE_TEST(what_the_work_throws_comes_out_where_it_was_called)
{
	TickFiber fiber;
	ENGINE_REQUIRE(fiber.prepare());
	const auto thrown = [](const std::function<void()>& call) -> std::string {
		try {
			call();
		} catch (const std::runtime_error& e) {
			return e.what();
		}
		return "nothing";
	};
	ENGINE_CHECK_EQ(thrown([&] { fiber.run([] { throw std::runtime_error("at once"); }); }), std::string("at once"));
	ENGINE_CHECK(!fiber.run([&] {
		fiber.stop();
		throw std::runtime_error("later");
	}));
	ENGINE_CHECK_EQ(thrown([&] { fiber.go_on(); }), std::string("later"));
	ENGINE_CHECK(fiber.run([] {})); // It can be used as before.
}

ENGINE_TEST(the_work_calculates_in_its_callers_floating_point_mode)
{
	TickFiber fiber;
	ENGINE_REQUIRE(fiber.prepare());
	const unsigned mine = _mm_getcsr();
	const unsigned flags = 0x3f; // What happened, not how to calculate.
	const auto mode = [&] {
		unsigned seen = 0, after = 0;
		ENGINE_CHECK(!fiber.run([&] {
			seen = _mm_getcsr();
			fiber.stop();
			after = _mm_getcsr();
		}));
		ENGINE_CHECK(fiber.go_on());
		ENGINE_CHECK_EQ(after & ~flags, seen & ~flags);
		return seen & ~flags;
	};
	ENGINE_CHECK_EQ(mode(), mine & ~flags);
	// Tiny numbers to zero, as a renderer's or a driver's code may leave the thread; and back. Each tick asks again.
	_mm_setcsr(mine | 0x8040);
	const auto flushing = mode();
	_mm_setcsr(mine);
	ENGINE_CHECK_EQ(flushing, (mine | 0x8040) & ~flags);
	ENGINE_CHECK_EQ(mode(), mine & ~flags);
}

// ---- Stopping and going on ----

ENGINE_TEST(a_breakpoint_stops_the_run_and_the_editor_goes_on)
{
	Game g;
	const auto a = g.add("A");
	g.at(5);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string());
	g.play_to_stop();
	const auto stop = *g.s.script_stop();
	ENGINE_CHECK(stop.reason == StopReason::Breakpoint);
	ENGINE_CHECK_EQ(stop.script, std::string("/Game/Scripts/S"));
	ENGINE_CHECK_EQ(stop.line, 5);
	ENGINE_CHECK_EQ(stop.entity, a);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
	ENGINE_CHECK(g.s.play_state() == PlayState::Playing);
	const auto ticks = g.s.runtime_ticks();
	// The editor's own loop goes on; the run stands still.
	const auto before = state_of(g.s);
	for (int i = 0; i < 300; ++i) { // Past the frames after which unused assets go.
		g.tick();
		ENGINE_REQUIRE(g.s.frame(1.5));
	}
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), ticks);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
	ENGINE_CHECK_EQ(state_of(g.s), before);
	// The next line's stop is the same callback's; then the tick's end.
	ENGINE_CHECK(g.go_on(Resume::Over) == Went::Stopped);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:6"));
	ENGINE_CHECK(g.s.script_stop()->reason == StopReason::Step);
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	ENGINE_CHECK_EQ(g.number(a, "count"), 1.0);
	ENGINE_CHECK_EQ(g.number(a, "late"), 1.0); // The rest of the tick ran.
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	g.tick(3);
	ENGINE_CHECK_EQ(g.number(a, "count"), 5.0);
	ENGINE_CHECK_EQ(g.errors(), std::string());
	ENGINE_CHECK(!g.s.continue_script(Resume::Continue)); // Nothing is stopped.
	ENGINE_CHECK(!g.s.continue_script(Resume::Abort));
}

// Read from the loop's stack while the script's is another one: its functions, values and fields.
ENGINE_TEST(a_stopped_script_is_read_from_the_loops_stack)
{
	Game g;
	const auto a = g.add("A"), b = g.add("B");
	g.at(6);
	g.play_to_stop();
	const auto& debugger = g.s.script_debugger();
	const auto stack = debugger.stack();
	ENGINE_REQUIRE(stack);
	ENGINE_REQUIRE(!stack.value().frames.empty());
	ENGINE_CHECK_EQ(stack.value().frames.front().line, 6);
	const auto locals = debugger.children(0);
	ENGINE_REQUIRE(locals);
	std::string names;
	for (const auto& child : locals.value().values) names += child.name + " ";
	ENGINE_CHECK(mentions(names, "self") && mentions(names, "dt") && mentions(names, "before"));
	const auto count = debugger.value(0, "self.count");
	ENGINE_REQUIRE(count);
	ENGINE_CHECK_EQ(count.value().text, std::string("1"));
	// As the Inspector and game_state read: A has run the line before, B has not begun.
	ENGINE_CHECK_EQ(g.number(a, "count"), 1.0);
	ENGINE_CHECK_EQ(g.number(b, "count"), 0.0);
	ENGINE_CHECK_EQ(g.number(b, "hp"), 7.0);
	ENGINE_CHECK(!g.s.script_field(a, "nothing"));
	ENGINE_CHECK(mentions(state_of(g.s), "\"hp\""));
	g.no_breakpoints();
	(void)g.go_on();
	ENGINE_CHECK(!debugger.stack());
	ENGINE_CHECK_EQ(g.number(b, "count"), 1.0);
}

ENGINE_TEST(a_step_that_reaches_the_ticks_end_pauses_the_game)
{
	Game g;
	const auto a = g.add("A");
	g.at(6);
	g.play_to_stop();
	g.no_breakpoints();
	// The end of tick(), then late_tick(), then nothing more: "tick finished".
	int steps = 0;
	auto went = Went::Stopped;
	while (went == Went::Stopped && ++steps < 20) went = g.go_on(Resume::Over);
	ENGINE_CHECK(went == Went::TickFinished);
	ENGINE_CHECK(g.s.play_state() == PlayState::Paused);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{1});
	ENGINE_CHECK_EQ(g.number(a, "late"), 1.0);
	// The step is over: a paused game's next tick stops for it no more...
	ENGINE_REQUIRE(g.s.step());
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{2});
	// ...but a step asked for begins the next tick, up to its first line.
	ENGINE_CHECK(g.go_on(Resume::Into) == Went::Stopped);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:4"));
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{3});
	ENGINE_CHECK(g.go_on() == Went::TickFinished); // It was being stepped.
	ENGINE_CHECK(g.s.play_state() == PlayState::Paused);
	ENGINE_REQUIRE(g.s.play());
	ENGINE_CHECK(!g.s.continue_script(Resume::Over)); // Of a game that plays, only a break can stop it.
	g.tick(2);
	ENGINE_CHECK_EQ(g.number(a, "count"), 5.0);
}

ENGINE_TEST(a_break_stops_at_the_next_line_of_any_script)
{
	Game g;
	g.add("A");
	ENGINE_CHECK(!g.s.break_script()); // Nothing runs.
	ENGINE_REQUIRE(g.s.play());
	g.tick(2);
	ENGINE_REQUIRE(g.s.break_script());
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:4"));
	ENGINE_CHECK(g.s.script_stop()->reason == StopReason::Break);
	const auto again = g.s.break_script();
	ENGINE_REQUIRE(!again);
	ENGINE_CHECK_EQ(again.error().message, std::string("stopped at S:4; continue or stop first"));
	g.s.pause_when_finished();
	ENGINE_CHECK(g.go_on() == Went::TickFinished);
	ENGINE_CHECK(g.s.play_state() == PlayState::Paused);
	// Paused while a break waits: the tick it is stepped by stops.
	ENGINE_REQUIRE(g.s.break_script());
	ENGINE_REQUIRE(g.s.step());
	ENGINE_CHECK(g.s.script_stop() != nullptr);
}

ENGINE_TEST(errors_stop_only_when_asked_to)
{
	Game g({{"S", "local S = {}\nfunction S:tick()\n\tlocal gone = nil\n\tself.x = gone.y\nend\nreturn S\n"}});
	g.add("A");
	ENGINE_REQUIRE(g.s.play());
	g.tick();
	ENGINE_CHECK(g.s.script_stop() == nullptr); // Off at first.
	ENGINE_CHECK(mentions(g.errors(), "gone"));
	g.s.set_break_on_script_error(true);
	ENGINE_REQUIRE(g.s.restart());
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK(g.s.script_stop()->reason == StopReason::Error);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:4"));
	ENGINE_CHECK(mentions(g.s.script_stop()->message, "gone"));
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK(mentions(g.errors(), "gone")); // Reported as ever.
}

// ---- The table of 2.3, while stopped, row by row ----

ENGINE_TEST(while_stopped_reading_selecting_frames_and_checks_are_allowed)
{
	Game g;
	const auto a = g.add("A"), b = g.add("B");
	g.at(5);
	g.play_to_stop();
	const auto before = state_of(g.s);
	const auto tagged = [&] { return g.s.scene().ecs().native().count<SelectedTag>(); };
	const auto tags = tagged();
	g.s.select(b);
	ENGINE_CHECK_EQ(g.s.selection(), b);
	ENGINE_REQUIRE(g.s.frame(1.5));
	ENGINE_CHECK_EQ(tagged(), tags); // The frame outlines it, and leaves the run's scene as the script knows it.
	ENGINE_CHECK(g.s.scene().inspect(a).has_value());
	ENGINE_CHECK(g.s.play_session() != nullptr);
	(void)g.s.script_report();
	Tools t(g.s);
	const auto read = t.call("game_state");
	ENGINE_CHECK(mentions(read, "\"hp\":7"));
	ENGINE_CHECK(!mentions(t.call("editor_status"), "! "));
	const auto checked = t.call("script_check", R"({"asset":"Scripts/S.lua","text":"local S = {}\nfunction S:tick() self.x = 1 end\nreturn S\n"})");
	ENGINE_CHECK(mentions(checked, "\"ok\":true"));
	ENGINE_CHECK_EQ(state_of(g.s), before);
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK_EQ(g.errors(), std::string());
	ENGINE_REQUIRE(g.s.frame(1.5));
	ENGINE_CHECK_EQ(tagged(), 1);
}

ENGINE_TEST(a_stopped_game_is_shown_and_not_handed_out)
{
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(sample));
	ENGINE_REQUIRE(s.load(sample / "physics_shooter.scene"));
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.game() != nullptr);
	s.game()->start();
	s.update(EditorSession::fixed_step);
	s.game()->update_view();
	const auto camera = [&] {
		for (const auto& e : s.scene().snapshot().entities)
			if (e.components.camera && e.components.camera->primary) return e.transform;
		ENGINE_REQUIRE(false);
		return Transform{};
	};
	const auto aimed = camera();
	ENGINE_REQUIRE(s.set_script_breakpoints("/Game/Scripts/Gate", {{56, {}}}));
	s.game()->look(200, 0); // The next frame's update_view() would write it.
	s.update(EditorSession::fixed_step);
	ENGINE_REQUIRE(s.script_stop() != nullptr);
	ENGINE_CHECK(s.game() == nullptr);
	ENGINE_REQUIRE(s.shown_game() != nullptr);
	ENGINE_CHECK(s.shown_game()->phase() == gameplay::GamePhase::Playing);
	s.clear_script_breakpoints();
	ENGINE_REQUIRE(s.continue_script(Resume::Continue));
	ENGINE_REQUIRE(s.game() != nullptr);
	const auto turned = camera();
	ENGINE_CHECK(!(turned.rotation == aimed.rotation)); // Written at the tick's end, as the frame's host found no game to ask.
	s.game()->update_view();
	ENGINE_CHECK(camera().rotation == turned.rotation);
}

ENGINE_TEST(while_stopped_everything_that_changes_is_refused)
{
	Game g;
	MeshComponent mesh;
	Components components;
	components.mesh = mesh;
	const auto a = g.add("A", "S", components);
	const auto scene_file = g.folder.path / "one.scene";
	ENGINE_REQUIRE(g.s.save(scene_file));
	const auto material = g.s.create_material("Stone");
	const auto effect = g.s.create_effect("Dust");
	ENGINE_REQUIRE(material && effect);
	const auto folder = g.s.create_folder("Walls");
	ENGINE_REQUIRE(folder);
	g.at(5);
	g.play_to_stop();
	const std::string refusal = "stopped at S:5; continue or stop first";
	const Folder other;
	const auto before = state_of(g.s);
	int refused = 0;
	const auto check = [&](const char* what, const auto& result) {
		++refused;
		const std::string said = result ? "it was allowed" : result.error().message;
		if (said != refusal) test::report_failure(__FILE__, __LINE__, std::string(what) + ": " + said);
	};
	auto& s = g.s;
	// Play, pause, step, simulate, eject.
	check("play", s.play());
	check("pause", s.pause());
	check("step", s.step());
	check("simulate", s.simulate());
	check("eject", s.set_ejected(true));
	check("possess", s.set_ejected(false));
	// Scene changes and all on them, undo, redo, history, drags, transactions.
	check("execute", s.execute(commands::CreateEntity{"New", {}, 0, 0, {}}));
	const std::vector<commands::Command> batch{commands::CreateEntity{"New", {}, 0, 0, {}}};
	check("execute several", s.execute(batch, "Two"));
	check("undo", s.undo());
	check("redo", s.redo());
	check("history", s.jump_history(0));
	s.select(a);
	check("clear the history", s.reset_history());
	check("drag", s.begin_drag("Move"));
	check("duplicate", s.duplicate_selection());
	check("delete", s.delete_selection());
	check("gather into a set", s.gather_into_set());
	check("new folder", s.create_folder("Props"));
	check("rename a folder", s.rename_folder(folder.value(), "Things"));
	check("move a folder", s.move_folder(folder.value(), 0));
	check("delete a folder", s.delete_folder(folder.value()));
	check("file an entity", s.file_entity(a, folder.value()));
	check("transaction", s.begin_transaction("Edit"));
	check("a script's property", s.set_script_property(a, "hp", 3.0));
	check("assign a script", s.assign_script(a, g.script("S")));
	check("assign a material", s.assign_material(a, material.value()));
	// Opening or making a scene or a project.
	check("save", s.save(scene_file));
	check("new scene", s.new_scene());
	check("load", s.load(scene_file));
	check("open a project", s.open_project(other.path));
	check("project settings", s.save_project_settings({}));
	check("duplicate a scene", s.duplicate_scene("one.scene"));
	check("rename a scene", s.rename_scene("one.scene", "two"));
	check("delete a scene", s.delete_scene("one.scene", false));
	// Assets, materials and effects.
	check("import", s.import_asset(sample / "Assets" / "nothing.png"));
	check("rescan", s.rescan_assets());
	check("reload an asset", s.reload_asset(material.value()));
	check("rename an asset", s.rename_asset(material.value(), "Materials/Rock.material"));
	check("fix up redirectors", s.fix_up_redirectors());
	check("clip events", s.set_clip_events(material.value(), {}));
	check("new material", s.create_material("Wood"));
	check("material preview", s.preview_material(material.value(), {}));
	check("material save", s.save_material(material.value(), {}));
	check("new effect", s.create_effect("Smoke"));
	check("effect preview", s.preview_effect(effect.value(), {}));
	check("effect save", s.save_effect(effect.value(), {}));
	check("new script", s.create_script("Other"));
	check("new graph", s.create_graph("Animation/New.animgraph", "ENGINE_ANIMGRAPH 1\n"));
	// Packaging.
	check("package", s.begin_package(g.folder.path / "out"));
	// Ragdolls and debris.
	check("ragdoll", s.start_ragdoll(a));
	check("stop a ragdoll", s.stop_ragdoll(a));
	check("debris", s.spawn_debris(a, {}, {}, {}, {}, 1.0));
	ENGINE_CHECK_EQ(refused, 51);
	// The run's parts that would change it are not handed out.
	ENGINE_CHECK(s.game() == nullptr);
	ENGINE_CHECK(s.animation_controls() == nullptr);
	ENGINE_CHECK(!s.scripts_take_input());
	s.restart_animations();
	s.restart_effects();
	ENGINE_CHECK_EQ(state_of(s), before);
	ENGINE_CHECK(fs::exists(scene_file));
	ENGINE_CHECK(!fs::exists(g.file("Other")));
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	// And allowed again.
	ENGINE_CHECK(s.execute(commands::CreateEntity{"New", {}, 0, 0, {}}));
	ENGINE_CHECK(s.pause());
	ENGINE_CHECK(s.animation_controls() != nullptr);
}

// What has no answer to refuse with does nothing, or waits.
ENGINE_TEST(while_stopped_imports_wait_drafts_and_poses_stay_and_a_drag_has_ended)
{
	Game g;
	auto& s = g.s;
	const auto a = g.add("A");
	const std::string graph_text = "ENGINE_ANIMGRAPH 1\nblend 0\nstart hold\nstate hold clip \"Hold\" loop 1\n";
	const auto graph = s.create_graph("Animation/Hold.animgraph", graph_text);
	const auto material = s.create_material("Stone");
	const auto effect = s.create_effect("Dust");
	ENGINE_REQUIRE(graph && material && effect);
	auto drafted = *s.material(material.value());
	drafted.roughness = 0.123;
	auto dust = *s.effect(effect.value());
	dust.duration = 7.5;
	ENGINE_REQUIRE(s.preview_material(material.value(), drafted));
	ENGINE_REQUIRE(s.preview_effect(effect.value(), dust));
	const auto pose = std::make_shared<std::vector<renderer::JointMatrix>>(1);
	s.set_pose(a, pose);
	ENGINE_REQUIRE(s.play());
	s.select(a);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_CHECK(s.dragging());
	g.at(5);
	g.tick();
	ENGINE_REQUIRE(s.script_stop() != nullptr);
	ENGINE_CHECK(!s.dragging());
	ENGINE_CHECK(!s.in_transaction());
	ENGINE_CHECK(!s.update_drag({}));

	write_file(g.folder.path / "dot.ppm", "P6\n1 1\n255\nabc");
	const auto assets_before = s.assets().size();
	const auto import = s.begin_import(g.folder.path / "dot.ppm");
	ENGINE_CHECK(s.wait_for_imports().empty()); // Decoded, and not taken into the project.
	ENGINE_CHECK_EQ(s.imports_pending(), std::size_t{1});
	ENGINE_CHECK_EQ(s.assets().size(), assets_before);

	const auto saved = s.save_script(graph.value(), graph_text + "param go bool 0\n");
	ENGINE_REQUIRE(!saved);
	ENGINE_CHECK_EQ(saved.error().message, std::string("stopped at S:5; continue or stop first"));
	ENGINE_CHECK_EQ(read_file(g.folder.path / "Assets" / "Animation" / "Hold.animgraph"), graph_text);

	s.discard_material_draft(material.value());
	s.discard_effect_draft(effect.value());
	s.set_pose(a, nullptr);
	s.clear_poses();
	ENGINE_CHECK_EQ(s.material(material.value())->roughness, drafted.roughness);
	ENGINE_CHECK_EQ(s.effect(effect.value())->duration, dust.duration);
	ENGINE_CHECK(s.pose(a) == pose);

	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	const auto finished = s.wait_for_imports();
	ENGINE_REQUIRE(finished.size() == 1);
	ENGINE_CHECK_EQ(finished.front().id, import);
	ENGINE_CHECK(bool(finished.front().result));
	ENGINE_CHECK_EQ(s.assets().size(), assets_before + 1);
	s.discard_material_draft(material.value());
	s.discard_effect_draft(effect.value());
	s.set_pose(a, nullptr);
	ENGINE_CHECK(s.material(material.value())->roughness != drafted.roughness);
	ENGINE_CHECK(s.effect(effect.value())->duration != dust.duration);
	ENGINE_CHECK(s.pose(a) == nullptr);
	ENGINE_CHECK(s.save_script(graph.value(), graph_text));
	ENGINE_CHECK(s.begin_drag("Move"));
}

ENGINE_TEST(an_entity_gone_earlier_in_the_stopped_tick_is_not_selected)
{
	Game g({{"S", counter}, {"D", "local D = {}\nfunction D:tick() self.entity:destroy() end\nreturn D\n"}});
	g.add("A");
	const auto gone = g.add("B", "D");
	ENGINE_REQUIRE(g.s.play());
	g.s.select(gone);
	g.at(8); // late_tick, after the tick's changes were made.
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_REQUIRE(!g.s.scene().contains(gone));
	ENGINE_CHECK_EQ(g.s.selection(), EntityId{0});
	ENGINE_CHECK(g.s.selected().items().empty());
}

// Every tool of the table is in one of the two lists, so a new one has to be put in one. command_run is tried with every
// command below, and in the real editor in editor_remote_tests.
ENGINE_TEST(every_mcp_tool_works_or_is_refused_while_stopped)
{
	Game g;
	const auto a = g.add("A");
	ENGINE_REQUIRE(g.s.save(g.folder.path / "one.scene"));
	ENGINE_REQUIRE(g.s.create_material("Stone"));
	// A script test of the project's, so that tests_run starts a second game with the same script beside the stopped one.
	write_file(g.folder.path / "Game.project", "ENGINE_PROJECT 1\nname \"One\"\nstart_scene \"one.scene\"\n");
	fs::create_directories(g.folder.path / "Tests");
	write_file(g.folder.path / "Tests" / "a.test", "test \"it counts\"\ntick 9: expect \"A\" script count is 9\n");
	g.at(5);
	g.play_to_stop();
	Tools t(g.s);
	const std::string id = std::to_string(a), refusal = "stopped at S:5; continue or stop first";
	const std::map<std::string, std::string, std::less<>> works{{"guide", R"({"about":"physics"})"}, {"editor_status", "{}"}, {"log_read", "{}"}, {"commands_list", "{}"}, {"scene_entities", "{}"},
		{"entity_get", "{\"id\":" + id + "}"}, {"instances_get", "{\"id\":" + id + "}"}, {"select", "{\"ids\":[" + id + "]}"}, {"assets_list", "{}"},
		{"asset_info", R"({"asset":"Scripts/S.lua"})"}, {"script_read", R"({"asset":"Scripts/S.lua"})"},
		{"script_check", R"({"asset":"Scripts/S.lua","text":"return {}"})"}, {"scripts_check", "{}"}, {"game_state", "{}"}, {"script_profile", "{}"}, {"tests_run", "{}"},
		{"viewport_capture", "{}"}, {"camera_focus", "{\"ids\":[" + id + "]}"}, {"debug_breakpoints", "{}"}, {"debug_state", "{}"}, {"debug_variables", "{}"},
		{"debug_continue", R"({"how":"over"})"}, {"script_write", R"({"asset":"Scripts/S.lua","text":"return {}\n","confirm":true})"}, {"stop", "{}"}, {"interactions_list", "{}"}};
	const std::map<std::string, std::string, std::less<>> refused{{"entity_create", R"({"name":"New"})"}, {"entity_set", "{\"id\":" + id + ",\"name\":\"Other\"}"},
		{"entity_delete", "{\"ids\":[" + id + "]}"}, {"entity_reparent", "{\"id\":" + id + ",\"parent\":0}"}, {"instances_set", "{\"id\":" + id + ",\"add\":[{\"position\":[0,0,0]}]}"},
		{"undo", "{}"}, {"redo", "{}"}, {"scene_open", R"({"scene":"one.scene"})"}, {"scene_save", "{}"}, {"asset_assign", "{\"entity\":" + id + ",\"asset\":\"Scripts/S.lua\"}"},
		{"material_create", R"({"name":"Wood"})"}, {"material_set", R"({"asset":"materials/Stone.material","text":"roughness 0.5"})"}, {"play", "{}"}, {"pause", "{}"}, {"step", "{}"},
		{"game_input", R"({"ticks":1})"}, {"interaction_use", R"({"object":"a","action":"open"})"}, {"interaction_set", R"({"object":"a","state":"door","value":"open"})"},
		{"interaction_preview", R"({"object":"a","action":"open"})"}};
	const auto before = state_of(g.s);
	for (const auto& spec : remote::tool_table()) {
		if (spec.name == "command_run") continue;
		const auto gives = refused.find(spec.name);
		if (gives == refused.end()) {
			if (!works.contains(spec.name)) test::report_failure(__FILE__, __LINE__, std::string(spec.name) + " is in neither list");
			continue;
		}
		const auto said = t.call(spec.name, gives->second);
		if (!said.starts_with("! ") || !mentions(said, refusal)) test::report_failure(__FILE__, __LINE__, std::string(spec.name) + ": " + said);
	}
	ENGINE_CHECK_EQ(state_of(g.s), before);
	for (const auto& [tool, arguments] : works) {
		if (tool == "stop" || tool == "script_write" || tool == "debug_continue") continue;
		const auto said = t.call(tool, arguments);
		// commands_list says of each command that is refused now why.
		if (tool != "commands_list" && mentions(said, refusal)) test::report_failure(__FILE__, __LINE__, tool + ": " + said);
		if (tool == "tests_run") {
			if (!mentions(said, "\"passed\":1,\"failed\":0,\"errors\":0")) test::report_failure(__FILE__, __LINE__, tool + ": " + said);
			ENGINE_REQUIRE(g.s.script_stop() != nullptr);
			ENGINE_CHECK_EQ(state_of(g.s), before);
		}
		// These two need a window, and an instance set.
		if (said.starts_with("! ") && tool != "viewport_capture" && tool != "instances_get") test::report_failure(__FILE__, __LINE__, tool + ": " + said);
	}
	ENGINE_CHECK_EQ(state_of(g.s), before);
	ENGINE_CHECK(mentions(t.call("script_write", works.at("script_write")), "once the stopped tick has ended"));
	ENGINE_CHECK_EQ(state_of(g.s), before);
	ENGINE_CHECK(mentions(t.call("debug_continue", works.at("debug_continue")), "\"stopped_at\":\"S:6\""));
	ENGINE_CHECK(!t.call("stop").starts_with("! "));
	ENGINE_CHECK(g.s.play_state() == PlayState::Editing);
}

ENGINE_TEST(input_given_while_stopped_is_dropped_and_what_was_held_is_let_go)
{
	Game g({{"S", R"lua(local S = {}
function S:tick()
	self.held = engine.input.held("MoveForward") and 1 or 0
	self.jump = (self.jump or 0) + (engine.input.pressed("Jump") and 1 or 0)
end
return S
)lua"}});
	const auto a = g.add("A");
	gameplay::InputFrame forward, jump;
	forward.held[std::size_t(gameplay::Action::MoveForward)] = true;
	jump = forward;
	jump.held[std::size_t(gameplay::Action::Jump)] = jump.pressed[std::size_t(gameplay::Action::Jump)] = true;
	ENGINE_REQUIRE(g.s.play());
	g.s.set_game_input(forward);
	g.tick();
	ENGINE_CHECK_EQ(g.number(a, "held"), 1.0);
	g.at(4);
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	g.s.set_game_input(jump);
	g.s.set_game_input({}); // The keys were let go of meanwhile.
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK_EQ(g.number(a, "jump"), 0.0); // The tick that was stopped goes on with the input it began with...
	ENGINE_CHECK_EQ(g.number(a, "held"), 1.0);
	g.tick();
	ENGINE_CHECK_EQ(g.number(a, "jump"), 0.0);
	ENGINE_CHECK_EQ(g.number(a, "held"), 0.0); // ...and the next one finds nothing held.
}

ENGINE_TEST(a_script_saved_while_stopped_is_reloaded_at_the_ticks_end)
{
	for (const bool outside : {false, true}) {
		Game g;
		const auto a = g.add("A");
		g.at(5);
		g.play_to_stop();
		const std::string edited = "local S = { properties = { hp = 7 } }\nfunction S:tick()\n\tself.fresh = self.hp + 1\nend\nreturn S\n";
		if (outside) { // By another program, seen by the watch on the files.
			write_file(g.file("S"), edited);
			for (int i = 0; i < 100; ++i) g.tick();
		} else ENGINE_REQUIRE(g.s.save_script(g.script("S"), edited));
		ENGINE_CHECK_EQ(read_file(g.file("S")), edited);
		// Nothing runs it yet, and the breakpoints say so.
		ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
		const auto report = g.s.script_breakpoints("/Game/Scripts/S");
		ENGINE_CHECK(report.running_text_older);
		ENGINE_REQUIRE(report.points.size() == 1);
		ENGINE_CHECK_EQ(report.points[0].place.line, 5);
		(void)g.output();
		ENGINE_CHECK(g.go_on() == Went::GoesOn);
		ENGINE_CHECK_EQ(g.number(a, "late"), 1.0); // The old text's to the end of the tick.
		ENGINE_CHECK(mentions(g.output(), "Reloaded"));
		// The line has no code any more, so the breakpoint finds no place and says why.
		const auto now = g.s.script_breakpoints("/Game/Scripts/S");
		ENGINE_CHECK(!now.running_text_older);
		ENGINE_CHECK(now.points.at(0).place.line != 5 || now.points.at(0).place.spot != report.points[0].place.spot);
		g.no_breakpoints();
		g.tick();
		ENGINE_CHECK_EQ(g.number(a, "fresh"), 1.0);
		ENGINE_CHECK_EQ(g.errors(), std::string());
	}
}

// ---- Breakpoints and the text that runs ----

ENGINE_TEST(breakpoints_are_judged_by_the_running_text)
{
	Game g;
	const auto a = g.add("A");
	// Line 7 is tick's end; 1 the table; far past the end there is nothing.
	const auto set = g.s.set_script_breakpoints("/Game/Scripts/S", {{5, "self.count == 2"}, {900, {}}});
	ENGINE_REQUIRE(set);
	ENGINE_CHECK_EQ(set.value().script, std::string("/Game/Scripts/S"));
	ENGINE_REQUIRE(set.value().points.size() == 2);
	ENGINE_CHECK_EQ(set.value().points[0].place.line, 5);
	ENGINE_CHECK_EQ(set.value().points[1].place.line, 0);
	ENGINE_CHECK(!set.value().running_text_older);
	ENGINE_CHECK((g.s.scripts_with_breakpoints() == std::vector<std::string>{"/Game/Scripts/S"}));
	ENGINE_CHECK(!g.s.set_script_breakpoints("/Game/Scripts/Nothing", {{1, {}}}));
	ENGINE_CHECK(!g.s.set_script_breakpoints("/Game/Scripts/S", {{0, {}}}));
	ENGINE_CHECK(!g.s.set_script_breakpoints("/Game/Scripts/S", {{5, "self.count = "}}));
	ENGINE_CHECK_EQ(g.s.script_breakpoints("/Game/Scripts/S").points.size(), std::size_t{2}); // As it was.
	ENGINE_REQUIRE(g.s.play());
	g.tick(2);
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr); // The third tick, whose condition holds.
	ENGINE_CHECK_EQ(g.s.script_breakpoints("/Game/Scripts/S").points[0].use.stopped, std::uint64_t{1});
	(void)g.go_on();
	// Two lines are put in front, by a text that does not load: the old one runs, and the breakpoints stay on its lines.
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), "--\n--\n" + counter + "end end"));
	auto now = g.s.script_breakpoints("/Game/Scripts/S");
	ENGINE_CHECK(now.running_text_older);
	ENGINE_CHECK_EQ(now.points[0].place.line, 5);
	ENGINE_CHECK(now.problem.empty());
	// One that loads: judged again. Line 5 is then where tick is made, at the top level, which is not stopped in.
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), "--\n--\n" + counter));
	now = g.s.script_breakpoints("/Game/Scripts/S");
	ENGINE_CHECK(!now.running_text_older);
	ENGINE_CHECK(now.points[0].place.spot == scripting::ScriptLines::Spot::TopLevel);
	g.tick();
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	g.at(7);
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK_EQ(g.s.script_stop()->line, 7);
	g.at(5);
	// Judged again by a reload alone: line 6 becomes a comment, and what was asked for there stops at line 7.
	g.no_breakpoints();
	(void)g.go_on();
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), counter));
	g.at(6);
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:6"));
	(void)g.go_on();
	std::string commented = counter;
	commented.replace(commented.find("\tself.hp = before"), 1, "\t-- ");
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), commented));
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:7"));
	g.at(5);
	// Changed after Stop and judged again when Play starts.
	ENGINE_REQUIRE(g.s.stop());
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), counter));
	g.tick();
	g.play_to_stop();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
	ENGINE_CHECK_EQ(g.number(a, "count"), 0.0);
	// Another project has other scripts.
	ENGINE_REQUIRE(g.s.stop());
	const Folder other;
	ENGINE_REQUIRE(g.s.open_project(other.path));
	ENGINE_CHECK(g.s.scripts_with_breakpoints().empty());
}

ENGINE_TEST(a_modules_breakpoint_is_placed_when_it_runs)
{
	Game g({{"S", "local S = {}\nfunction S:tick()\n\tlocal m = require('/Game/Scripts/M')\n\tself.x = m.twice(2)\nend\nreturn S\n"},
		{"M", "local M = {}\nM.base = 2\nfunction M.twice(x)\n\treturn x * M.base\nend\nreturn M\n"}});
	const auto a = g.add("A");
	ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/M", {{2, {}}, {4, {}}}));
	g.play_to_stop();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("M:2")); // Its top level, the once a callback asks for it.
	ENGINE_CHECK(g.go_on() == Went::Stopped);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("M:4"));
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK(!g.s.script_breakpoints("/Game/Scripts/M").running_text_older);
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("M:4"));
	g.no_breakpoints();
	(void)g.go_on();
	ENGINE_CHECK_EQ(g.number(a, "x"), 4.0);
}

// A module is only loaded once its top level has run: until then, and when that fails, the scripts run what they had.
ENGINE_TEST(breakpoints_stay_in_a_module_whose_new_text_fails_as_it_runs)
{
	const std::string module = "local M = {}\nM.base = 2\nfunction M.twice(x)\n\treturn x * M.base\nend\nreturn M\n";
	const std::string script = "local M = require('/Game/Scripts/M')\nlocal S = {}\nfunction S:tick()\n\tself.x = M.twice(2)\nend\nreturn S\n";
	Game g({{"S", script}, {"M", module}});
	const auto a = g.add("A");
	ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/M", {{4, {}}}));
	g.play_to_stop();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("M:4"));
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	std::string failing = "--\n--\n" + module;
	failing.replace(failing.find("return M\n"), 9, "error('not yet')\nreturn M\n");
	ENGINE_REQUIRE(g.s.save_script(g.script("M"), failing));
	ENGINE_CHECK(mentions(g.errors(), "not yet"));
	const auto old = g.s.script_breakpoints("/Game/Scripts/M");
	ENGINE_CHECK(old.running_text_older);
	ENGINE_CHECK_EQ(old.points.at(0).place.line, 4);
	ENGINE_CHECK(old.points.at(0).place.spot == scripting::ScriptLines::Spot::Here);
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("M:4"));
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK_EQ(g.number(a, "x"), 4.0);
	// One that runs, taken with the script that requires it: judged by it.
	ENGINE_REQUIRE(g.s.save_script(g.script("M"), "--\n--\n" + module));
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), script + "--\n"));
	const auto now = g.s.script_breakpoints("/Game/Scripts/M");
	ENGINE_CHECK(!now.running_text_older);
	g.at(6, "M");
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("M:6"));
}

ENGINE_TEST(a_module_that_never_ran_has_no_running_text)
{
	std::string text = "error('no')\n";
	scripting::ScriptRuntime runtime([&](std::string_view name) -> Result<scripting::ScriptSource> {
		return scripting::ScriptSource{std::string(name), name == "/Game/M" ? text : "require('/Game/M')\nreturn {}\n"};
	});
	runtime.keep_texts();
	ENGINE_CHECK(!runtime.load("/Game/S"));
	ENGINE_CHECK(runtime.text_of("/Game/M").text == nullptr);
	text = ""; // An empty one runs, and stays the running one when the next fails.
	ENGINE_REQUIRE(runtime.load("/Game/S"));
	ENGINE_REQUIRE(runtime.text_of("/Game/M").text != nullptr);
	text = "error('no')\n";
	ENGINE_CHECK(!runtime.reload("/Game/M"));
	const auto kept = runtime.text_of("/Game/M");
	ENGINE_REQUIRE(kept.text != nullptr);
	ENGINE_CHECK_EQ(*kept.text, std::string());
	ENGINE_CHECK(kept.module);
}

ENGINE_TEST(breakpoints_of_a_script_that_is_gone_can_be_taken_away)
{
	Game g;
	g.at(5);
	fs::remove(g.file("S"));
	ENGINE_REQUIRE(g.s.rescan_assets());
	const auto left = g.s.scripts_with_breakpoints();
	ENGINE_CHECK((left == std::vector<std::string>{"/Game/Scripts/S"}));
	ENGINE_CHECK(!g.s.script_breakpoints("/Game/Scripts/S").problem.empty());
	ENGINE_CHECK(!g.s.set_script_breakpoints("/Game/Scripts/S", {{4, {}}}));
	const auto none = g.s.set_script_breakpoints("/Game/Scripts/S", {});
	ENGINE_REQUIRE(none);
	ENGINE_CHECK(none.value().points.empty());
	ENGINE_CHECK(g.s.scripts_with_breakpoints().empty());
}

// ---- After the unfinished tick ----

ENGINE_TEST(what_an_update_had_left_is_dropped_and_not_called_slow)
{
	Game g;
	const auto a = g.add("A");
	ENGINE_REQUIRE(g.s.play());
	g.at(5);
	const auto before = g.s.run_timing();
	g.s.update(EditorSession::fixed_step + EditorSession::fixed_step / 2);
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK_EQ(g.s.play_session()->interpolation_alpha(), 1.0); // Drawn as it stands, not half way to the next tick.
	ENGINE_REQUIRE(g.s.restart());
	g.s.update(4 * EditorSession::fixed_step); // Four ticks' time, of which the first stops.
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{1});
	ENGINE_CHECK_EQ(g.s.play_session()->interpolation_alpha(), 1.0);
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{1});
	g.s.update(EditorSession::fixed_step / 2);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{1}); // No time of the three was kept.
	g.s.update(EditorSession::fixed_step - EditorSession::fixed_step / 2);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{2});
	ENGINE_CHECK_EQ(g.s.run_timing().slow_updates, before.slow_updates);
	ENGINE_CHECK(g.s.run_timing().dropped == before.dropped);
	ENGINE_CHECK_EQ(g.number(a, "count"), 2.0);
}

ENGINE_TEST(time_stopped_is_in_no_measurement)
{
	Game g;
	const auto a = g.add("A");
	g.s.set_script_recording(true);
	ENGINE_REQUIRE(g.s.play());
	g.at(5);
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	const auto cost = [&] {
		const auto report = g.s.script_report();
		std::chrono::nanoseconds most{0};
		for (const auto& row : report.costs.instances) most = std::max(most, std::chrono::nanoseconds(row.cost.total.time));
		return most;
	};
	std::this_thread::sleep_for(300ms);
	ENGINE_CHECK(cost() < 150ms); // Read while it is stopped.
	ENGINE_CHECK(g.go_on(Resume::Over) == Went::Stopped);
	std::this_thread::sleep_for(300ms);
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK_EQ(g.number(a, "count"), 1.0);
	const auto timing = g.s.run_timing();
	ENGINE_CHECK_EQ(timing.ticks, std::uint64_t{1});
	ENGINE_CHECK(timing.scripts < 150ms);
	ENGINE_CHECK(timing.gameplay < 150ms);
	ENGINE_CHECK(cost() < 150ms);
	ENGINE_CHECK(cost() > 0ms);
}

ENGINE_TEST(the_runtime_refuses_calls_and_reloads_while_stopped)
{
	const std::string text = "local S = {}\nfunction S:tick()\n\tself.n = (self.n or 0) + 1\nend\nreturn S\n";
	scripting::ScriptRuntime runtime([&](std::string_view name) -> Result<scripting::ScriptSource> { return scripting::ScriptSource{std::string(name), text}; });
	runtime.keep_texts();
	ENGINE_REQUIRE(runtime.load("/Game/S"));
	ENGINE_REQUIRE(runtime.attach(1, "/Game/S", {}));
	ENGINE_REQUIRE(runtime.attach(2, "/Game/S", {}));
	const auto revision = runtime.texts_revision();
	ENGINE_REQUIRE(runtime.text_of("/Game/S").text != nullptr);
	ENGINE_CHECK_EQ(*runtime.text_of("/Game/S").text, text);
	int stops = 0;
	scripting::ScriptDebugger debugger([&](const scripting::DebugStop&) {
		++stops;
		ENGINE_CHECK(runtime.held());
		const auto loaded = runtime.load("/Game/Other");
		ENGINE_CHECK(!loaded && mentions(loaded.error().message, "stopped in the debugger"));
		ENGINE_CHECK(!runtime.reload("/Game/S"));
		ENGINE_CHECK(!runtime.attach(3, "/Game/S", {}));
		ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{0});
		ENGINE_CHECK(!runtime.call(2, "tick"));
		runtime.detach(1); // Its own.
		runtime.begin_tick();
		runtime.record(true);
	});
	debugger.attach(&runtime);
	debugger.set_breakpoints("/Game/S", {3});
	const auto clock = runtime.tick_instructions();
	ENGINE_CHECK_EQ(runtime.call("tick"), std::size_t{2});
	ENGINE_CHECK_EQ(stops, 2);
	ENGINE_CHECK(!runtime.held());
	ENGINE_CHECK(runtime.tick_instructions() >= clock);
	ENGINE_CHECK((runtime.instances() == std::vector<EntityId>{1, 2}));
	ENGINE_CHECK((runtime.loaded() == std::vector<std::string>{"/Game/S"}));
	ENGINE_CHECK_EQ(runtime.texts_revision(), revision);
	const auto n = runtime.field(2, "n");
	ENGINE_REQUIRE(n.has_value());
	ENGINE_CHECK_EQ(std::get<double>(*n), 1.0);
	debugger.set_breakpoints("/Game/S", {});
	ENGINE_CHECK(runtime.reload("/Game/S"));
	ENGINE_CHECK(runtime.texts_revision() > revision);
}

ENGINE_TEST(ticks_asked_for_over_mcp_end_at_a_stop)
{
	Game g;
	const auto a = g.add("A");
	Tools t(g.s);
	ENGINE_CHECK(!t.call("play").starts_with("! "));
	ENGINE_CHECK(!t.call("pause").starts_with("! "));
	const auto from = g.s.runtime_ticks();
	g.at(5, "S", "self.count == " + std::to_string(from + 2));
	const auto stepped = t.call("step", R"({"ticks":10})");
	ENGINE_CHECK(mentions(stepped, "\"stopped_at\":\"S:5\""));
	ENGINE_CHECK(mentions(stepped, "\"ticks\":2")); // Those that ended.
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), from + 3);
	g.no_breakpoints();
	ENGINE_CHECK(g.go_on() == Went::TickFinished); // The game was paused before the call, and is again.
	ENGINE_CHECK(g.s.play_state() == PlayState::Paused);
	ENGINE_CHECK_EQ(g.number(a, "count"), double(from + 3));
	ENGINE_CHECK(!mentions(t.call("step", R"({"ticks":2})"), "stopped_at"));
	ENGINE_CHECK_EQ(g.s.runtime_ticks(), from + 5);
}

// ---- The debugger's tools (slice 3d) ----

// Of every command, whether command_run runs it at a stop: those here only look, or select. The rest is refused, which
// commands_list says too.
ENGINE_TEST(command_run_at_a_stop_runs_only_what_looks)
{
	Game g;
	g.add("A");
	CommandRegistry registry;
	std::string ran;
	for (const auto& info : default_command_table()) {
		ENGINE_REQUIRE(registry.add(info));
		ENGINE_REQUIRE(registry.bind(info.id, [&ran, id = info.id] { ran = id; }));
	}
	Tools t(g.s);
	t.host.commands = &registry;
	const auto allowed = [&] {
		std::map<std::string, std::string> all;
		const auto list = t.json("commands_list");
		for (const auto& command : list.find("commands")->items()) all[command.find("id")->as_string()] = command.find("command_run")->as_string();
		return all;
	};
	const auto before = allowed();
	g.at(5);
	g.play_to_stop();
	const auto now = allowed();
	const std::string refusal = "stopped at S:5; continue or stop first";
	const std::set<std::string> looks{"Edit.SelectAll", "Edit.Deselect", "Assets.CloseDrawer", "Assets.FindInBrowser", "Viewport.FocusSelected", "Viewport.ToggleColliders",
		"Viewport.ShowGrid", "Viewport.ShowMarkers", "Viewport.ShowSkybox", "Viewport.ShowShadows", "Viewport.ShowAmbientOcclusion", "Viewport.ShowBloom", "Viewport.ShowBones",
		"Viewport.ShowRagdolls", "Viewport.GameView", "Viewport.Maximize", "Viewport.Perspective", "Viewport.Front", "Viewport.Top", "Viewport.Side", "Viewport.Lit", "Gizmo.Move",
		"Gizmo.Rotate", "Gizmo.Scale", "Gizmo.Cycle", "Gizmo.ToggleSpace", "Snap.ToggleGrid", "Snap.ToggleRotation", "Snap.ToggleScale", "Snap.GridSmaller", "Snap.GridLarger",
		"Window.UndoHistory", "Window.Toolbar", "Window.Hierarchy", "Window.Inspector", "Window.Lighting", "Window.MaterialEditor", "Window.EffectEditor", "Window.ScriptEditor",
		"Window.Animation", "Window.AssetBrowser", "Window.Console", "Window.MessageLog", "Window.Horde", "Window.Interactions", "Window.ScriptPerformance", "Window.ScriptPerformanceRecent",
		"Window.ScriptDebugger", "Bookmark.Go0", "Bookmark.Go1", "Bookmark.Go2", "Bookmark.Go3", "Bookmark.Go4", "Bookmark.Go5", "Bookmark.Go6", "Bookmark.Go7", "Bookmark.Go8", "Bookmark.Go9"};
	std::size_t running = 0, refused = 0;
	for (const auto& command : registry.commands()) {
		const auto& id = command.info.id;
		ran.clear();
		const auto said = t.call("command_run", "{\"id\":\"" + id + "\"}");
		const bool works = looks.contains(id);
		(works ? running : refused) += 1;
		if (works != (ran == id) || works == said.starts_with("! ")) test::report_failure(__FILE__, __LINE__, id + ": " + said);
		if (!before.contains(id)) continue; // A key the camera reads.
		if (works != (now.at(id) == "allowed")) test::report_failure(__FILE__, __LINE__, id + " is listed as " + now.at(id));
		// Only for the stop: one that is always refused says its own reason.
		if (before.at(id) != "allowed") ENGINE_CHECK_EQ(now.at(id), before.at(id));
		else if (!works && (!mentions(said, refusal) || !mentions(now.at(id), refusal))) test::report_failure(__FILE__, __LINE__, id + ": " + said);
	}
	ENGINE_CHECK_EQ(running, looks.size());
	ENGINE_CHECK_EQ(running + refused, default_command_table().size());
	std::printf("command_run at a stop: %zu commands run, %zu are refused\n", running, refused);
	ENGINE_REQUIRE(g.s.stop());
	ENGINE_CHECK((allowed() == before));
}

ENGINE_TEST(an_agents_breakpoints_leave_the_persons_alone)
{
	using Owner = EditorSession::BreakpointOwner;
	Game g;
	const auto a = g.add("A");
	Tools t(g.s);
	const std::string script = "/Game/Scripts/S";
	const auto persons = [&] {
		std::vector<int> lines;
		for (const auto& point : g.s.script_breakpoints(script).points)
			if (point.owner == Owner::Person) lines.push_back(point.wanted.line);
		return lines;
	};
	g.at(6, "S", "self.count == 2");
	// Given by path, by id and by name, each time in place of the agent's list before.
	auto said = t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":5},{"line":7}]})");
	ENGINE_CHECK_EQ(str(at(said, "scripts", 0, "script")), script);
	ENGINE_CHECK_EQ(at(said, "scripts", 0, "breakpoints").size(), std::size_t{2});
	ENGINE_CHECK_EQ(at(said, "scripts", 0, "users_breakpoints").size(), std::size_t{1});
	ENGINE_CHECK_EQ(str(at(said, "scripts", 0, "users_breakpoints", 0, "condition")), std::string("self.count == 2"));
	said = t.json("debug_breakpoints", "{\"script\":\"" + assets::to_string(g.script("S")) + "\",\"breakpoints\":[{\"line\":5}]}");
	ENGINE_CHECK_EQ(at(said, "scripts", 0, "breakpoints").size(), std::size_t{1});
	said = t.json("debug_breakpoints", R"({"script":"/Game/Scripts/S","breakpoints":[{"line":5,"condition":"self.count == 1"}]})");
	ENGINE_CHECK_EQ(at(said, "scripts", 0, "breakpoints").size(), std::size_t{1});
	ENGINE_CHECK((persons() == std::vector<int>{6}));
	ENGINE_CHECK(mentions(t.host.said, "MCP: Breakpoints in S at 5 if self.count == 1\n"));
	// Without a list it only says what there is.
	const auto lines = t.host.said;
	ENGINE_CHECK(t.json("debug_breakpoints") == said);
	ENGINE_CHECK_EQ(t.host.said, lines);
	// Each stops the run, and the stop says whose it is.
	g.play_to_stop();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
	ENGINE_CHECK((g.s.stopped_by() == std::vector<Owner>{Owner::Agent}));
	ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string("S:5 (breakpoint set over MCP)"));
	ENGINE_CHECK_EQ(g.s.script_stops(), std::uint64_t{1});
	auto state = t.json("debug_state");
	ENGINE_CHECK_EQ(str(at(state, "stopped", "breakpoint_of", 0)), std::string("you"));
	ENGINE_CHECK(g.go_on() == Went::Stopped); // The person goes on from the agent's stop, to their own in the same tick.
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:6"));
	ENGINE_CHECK((g.s.stopped_by() == std::vector<Owner>{Owner::Person}));
	ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string("S:6 (breakpoint)"));
	ENGINE_CHECK_EQ(g.s.script_stops(), std::uint64_t{2});
	ENGINE_CHECK_EQ(str(at(t.json("debug_state"), "stopped", "breakpoint_of", 0)), std::string("the user"));
	ENGINE_CHECK_EQ(str(at(t.json("debug_continue", R"({"how":"continue"})"), "went")), std::string("goes on")); // And the agent from the person's.
	ENGINE_CHECK(g.s.stopped_by().empty());
	// On one line both conditions count, and one of the two without any always stops.
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":6,"condition":"self.count == 4"}]})");
	g.at(6, "S", "self.count == 5");
	g.tick();
	ENGINE_CHECK(g.s.script_stop() == nullptr); // The third tick.
	for (const double count : {4.0, 5.0}) {
		g.tick();
		ENGINE_REQUIRE(g.s.script_stop() != nullptr);
		ENGINE_CHECK_EQ(g.number(a, "count"), count);
		const bool agents = count == 4; // Whose condition holds, not who has one on the line.
		ENGINE_CHECK((g.s.stopped_by() == std::vector<Owner>{agents ? Owner::Agent : Owner::Person}));
		ENGINE_CHECK(at(t.json("debug_state"), "stopped", "breakpoint_of") == Json::array({Json(agents ? "you" : "the user")}));
		ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string(agents ? "S:6 (breakpoint set over MCP)" : "S:6 (breakpoint)"));
		ENGINE_CHECK(g.go_on() == Went::GoesOn);
	}
	g.at(6);
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK((g.s.stopped_by() == std::vector<Owner>{Owner::Person})); // The agent's 4 is over.
	{ // Of both when both would have stopped it.
		const auto both = "{\"script\":\"Scripts/S.lua\",\"breakpoints\":[{\"line\":6,\"condition\":\"self.count > 5\"}]}";
		(void)g.go_on();
		t.json("debug_breakpoints", both);
		g.tick();
		ENGINE_CHECK((g.s.stopped_by() == std::vector<Owner>{Owner::Person, Owner::Agent}));
		ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string("S:6 (breakpoint)"));
	}
	ENGINE_CHECK_EQ(at(t.json("debug_breakpoints"), "scripts", 0, "breakpoints", 0, "stopped").as_number(), 5.0); // Of the line, however often its breakpoints were set anew.
	// The agent's empty lists, for one script and for all, take only its own away.
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[]})");
	ENGINE_CHECK((persons() == std::vector<int>{6}));
	ENGINE_CHECK_EQ(g.s.script_breakpoints(script).points.size(), std::size_t{1});
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":5}]})");
	said = t.json("debug_breakpoints", R"({"breakpoints":[]})");
	ENGINE_CHECK_EQ(at(said, "scripts", 0, "breakpoints").size(), std::size_t{0});
	ENGINE_CHECK_EQ(at(said, "scripts", 0, "users_breakpoints").size(), std::size_t{1});
	(void)g.go_on();
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:6")); // Not at 5, and the person's still stops.
	// The person's empty list leaves the agent's.
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":5}]})");
	ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {}));
	ENGINE_CHECK((persons() == std::vector<int>{}));
	ENGINE_CHECK_EQ(g.s.script_breakpoints(script).points.size(), std::size_t{1});
	// Breaking on errors: while either wants it, and neither turns the other's off.
	ENGINE_CHECK(!g.s.break_on_script_error(Owner::Person) && !g.s.break_on_script_error(Owner::Agent)); // Off at first.
	g.s.set_break_on_script_error(true);
	said = t.json("debug_breakpoints", R"({"break_on_error":false})");
	ENGINE_CHECK(at(said, "break_on_error") == Json(false) && at(said, "users_break_on_error") == Json(true));
	ENGINE_CHECK(g.s.break_on_script_error(Owner::Person));
	ENGINE_CHECK(at(t.json("debug_breakpoints", R"({"break_on_error":true})"), "break_on_error") == Json(true));
	g.s.set_break_on_script_error(false);
	ENGINE_CHECK(g.s.break_on_script_error(Owner::Agent));
	ENGINE_CHECK(mentions(t.host.said, "MCP: Break on script errors\n"));
	// A script that is gone is named as the list names it.
	ENGINE_REQUIRE(g.s.stop());
	fs::remove(g.file("S"));
	ENGINE_REQUIRE(g.s.rescan_assets());
	said = t.json("debug_breakpoints");
	ENGINE_CHECK(!at(said, "scripts", 0, "problem").as_string().empty());
	ENGINE_CHECK(at(said, "scripts", 0, "breakpoints", 0, "stops_at").is_null());
	t.json("debug_breakpoints", R"({"script":"/Game/Scripts/S","breakpoints":[]})");
	ENGINE_CHECK(g.s.scripts_with_breakpoints().empty());
}

ENGINE_TEST(script_errors_stop_the_run_while_either_asks_for_it)
{
	using Owner = EditorSession::BreakpointOwner;
	for (const bool person : {false, true})
		for (const bool agent : {false, true}) {
			Game g({{"S", "local S = {}\nfunction S:tick()\n\terror('no')\nend\nreturn S\n"}});
			g.add("A");
			g.s.set_break_on_script_error(agent, Owner::Agent); // The last to say so is the person.
			g.s.set_break_on_script_error(person);
			ENGINE_REQUIRE(g.s.play());
			g.tick();
			ENGINE_CHECK_EQ(g.s.script_stop() != nullptr, person || agent);
			ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string(person ? "S:3 (script error): no" : agent ? "S:3 (script error, break set over MCP): no" : ""));
			std::vector<Owner> by;
			if (person) by.push_back(Owner::Person);
			if (agent) by.push_back(Owner::Agent);
			ENGINE_CHECK((g.s.stopped_by() == by));
			Tools t(g.s);
			ENGINE_CHECK_EQ(at(t.json("debug_state"), "stopped", "asked_by").size(), by.size());
		}
}

// What was set over MCP would stop the person's game with nobody to take it away.
ENGINE_TEST(turning_mcp_off_takes_the_agents_breakpoints_away)
{
	using Owner = EditorSession::BreakpointOwner;
	Game g;
	g.add("A");
	FakeHost host;
	McpControl control(g.s, host, [](Severity, std::string) {});
	control.discovery_folder = g.folder.path / "mcp";
	control.set(true);
	ENGINE_REQUIRE(control.on());
	ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/S", {{5, {}}}, Owner::Agent));
	g.s.set_break_on_script_error(true, Owner::Agent);
	g.at(6);
	g.s.set_break_on_script_error(true);
	control.pump();
	ENGINE_CHECK_EQ(g.s.script_breakpoints("/Game/Scripts/S").points.size(), std::size_t{2});
	control.set(false);
	const auto left = g.s.script_breakpoints("/Game/Scripts/S").points;
	ENGINE_REQUIRE(left.size() == 1);
	ENGINE_CHECK(left[0].owner == Owner::Person);
	ENGINE_CHECK(g.s.break_on_script_error(Owner::Person) && !g.s.break_on_script_error(Owner::Agent));
	// A break it asked for that no script has come to yet, also in a paused game; the person's stays.
	ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/S", {}));
	ENGINE_REQUIRE(g.s.play());
	g.tick();
	for (const bool persons : {false, true}) {
		control.set(true);
		ENGINE_REQUIRE(g.s.pause());
		ENGINE_REQUIRE(g.s.break_script(Owner::Agent));
		if (persons) ENGINE_REQUIRE(g.s.break_script());
		control.set(false);
		ENGINE_REQUIRE(g.s.play());
		g.tick();
		ENGINE_CHECK_EQ(g.s.script_stop() != nullptr, persons);
	}
	ENGINE_CHECK((g.s.stopped_by() == std::vector<Owner>{Owner::Person}));
	ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string("S:4 (break)"));
}

ENGINE_TEST(another_project_takes_what_the_agent_set_away)
{
	using Owner = EditorSession::BreakpointOwner;
	Game g;
	const Folder other;
	ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/S", {{5, {}}}, Owner::Agent));
	g.s.set_break_on_script_error(true, Owner::Agent);
	g.s.set_break_on_script_error(true);
	ENGINE_REQUIRE(g.s.open_project(g.folder.path)); // The same again.
	ENGINE_CHECK(g.s.break_on_script_error(Owner::Agent) && g.s.scripts_with_breakpoints().size() == 1);
	ENGINE_REQUIRE(g.s.open_project(other.path));
	ENGINE_CHECK(g.s.break_on_script_error(Owner::Person) && !g.s.break_on_script_error(Owner::Agent));
	ENGINE_CHECK(g.s.scripts_with_breakpoints().empty());
}

ENGINE_TEST(debug_breakpoints_says_where_each_stops_or_why_it_cannot)
{
	// 1 the table, 2 and 4 of start, 3 a comment, 5 to 8 tick, 9 to 11 on_stop, 12 the top level's end.
	const std::string text = "local S = { properties = { hp = 7 } }\nfunction S:start()\n\t-- nothing\n\tself.count = 0 end\nfunction S:tick(dt)\n\tself.count = self.count + 1\n"
							 "\tself.count = self.count + 0\nend\nfunction S:on_stop()\n\tself.gone = true\nend\nreturn S\n";
	Game g({{"S", text}});
	g.add("A");
	Tools t(g.s);
	const auto ask = [&] {
		return t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":6,"condition":"self.speed.x < 3"},{"line":3},{"line":1},{"line":12},{"line":10},{"line":900},{"line":7,"condition":"speed == 3"}]})");
	};
	auto said = ask();
	const auto point = [&](int index, const char* key) { return at(said, "scripts", 0, "breakpoints", index, key); };
	ENGINE_CHECK(point(0, "stops_at") == Json(6) && point(0, "why").is_null() && point(0, "reached") == Json(0));
	ENGINE_CHECK(point(1, "stops_at") == Json(4) && mentions(point(1, "why").as_string(), "the next that has some is 4"));
	ENGINE_CHECK(point(2, "stops_at").is_null() && mentions(point(2, "why").as_string(), "only while the script loads"));
	ENGINE_CHECK(point(3, "stops_at").is_null());
	ENGINE_CHECK(point(4, "stops_at") == Json(10) && point(4, "on_stop") == Json(true) && mentions(point(4, "why").as_string(), "on_stop"));
	ENGINE_CHECK(point(5, "stops_at").is_null() && mentions(point(5, "why").as_string(), "no code"));
	ENGINE_CHECK(mentions(at(said, "note").as_string(), "coroutine"));
	ENGINE_REQUIRE(g.s.play());
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:4")); // start, moved from the comment.
	(void)g.go_on();
	g.tick();
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	// Why a condition does not stop: how often it could not be compared, and the last reason.
	said = t.json("debug_breakpoints");
	ENGINE_CHECK(point(0, "failed").as_number() >= 1 && point(0, "failed") == point(0, "reached"));
	ENGINE_CHECK(mentions(point(0, "problem").as_string(), "self.speed is nil"));
	ENGINE_CHECK(mentions(point(6, "problem").as_string(), "speed is no variable of this function"));
	// Saved at a stop: the run has the old text until its tick ends, and the answers say so.
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":6}]})");
	g.tick();
	ENGINE_REQUIRE(g.s.script_stop() != nullptr);
	ENGINE_CHECK(at(t.json("debug_state"), "running_text_older").is_null());
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), "--\n" + text));
	ENGINE_CHECK(at(t.json("debug_state"), "running_text_older") == Json(true));
	said = t.json("debug_breakpoints");
	ENGINE_CHECK(at(said, "scripts", 0, "running_text_older") == Json(true) && point(0, "stops_at") == Json(6));
	ENGINE_REQUIRE(g.s.stop());
	// A text that is no Lua.
	write_file(g.file("S"), "local = 5\n");
	said = t.json("debug_breakpoints");
	ENGINE_CHECK(mentions(at(said, "scripts", 0, "problem").as_string(), "/Game/Scripts/S:1:"));
	ENGINE_CHECK(point(0, "stops_at").is_null() && mentions(point(0, "why").as_string(), "cannot be read"));
	// What is refused, with nothing changed, the switch beside it too.
	const auto kept = t.call("debug_breakpoints");
	for (const auto& [arguments, why] : std::map<std::string, std::string>{{R"({"script":"Scripts/None.lua","breakpoints":[{"line":1}],"break_on_error":true})", "No script Scripts/None.lua"},
			 {R"({"breakpoints":[{"line":1}],"break_on_error":true})", "needs the \"script\""},
			 {R"({"script":"Scripts/S.lua","breakpoints":[{"line":6},{"line":6,"condition":"self.count = 1"}],"break_on_error":true})", "'self.count = 1'"}}) {
		const auto refused = t.call("debug_breakpoints", arguments);
		if (!refused.starts_with("! ") || !mentions(refused, why)) test::report_failure(__FILE__, __LINE__, refused);
	}
	ENGINE_CHECK_EQ(t.call("debug_breakpoints"), kept);
}

ENGINE_TEST(an_agent_steps_with_the_answer_in_the_same_call)
{
	Game g({{"S", R"lua(local S = {}
local function twice(n)
	local twofold = n * 2
	return twofold
end
function S:start() self.count = 1 end
function S:tick(dt)
	self.count = twice(self.count)
	self.last = math.abs(self.count)
end
return S
)lua"}});
	const auto a = g.add("A");
	Tools t(g.s);
	// Nothing to go on with, and nothing to read.
	ENGINE_CHECK_EQ(str(at(t.json("debug_state"), "play_state")), std::string("editing"));
	ENGINE_CHECK(mentions(t.call("debug_variables"), "! No script is stopped"));
	for (const char* how : {"continue", "into", "break"}) ENGINE_CHECK(t.call("debug_continue", "{\"how\":\"" + std::string(how) + "\"}").starts_with("! "));
	ENGINE_CHECK(t.host.said.empty());
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":8}]})");
	t.json("play");
	ENGINE_CHECK(mentions(t.call("debug_continue", R"({"how":"over"})"), "! The game is running"));
	t.json("pause");
	const auto went = [&](const char* how) { return t.json("debug_continue", "{\"how\":\"" + std::string(how) + "\"}"); };
	auto state = t.json("step", R"({"ticks":5})"); // Its first tick stops, for `ticks` counts those that ended.
	ENGINE_CHECK_EQ(str(at(state, "stopped_at")), std::string("S:8"));
	ENGINE_CHECK(at(state, "ticks") == Json(0));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "reason")), std::string("breakpoint"));
	ENGINE_CHECK(mentions(t.host.said, "MCP: Step 0 ticks, stopped at S:8 (breakpoint set over MCP)\n"));
	ENGINE_CHECK_EQ(t.host.stops_logged, 1);
	ENGINE_CHECK_EQ(str(at(t.json("editor_status"), "stopped_at")), std::string("S:8"));
	state = went("into");
	ENGINE_CHECK_EQ(str(at(state, "went")), std::string("stopped"));
	ENGINE_CHECK_EQ(str(at(state, "stopped_at")), std::string("S:3"));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "reason")), std::string("step"));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "script")), std::string("/Game/Scripts/S"));
	ENGINE_CHECK(at(state, "stopped", "line") == Json(3) && at(state, "stopped", "entity") == Json(std::uint64_t(a)));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "name")), std::string("A"));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "callback")), std::string("tick"));
	// The stack from the function that stopped, and its values, in the same answer.
	ENGINE_CHECK_EQ(at(state, "stack").size(), std::size_t{2});
	ENGINE_CHECK_EQ(str(at(state, "stack", 0, "function")), std::string("twice"));
	ENGINE_CHECK(at(state, "stack", 1, "line") == Json(8) && at(state, "stack", 1, "frame") == Json(1) && at(state, "stack", 1, "begins") == Json(7));
	ENGINE_CHECK_EQ(str(at(named(at(state, "values"), "n"), "text")), std::string("1"));
	ENGINE_CHECK_EQ(str(at(named(at(state, "values"), "n"), "kind")), std::string("local"));
	{ // debug_state says the same.
		const auto again = t.json("debug_state");
		ENGINE_CHECK(at(again, "stack") == at(state, "stack") && at(again, "values") == at(state, "values"));
	}
	// The calling function's values, by its frame.
	auto seen = t.json("debug_variables", R"({"frame":1,"path":"self"})");
	ENGINE_CHECK_EQ(str(at(seen, "value", "type")), std::string("table"));
	ENGINE_CHECK_EQ(str(at(named(at(seen, "values"), "count"), "text")), std::string("1"));
	ENGINE_CHECK_EQ(str(at(named(at(seen, "values"), "count"), "path")), std::string("self.count"));
	ENGINE_CHECK(mentions(t.call("debug_variables", R"({"frame":9})"), "! there is no function 9"));
	ENGINE_CHECK(mentions(t.call("debug_variables", R"({"path":"self."})"), "! a name is missing"));
	ENGINE_CHECK(at(t.json("debug_variables", R"({"path":"slef"})"), "value", "unknown") == Json(true));
	ENGINE_CHECK_EQ(str(at(went("out"), "stopped_at")), std::string("S:9"));
	ENGINE_CHECK(mentions(t.host.said, "MCP: Step out from S:3, stopped at S:9 (step)\n"));
	ENGINE_CHECK(mentions(t.call("debug_continue", R"({"how":"break"})"), "! stopped at S:9"));
	state = went("over"); // To line 10, the function's end, or the tick's.
	if (at(state, "went").as_string() == "stopped") state = went("over");
	ENGINE_CHECK_EQ(str(at(state, "went")), std::string("tick finished"));
	ENGINE_CHECK_EQ(str(at(state, "play_state")), std::string("paused"));
	ENGINE_CHECK(at(state, "stopped").is_null() && at(state, "stack").is_null());
	ENGINE_CHECK(mentions(t.host.said, ", tick finished\n"));
	ENGINE_CHECK_EQ(g.number(a, "count"), 2.0);
	// From a paused game the next tick, up to its first line.
	ENGINE_CHECK_EQ(str(at(went("over"), "stopped_at")), std::string("S:8"));
	ENGINE_CHECK_EQ(str(at(went("over"), "stopped_at")), std::string("S:9"));
	// continue leaves the game as it was; break asks for the next line there is.
	ENGINE_CHECK_EQ(str(at(went("continue"), "went")), std::string("tick finished"));
	t.json("debug_breakpoints", R"({"breakpoints":[]})");
	ENGINE_CHECK(mentions(at(went("break"), "note").as_string(), "paused"));
	t.json("play");
	g.tick();
	state = t.json("debug_state");
	ENGINE_CHECK_EQ(str(at(state, "stopped", "reason")), std::string("break"));
	ENGINE_CHECK_EQ(str(at(state, "stopped_at")), std::string("S:8"));
	ENGINE_CHECK(at(state, "stopped", "asked_by") == Json::array({Json("you")}));
	ENGINE_CHECK_EQ(g.s.script_stop_line(), std::string("S:8 (break asked for over MCP)")); // What the window logs.
	ENGINE_CHECK_EQ(str(at(went("continue"), "went")), std::string("goes on"));
	ENGINE_CHECK_EQ(str(at(t.json("debug_state"), "play_state")), std::string("playing"));
	ENGINE_CHECK_EQ(g.errors(), std::string());
	// Input's ticks end there too.
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":8}]})");
	state = t.json("game_input", R"({"ticks":9})");
	ENGINE_CHECK_EQ(str(at(state, "stopped", "reason")), std::string("breakpoint"));
	ENGINE_CHECK(mentions(t.host.said, "MCP: Game input for 0 ticks, stopped at S:8"));
	// Every stop an answer told of was logged, and nothing else was.
	ENGINE_CHECK_EQ(t.host.stops_logged + 1, int(g.s.script_stops())); // The break's stop came in an update.
}

ENGINE_TEST(texts_of_any_bytes_reach_the_agent_and_their_paths_come_back)
{
	Game g({{"S", R"lua(local S = {}
function S:tick(dt)
	self.odd = '\255\\1"\0\n\195'
	self.plain = 'caf\195\169 \\1'
	self.long = ('x'):rep(4095) .. '\195\169' .. ('y'):rep(10)
	self.cut_odd = ('\255'):rep(5000)
	self.keys = { ['\255 "\\'] = { deep = 1 }, ['\195\169'] = 2, [3] = 3 }
	self.bad = 1
	local made = load('local q = ...\nerror("gone! \\255" .. ("\\195\\169"):rep(9000))', '=odd\254 name', 't', { error = error })
	made(5)
end
return S
)lua"}});
	g.add("A");
	Tools t(g.s);
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":8}],"break_on_error":true})");
	g.play_to_stop();
	const auto self = at(t.json("debug_variables", R"({"path":"self"})"), "values");
	const auto lists = [](const Json& value, const char* list) { return at(value, list) == Json::array({Json("text")}); };
	// No byte is lost: escaped, which the member "escaped" says.
	auto value = named(self, "odd");
	ENGINE_CHECK_EQ(str(at(value, "text")), std::string("\\255\\\\1\"\0\n\\195", 14));
	ENGINE_CHECK(lists(value, "escaped") && at(value, "cut").is_null());
	value = named(self, "plain"); // As it is, its backslash too.
	ENGINE_CHECK_EQ(str(at(value, "text")), std::string("caf\xc3\xa9 \\1"));
	ENGINE_CHECK(at(value, "escaped").is_null() && at(value, "cut").is_null());
	value = named(self, "long"); // Cut, and not within a character.
	ENGINE_CHECK_EQ(str(at(value, "text")), std::string(4095, 'x'));
	ENGINE_CHECK(lists(value, "cut") && at(value, "escaped").is_null());
	value = named(self, "cut_odd");
	ENGINE_CHECK_EQ(at(value, "text").as_string().size(), std::size_t{4 * 4096});
	ENGINE_CHECK(lists(value, "cut") && lists(value, "escaped"));
	// A key of such bytes: the path given leads to it.
	const auto keys = at(t.json("debug_variables", R"({"path":"self.keys"})"), "values");
	ENGINE_CHECK_EQ(keys.size(), std::size_t{3});
	bool found = false;
	for (const auto& key : keys.items()) {
		const auto path = at(key, "path").as_string();
		const auto back = t.json("debug_variables", remote::to_json(Json::object({{"path", path}})));
		ENGINE_CHECK_EQ(str(at(back, "value", "text")), str(at(key, "text")));
		if (at(key, "opens") == Json(true)) {
			found = true;
			ENGINE_CHECK_EQ(path, std::string("self.keys[\"\\255 \\\"\\\\\"]"));
			ENGINE_CHECK_EQ(str(at(back, "values", 0, "path")), path + ".deep");
		}
	}
	ENGINE_CHECK(found);
	// Pages.
	auto page = t.json("debug_variables", R"({"path":"self.keys","limit":2})");
	ENGINE_CHECK_EQ(at(page, "values").size(), std::size_t{2});
	ENGINE_CHECK(at(page, "cursor") == Json(2));
	page = t.json("debug_variables", R"({"path":"self.keys","limit":2,"cursor":2})");
	ENGINE_CHECK_EQ(at(page, "values").size(), std::size_t{1});
	ENGINE_CHECK(at(page, "cursor").is_null());
	// An uncaught error, in a chunk of an odd name: where it happened, with the values there.
	const auto state = t.json("debug_continue", R"({"how":"continue"})");
	ENGINE_CHECK_EQ(str(at(state, "went")), std::string("stopped"));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "reason")), std::string("script error"));
	ENGINE_CHECK_EQ(str(at(state, "stopped", "script")), std::string("odd\\254 name"));
	ENGINE_CHECK_EQ(str(at(state, "stopped_at")), std::string("odd\\254 name:2"));
	ENGINE_CHECK(at(state, "stopped", "escaped") == Json::array({Json("script"), Json("message")}));
	ENGINE_CHECK(at(state, "stopped", "cut") == Json::array({Json("message")}));
	const auto message = str(at(state, "stopped", "message"));
	ENGINE_CHECK(message.starts_with("gone! \\255\xc3\xa9") && message.ends_with("\xc3\xa9")); // Not cut within a character.
	ENGINE_CHECK_EQ(message.size(), std::size_t{4095 + 3});
	ENGINE_CHECK_EQ(str(at(named(at(state, "values"), "q"), "text")), std::string("5"));
	// The log has the error itself, and the place is written the same everywhere: there, in every refusal and in the lists.
	const std::string place = "stopped at odd\\254 name:2";
	ENGINE_CHECK(mentions(t.host.said, "MCP: Continue from S:8, " + place + " (script error, break set over MCP): gone! \\255\xc3\xa9"));
	ENGINE_CHECK_EQ(t.call("undo"), "! " + place + "; continue or stop first");
	ENGINE_CHECK_EQ(t.call("debug_continue", R"({"how":"break"})"), "! " + place + "; continue or stop first");
	{
		CommandRegistry registry;
		for (const auto& info : default_command_table()) ENGINE_REQUIRE(registry.add(info));
		t.host.commands = &registry;
		ENGINE_CHECK_EQ(t.call("command_run", R"({"id":"Edit.Duplicate"})"), "! " + place + "; continue or stop first");
		ENGINE_CHECK(mentions(t.call("commands_list"), "refused: stopped at odd\\\\254 name:2")); // As JSON has it.
		t.host.commands = nullptr;
	}
	// The whole answer is JSON a strict reader takes, also inside the message that carries it.
	const auto line = t.tools.handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"debug_state","arguments":{}}})");
	ENGINE_CHECK(remote::parse_json(line));
	ENGINE_CHECK(!mentions(line, "\xEF\xBF\xBD"));
	t.json("debug_continue", R"({"how":"over"})"); // From there.
	ENGINE_CHECK(mentions(t.host.said, "MCP: Step over from odd\\254 name:2"));
	ENGINE_CHECK(remote::is_utf8(t.host.said));
}

ENGINE_TEST(a_deep_stack_comes_in_pages)
{
	Game g({{"S", "local S = {}\nlocal function down(n)\n\tif n > 0 then return 1 + down(n - 1) end\n\treturn n\nend\nfunction S:tick(dt)\n\tself.x = down(150)\nend\nreturn S\n"}});
	g.add("A");
	Tools t(g.s);
	t.json("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":4}]})");
	g.play_to_stop();
	const auto first = t.json("debug_state");
	ENGINE_CHECK_EQ(at(first, "stack").size(), std::size_t{100});
	ENGINE_CHECK(at(first, "cursor") == Json(100));
	const auto rest = t.json("debug_state", R"({"cursor":100})");
	ENGINE_CHECK_EQ(at(rest, "stack").size(), std::size_t{52}); // 151 of down, and tick.
	ENGINE_CHECK(at(rest, "stack", 0, "frame") == Json(100) && at(rest, "cursor").is_null() && at(rest, "values").is_null());
	ENGINE_CHECK_EQ(str(at(rest, "stack", 51, "function")), std::string("tick"));
	ENGINE_CHECK_EQ(str(at(t.json("debug_variables", R"({"frame":150,"path":"n"})"), "value", "text")), std::string("150"));
}

// ---- How a stopped run ends ----

ENGINE_TEST(stop_and_restart_end_a_stopped_run_with_on_stop_and_no_error)
{
	// L asks for another scene and is stopped in that tick: what an aborted tick wanted is not done.
	Game g({{"S", counter}, {"L", "local L = {}\nfunction L:tick()\n\tengine.game.load_scene('two.scene')\n\tself.x = 1\nend\nfunction L:on_stop() print('L ended') end\nreturn L\n"}});
	g.add("A");
	ENGINE_REQUIRE(g.s.save(g.folder.path / "two.scene"));
	g.add("B", "L");
	ENGINE_REQUIRE(g.s.save(g.folder.path / "one.scene"));
	const auto edited = g.s.scene().snapshot().entities.size();
	for (const bool restart : {false, true}) {
		g.no_breakpoints();
		ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/L", {{4, {}}}));
		if (g.s.play_state() == PlayState::Editing) ENGINE_REQUIRE(g.s.play());
		g.tick();
		ENGINE_REQUIRE(g.s.script_stop() != nullptr);
		ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("L:4"));
		(void)g.output();
		const auto scene = g.s.play_scene();
		if (restart) ENGINE_REQUIRE(g.s.restart());
		else ENGINE_REQUIRE(g.s.stop());
		ENGINE_CHECK(g.s.script_stop() == nullptr);
		ENGINE_CHECK_EQ(g.errors(), std::string());
		ENGINE_CHECK_EQ(g.s.script_errors_since_play(), std::size_t{0});
		const auto said = g.output();
		ENGINE_CHECK(mentions(said, "stopped at 1"));
		ENGINE_CHECK(mentions(said, "L ended"));
		ENGINE_CHECK(g.s.play_state() == (restart ? PlayState::Playing : PlayState::Editing));
		if (!restart) {
			ENGINE_CHECK_EQ(g.s.scene().snapshot().entities.size(), edited);
			continue;
		}
		ENGINE_CHECK_EQ(g.s.play_scene(), scene); // Not two.scene.
		ENGINE_CHECK_EQ(g.s.runtime_ticks(), std::uint64_t{0});
		g.tick(); // A new world, stopped in as the last one: the debugger is attached to it.
		ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("L:4"));
	}
	ENGINE_REQUIRE(g.s.stop());
	// The editor works as before.
	ENGINE_REQUIRE(g.s.undo());
}

ENGINE_TEST(a_scene_a_script_loads_is_stopped_in_too)
{
	Game g({{"S", counter}, {"L", "local L = {}\nfunction L:tick()\n\tif engine.ticks() == 2 then engine.game.load_scene('two.scene') end\nend\nreturn L\n"}});
	g.add("A");
	ENGINE_REQUIRE(g.s.save(g.folder.path / "two.scene"));
	ENGINE_REQUIRE(g.s.new_scene());
	g.add("B", "L");
	ENGINE_REQUIRE(g.s.save(g.folder.path / "one.scene"));
	ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/L", {{3, {}}}));
	g.at(5);
	g.play_to_stop();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("L:3"));
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("L:3"));
	ENGINE_CHECK(g.go_on() == Went::GoesOn); // The end of that tick starts the other scene.
	ENGINE_CHECK_EQ(g.s.play_scene(), std::string("two.scene"));
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
}

ENGINE_TEST(a_session_that_ends_while_stopped_runs_the_tick_to_its_end)
{
	const Folder folder;
	write_file(folder.path / "Assets" / "Scripts" / "S.lua", counter);
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(folder.path));
		const auto made = s.execute(commands::CreateEntity{"A", {}, 0, 0, {}});
		ENGINE_REQUIRE(made);
		ENGINE_REQUIRE(s.assign_script(made.value().created.front(), s.assets().front().id));
		ENGINE_REQUIRE(s.set_script_breakpoints("/Game/Scripts/S", {{5, {}}}));
		ENGINE_REQUIRE(s.play());
		s.update(EditorSession::fixed_step);
		ENGINE_REQUIRE(s.script_stop() != nullptr);
	} // TickFiber's destructor ends the program were the tick, and the C++ objects of it, still on its stack.
	EditorSession next; // The thread can stop scripts again.
	ENGINE_REQUIRE(next.open_project(folder.path));
	ENGINE_REQUIRE(next.set_script_breakpoints("/Game/Scripts/S", {{5, {}}}));
}

// ---- Criterion 10: a run that was stopped is the run that was not ----

namespace {

gameplay::InputFrame act(int t)
{
	using gameplay::Action;
	gameplay::InputFrame input;
	const auto hold = [&](Action action, bool on) { input.held[std::size_t(action)] = on; };
	hold(Action::MoveForward, t % 240 < 150);
	hold(Action::MoveRight, t % 300 >= 230 && t % 300 < 260);
	hold(Action::Fire, t % 90 < 35);
	hold(Action::Jump, t % 180 == 70);
	input.pressed[std::size_t(gameplay::Action::Jump)] = t % 180 == 70;
	return input;
}

struct Played {
	std::string state;
	int breaks = 0;
	std::vector<EntityRecord> entities;
};

// Plays it for `ticks`, stopped at the breakpoints up to `most` times, looked at in every way each time.
Played play(const fs::path& project, const std::string& scene, int ticks, const std::map<std::string, std::vector<int>>& breakpoints, int most, bool step)
{
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	ENGINE_REQUIRE(s.load(project / scene));
	for (const auto& [script, lines] : breakpoints) {
		std::vector<EditorSession::ScriptBreakpoint> points;
		for (const int line : lines) points.push_back({line, {}});
		const auto set = s.set_script_breakpoints(script, points);
		ENGINE_REQUIRE(set);
		for (const auto& point : set.value().points) ENGINE_REQUIRE(point.place.line != 0);
	}
	ENGINE_REQUIRE(s.play());
	if (auto* game = s.game()) game->start();
	Played run;
	for (int t = 0; t < ticks; ++t) {
		ENGINE_REQUIRE(s.frame(1.5));
		if (auto* game = s.game()) game->look(t % 120 < 60 ? 2.5 : -2.0, 0.2);
		s.set_game_input(act(t));
		s.update(EditorSession::fixed_step);
		while (s.script_stop()) {
			if (++run.breaks >= most) s.clear_script_breakpoints();
			ENGINE_REQUIRE(s.frame(1.5));
			s.update(EditorSession::fixed_step);
			ENGINE_REQUIRE(s.script_debugger().stack());
			ENGINE_REQUIRE(s.script_debugger().children(0));
			(void)state_of(s);
			// Steps end the tick paused, so only within one callback; then on.
			ENGINE_REQUIRE(s.continue_script(step && run.breaks < most && run.breaks % 2 ? Resume::Into : Resume::Continue));
			if (s.play_state() == PlayState::Paused) ENGINE_REQUIRE(s.play());
		}
		if (auto* game = s.game()) game->update_view(); // As every host does each frame.
	}
	run.state = state_of(s);
	run.entities = s.scene().snapshot().entities;
	return run;
}

} // namespace

ENGINE_TEST(a_hundred_breaks_leave_the_physics_shooter_as_it_would_be)
{
	const auto free = play(sample, "physics_shooter.scene", 300, {}, 0, false);
	const auto stopped = play(sample, "physics_shooter.scene", 300, {{"/Game/Scripts/Gate", {56}}}, 100, false);
	ENGINE_CHECK_EQ(free.breaks, 0);
	ENGINE_CHECK_EQ(stopped.breaks, 100);
	ENGINE_CHECK(free.state.size() > 1000);
	ENGINE_CHECK(free.state == stopped.state);
	ENGINE_CHECK(free.entities == stopped.entities);
	// Inside a call of the engine's too, with steps between.
	const auto inner = play(sample, "physics_shooter.scene", 300, {{"/Game/Scripts/Gate", {15, 56}}}, 100, true);
	ENGINE_CHECK_EQ(inner.breaks, 100);
	ENGINE_CHECK(free.state == inner.state);
	std::printf("the Physics Shooter, 300 ticks: %d and %d breaks, state of %zu bytes %s\n", stopped.breaks, inner.breaks, free.state.size(),
		free.state == stopped.state && free.state == inner.state ? "the same" : "different");
}

ENGINE_TEST(a_hundred_breaks_leave_third_person_as_it_would_be)
{
	const auto free = play(third_person, "Scenes/level.scene", 200, {}, 0, false);
	const auto stopped = play(third_person, "Scenes/level.scene", 200, {{"/Game/Scripts/Goal", {22, 29}}}, 100, false);
	ENGINE_CHECK_EQ(stopped.breaks, 100);
	ENGINE_CHECK(free.state == stopped.state);
	ENGINE_CHECK(free.entities == stopped.entities);
	std::printf("Third Person, 200 ticks: %d breaks, state of %zu bytes %s\n", stopped.breaks, free.state.size(), free.state == stopped.state ? "the same" : "different");
}

// ---- What the Script Debugger panel shows (slice 3e) ----

using Owner = EditorSession::BreakpointOwner;

const DebugValueRow* row_named(const ScriptDebugView& view, std::string_view name)
{
	for (const auto& row : view.values())
		if (row.kind == DebugValueRow::Kind::Value && row.name == name) return &row;
	return nullptr;
}
std::vector<int> lines_wanted(const EditorSession& s, Owner owner = Owner::Person, const std::string& script = "/Game/Scripts/S")
{
	std::vector<int> lines;
	for (const auto& point : s.wanted_breakpoints(script, owner)) lines.push_back(point.line);
	return lines;
}

ENGINE_TEST(lines_are_followed_from_one_text_to_the_next)
{
	using Map = std::vector<int>;
	ENGINE_CHECK((line_map("a\nb\nc", "a\nb\nc") == Map{1, 2, 3}));
	ENGINE_CHECK((line_map("a\nb\nc", "x\ny\na\nb\nc") == Map{3, 4, 5}));  // Two above.
	ENGINE_CHECK((line_map("a\nb\nc", "a\nc") == Map{1, 0, 2}));           // One gone.
	ENGINE_CHECK((line_map("a\nb\nc", "a\nB\nc") == Map{1, 2, 3}));        // Changed in its place.
	ENGINE_CHECK((line_map("a\nb\nc\nd", "a\nB\nnew\nc\nd") == Map{1, 2, 4, 5}));
	ENGINE_CHECK((line_map("a\r\nb\r\nc\r\n", "new\na\nb\nc\n") == Map{2, 3, 4, 5})); // The line ends are not the line.
	ENGINE_CHECK((line_map("a\nx\nb\nx\nc", "x\nb\nx\nc\nz") == Map{0, 1, 2, 3, 4}));
	const auto map = line_map("a\nb\nc", "x\na\nc");
	ENGINE_CHECK_EQ(line_before(map, 1), 0);
	ENGINE_CHECK_EQ(line_before(map, 2), 1);
	ENGINE_CHECK_EQ(line_before(map, 3), 3);
	ENGINE_CHECK_EQ(line_before(map, 0), 0);
	ENGINE_CHECK_EQ(line_before(map, 9), 0);
	// Two texts with nothing in common, too long to compare each line with each: still an answer, and a quick one.
	std::string one, two;
	for (int i = 0; i < 20000; ++i) one += "a" + std::to_string(i) + "\n", two += "b" + std::to_string(i) + "\n";
	const auto whole = line_map(one, two);
	ENGINE_CHECK_EQ(whole.size(), std::size_t{20001});
}

ENGINE_TEST(the_debugger_shows_where_a_script_is_stopped_and_its_values)
{
	const std::string text = R"lua(local S = {}
local limit = 3
function S:start()
	self.list = {}
	for i = 1, 250 do self.list[i] = i end
	self.say = 'two\nlines'
	self.long = string.rep('x', 500)
	self.deep = { inner = { value = 42 } }
end
function S:help(amount)
	local twice = amount * 2
	return twice + limit
end
function S:tick(dt)
	local answer = self:help(4)
	self.answer = answer
end
return S
)lua";
	Game g({{"S", text}});
	const auto id = g.add("Front door");
	ScriptDebugView view;
	ENGINE_CHECK(view.update(g.s, 0));
	ENGINE_CHECK(!view.stopped());
	ENGINE_CHECK(mentions(view.message(), "then Play"));
	g.at(12);
	g.play_to_stop();
	ENGINE_CHECK(view.update(g.s, 0.1));
	ENGINE_CHECK(view.stopped());
	ENGINE_CHECK(view.message().empty());
	ENGINE_CHECK_EQ(view.headline(), std::string("Stopped at S:12 (breakpoint)"));
	ENGINE_CHECK_EQ(view.where(), "In tick of Front door (entity " + std::to_string(id) + ")");
	ENGINE_CHECK_EQ(view.source_script(), std::string("/Game/Scripts/S"));
	ENGINE_CHECK_EQ(view.source(), text);
	ENGINE_CHECK_EQ(view.source_line(), 12);
	ENGINE_REQUIRE(view.frames().size() == 2);
	ENGINE_CHECK_EQ(view.frames()[0].line, 12);
	ENGINE_CHECK_EQ(view.frames()[1].line, 15);
	ENGINE_CHECK(mentions(view.frames()[1].text, "tick  S:15"));
	// The function's own come before `self`, which is open.
	ENGINE_REQUIRE(view.values().size() > 3);
	ENGINE_CHECK_EQ(view.values()[0].name, std::string("amount"));
	ENGINE_CHECK_EQ(view.values()[1].name, std::string("twice"));
	ENGINE_CHECK_EQ(view.values()[1].text, std::string("8"));
	ENGINE_CHECK_EQ(view.values()[2].name, std::string("self"));
	ENGINE_CHECK(view.values()[2].open);
	const auto* say = row_named(view, "say");
	ENGINE_REQUIRE(say);
	ENGINE_CHECK_EQ(say->text, std::string("\"two\\nlines\"")); // One line.
	ENGINE_CHECK_EQ(say->depth, 1);
	const auto* whole = row_named(view, "long");
	ENGINE_REQUIRE(whole);
	ENGINE_CHECK(whole->text.size() < 200);
	ENGINE_CHECK_EQ(whole->whole.size(), std::size_t{502});
	// Nothing changed: nothing is read again.
	const auto builds = view.builds();
	for (int i = 0; i < 20; ++i) ENGINE_CHECK(!view.update(g.s, 0.11 + i * 0.001));
	ENGINE_CHECK_EQ(view.builds(), builds);
	// A table opens and closes, and a long one comes by the hundred.
	const auto before = view.values().size();
	const auto list = row_named(view, "list")->path;
	view.toggle(g.s, list);
	ENGINE_CHECK_EQ(view.values().size(), before + 101); // A hundred, and the row that offers more.
	view.show_more(g.s, list);
	ENGINE_CHECK_EQ(view.values().size(), before + 201);
	view.show_more(g.s, list);
	ENGINE_CHECK_EQ(view.values().size(), before + 250);
	view.toggle(g.s, list);
	ENGINE_CHECK_EQ(view.values().size(), before);
	view.toggle(g.s, row_named(view, "deep")->path);
	view.toggle(g.s, row_named(view, "inner")->path);
	ENGINE_REQUIRE(row_named(view, "value"));
	ENGINE_CHECK_EQ(row_named(view, "value")->depth, 3);
	// The caller: its line, text and values.
	const auto source = view.source_revision();
	view.choose_frame(g.s, 1);
	ENGINE_CHECK_EQ(view.frame(), 1);
	ENGINE_CHECK_EQ(view.source_line(), 15);
	ENGINE_CHECK(view.source_revision() > source);
	ENGINE_CHECK(row_named(view, "dt") != nullptr);
	ENGINE_CHECK(row_named(view, "twice") == nullptr);
	ENGINE_CHECK(row_named(view, "value") != nullptr); // What was opened in self stays open.
	view.choose_frame(g.s, 7);
	ENGINE_CHECK_EQ(view.frame(), 1);
	// A step: the new line, at the top function, with what was open.
	ENGINE_CHECK(g.go_on(Resume::Out) == Went::Stopped);
	ENGINE_CHECK(view.update(g.s, 0.2));
	ENGINE_CHECK_EQ(view.frame(), 0);
	ENGINE_CHECK_EQ(view.source_line(), 15 + (g.s.script_stop()->line == 16));
	ENGINE_CHECK(row_named(view, "value") != nullptr);
	g.no_breakpoints();
	(void)g.go_on();
	ENGINE_CHECK(view.update(g.s, 0.3));
	ENGINE_CHECK(!view.stopped());
	ENGINE_CHECK(view.frames().empty() && view.values().empty() && view.headline().empty());
	ENGINE_CHECK(mentions(view.message(), "Break stops"));
	ENGINE_REQUIRE(g.s.pause());
	ENGINE_CHECK(view.update(g.s, 0.4));
	ENGINE_CHECK(mentions(view.message(), "paused"));
}

ENGINE_TEST(a_stop_at_an_error_shows_the_error_and_a_newer_text_is_said)
{
	const std::string failing = "local S = {}\nfunction S:tick()\n\tlocal a = nil\n\terror('no\\nway')\nend\nreturn S\n";
	Game g({{"S", failing}});
	g.add("A");
	g.s.set_break_on_script_error(true);
	ScriptDebugView view;
	g.play_to_stop();
	view.update(g.s, 0);
	ENGINE_CHECK(mentions(view.headline(), "Stopped at S:4 (script error)"));
	ENGINE_CHECK(mentions(view.headline(), "way"));
	ENGINE_CHECK_EQ(view.source_line(), 4); // Of the script's function, not of error() itself.
	ENGINE_CHECK(!view.running_text_older());
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), "--\n" + failing));
	view.follow(g.s);
	view.update(g.s, 0.01);
	ENGINE_CHECK(view.running_text_older());
	ENGINE_CHECK_EQ(view.source(), failing); // What runs, not what the file holds.
}

ENGINE_TEST(a_click_sets_a_breakpoint_where_a_stop_can_be)
{
	Game g({{"S", "local S = {}\nfunction S:tick()\n\t-- a comment\n\n\tself.n = 1\n\tself.m = 2\nend\nreturn S\n"}});
	g.add("A");
	const std::string script = "/Game/Scripts/S";
	ScriptDebugView view;
	view.update(g.s, 0);
	// Asked for at a comment: at the next line with code, and kept there.
	const auto moved = view.toggle_breakpoint(g.s, script, 3);
	ENGINE_REQUIRE(moved);
	ENGINE_CHECK(moved.value().set);
	ENGINE_CHECK_EQ(moved.value().line, 5);
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{5}));
	ENGINE_CHECK(view.update(g.s, 0.01));
	auto marks = view.marks(script);
	ENGINE_REQUIRE(marks.size() == 1);
	ENGINE_CHECK(marks[0].line == 5 && marks[0].person && !marks[0].agent && marks[0].stops && !marks[0].conditional);
	// Again at the comment: there is one already.
	ENGINE_REQUIRE(view.toggle_breakpoint(g.s, script, 3));
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{5}));
	// Where nothing stops is refused with the reason, and nothing changes.
	const auto top = view.toggle_breakpoint(g.s, script, 1);
	ENGINE_REQUIRE(!top);
	ENGINE_CHECK(mentions(top.error().message, "while the script loads"));
	const auto nowhere = view.toggle_breakpoint(g.s, script, 400);
	ENGINE_REQUIRE(!nowhere);
	ENGINE_CHECK(mentions(nowhere.error().message, "no code"));
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{5}));
	// A condition takes the place of the one there; one that does not read changes nothing.
	ENGINE_REQUIRE(view.set_condition(g.s, script, 3, "self.n == 1"));
	ENGINE_CHECK((g.s.wanted_breakpoints(script, Owner::Person) == std::vector<EditorSession::ScriptBreakpoint>{{5, "self.n == 1"}}));
	ENGINE_CHECK(!view.set_condition(g.s, script, 5, "self.n = 1"));
	ENGINE_CHECK((g.s.wanted_breakpoints(script, Owner::Person) == std::vector<EditorSession::ScriptBreakpoint>{{5, "self.n == 1"}}));
	// An agent's at the same line is another one: the person's click takes only their own.
	ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {{5, {}}, {6, {}}}, Owner::Agent));
	view.update(g.s, 0.02);
	marks = view.marks(script);
	ENGINE_REQUIRE(marks.size() == 2);
	ENGINE_CHECK(marks[0].person && marks[0].agent && !marks[0].conditional); // The agent's always stops.
	ENGINE_CHECK(!marks[1].person && marks[1].agent);
	const auto off = view.toggle_breakpoint(g.s, script, 5);
	ENGINE_REQUIRE(off);
	ENGINE_CHECK(!off.value().set);
	ENGINE_CHECK(lines_wanted(g.s).empty());
	ENGINE_CHECK((lines_wanted(g.s, Owner::Agent) == std::vector<int>{5, 6}));
	view.remove(g.s, script, 6, Owner::Agent);
	ENGINE_CHECK((lines_wanted(g.s, Owner::Agent) == std::vector<int>{5}));
	// What each was reached and stopped is in its row, a condition that cannot be compared too.
	ENGINE_REQUIRE(view.set_condition(g.s, script, 6, "self.nothing.there < 3"));
	g.play_to_stop();
	(void)g.go_on();
	view.update(g.s, 10);
	ENGINE_REQUIRE(view.breakpoints().size() == 2);
	ENGINE_CHECK(view.breakpoints()[0].owner == Owner::Person); // Theirs first.
	ENGINE_CHECK(mentions(view.breakpoints()[0].why, "could not be compared"));
	ENGINE_CHECK_EQ(view.breakpoints()[0].text, std::string("S:6  if self.nothing.there < 3"));
	ENGINE_CHECK(mentions(view.breakpoints()[1].use, "reached 1, stopped 1"));
	// The counts are looked at again four times a second, not every frame.
	for (int i = 0; i < 3 && !g.s.script_stop(); ++i) g.tick();
	(void)g.go_on();
	g.s.clear_script_breakpoints(Owner::Person);
	ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {{5, "self.n == 100"}}, Owner::Agent));
	view.update(g.s, 20);
	const auto use = view.breakpoints()[0].use;
	g.tick(3);
	view.update(g.s, 20.01);
	ENGINE_CHECK_EQ(view.breakpoints()[0].use, use);
	view.update(g.s, 20.5);
	ENGINE_CHECK(view.breakpoints()[0].use != use);
}

ENGINE_TEST(a_persons_breakpoints_follow_their_lines_and_an_agents_do_not)
{
	Game g;
	g.add("A");
	const std::string script = "/Game/Scripts/S";
	ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {{4, {}}, {5, "self.count >= 0"}}));
	ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {{6, {}}}, Owner::Agent));
	ScriptDebugView view;
	view.update(g.s, 0);
	// Edited, not running: the saved text is the one they go by.
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), "--\n--\n" + counter));
	view.follow(g.s);
	ENGINE_CHECK((g.s.wanted_breakpoints(script, Owner::Person) == std::vector<EditorSession::ScriptBreakpoint>{{6, {}}, {7, "self.count >= 0"}}));
	ENGINE_CHECK((lines_wanted(g.s, Owner::Agent) == std::vector<int>{6}));
	ENGINE_CHECK(view.take_notes().empty());
	// While stopped the running text counts, and it is replaced when the tick has ended.
	view.update(g.s, 1);
	g.play_to_stop();
	view.update(g.s, 2);
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), counter));
	view.follow(g.s);
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{6, 7}));
	view.update(g.s, 2.1);
	ENGINE_CHECK(view.running_text_older());
	// A step on: what is shown is what runs, not what the file holds.
	ENGINE_CHECK(g.go_on(Resume::Over) == Went::Stopped);
	view.update(g.s, 2.2);
	ENGINE_CHECK_EQ(view.source_line(), 7);
	ENGINE_CHECK_EQ(view.source(), "--\n--\n" + counter);
	g.s.clear_script_breakpoints(Owner::Agent);
	while (g.s.script_stop()) (void)g.go_on();
	view.follow(g.s);
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{4, 5}));
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:4"));
	while (g.s.script_stop()) (void)g.go_on();
	// One whose line is gone goes with it, and that is said.
	std::string cut = counter;
	const std::string line = "\tlocal before = self.count\n";
	cut.replace(cut.find(line), line.size(), "");
	cut.replace(cut.find("self.hp = before"), 16, "self.hp = 1");
	view.update(g.s, 3);
	view.update(g.s, 3.01);
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), cut));
	view.update(g.s, 3.02); // The run took it: noticed at once, not when files are looked at again.
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{4}));
	const auto notes = view.take_notes();
	ENGINE_REQUIRE(notes.size() == 1);
	ENGINE_CHECK(mentions(notes[0], "S:4 went with its line"));
	ENGINE_CHECK(view.take_notes().empty());
}

// The run takes a changed file and runs ticks in one update: the breakpoints have moved in between, with no frame drawn.
ENGINE_TEST(no_tick_runs_a_new_text_with_breakpoints_at_the_old_lines)
{
	// Line 7 never runs. With three lines on top it is the `if`, which always does.
	const std::string text = "local S = {}\nfunction S:start() self.n = 0 end\nfunction S:tick()\n\tself.n = self.n + 1\n\tself.m = self.n\n\tif self.n < 0 then\n\t\tself.dead = 1\n\tend\nend\nreturn S\n";
	const std::string longer = "--\n--\n--\n" + text;
	Game g({{"S", text}});
	const auto id = g.add("A");
	ScriptDebugView view;
	g.s.on_script_texts_changed = [&] { view.follow(g.s); };
	g.at(7);
	view.update(g.s, 0);
	ENGINE_REQUIRE(g.s.play());
	g.tick(3);
	view.update(g.s, 0.1);
	// By another program, seen by the update that then runs ticks.
	write_file(g.file("S"), longer);
	for (int i = 0; i < 6; ++i) g.s.update(100ms);
	ENGINE_CHECK(g.s.script_stop() == nullptr);
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{10}));
	ENGINE_CHECK(g.number(id, "n") > 10);
	// The other way about: one that is reached is not missed in the first tick.
	g.at(8);
	view.update(g.s, 0.2);
	while (g.s.script_stop()) (void)g.go_on();
	g.no_breakpoints();
	g.tick(2);
	g.at(8);
	view.update(g.s, 0.3);
	write_file(g.file("S"), text);
	g.s.update(500ms);
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
	// At a stop the text waits for the tick's end, which `continue_script` runs; the next tick stops at the line's new place.
	ENGINE_REQUIRE(g.s.save_script(g.script("S"), longer));
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{5}));
	ENGINE_CHECK(g.go_on() == Went::GoesOn);
	ENGINE_CHECK((lines_wanted(g.s) == std::vector<int>{8}));
	g.tick();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:8"));
	// Changed while editing and played before anything was drawn.
	ENGINE_REQUIRE(g.s.stop());
	view.update(g.s, 0.4);
	write_file(g.file("S"), text);
	g.play_to_stop();
	ENGINE_CHECK_EQ(g.s.script_stop_text(), std::string("S:5"));
}

ENGINE_TEST(a_persons_breakpoints_are_remembered_and_an_agents_are_not)
{
	Folder settings, other;
	const auto file = settings.path / "breakpoints.txt";
	const std::string script = "/Game/Scripts/S", quoted = "self.name == \"a \\\"b\\\"\"";
	write_file(other.path / "Assets" / "Scripts" / "S.lua", counter);
	Game g({{"S", counter}, {"T", counter}});
	{
		RememberedBreakpoints remembered(file);
		ENGINE_CHECK(remembered.sync(g.s).empty());
		ENGINE_CHECK(!fs::exists(file)); // Nothing to remember.
		ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {{5, quoted}, {6, {}}}));
		ENGINE_REQUIRE(g.s.set_script_breakpoints("/Game/Scripts/T", {{4, {}}}));
		ENGINE_REQUIRE(g.s.set_script_breakpoints(script, {{4, {}}}, Owner::Agent));
		g.s.set_break_on_script_error(true);
		ENGINE_CHECK(remembered.sync(g.s).empty());
		ENGINE_CHECK_EQ(remembered.of(g.folder.path).size(), std::size_t{3});
		ENGINE_CHECK(!mentions(read_file(file), "\"/Game/Scripts/S\" 4"));
		ENGINE_CHECK(!fs::exists(g.folder.path / "breakpoints.txt"));
	}
	// The next session, and another project in it: each has its own.
	fs::remove(g.file("T"));
	{
		EditorSession s;
		RememberedBreakpoints remembered(file);
		ENGINE_REQUIRE(s.open_project(g.folder.path));
		const auto said = remembered.sync(s);
		ENGINE_REQUIRE(said.size() == 1);
		ENGINE_CHECK(mentions(said[0], "The breakpoints in T are not set again"));
		ENGINE_CHECK((s.wanted_breakpoints(script, Owner::Person) == std::vector<EditorSession::ScriptBreakpoint>{{5, quoted}, {6, {}}}));
		ENGINE_CHECK(s.wanted_breakpoints(script, Owner::Agent).empty());
		ENGINE_CHECK(!s.break_on_script_error(Owner::Person));
		// One is taken away; T's, whose script may be back, stay in the file.
		ENGINE_REQUIRE(s.set_script_breakpoints(script, {{6, {}}}));
		ENGINE_CHECK(remembered.sync(s).empty());
		ENGINE_CHECK_EQ(remembered.of(g.folder.path).size(), std::size_t{2});
		ENGINE_REQUIRE(s.open_project(other.path));
		ENGINE_CHECK(remembered.sync(s).empty());
		ENGINE_CHECK(s.wanted_breakpoints(script, Owner::Person).empty());
		ENGINE_REQUIRE(s.set_script_breakpoints(script, {{8, {}}}));
		ENGINE_CHECK(remembered.sync(s).empty());
		ENGINE_CHECK_EQ(remembered.of(other.path).size(), std::size_t{1});
		ENGINE_CHECK_EQ(remembered.of(g.folder.path).size(), std::size_t{2});
		// All removed: the project is not in the file any more.
		s.clear_script_breakpoints(Owner::Person);
		ENGINE_CHECK(remembered.sync(s).empty());
		ENGINE_CHECK(remembered.of(other.path).empty());
	}
	// Those of a script that is gone are set again when it is back, beside what was set there meanwhile, or removed with the others.
	{
		const auto points = [](const EditorSession& s) { return s.wanted_breakpoints("/Game/Scripts/T", Owner::Person); };
		EditorSession s;
		RememberedBreakpoints remembered(file);
		ENGINE_REQUIRE(s.open_project(g.folder.path));
		ENGINE_CHECK_EQ(remembered.sync(s).size(), std::size_t{1});
		ENGINE_CHECK(remembered.missing());
		ENGINE_REQUIRE(s.rescan_assets());
		ENGINE_CHECK(remembered.sync(s).empty()); // Said once.
		write_file(g.file("T"), counter);
		ENGINE_REQUIRE(s.rescan_assets());
		ENGINE_CHECK(remembered.sync(s).empty());
		ENGINE_CHECK(!remembered.missing());
		ENGINE_CHECK((points(s) == std::vector<EditorSession::ScriptBreakpoint>{{4, {}}}));
		ENGINE_CHECK_EQ(remembered.of(g.folder.path).size(), std::size_t{2});
		fs::remove(g.file("T"));
	}
	{
		EditorSession s;
		RememberedBreakpoints remembered(file);
		ENGINE_REQUIRE(s.open_project(g.folder.path));
		ENGINE_CHECK_EQ(remembered.sync(s).size(), std::size_t{1});
		remembered.forget_missing();
		ENGINE_CHECK(!remembered.missing());
		ENGINE_CHECK(remembered.sync(s).empty());
		ENGINE_CHECK_EQ(remembered.of(g.folder.path).size(), std::size_t{1}); // S's.
		RememberedBreakpoints next(file);
		EditorSession again;
		ENGINE_REQUIRE(again.open_project(g.folder.path));
		ENGINE_CHECK(next.sync(again).empty()); // No warning any more.
	}
	// Lines that do not read are skipped, and another file is not taken for one.
	const auto folder = remote::escape_bytes(fs::weakly_canonical(other.path).generic_string(), false);
	write_file(file, "ENGINE_BREAKPOINTS 1\nat \"/Game/Scripts/S\" 3 \"\"\nproject \"" + folder + "\"\nat \"/Game/Scripts/S\" x \"\"\nat \"/Game/Scripts/S\" 0 \"\"\nwhat\nat \"/Game/Scripts/S\" 6 \"\"\n");
	RememberedBreakpoints broken(file);
	ENGINE_REQUIRE(broken.of(other.path).size() == 1);
	ENGINE_CHECK_EQ(broken.of(other.path)[0].point.line, 6);
	write_file(file, "ENGINE_BREAKPOINTS 2\nproject \"" + folder + "\"\nat \"/Game/Scripts/S\" 6 \"\"\n");
	ENGINE_CHECK(broken.of(other.path).empty());
}

ENGINE_TEST(an_agent_cannot_run_the_users_debugger_commands)
{
	Game g;
	g.add("A");
	Tools t(g.s);
	CommandRegistry registry;
	int ran = 0;
	for (auto command : default_command_table()) {
		const auto id = command.id;
		ENGINE_REQUIRE(registry.add(std::move(command)));
		ENGINE_REQUIRE(registry.bind(id, [&] { ++ran; }));
	}
	t.host.commands = &registry;
	for (const char* id : {"Debug.Continue", "Debug.StepInto", "Debug.ToggleBreakpoint", "Debug.BreakOnErrors", "Debug.ClearBreakpoints"}) {
		const auto said = t.call("command_run", std::string("{\"id\":\"") + id + "\"}");
		ENGINE_CHECK(said.starts_with("! "));
		ENGINE_CHECK(mentions(said, "debug_breakpoints and debug_continue"));
	}
	ENGINE_CHECK_EQ(ran, 0);
}

// ---- The real editor, closed while stopped ----

#if defined(ENGINE_EDITOR_EXE)
ENGINE_TEST(a_hidden_editor_closed_while_stopped_ends_cleanly)
{
	const Folder folder;
	write_file(folder.path / "Assets" / "Scripts" / "S.lua", counter);
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(folder.path));
		const auto made = s.execute(commands::CreateEntity{"A", {}, 0, 0, {}});
		ENGINE_REQUIRE(made);
		ENGINE_REQUIRE(s.assign_script(made.value().created.front(), s.assets().front().id));
		ENGINE_REQUIRE(s.save(folder.path / "one.scene"));
	}
	for (const bool stopped : {true, false}) {
		const auto log = folder.path / "game.log", perf = folder.path / "perf.log";
		std::vector<std::wstring> arguments{L"--hidden", L"--config-dir", (folder.path / "cfg").wstring(), L"--project", folder.path.wstring(), L"--scene",
			(folder.path / "one.scene").wstring(), L"--perf-run", L"2", L"--perf-log", perf.wstring(), L"--game-log", log.wstring()};
		if (stopped) arguments.insert(arguments.end(), {L"--break-at", L"/Game/Scripts/S:5"});
		const auto run = test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), arguments, {}, {}, 90000);
		ENGINE_REQUIRE(run.started);
		ENGINE_CHECK(!run.timed_out);
		if (run.exit_code != 0) test::report_failure(__FILE__, __LINE__, "exit " + std::to_string(run.exit_code) + ": " + run.err);
		const auto text = read_file(log);
		ENGINE_CHECK(!text.empty());
		ENGINE_CHECK_EQ(mentions(text, " stopped=S:5"), stopped);
		ENGINE_CHECK_EQ(mentions(text, "closed_while_stopped=ok errors=0"), stopped);
		ENGINE_CHECK_EQ(mentions(text, "script_said stopped at 0"), stopped); // on_stop's own words.
	}
	// Its panels: the Inspector shows the running value beside the scene's.
	const auto map = folder.path / "map.txt";
	const auto capture = [&](std::vector<std::wstring> more) {
		std::vector<std::wstring> arguments{L"--hidden", L"--config-dir", (folder.path / "cfg").wstring(), L"--project", folder.path.wstring(), L"--scene",
			(folder.path / "one.scene").wstring(), L"--select", L"A", L"--panel", L"Inspector", L"--ui-map", map.wstring(), L"--screenshot", (folder.path / "shot.ppm").wstring(),
			L"--screenshot-frame", L"120", L"--game-log", (folder.path / "steps.log").wstring(), L"--run", L"Play.Play"};
		arguments.insert(arguments.end(), more.begin(), more.end());
		fs::remove(map);
		const auto run = test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), arguments, {}, {}, 90000);
		ENGINE_REQUIRE(run.started);
		ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
		return read_file(map);
	};
	ENGINE_CHECK(mentions(capture({L"--break-at", L"/Game/Scripts/S:5"}), "Details.Script.Now.hp"));
	// Not stopped it has none; and each Step says so once in the Message Log, with no empty line.
	ENGINE_CHECK(!mentions(capture({L"--run", L"Play.Pause"}), "Details.Script.Now.hp"));
	const auto successes = [&] {
		const auto text = read_file(folder.path / "steps.log");
		const auto at = text.rfind(" log_success=");
		ENGINE_REQUIRE(at != std::string::npos);
		return std::stoi(text.substr(at + 13));
	};
	const int paused = successes();
	(void)capture({L"--run", L"Play.Pause", L"--run", L"Play.Step", L"--run", L"Play.Step"});
	ENGINE_CHECK_EQ(successes(), paused + 2);
	const auto wrong = test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), {L"--hidden", L"--config-dir", (folder.path / "cfg").wstring(), L"--break-at", L"S"}, {}, {}, 60000);
	ENGINE_CHECK_EQ(wrong.exit_code, DWORD(1));
	ENGINE_CHECK(mentions(wrong.err, "--break-at takes a script and a line"));
}

// The session of slice 3d's evidence by clicks and keys, in the hidden editor: they are given to ImGui alone, so nothing of the
// user's mouse, keyboard or focus is used (Tests/RealInput/milestone13_scripts.ps1 does it with those).
ENGINE_TEST(a_debugging_session_by_clicks_and_keys_keeps_unsaved_text)
{
	const Folder folder;
	const auto script = folder.path / "Assets" / "Scripts" / "S.lua";
	// With a function that the tick calls at line 7, for a step into it and out again.
	std::string text = counter;
	text.replace(text.find("before\nend"), 6, "before\n\tself:note()");
	text.replace(text.find("return S"), 0, "function S:note()\n\tself.noted = self.count\nend\n");
	write_file(script, text);
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(folder.path));
		const auto made = s.execute(commands::CreateEntity{"A", {}, 0, 0, {}});
		ENGINE_REQUIRE(made);
		ENGINE_REQUIRE(s.assign_script(made.value().created.front(), s.assets().front().id));
		ENGINE_REQUIRE(s.save(folder.path / "one.scene"));
	}
	const auto work = [&](const std::string& steps, std::vector<std::wstring> more = {}) {
		write_file(folder.path / "steps.txt", steps);
		std::vector<std::wstring> arguments{L"--hidden", L"--config-dir", (folder.path / "cfg").wstring(), L"--project", folder.path.wstring(), L"--scene",
			(folder.path / "one.scene").wstring(), L"--ui-map", (folder.path / "map.txt").wstring(), L"--ui-steps", (folder.path / "steps.txt").wstring()};
		arguments.insert(arguments.end(), more.begin(), more.end());
		return test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), arguments, {}, {}, 90000);
	};
	const std::vector<std::wstring> opened{L"--select", L"A", L"--run", L"Window.ScriptEditor"};
	const auto run = work(R"(# The script, by its asset.
double_click Asset.Scripts/S.lua
expect script_open=/Game/Scripts/S
# A line typed above and not saved: the click is on the typed line 6, which is line 5 of what runs.
click Script.Text
key Ctrl+Home
type --
key Enter
expect script_unsaved=1
click Script.Break.6
expect first_breakpoint=S:5
expect breakpoints_mine=1
# F9 takes the one at the cursor's line, and sets it again.
click Script.Text
key Ctrl+Home
key Down
key Down
key Down
key Down
key Down
key F9
expect breakpoints_mine=0
key F9
expect first_breakpoint=S:5
click Play.Simulate
expect debug_stop=S:5
expect debug_panel=1
expect debug_older=0
expect script_unsaved=1
# Keys, in the Script Editor and in the panel.
click Script.Text
key F10
expect debug_stop=S:6
click Debug.Text
key F11
expect debug_stop=S:7
key F11
expect debug_stop=S:12
key Shift+F11
expect debug_stop=S:8
expect debug_stops=5
# A value opens and closes.
click Debug.Value.self
key F5
expect debug_stop=S:5
expect debug_stops=6
# The buttons of the panel.
click Debug.StepOver
expect debug_stop=S:6
click Debug.StepOut
expect script_unsaved=1
click Debug.BreakOnErrors
expect break_on_errors=1
# A condition by the right mouse button, in the panel's own column.
expect debug_panel=1
right_click Debug.Breakpoint.0
click Breakpoint.Condition
type self.count == 6
key Enter
expect breakpoint_conditions=1
expect breakpoints_mine=1
click Debug.Continue
expect debug_stop=S:5
click Debug.Breakpoint.0.Remove
expect breakpoints=0
click Debug.Continue
expect debug_stop=-
click Play.Stop
expect script_unsaved=1
)", opened);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	if (run.exit_code != 0) test::report_failure(__FILE__, __LINE__, "exit " + std::to_string(run.exit_code) + ": " + run.err);
	ENGINE_CHECK_EQ(read_file(script), text); // Nothing was saved by any of it.
	// A step that cannot be done is a failure, and only a hidden editor takes steps.
	const auto wrong = work("key NoSuchKey\n");
	ENGINE_CHECK_EQ(wrong.exit_code, DWORD(1));
	ENGINE_CHECK(mentions(wrong.err, "step 1"));
}
#endif
