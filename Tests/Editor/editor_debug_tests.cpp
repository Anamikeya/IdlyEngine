// Stopping a run in a script, without a window (Milestone 13, slice 3c; docs/MILESTONE_13_PLAN.md, 2.3): the tick on its own
// stack, what a stopped editor allows and what it refuses, what comes after the tick, how a stopped run ends, and
// breakpoints judged by the text that runs. Real EditorSession, scenes, Box3D, Lua, MCP tools; the last cases start the real
// editor with --hidden, whose window is never shown.
#include "engine/test/test.h"

#include "child_process.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RemoteTools.hpp>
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
#include <vector>

using namespace engine;
using namespace engine::editor;
using namespace std::chrono_literals;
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
	const MessageLog* messages() const override { return nullptr; }
	const CommandRegistry* registry() const override { return nullptr; }
	bool busy() const override { return false; }
	void log(Severity, std::string, LogLink) override {}
	void document_changed(const fs::path&) override {}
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
};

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

// Every tool of the table is in one of the two lists, so a new one has to be put in one. command_run needs a window's
// commands, and is tried with each of them in slice 3d.
ENGINE_TEST(every_mcp_tool_works_or_is_refused_while_stopped)
{
	Game g;
	const auto a = g.add("A");
	ENGINE_REQUIRE(g.s.save(g.folder.path / "one.scene"));
	ENGINE_REQUIRE(g.s.create_material("Stone"));
	g.at(5);
	g.play_to_stop();
	Tools t(g.s);
	const std::string id = std::to_string(a), refusal = "stopped at S:5; continue or stop first";
	const std::map<std::string, std::string, std::less<>> works{{"editor_status", "{}"}, {"log_read", "{}"}, {"commands_list", "{}"}, {"scene_entities", "{}"},
		{"entity_get", "{\"id\":" + id + "}"}, {"instances_get", "{\"id\":" + id + "}"}, {"select", "{\"ids\":[" + id + "]}"}, {"assets_list", "{}"},
		{"asset_info", R"({"asset":"Scripts/S.lua"})"}, {"script_read", R"({"asset":"Scripts/S.lua"})"},
		{"script_check", R"({"asset":"Scripts/S.lua","text":"return {}"})"}, {"scripts_check", "{}"}, {"game_state", "{}"}, {"script_profile", "{}"},
		{"viewport_capture", "{}"}, {"camera_focus", "{\"ids\":[" + id + "]}"}, {"script_write", R"({"asset":"Scripts/S.lua","text":"return {}\n","confirm":true})"}, {"stop", "{}"}};
	const std::map<std::string, std::string, std::less<>> refused{{"entity_create", R"({"name":"New"})"}, {"entity_set", "{\"id\":" + id + ",\"name\":\"Other\"}"},
		{"entity_delete", "{\"ids\":[" + id + "]}"}, {"entity_reparent", "{\"id\":" + id + ",\"parent\":0}"}, {"instances_set", "{\"id\":" + id + ",\"add\":[{\"position\":[0,0,0]}]}"},
		{"undo", "{}"}, {"redo", "{}"}, {"scene_open", R"({"scene":"one.scene"})"}, {"scene_save", "{}"}, {"asset_assign", "{\"entity\":" + id + ",\"asset\":\"Scripts/S.lua\"}"},
		{"material_create", R"({"name":"Wood"})"}, {"material_set", R"({"asset":"materials/Stone.material","text":"roughness 0.5"})"}, {"play", "{}"}, {"pause", "{}"}, {"step", "{}"},
		{"game_input", R"({"ticks":1})"}};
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
		if (tool == "stop" || tool == "script_write") continue;
		const auto said = t.call(tool, arguments);
		if (mentions(said, refusal)) test::report_failure(__FILE__, __LINE__, tool + ": " + said);
		// These two need a window, and an instance set.
		if (said.starts_with("! ") && tool != "viewport_capture" && tool != "instances_get") test::report_failure(__FILE__, __LINE__, tool + ": " + said);
	}
	ENGINE_CHECK_EQ(state_of(g.s), before);
	ENGINE_CHECK(mentions(t.call("script_write", works.at("script_write")), "once the stopped tick has ended"));
	ENGINE_CHECK_EQ(state_of(g.s), before);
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
#endif
