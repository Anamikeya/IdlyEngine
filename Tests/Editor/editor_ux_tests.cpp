// The editor's foundation, without a window: command registry, keymaps, routing, transactions, history, selection and
// property metadata. Real Scene, CommandBus and EditorSession; no mocks.
#include "engine/test/test.h"

#include <engine/editor/EditorCommands.hpp>
#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/EditorSession.hpp>
#include <engine/editor/FuzzyMatch.hpp>
#include <engine/editor/HierarchyRows.hpp>
#include <engine/editor/PropertyMeta.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <string>

using namespace engine;
using namespace engine::editor;

namespace {
const std::string_view viewport_only[] = {context::viewport};
const std::string_view outliner_first[] = {context::outliner};
CommandInfo info(std::string id, std::string context_name, std::vector<KeyChord> chords = {}) {
	return {std::move(id), "Label", "", "Test", std::move(context_name), std::move(chords)};
}
KeyChord key(std::string_view text) {
	const auto chord = parse_chord(text);
	ENGINE_REQUIRE(chord);
	return *chord;
}
const commands::Context editor_context{"test", 3};
std::filesystem::path fresh_folder(const std::string& name) {
	const auto folder = std::filesystem::temp_directory_path() / ("engine-ux-" + name);
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}
WorldTransform translation(double x, double y, double z) {
	WorldTransform t;
	t.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1};
	return t;
}
double world_x(const EditorSession& s, EntityId id) { return s.scene().world_transform(id)->matrix[12]; }
EntityId make(EditorSession& s, const std::string& name, EntityId parent = 0) {
	const auto created = s.create(name, parent);
	ENGINE_REQUIRE(created);
	return created.value().created.front();
}
} // namespace

// ---- Chords ----
ENGINE_TEST(chord_text_round_trips_every_key) {
	for (int k = 1; k < int(Key::Count); ++k)
		for (const std::uint8_t modifiers : {modifier::none, modifier::ctrl, std::uint8_t(modifier::ctrl | modifier::shift), std::uint8_t(modifier::ctrl | modifier::shift | modifier::alt)}) {
			const KeyChord chord{Key(k), modifiers};
			const auto parsed = parse_chord(to_string(chord));
			ENGINE_REQUIRE(parsed);
			ENGINE_CHECK(*parsed == chord);
		}
}
ENGINE_TEST(chords_parse_in_any_order_and_case) {
	ENGINE_CHECK((key("shift+CTRL+s") == KeyChord{Key::S, std::uint8_t(modifier::ctrl | modifier::shift)}));
	ENGINE_CHECK((key(" Alt + f4 ") == KeyChord{Key::F4, modifier::alt}));
	ENGINE_CHECK((key("Ctrl+`") == KeyChord{Key::Grave, modifier::ctrl}));
	ENGINE_CHECK_EQ(to_string(key("shift+ctrl+alt+z")), std::string("Ctrl+Shift+Alt+Z"));
}
ENGINE_TEST(bad_chords_are_refused) {
	for (const auto* text : {"", "Ctrl", "Ctrl+", "Banana", "Ctrl+Banana", "Super+A", "A+B"}) ENGINE_CHECK(!parse_chord(text));
}

// ---- Registry ----
ENGINE_TEST(registry_refuses_duplicates_and_empty_ids) {
	CommandRegistry r;
	ENGINE_CHECK(r.add(info("A.One", "Global")));
	ENGINE_CHECK(!r.add(info("A.One", "Global")));
	ENGINE_CHECK(!r.add(info("", "Global")));
	ENGINE_CHECK(!r.bind("A.Missing", [] {}));
}
ENGINE_TEST(enabled_and_checked_follow_the_handlers) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("A.One", "Global")));
	ENGINE_CHECK(!r.enabled("A.One")); // No behavior yet.
	ENGINE_CHECK_EQ(r.unbound().size(), std::size_t{1});
	bool can = false, on = false;
	int runs = 0;
	ENGINE_REQUIRE(r.bind("A.One", [&] { ++runs; }, [&] { return can; }, [&] { return on; }));
	ENGINE_CHECK(r.unbound().empty());
	ENGINE_CHECK(!r.enabled("A.One"));
	ENGINE_CHECK(!r.run("A.One"));
	can = true; on = true;
	ENGINE_CHECK(r.enabled("A.One"));
	ENGINE_CHECK(r.checked("A.One"));
	ENGINE_CHECK(r.run("A.One"));
	ENGINE_CHECK_EQ(runs, 1);
}
ENGINE_TEST(shortcut_and_tooltip_show_the_current_binding) {
	CommandRegistry r;
	auto command = info("A.One", "Global", {key("F")});
	command.label = "Focus Selected"; command.tooltip = "Frames it.";
	ENGINE_REQUIRE(r.add(command));
	ENGINE_CHECK_EQ(r.shortcut("A.One"), std::string("F"));
	ENGINE_CHECK_EQ(r.tooltip("A.One"), std::string("Focus Selected (F)\nFrames it."));
	ENGINE_REQUIRE(r.set_chords("A.One", {key("Ctrl+G")}));
	ENGINE_CHECK_EQ(r.tooltip("A.One"), std::string("Focus Selected (Ctrl+G)\nFrames it."));
	ENGINE_CHECK(r.overridden("A.One"));
	ENGINE_REQUIRE(r.reset_chords("A.One"));
	ENGINE_CHECK(!r.overridden("A.One"));
	ENGINE_CHECK_EQ(r.shortcut("A.One"), std::string("F"));
}

// ---- Routing ----
ENGINE_TEST(the_active_context_wins_over_global) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("G.One", "Global", {key("F")})));
	ENGINE_REQUIRE(r.add(info("V.One", "Viewport", {key("F")})));
	std::string ran;
	ENGINE_REQUIRE(r.bind("G.One", [&] { ran = "global"; }));
	ENGINE_REQUIRE(r.bind("V.One", [&] { ran = "viewport"; }));
	ENGINE_CHECK(r.dispatch(key("F"), viewport_only));
	ENGINE_CHECK_EQ(ran, std::string("viewport"));
	ENGINE_CHECK(r.dispatch(key("F"), outliner_first));
	ENGINE_CHECK_EQ(ran, std::string("global"));
}
ENGINE_TEST(another_panels_binding_does_not_fire) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("V.One", "Viewport", {key("F")})));
	ENGINE_REQUIRE(r.bind("V.One", [] {}));
	ENGINE_CHECK(!r.dispatch(key("F"), outliner_first));
	ENGINE_CHECK(r.resolve(key("F"), {}) == nullptr);
}
ENGINE_TEST(a_disabled_command_passes_to_the_next_context) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("G.One", "Global", {key("X")})));
	ENGINE_REQUIRE(r.add(info("V.One", "Viewport", {key("X")})));
	std::string ran;
	ENGINE_REQUIRE(r.bind("G.One", [&] { ran = "global"; }));
	ENGINE_REQUIRE(r.bind("V.One", [&] { ran = "viewport"; }, [] { return false; }));
	ENGINE_CHECK(r.dispatch(key("X"), viewport_only));
	ENGINE_CHECK_EQ(ran, std::string("global"));
}
ENGINE_TEST(modifiers_must_match_exactly) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("G.One", "Global", {key("Ctrl+Z")})));
	ENGINE_REQUIRE(r.bind("G.One", [] {}));
	ENGINE_CHECK(!r.dispatch(key("Z"), {}));
	ENGINE_CHECK(!r.dispatch(key("Ctrl+Shift+Z"), {}));
	ENGINE_CHECK(r.dispatch(key("Ctrl+Z"), {}));
}
ENGINE_TEST(nothing_fires_while_a_text_field_or_other_block_is_active) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("G.One", "Global", {key("Delete")})));
	int runs = 0;
	ENGINE_REQUIRE(r.bind("G.One", [&] { ++runs; }));
	InputBlock block;
	block.text_input = true;
	ENGINE_CHECK(!r.dispatch(key("Delete"), {}, block));
	block = {}; block.modal = true;
	ENGINE_CHECK(!r.dispatch(key("Delete"), {}, block));
	block = {}; block.captured = true;
	ENGINE_CHECK(!r.dispatch(key("Delete"), {}, block));
	block = {}; block.interacting = true;
	ENGINE_CHECK(!r.dispatch(key("Delete"), {}, block));
	block = {}; block.rebinding = true;
	ENGINE_CHECK(!r.dispatch(key("Delete"), {}, block));
	ENGINE_CHECK_EQ(runs, 0);
	ENGINE_CHECK(r.dispatch(key("Delete"), {}, {}));
	ENGINE_CHECK_EQ(runs, 1);
}
ENGINE_TEST(conflicts_are_found_in_overlapping_contexts_only) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("G.One", "Global", {key("F")})));
	ENGINE_REQUIRE(r.add(info("V.One", "Viewport", {key("F")})));
	ENGINE_REQUIRE(r.add(info("O.One", "Outliner", {key("F")})));
	ENGINE_REQUIRE(r.add(info("V.Two", "Viewport")));
	ENGINE_CHECK_EQ(r.conflicts("G.One", key("F")).size(), std::size_t{2}); // Global overlaps every context.
	const auto viewport = r.conflicts("V.Two", key("F"));
	ENGINE_REQUIRE(viewport.size() == 2);
	ENGINE_CHECK(viewport[0]->info.id == "G.One" && viewport[1]->info.id == "V.One"); // Not the Outliner's.
	ENGINE_CHECK(r.conflicts("V.Two", key("Q")).empty());
}

ENGINE_TEST(the_debuggers_keys_work_in_its_two_panels_only) {
	CommandRegistry r;
	std::string ran;
	bool can_step = true;
	for (auto command : default_command_table()) {
		const auto id = command.id;
		ENGINE_REQUIRE(r.add(std::move(command)));
		ENGINE_REQUIRE(r.bind(id, [&ran, id] { ran = id; }, id.starts_with("Debug.Step") ? std::function<bool()>([&] { return can_step; }) : std::function<bool()>{}));
	}
	const auto pressed = [&](const char *chord, bool playing, std::string_view hovered, std::string_view focused, InputBlock block = {}) {
		ran.clear();
		(void)r.dispatch(key(chord), context_stack(playing, hovered, focused), block);
		return ran;
	};
	InputBlock typing;
	typing.text_input = true;
	const std::pair<const char *, const char *> keys[] = {{"F5", "Debug.Continue"}, {"F9", "Debug.ToggleBreakpoint"}, {"F10", "Debug.StepOver"}, {"F11", "Debug.StepInto"}, {"Shift+F11", "Debug.StepOut"}};
	for (const auto &[chord, id] : keys) {
		for (const auto panel : {context::script_editor, context::script_debugger}) {
			ENGINE_CHECK_EQ(pressed(chord, true, {}, panel), std::string(id));
			ENGINE_CHECK_EQ(pressed(chord, false, panel, panel), std::string(id));
			ENGINE_CHECK_EQ(pressed(chord, true, panel, panel, typing), std::string(id)); // Their text has the keyboard.
			ENGINE_CHECK_EQ(pressed(chord, true, context::viewport, panel), std::string(id)); // The mouse was left over the view.
		}
		for (const auto panel : {context::viewport, context::outliner, context::details, context::asset_browser, std::string_view{}})
			ENGINE_CHECK(!pressed(chord, true, context::viewport, panel).starts_with("Debug."));
		// The mouse over a panel does not give it the keys: the keyboard does.
		ENGINE_CHECK(!pressed(chord, true, context::script_debugger, context::outliner).starts_with("Debug."));
	}
	ENGINE_CHECK_EQ(pressed("F11", false, context::viewport, context::outliner), std::string("Viewport.Maximize"));
	// The ways out of a running game keep their keys.
	ENGINE_CHECK(pressed("Esc", true, {}, context::script_debugger).starts_with("Play."));
	// With nothing to step the key is what it is elsewhere.
	can_step = false;
	ENGINE_CHECK(!pressed("F11", false, context::viewport, context::script_editor).starts_with("Debug."));
	using Stack = std::vector<std::string_view>;
	ENGINE_CHECK((context_stack(false, {}, {}) == Stack{}));
	ENGINE_CHECK((context_stack(true, context::viewport, context::viewport) == Stack{context::playing, context::viewport}));
	ENGINE_CHECK((context_stack(false, context::viewport, context::script_editor) == Stack{context::script_debugger, context::viewport, context::script_editor}));
}

// ---- Keymap files ----
ENGINE_TEST(keymap_saves_only_overrides_and_loads_them_back) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("A.One", "Global", {key("F")})));
	ENGINE_REQUIRE(r.add(info("A.Two", "Global", {key("G")})));
	ENGINE_REQUIRE(r.add(info("A.Three", "Global", {key("H")})));
	ENGINE_REQUIRE(r.set_chords("A.One", {key("Ctrl+1"), key("Ctrl+,")}));
	ENGINE_REQUIRE(r.set_chords("A.Three", {})); // Unbound.
	const auto text = r.save_keymap();
	ENGINE_CHECK(text.find("A.Two") == std::string::npos);
	CommandRegistry other;
	ENGINE_REQUIRE(other.add(info("A.One", "Global", {key("F")})));
	ENGINE_REQUIRE(other.add(info("A.Two", "Global", {key("G")})));
	ENGINE_REQUIRE(other.add(info("A.Three", "Global", {key("H")})));
	const auto loaded = other.load_keymap(text);
	ENGINE_REQUIRE(loaded);
	ENGINE_CHECK_EQ(loaded.value().applied, std::size_t{2});
	ENGINE_CHECK((other.find("A.One")->chords == std::vector<KeyChord>{key("Ctrl+1"), key("Ctrl+,")}));
	ENGINE_CHECK(other.find("A.Three")->chords.empty());
	ENGINE_CHECK((other.find("A.Two")->chords == std::vector<KeyChord>{key("G")}));
}
ENGINE_TEST(keymap_accepts_separator_characters_as_keys) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("A.One", "Global")));
	const auto loaded = r.load_keymap("A.One = Ctrl+=, Ctrl+,, ,\n");
	ENGINE_REQUIRE(loaded);
	ENGINE_CHECK((r.find("A.One")->chords == std::vector<KeyChord>{key("Ctrl+="), key("Ctrl+,"), KeyChord{Key::Comma, modifier::none}}));
}
ENGINE_TEST(keymap_with_a_bad_line_changes_nothing) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("A.One", "Global", {key("F")})));
	ENGINE_REQUIRE(r.set_chords("A.One", {key("G")}));
	const auto loaded = r.load_keymap("# comment\nA.One = H\nA.Two = Banana\n");
	ENGINE_REQUIRE(!loaded);
	ENGINE_CHECK(loaded.error().message.find("line 3") != std::string::npos);
	ENGINE_CHECK((r.find("A.One")->chords == std::vector<KeyChord>{key("G")}));
	ENGINE_CHECK(!r.load_keymap("no equals sign"));
}
ENGINE_TEST(keymap_reports_commands_this_build_does_not_have) {
	CommandRegistry r;
	ENGINE_REQUIRE(r.add(info("A.One", "Global", {key("F")})));
	const auto loaded = r.load_keymap("A.Gone = H\nA.One = G\n");
	ENGINE_REQUIRE(loaded);
	ENGINE_REQUIRE(loaded.value().unknown.size() == 1);
	ENGINE_CHECK_EQ(loaded.value().unknown[0], std::string("A.Gone"));
	ENGINE_CHECK_EQ(r.shortcut("A.One"), std::string("G"));
}
ENGINE_TEST(keymap_file_survives_a_save_and_read) {
	const auto folder = fresh_folder("keymap");
	const auto file = folder / "deep" / "keymap.ini";
	ENGINE_REQUIRE(write_text_file(file, "A.One = F\n"));
	const auto text = read_text_file(file);
	ENGINE_REQUIRE(text);
	ENGINE_CHECK_EQ(text.value(), std::string("A.One = F\n"));
	ENGINE_CHECK(!read_text_file(folder / "missing.ini"));
	ENGINE_CHECK(!std::filesystem::exists(folder / "deep" / "keymap.ini.tmp"));
}

// ---- The real table ----
ENGINE_TEST(default_table_has_unique_ids_and_no_conflicts_within_a_context) {
	CommandRegistry r;
	for (auto command : default_command_table()) {
		ENGINE_CHECK(!command.category.empty());
		ENGINE_CHECK(!command.tooltip.empty());
		ENGINE_CHECK(r.add(std::move(command)));
	}
	// Two commands in one context would be a real conflict. A panel's binding over a global one is a choice: it is what
	// the routing is for. Those are listed here so that a new one is a decision too.
	// Ctrl+S in the Script Editor saves the script, not the scene (Milestone 6).
	const std::string allowed[] = {"Edit.Rename F2", "Asset.Rename F2", "Edit.Deselect Esc", "Assets.CloseDrawer Esc", "Play.Escape Esc",
		"File.Save Ctrl+S", "Script.Save Ctrl+S"};
	for (const auto& command : r.commands())
		for (const auto chord : command.chords)
			for (const auto* other : r.conflicts(command.info.id, chord)) {
				const auto entry = command.info.id + " " + to_string(chord);
				ENGINE_CHECK(other->info.context != command.info.context);
				if (std::ranges::find(allowed, entry) == std::end(allowed)) ENGINE_CHECK_EQ(entry, std::string("no overlap"));
			}
}
ENGINE_TEST(default_table_keeps_the_existing_shortcuts) {
	CommandRegistry r;
	for (auto command : default_command_table()) ENGINE_REQUIRE(r.add(std::move(command)));
	ENGINE_CHECK_EQ(r.shortcut("Edit.Undo"), std::string("Ctrl+Z"));
	ENGINE_CHECK_EQ(r.find("Edit.Redo")->chords.size(), std::size_t{2});
	ENGINE_CHECK_EQ(r.shortcut("File.Save"), std::string("Ctrl+S"));
	ENGINE_CHECK_EQ(r.shortcut("File.NewScene"), std::string("Ctrl+N"));
	ENGINE_CHECK_EQ(r.shortcut("Edit.Duplicate"), std::string("Ctrl+D"));
	ENGINE_CHECK_EQ(r.shortcut("Edit.Delete"), std::string("Delete"));
	ENGINE_CHECK_EQ(r.shortcut("Viewport.FocusSelected"), std::string("F"));
}
ENGINE_TEST(shortcuts_document_is_current) {
	const auto on_disk = read_text_file(std::filesystem::path(GAMEENGINE_TEST_DOCS_DIR) / "EDITOR_SHORTCUTS.md");
	ENGINE_REQUIRE(on_disk);
	const auto table = default_command_table();
	ENGINE_CHECK(on_disk.value() == shortcuts_markdown(table));
}

// ---- Transactions on the bus ----
ENGINE_TEST(bus_transaction_is_one_step_and_each_execute_commits) {
	Scene scene;
	commands::CommandBus bus(scene);
	const auto created = bus.execute(editor_context, 0, commands::CreateEntity{"A"});
	ENGINE_REQUIRE(created);
	const auto id = created.value().created.front();
	ENGINE_REQUIRE(bus.begin_transaction("Drag"));
	for (int i = 1; i <= 5; ++i) {
		Transform t; t.position.x = i;
		ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::SetTransform{id, t}));
		ENGINE_CHECK_EQ(scene.inspect(id)->transform.position.x, double(i)); // Live.
	}
	ENGINE_CHECK_EQ(bus.undo_size(), std::size_t{1});
	ENGINE_REQUIRE(bus.end_transaction());
	ENGINE_CHECK_EQ(bus.undo_size(), std::size_t{2});
	ENGINE_CHECK_EQ(bus.latest_name(), std::string_view("Drag"));
	ENGINE_REQUIRE(bus.undo(editor_context, bus.revision()));
	ENGINE_CHECK_EQ(scene.inspect(id)->transform.position.x, 0.0);
	ENGINE_REQUIRE(bus.redo(editor_context, bus.revision()));
	ENGINE_CHECK_EQ(scene.inspect(id)->transform.position.x, 5.0);
}
ENGINE_TEST(bus_transaction_that_changes_nothing_adds_no_step_and_keeps_redo) {
	Scene scene;
	commands::CommandBus bus(scene);
	const auto id = bus.execute(editor_context, 0, commands::CreateEntity{"A"}).value().created.front();
	Transform moved; moved.position.x = 1;
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::SetTransform{id, moved}));
	ENGINE_REQUIRE(bus.undo(editor_context, bus.revision()));
	ENGINE_REQUIRE(bus.begin_transaction("Back and forth"));
	Transform there; there.position.x = 9;
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::SetTransform{id, there}));
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::SetTransform{id, Transform{}}));
	ENGINE_REQUIRE(bus.end_transaction());
	ENGINE_CHECK_EQ(bus.undo_size(), std::size_t{1});
	ENGINE_CHECK_EQ(bus.redo_size(), std::size_t{1});
}
ENGINE_TEST(bus_transaction_create_then_delete_nets_to_nothing) {
	Scene scene;
	commands::CommandBus bus(scene);
	ENGINE_REQUIRE(bus.begin_transaction("Nothing"));
	const auto created = bus.execute(editor_context, 0, commands::CreateEntity{"A"});
	ENGINE_REQUIRE(created);
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::DeleteEntity{created.value().created.front()}));
	ENGINE_REQUIRE(bus.end_transaction());
	ENGINE_CHECK_EQ(bus.undo_size(), std::size_t{0});
}
ENGINE_TEST(bus_abort_restores_and_adds_no_step) {
	Scene scene;
	commands::CommandBus bus(scene);
	const auto id = bus.execute(editor_context, 0, commands::CreateEntity{"A"}).value().created.front();
	ENGINE_REQUIRE(bus.begin_transaction("Cancelled"));
	Transform t; t.position.x = 3;
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::SetTransform{id, t}));
	const auto extra = bus.execute(editor_context, bus.revision(), commands::CreateEntity{"B"});
	ENGINE_REQUIRE(extra);
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::DeleteEntity{id}));
	ENGINE_REQUIRE(bus.abort_transaction(editor_context));
	ENGINE_CHECK_EQ(bus.undo_size(), std::size_t{1});
	ENGINE_REQUIRE(scene.inspect(id));
	ENGINE_CHECK_EQ(scene.inspect(id)->transform.position.x, 0.0);
	ENGINE_CHECK(!scene.inspect(extra.value().created.front()));
	ENGINE_CHECK(!bus.in_transaction());
}
ENGINE_TEST(bus_refuses_undo_and_a_second_begin_while_open) {
	Scene scene;
	commands::CommandBus bus(scene);
	ENGINE_REQUIRE(bus.execute(editor_context, 0, commands::CreateEntity{"A"}));
	ENGINE_REQUIRE(bus.begin_transaction("Open"));
	ENGINE_CHECK(!bus.begin_transaction("Again"));
	ENGINE_CHECK(!bus.undo(editor_context, bus.revision()));
	ENGINE_CHECK(!bus.redo(editor_context, bus.revision()));
	ENGINE_REQUIRE(bus.end_transaction());
	ENGINE_CHECK(!bus.end_transaction());
	ENGINE_CHECK(bus.undo(editor_context, bus.revision()));
}
ENGINE_TEST(bus_transaction_failure_inside_keeps_earlier_changes_until_aborted) {
	Scene scene;
	commands::CommandBus bus(scene);
	const auto id = bus.execute(editor_context, 0, commands::CreateEntity{"A"}).value().created.front();
	ENGINE_REQUIRE(bus.begin_transaction("Partly"));
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::RenameEntity{id, "B"}));
	ENGINE_CHECK(!bus.execute(editor_context, bus.revision(), commands::DeleteEntity{999}));
	ENGINE_CHECK_EQ(std::string(scene.inspect(id)->name), std::string("B"));
	ENGINE_REQUIRE(bus.abort_transaction(editor_context));
	ENGINE_CHECK_EQ(std::string(scene.inspect(id)->name), std::string("A"));
}
ENGINE_TEST(bus_without_history_tracks_but_cannot_abort) {
	Scene scene;
	commands::CommandBus bus(scene, 0);
	ENGINE_REQUIRE(bus.begin_transaction("Runtime"));
	ENGINE_REQUIRE(bus.execute(editor_context, 0, commands::CreateEntity{"A"}));
	ENGINE_CHECK(!bus.abort_transaction(editor_context));
	ENGINE_CHECK(bus.in_transaction()); // Refused, so still open.
	ENGINE_REQUIRE(bus.end_transaction());
	ENGINE_CHECK_EQ(bus.undo_size(), std::size_t{0});
}
ENGINE_TEST(commands_have_readable_names_in_history) {
	Scene scene;
	commands::CommandBus bus(scene);
	const auto id = bus.execute(editor_context, 0, commands::CreateEntity{"A"}).value().created.front();
	ENGINE_CHECK_EQ(bus.latest_name(), std::string_view("Create Entity"));
	ENGINE_REQUIRE(bus.execute(editor_context, bus.revision(), commands::RenameEntity{id, "B"}, "Rename to B"));
	ENGINE_CHECK_EQ(bus.latest_name(), std::string_view("Rename to B"));
	for (const auto& descriptor : commands::registry()) ENGINE_CHECK(!descriptor.label.empty());
}

// ---- Transactions and history in the session ----
ENGINE_TEST(session_scoped_transactions_nest_into_one_step) {
	EditorSession s;
	const auto id = make(s, "A");
	const auto before = s.history_position();
	{
		ScopedTransaction outer(s, "Outer name");
		ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
		{
			ScopedTransaction inner(s, "Inner name");
			ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "C"}));
		}
		ENGINE_CHECK(s.in_transaction());
		ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "D"}));
	}
	ENGINE_CHECK(!s.in_transaction());
	ENGINE_CHECK_EQ(s.history_position(), before + 1);
	ENGINE_CHECK_EQ(std::string(s.history_names().back()), std::string("Outer name"));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("A"));
}
ENGINE_TEST(session_cancelled_transaction_restores) {
	EditorSession s;
	const auto id = make(s, "A");
	const auto before = s.history_position();
	{
		ScopedTransaction t(s, "Cancelled");
		ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
		t.cancel();
	}
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("A"));
	ENGINE_CHECK_EQ(s.history_position(), before);
	ENGINE_CHECK(!s.can_redo());
}
ENGINE_TEST(session_refuses_undo_during_a_transaction) {
	EditorSession s;
	make(s, "A");
	ScopedTransaction t(s, "Open");
	ENGINE_CHECK(!s.undo());
	ENGINE_CHECK(!s.redo());
	ENGINE_CHECK(!s.play());
}
ENGINE_TEST(history_names_are_readable_and_ordered) {
	EditorSession s;
	const auto id = make(s, "A");
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	ENGINE_REQUIRE(s.duplicate(id));
	const auto names = s.history_names();
	ENGINE_REQUIRE(names.size() == 3);
	ENGINE_CHECK_EQ(names[0], std::string("Create A"));
	ENGINE_CHECK_EQ(names[1], std::string("Rename Entity"));
	ENGINE_CHECK_EQ(names[2], std::string("Duplicate B"));
}
ENGINE_TEST(history_jump_goes_both_ways) {
	EditorSession s;
	const auto id = make(s, "Start");
	for (const auto* name : {"One", "Two", "Three"}) ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, name}));
	ENGINE_CHECK_EQ(s.history_position(), std::size_t{4});
	ENGINE_REQUIRE(s.jump_history(2));
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("One"));
	ENGINE_CHECK_EQ(s.history_position(), std::size_t{2});
	ENGINE_CHECK_EQ(s.history_names().size(), std::size_t{4}); // The rest can still be redone.
	ENGINE_REQUIRE(s.jump_history(4));
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("Three"));
	ENGINE_REQUIRE(s.jump_history(0));
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{0});
	ENGINE_CHECK(!s.jump_history(99));
}
ENGINE_TEST(a_new_edit_after_undo_ends_the_redo_chain) {
	EditorSession s;
	const auto id = make(s, "A");
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(s.can_redo());
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "C"}));
	ENGINE_CHECK(!s.can_redo());
	ENGINE_CHECK_EQ(s.history_names().size(), std::size_t{2});
}
ENGINE_TEST(history_follows_the_bus_past_its_limit) {
	EditorSession s;
	const auto id = make(s, "A");
	for (int i = 0; i < 200; ++i) ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, std::to_string(i)}));
	ENGINE_CHECK_EQ(s.commands().undo_size(), std::size_t{128});
	ENGINE_CHECK_EQ(s.history_position(), std::size_t{128});
	ENGINE_REQUIRE(s.jump_history(0));
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("71"));
	ENGINE_CHECK(!s.can_undo());
}
ENGINE_TEST(material_and_scene_edits_share_one_order) {
	const auto folder = fresh_folder("history-materials");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto material = s.create_material("Steel");
	ENGINE_REQUIRE(material);
	const auto id = make(s, "A");
	assets::MaterialData data;
	data.metallic = 1;
	ENGINE_REQUIRE(s.save_material(material.value(), data));
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	data.metallic = 0.5;
	ENGINE_REQUIRE(s.save_material(material.value(), data));
	const auto names = s.history_names();
	ENGINE_REQUIRE(names.size() == 4);
	ENGINE_CHECK_EQ(names[1], std::string("Edit Material Steel"));
	ENGINE_CHECK_EQ(names[3], std::string("Edit Material Steel"));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.material(material.value())->metallic, 1.0);
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("B"));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("A"));
	ENGINE_CHECK_EQ(s.material(material.value())->metallic, 1.0);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.material(material.value())->metallic, assets::MaterialData{}.metallic);
	ENGINE_REQUIRE(s.jump_history(4));
	ENGINE_CHECK_EQ(s.material(material.value())->metallic, 0.5);
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("B"));
}
// Object files take their place among the others' steps (Milestone 14, slice 5a).
ENGINE_TEST(object_file_and_scene_edits_share_one_order) {
	const auto folder = fresh_folder("history-objects");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const std::string text = "ENGINE_OBJECT 1\nname \"Stool\" # to sit on\npoint seat at 0 0 0.2 yaw 0\n";
	const auto object = s.create_object("stool.object", text);
	ENGINE_REQUIRE(object);
	const auto id = make(s, "A");
	ENGINE_REQUIRE(s.assign_object(id, object.value()));
	auto lower = text;
	lower.replace(lower.find("0.2"), 3, "0.3");
	ENGINE_REQUIRE(s.save_object(object.value(), lower));
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	const auto names = s.history_names();
	ENGINE_REQUIRE(names.size() == 4);
	ENGINE_CHECK_EQ(names[1], std::string("Assign Object File"));
	const auto seat = [&] { return s.object_data(id)->point("seat")->at[2]; };
	ENGINE_CHECK_NEAR(seat(), 0.3, 1e-12);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_NEAR(seat(), 0.3, 1e-12);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_NEAR(seat(), 0.2, 1e-12);
	ENGINE_CHECK(s.scene().inspect(id)->components.interact.has_value());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(!s.scene().inspect(id)->components.interact);
	ENGINE_REQUIRE(s.jump_history(4));
	ENGINE_CHECK_NEAR(seat(), 0.3, 1e-12);
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(id)->name), std::string("B"));
	// Another project has none of these files.
	ENGINE_REQUIRE(s.open_project(fresh_folder("history-objects-2")));
	ENGINE_CHECK_EQ(s.history_names().size(), std::size_t{3});
}
ENGINE_TEST(a_material_edit_after_a_scene_undo_ends_redo) {
	const auto folder = fresh_folder("history-redo");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto material = s.create_material("Steel");
	ENGINE_REQUIRE(material);
	const auto id = make(s, "A");
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	ENGINE_REQUIRE(s.undo());
	assets::MaterialData data;
	data.metallic = 1;
	ENGINE_REQUIRE(s.save_material(material.value(), data));
	ENGINE_CHECK(!s.can_redo());
	ENGINE_CHECK_EQ(s.commands().redo_size(), std::size_t{0});
	ENGINE_REQUIRE(s.undo());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{0});
}
ENGINE_TEST(opening_a_project_drops_only_material_steps) {
	const auto folder = fresh_folder("history-project");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto material = s.create_material("Steel");
	ENGINE_REQUIRE(material);
	make(s, "A");
	assets::MaterialData data;
	data.metallic = 1;
	ENGINE_REQUIRE(s.save_material(material.value(), data));
	ENGINE_REQUIRE(s.open_project(fresh_folder("history-project-2")));
	const auto names = s.history_names();
	ENGINE_REQUIRE(names.size() == 1);
	ENGINE_CHECK_EQ(names[0], std::string("Create A"));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{0});
}
ENGINE_TEST(dirty_follows_transactions_and_undo) {
	EditorSession s;
	const auto id = make(s, "A");
	s.mark_clean();
	ENGINE_CHECK(!s.dirty());
	{
		ScopedTransaction t(s, "Rename");
		ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
		ENGINE_CHECK(s.dirty());
	}
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(!s.dirty());
}

// ---- Dirty, kept entity by entity (Milestone 12, slice 1a) ----
namespace {
// What dirty() did before: the whole scene against a copy of it as saved.
struct SavedCopy {
	std::vector<EntityRecord> entities;
	void save(const EditorSession& s) { entities = s.editor_scene().snapshot().entities; }
	bool differs(const EditorSession& s) const { return s.editor_scene().snapshot().entities != entities; }
};
}
ENGINE_TEST(moving_back_to_where_it_was_saved_is_clean) {
	EditorSession s;
	const auto id = make(s, "A");
	s.mark_clean();
	Transform away = *s.scene().local_transform(id), home = away;
	away.position.x += 1;
	ENGINE_REQUIRE(s.execute(commands::SetTransform{id, away}));
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.execute(commands::SetTransform{id, home}));
	ENGINE_CHECK(!s.dirty());
	// Deleted and made again it has another ID, so it is another entity.
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{id}));
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(!s.dirty());
	// Made and deleted again: nothing is left of it.
	const auto passing = make(s, "Passing");
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{passing}));
	ENGINE_CHECK(!s.dirty());
}
ENGINE_TEST(dirty_across_undo_past_a_save) {
	EditorSession s;
	const auto id = make(s, "A");
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	s.mark_clean();
	ENGINE_REQUIRE(s.undo()); // Before the save now.
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.undo()); // The entity itself is gone.
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK(!s.dirty());
}
ENGINE_TEST(dirty_after_save_load_new_scene_and_play) {
	const auto folder = fresh_folder("dirty");
	EditorSession s;
	const auto id = make(s, "A");
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.save(folder / "a.scene"));
	ENGINE_CHECK(!s.dirty());
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "B"}));
	ENGINE_CHECK(s.dirty());
	ENGINE_CHECK(!s.save(folder / "no such folder" / "b.scene")); // A save that failed leaves it dirty.
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.load(folder / "a.scene"));
	ENGINE_CHECK(!s.dirty());
	// Play changes a copy; the editor's scene stays as clean, or as dirty, as it was.
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "Runtime"}));
	ENGINE_REQUIRE(s.create("Runtime only"));
	ENGINE_CHECK(!s.dirty());
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(!s.dirty());
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "C"}));
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.new_scene());
	ENGINE_CHECK(!s.dirty());
	ENGINE_REQUIRE(s.undo()); // Back to the scene before, which is not what the new document starts from.
	ENGINE_CHECK(s.dirty());
	std::filesystem::remove_all(folder);
}
ENGINE_TEST(dirty_agrees_with_comparing_whole_scenes) {
	EditorSession s;
	SavedCopy saved;
	std::vector<EntityId> ids;
	for (int i = 0; i < 12; ++i) ids.push_back(make(s, "E" + std::to_string(i), i % 3 ? ids.back() : 0));
	s.mark_clean(); saved.save(s);
	std::uint32_t seed = 12345;
	const auto roll = [&](std::uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 16) % n; };
	int clean = 0, dirty = 0, refused = 0, placed = 0;
	for (int step = 0; step < 4000; ++step) {
		const auto alive = s.scene().ids();
		const EntityId id = alive.empty() ? 0 : alive[roll(std::uint32_t(alive.size()))];
		const EntityId to = alive.empty() || roll(3) == 0 ? 0 : alive[roll(std::uint32_t(alive.size()))];
		switch (roll(16)) {
		// Milestone 12, slice 2a: an instance set made, removed, and its placements added, changed and removed.
		case 13: case 14: case 15: {
			const auto with = s.scene().with<InstancesComponent>();
			if (with.empty() || roll(8) == 0) {
				if (!id) break;
				if (roll(3) == 0) ENGINE_REQUIRE(s.execute(commands::SetInstances{id, std::nullopt}));
				else {
					const commands::Command batch[] = {commands::SetMesh{id, MeshComponent{}}, commands::SetInstances{id, InstancesComponent{}}};
					ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(batch), "Make a set"));
				}
				break;
			}
			const auto set = with[roll(std::uint32_t(with.size()))];
			const auto many = std::uint32_t(s.scene().view(set)->get<InstancesComponent>()->placements.size());
			Transform t; // Few places here too.
			t.position.x = double(roll(2));
			if (many < 2 || (many < 6 && roll(3) == 0)) ENGINE_REQUIRE(s.execute(commands::AddInstances{set, {t}}));
			else if (roll(2)) ENGINE_REQUIRE(s.execute(commands::SetInstanceTransforms{set, {roll(many)}, {t}}));
			else ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {roll(many)}}));
			++placed;
			break;
		}
		case 0: case 1: { // Few places and names, so entities come back to how they were saved.
			if (!id) break;
			auto t = *s.scene().local_transform(id);
			t.position.x = double(roll(2));
			ENGINE_REQUIRE(s.execute(commands::SetTransform{id, t}));
			break;
		}
		case 2: if (id) ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "N" + std::to_string(roll(2))})); break;
		case 3: if (alive.size() < 20) ENGINE_REQUIRE(s.create("Made")); break;
		case 4: if (id && roll(3) == 0) ENGINE_REQUIRE(s.execute(commands::DeleteEntity{id})); break;
		case 5: case 6: if (s.can_undo()) ENGINE_REQUIRE(s.undo()); break;
		case 7: if (s.can_redo()) ENGINE_REQUIRE(s.redo()); break;
		// Milestone 12, slice 1c: another parent (refused in a cycle, which changes nothing), a copied subtree, several made
		// at once, and a batch of all kinds.
		case 8: if (id) refused += !s.execute(commands::SetParent{id, to}); break;
		case 9: if (id && alive.size() < 20) ENGINE_REQUIRE(s.duplicate(id)); break;
		case 10:
			if (alive.size() < 20) ENGINE_REQUIRE(s.execute(commands::CreateEntities{{{"One", {}, to}, {"Two", {}, s.scene().next_id()}, {"Three"}}}));
			break;
		case 11: {
			if (!id) break;
			const commands::Command batch[] = {commands::SetParent{id, to}, commands::RenameEntity{id, "N0"}, commands::CreateEntity{"In a batch", {}, id},
				commands::DeleteEntity{alive[roll(std::uint32_t(alive.size()))]}};
			refused += !s.execute(std::span<const commands::Command>(batch), "Batch"); // Refused when the deleted one was above.
			break;
		}
		default: { // A transaction of several, sometimes taken back.
			if (!id) break;
			ScopedTransaction t(s, "Several");
			ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "T"}));
			ENGINE_REQUIRE(s.create("In it"));
			ENGINE_CHECK_EQ(s.dirty(), saved.differs(s));
			refused += !s.execute(commands::SetParent{id, to});
			if (roll(2)) ENGINE_REQUIRE(s.execute(commands::DeleteEntity{id}));
			ENGINE_CHECK_EQ(s.dirty(), saved.differs(s));
			if (roll(2)) t.cancel();
		}
		}
		if (roll(40) == 0) { s.mark_clean(); saved.save(s); }
		const bool expected = saved.differs(s);
		ENGINE_CHECK_EQ(s.dirty(), expected);
		++(expected ? dirty : clean);
	}
	ENGINE_CHECK(clean > 50);
	ENGINE_CHECK(dirty > 50);
	ENGINE_CHECK(refused > 50);
	ENGINE_CHECK(placed > 100);
}

// ---- What a frame keeps between frames ----
ENGINE_TEST(a_frame_from_kept_lists_equals_a_fresh_one) {
	EditorSession s;
	const auto same = [&](const char* when) {
		EditorSession fresh; // Nothing kept: it makes every list anew.
		ENGINE_REQUIRE(fresh.execute(commands::ReplaceScene{s.scene().snapshot()}));
		fresh.selection_set().set(std::span<const EntityId>(s.selected().items()));
		fresh.camera = s.camera;
		const auto kept = s.frame(1.5), made = fresh.frame(1.5);
		ENGINE_REQUIRE(kept);
		ENGINE_REQUIRE(made);
		const auto &a = *kept.value(), &b = *made.value();
		bool equal = a.objects.size() == b.objects.size() && a.lights.size() == b.lights.size() && a.environment.ev100 == b.environment.ev100;
		for (std::size_t i = 0; equal && i < a.objects.size(); ++i)
			equal = a.objects[i].entity == b.objects[i].entity && a.objects[i].world.matrix == b.objects[i].world.matrix && a.objects[i].outline == b.objects[i].outline &&
					a.objects[i].mesh.index == b.objects[i].mesh.index && a.objects[i].surface.roughness == b.objects[i].surface.roughness &&
					a.objects[i].surface.linear_color.x == b.objects[i].surface.linear_color.x;
		for (std::size_t i = 0; equal && i < a.lights.size(); ++i)
			equal = a.lights[i].entity == b.lights[i].entity && a.lights[i].intensity == b.lights[i].intensity && a.lights[i].position.x == b.lights[i].position.x;
		if (!equal) test::report_failure(__FILE__, __LINE__, std::string("a kept frame differs ") + when);
		ENGINE_CHECK((s.markers() == fresh.markers()));
		ENGINE_CHECK_EQ(s.environment_entity(), fresh.environment_entity());
		ENGINE_CHECK(s.asset_problems() == fresh.asset_problems());
	};
	const auto root = make(s, "Root"), child = make(s, "Child", root), grandchild = make(s, "Grandchild", child), other = make(s, "Other");
	same("at first");
	auto t = *s.scene().local_transform(root);
	t.position.x = 4;
	ENGINE_REQUIRE(s.execute(commands::SetTransform{root, t}));
	same("after a move");
	const EntityId both[] = {other, root};
	s.selection_set().set(std::span<const EntityId>(both));
	same("with a group selected");
	s.selection_set().toggle(child);
	same("with a child selected under a selected one");
	ENGINE_REQUIRE(s.execute(commands::SetParent{grandchild, other}));
	same("after moving to another parent");
	ENGINE_REQUIRE(s.execute(commands::SetMesh{other, MeshComponent{BuiltinMesh::Sphere, {0.5, 0, 0}, 0.25, 0}}));
	same("after a mesh changed");
	ENGINE_REQUIRE(s.execute(commands::SetLight{child, LightComponent{LightType::Point, {1, 1, 1}, 900, 5}}));
	EnvironmentComponent dim;
	dim.ev100 = 9;
	ENGINE_REQUIRE(s.set_environment(dim));
	same("with a light and an environment");
	auto missing = MeshComponent{};
	missing.mesh_asset = AssetRef{77, "models/gone.glb"};
	ENGINE_REQUIRE(s.execute(commands::SetMesh{root, missing}));
	same("with a model that is not there");
	ENGINE_CHECK(!s.asset_problems().empty());
	same("again, the problem said again");
	ENGINE_REQUIRE(s.undo());
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{root}));
	same("after a delete");
	ENGINE_REQUIRE(s.undo());
	same("after undoing it");
	s.set_hidden(other, true);
	const auto hidden = s.frame(1.5);
	ENGINE_REQUIRE(hidden);
	ENGINE_CHECK(std::ranges::none_of(hidden.value()->objects, [&](const auto& o) { return o.entity == other; }));
}

ENGINE_TEST(a_frame_from_kept_lists_follows_the_asset_folder) {
	// The models as resolved are kept until the asset folder's content may have changed: a frame after a rescan, a reload, a
	// material draft or a trim is the one a session that kept nothing makes. Quick Open's list is kept until
	// catalogue_revision() changes, so that has to change whenever the assets' names do.
	const auto folder = fresh_folder("kept-assets");
	const auto write = [&](const char* name, const std::string& text) { std::ofstream(folder / "Assets" / name, std::ios::binary) << text; };
	const auto triangle = [](int size) { return "v 0 0 0\nv " + std::to_string(size) + " 0 0\nv 0 " + std::to_string(size) + " 0\nf 1 2 3\n"; };
	const auto pixel = [](char red) { return std::string("P6\n1 1\n255\n") + red + "\x10\x20"; };
	std::filesystem::create_directories(folder / "Assets");
	write("here.obj", triangle(1));
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto id_of = [&](std::string_view path) {
		for (const auto& meta : s.assets()) if (meta.path == path) return meta.id;
		return assets::AssetId{};
	};
	// What is drawn, by value: handles count the reloads a session has seen, so they differ from a fresh session's.
	const auto drawn = [](EditorSession& session) {
		const auto frame = session.frame(1.5);
		ENGINE_REQUIRE(frame);
		std::ostringstream out;
		const auto& held = session.resources();
		const auto color = [&](const Vec3& c) { out << ' ' << c.x << ',' << c.y << ',' << c.z; };
		const auto image = [&](renderer::TextureHandle handle) {
			const auto data = held.find(handle);
			out << (handle.index ? data ? " image " + std::to_string(int(data->pixels.at(0))) : " stale image" : " no image");
		};
		for (const auto& o : frame.value()->objects) {
			out << o.entity;
			if (o.mesh.index < renderer::ResourceRegistry::first_index) out << " built-in " << o.mesh.index;
			else if (const auto mesh = held.find(o.mesh)) out << " model " << mesh->bounds.max[0];
			else out << " stale model";
			color(o.surface.linear_color);
			image(o.surface.texture);
			if (o.material.index < renderer::ResourceRegistry::first_index) out << " built-in material";
			else if (const auto* material = held.find(o.material)) { color(material->base_color); image(material->base_color_map); }
			else out << " stale material";
			out << '\n';
		}
		for (const auto& problem : session.asset_problems()) out << problem << '\n';
		return out.str();
	};
	std::optional<std::pair<assets::AssetId, assets::MaterialData>> draft;
	std::string last;
	const auto same = [&](const char* when, bool changed) {
		EditorSession fresh;
		ENGINE_REQUIRE(fresh.open_project(folder));
		ENGINE_REQUIRE(fresh.execute(commands::ReplaceScene{s.scene().snapshot()}));
		if (draft) ENGINE_REQUIRE(fresh.preview_material(draft->first, draft->second));
		const auto structure = s.scene().structure_revision();
		const auto kept = drawn(s), made = drawn(fresh);
		if (kept != made) test::report_failure(__FILE__, __LINE__, std::string("a kept frame differs ") + when + ":\n" + kept + "from\n" + made);
		if ((kept != last) != changed) test::report_failure(__FILE__, __LINE__, std::string("the frame ") + (changed ? "did not change " : "changed ") + when + ":\n" + kept);
		ENGINE_CHECK_EQ(s.scene().structure_revision(), structure);
		last = kept;
	};
	std::vector<std::string> names;
	auto catalogue = s.catalogue_revision();
	const auto listed = [&](const char* when) {
		std::vector<std::string> now;
		for (const auto& meta : s.assets()) now.push_back(meta.path);
		ENGINE_CHECK(now != names); // The step is one that changes the list.
		if (s.catalogue_revision() == catalogue) test::report_failure(__FILE__, __LINE__, std::string("the catalogue's revision is the same ") + when);
		names = now;
		catalogue = s.catalogue_revision();
	};
	const auto a = make(s, "Here"), b = make(s, "Late");
	auto mesh = MeshComponent{};
	mesh.mesh_asset = AssetRef{id_of("here.obj").value, "here.obj"};
	ENGINE_REQUIRE(s.execute(commands::SetMesh{a, mesh}));
	mesh.mesh_asset = AssetRef{77, "late.obj"};
	mesh.texture = AssetRef{78, "skin.ppm"};
	ENGINE_REQUIRE(s.execute(commands::SetMesh{b, mesh}));
	same("with a model and an image missing", true);
	ENGINE_CHECK_EQ(s.asset_problems().size(), std::size_t{2});
	same("again", false);
	// The scene is not touched from here to the trim: only the asset folder changes.
	write("late.obj", triangle(2));
	write("skin.ppm", pixel('\x40'));
	ENGINE_REQUIRE(s.rescan_assets());
	listed("after a rescan");
	same("once the files are there and scanned", true);
	ENGINE_CHECK(s.asset_problems().empty());
	write("late.obj", triangle(3));
	ENGINE_REQUIRE(s.reload_asset(id_of("late.obj")));
	same("after the model was reloaded", true);
	write("skin.ppm", pixel('\x50'));
	ENGINE_REQUIRE(s.reload_asset(id_of("skin.ppm")));
	same("after the image was reloaded", true);
	std::filesystem::remove(folder / "Assets" / "late.obj");
	ENGINE_REQUIRE(s.rescan_assets());
	listed("after a file went");
	same("with the model gone again", true);
	write("late.obj", triangle(3));
	ENGINE_REQUIRE(s.rescan_assets());
	listed("after it came back");
	same("with it back", true);
	// A material, its drafts, and the image it uses.
	assets::MaterialData look;
	look.base_color = {0.25f, 0.5f, 0.75f, 1};
	const auto material = s.create_material("Paint", look);
	ENGINE_REQUIRE(material);
	listed("after making a material");
	ENGINE_REQUIRE(s.assign_material(a, material.value()));
	same("with a material", true);
	look.base_color = {1, 0, 0, 1};
	draft.emplace(material.value(), look);
	ENGINE_REQUIRE(s.preview_material(material.value(), look));
	same("with a draft of it", true);
	s.discard_material_draft(material.value());
	draft.reset();
	same("with the draft dropped", true);
	look.base_color_map = assets::MaterialTexture{id_of("skin.ppm"), "skin.ppm"};
	ENGINE_REQUIRE(s.save_material(material.value(), look));
	same("with the material saved", true);
	ENGINE_REQUIRE(s.undo());
	same("with that undone", true);
	// Trimming lets go of what nothing uses; what is used, or used again, still draws.
	(void)s.release_unused_assets();
	same("after a trim", false);
	ENGINE_REQUIRE(s.execute(commands::SetMesh{b, MeshComponent{}}));
	same("without the model", true);
	(void)s.release_unused_assets();
	ENGINE_REQUIRE(s.undo());
	same("after a trim and an undo", true);
	ENGINE_REQUIRE(s.rename_asset(id_of("late.obj"), "moved.obj"));
	listed("after a rename");
	same("after a rename", false);
	std::filesystem::remove_all(folder);
}

// ---- The Scene Hierarchy's rows ----
namespace {
// The rows as text: "0 A", "1  B" and so on, folders in brackets, closed ones with a plus.
std::vector<std::string> as_text(const HierarchyRows& rows, const EditorSession& s) {
	std::vector<std::string> out;
	for (const auto& row : rows.rows()) {
		const std::string name = row.folder ? "[" + s.view_state().folders.find(row.id)->name + "]" : std::string(s.scene().view(row.id)->name());
		out.push_back((row.place < 0 ? "-" : std::to_string(row.place)) + std::string(std::size_t(row.depth) + 1, ' ') + name + (row.open || row.leaf ? "" : " +"));
	}
	return out;
}
const HierarchyRow& row_named(const HierarchyRows& rows, EntityId id) { return rows.rows().at(rows.row_of(id)); }
}
ENGINE_TEST(hierarchy_rows_are_in_tree_order) {
	EditorSession s;
	const auto a = make(s, "A"), b = make(s, "B"), a1 = make(s, "A1", a), b1 = make(s, "B1", b), a11 = make(s, "A11", a1), a2 = make(s, "A2", a);
	HierarchyRows rows;
	const auto update = [&](const HierarchyFilter& filter = {}) { rows.update(s.scene(), s.view_state().folders, s.folders_revision(), filter); return as_text(rows, s); };
	ENGINE_CHECK((update() == std::vector<std::string>{"0 A", "1  A1", "2   A11", "3  A2", "4 B", "5  B1"}));
	// Closed: what is under it is not there, and the places count on without it.
	rows.set_open(row_named(rows, a), false);
	ENGINE_CHECK((update() == std::vector<std::string>{"0 A +", "1 B", "2  B1"}));
	ENGINE_CHECK_EQ(rows.row_of(a11), rows.rows().size());
	// Shift+click ranges over the rows there are, either way round; not when one has no row.
	ENGINE_CHECK((rows.between(b1, a) == std::vector<EntityId>{a, b, b1}));
	ENGINE_CHECK(rows.between(a11, b).empty());
	// Selecting something inside opens what is above it, and only that.
	rows.set_open(row_named(rows, b), false);
	rows.reveal(s.scene(), s.view_state().folders, a11);
	ENGINE_CHECK((update() == std::vector<std::string>{"0 A", "1  A1", "2   A11", "3  A2", "4 B +"}));
	// Made again only when something it is made from changed: a move is not.
	const auto builds = rows.builds();
	auto t = *s.scene().local_transform(a2);
	t.position.x = 3;
	ENGINE_REQUIRE(s.execute(commands::SetTransform{a2, t}));
	(void)update();
	ENGINE_CHECK_EQ(rows.builds(), builds);
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{a2, "Z"}));
	ENGINE_CHECK((update() == std::vector<std::string>{"0 A", "1  A1", "2   A11", "3  Z", "4 B +"}));
	// The search: matches and what leads to them, open, and open afterwards.
	ENGINE_CHECK((update({"b1"}) == std::vector<std::string>{"0 B", "1  B1"}));
	ENGINE_CHECK((update() == std::vector<std::string>{"0 A", "1  A1", "2   A11", "3  Z", "4 B", "5  B1"}));
	ENGINE_CHECK(update({"nothing like it"}).empty());
	ENGINE_REQUIRE(s.execute(commands::SetMesh{a11, std::nullopt}));
	ENGINE_REQUIRE(s.execute(commands::SetLight{a11, LightComponent{}}));
	ENGINE_CHECK((update({"", false, true}) == std::vector<std::string>{"0 A", "1  A1", "2   A11"}));
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{a}));
	ENGINE_CHECK((update() == std::vector<std::string>{"0 B", "1  B1"}));
}
ENGINE_TEST(hierarchy_rows_with_folders) {
	EditorSession s;
	const auto a = make(s, "A"), b = make(s, "B"), a1 = make(s, "A1", a);
	const auto outer = s.create_folder("Outer", 0);
	ENGINE_REQUIRE(outer);
	const auto inner = s.create_folder("Inner", outer.value());
	ENGINE_REQUIRE(inner);
	HierarchyRows rows;
	const auto update = [&](const HierarchyFilter& filter = {}) { rows.update(s.scene(), s.view_state().folders, s.folders_revision(), filter); return as_text(rows, s); };
	ENGINE_CHECK((update() == std::vector<std::string>{"- [Outer]", "-  [Inner]", "0 A", "1  A1", "2 B"}));
	ENGINE_REQUIRE(s.file_entity(a, outer.value()));
	ENGINE_CHECK((update() == std::vector<std::string>{"- [Outer]", "-  [Inner]", "0  A", "1   A1", "2 B"}));
	ENGINE_CHECK((rows.contents(outer.value()) == std::vector<EntityId>{a}));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((update() == std::vector<std::string>{"- [Outer]", "-  [Inner]", "0 A", "1  A1", "2 B"}));
	ENGINE_REQUIRE(s.redo());
	(void)update();
	rows.set_open(rows.rows()[0], false);
	ENGINE_CHECK((update() == std::vector<std::string>{"- [Outer] +", "0 B"}));
	// A folder with nothing that matches is left out unless a folder is in it; the search opens the rest.
	ENGINE_CHECK((update({"a1"}) == std::vector<std::string>{"- [Outer]", "0  A", "1   A1"}));
	ENGINE_CHECK((update({"b"}) == std::vector<std::string>{"- [Outer]", "0 B"}));
	// Selecting something in the viewport opens the folders it is filed in too, whichever of them are closed, and no other.
	ENGINE_REQUIRE(s.file_entity(a, inner.value()));
	const auto aside = s.create_folder("Aside", 0);
	ENGINE_REQUIRE(aside);
	const auto close = [&](std::uint64_t folder) {
		(void)update();
		const auto row = std::ranges::find_if(rows.rows(), [&](const HierarchyRow& r) { return r.folder && r.id == folder; });
		ENGINE_REQUIRE(row != rows.rows().end());
		rows.set_open(HierarchyRow(*row), false);
	};
	const std::vector<std::string> all_but_aside{"- [Outer]", "-  [Inner]", "0   A", "1    A1", "- [Aside] +", "2 B"};
	close(aside.value());
	close(inner.value());
	close(outer.value());
	ENGINE_CHECK((update() == std::vector<std::string>{"- [Outer] +", "- [Aside] +", "0 B"}));
	rows.reveal(s.scene(), s.view_state().folders, b); // Not in a folder: nothing opens.
	ENGINE_CHECK((update() == std::vector<std::string>{"- [Outer] +", "- [Aside] +", "0 B"}));
	rows.reveal(s.scene(), s.view_state().folders, a); // The filed entity itself.
	ENGINE_CHECK((update() == std::vector<std::string>(all_but_aside)));
	ENGINE_CHECK((rows.between(a, b) == std::vector<EntityId>{a, a1, b}));
	close(inner.value());
	close(outer.value());
	rows.reveal(s.scene(), s.view_state().folders, a1); // Something under it.
	ENGINE_CHECK((update() == std::vector<std::string>(all_but_aside)));
	// Only the inner one closed.
	close(inner.value());
	rows.reveal(s.scene(), s.view_state().folders, a1);
	ENGINE_CHECK((update() == std::vector<std::string>(all_but_aside)));
	// A view state file whose folders are each other's parents does not make it endless.
	EditorFolders loop;
	loop.folders = {{1, 2, "One"}, {2, 1, "Two"}};
	loop.members = {{a, 1}};
	rows.reveal(s.scene(), loop, a1);
}

// ---- Gizmo drags ----
ENGINE_TEST(a_drag_is_live_and_one_named_step) {
	EditorSession s;
	const auto id = make(s, "Crate");
	const auto before = s.history_position();
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_CHECK(s.dragging());
	for (int i = 1; i <= 120; ++i) {
		ENGINE_REQUIRE(s.update_drag(translation(i * 0.1, 0, 0)));
		ENGINE_CHECK_NEAR(world_x(s, id), i * 0.1, 1e-9);
	}
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_EQ(s.history_position(), before + 1);
	ENGINE_CHECK_EQ(std::string(s.history_names().back()), std::string("Move Crate"));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_NEAR(world_x(s, id), 0.0, 1e-9);
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK_NEAR(world_x(s, id), 12.0, 1e-9);
}
ENGINE_TEST(a_drag_moves_every_selected_root_once) {
	EditorSession s;
	const auto a = make(s, "A");
	const auto child = make(s, "Child", a);
	const auto b = make(s, "B");
	const EntityId all[] = {a, child, b};
	s.selection_set().set(std::span<const EntityId>(all));
	ENGINE_REQUIRE(s.selection_roots().size() == 2); // The child follows its parent.
	const auto child_start = world_x(s, child);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(2, 0, 0)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_NEAR(world_x(s, a), 2.0, 1e-9);
	ENGINE_CHECK_NEAR(world_x(s, b), 2.0, 1e-9);
	ENGINE_CHECK_NEAR(world_x(s, child), child_start + 2.0, 1e-9); // Not moved twice.
	ENGINE_CHECK_EQ(std::string(s.history_names().back()), std::string("Move 2 Entities"));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_NEAR(world_x(s, a), 0.0, 1e-9);
	ENGINE_CHECK_NEAR(world_x(s, b), 0.0, 1e-9);
}
ENGINE_TEST(a_cancelled_drag_leaves_no_trace) {
	EditorSession s;
	const auto id = make(s, "A");
	s.mark_clean();
	const auto before = s.history_position();
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(5, 0, 0)));
	ENGINE_REQUIRE(s.cancel_drag());
	ENGINE_CHECK_NEAR(world_x(s, id), 0.0, 1e-9);
	ENGINE_CHECK_EQ(s.history_position(), before);
	ENGINE_CHECK(!s.dirty());
	ENGINE_CHECK(!s.dragging());
}
ENGINE_TEST(a_drag_that_changes_nothing_adds_no_step) {
	EditorSession s;
	make(s, "A");
	const auto before = s.history_position();
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_EQ(s.history_position(), before);
}
ENGINE_TEST(a_sheared_step_leaves_the_last_good_place) {
	EditorSession s;
	const auto parent = make(s, "Parent");
	Transform stretched; stretched.scale = {1, 3, 1};
	ENGINE_REQUIRE(s.execute(commands::SetTransform{parent, stretched}));
	const auto child = make(s, "Child", parent);
	s.select(child);
	ENGINE_REQUIRE(s.begin_drag("Rotate"));
	ENGINE_REQUIRE(s.update_drag(translation(1, 0, 0)));
	const auto good = world_x(s, child);
	// A rotation of a child under a non-uniform parent would need shear.
	WorldTransform turn;
	turn.matrix = {0.7071, 0.7071, 0, 0, -0.7071, 0.7071, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	ENGINE_CHECK(!s.update_drag(turn));
	ENGINE_CHECK_NEAR(world_x(s, child), good, 1e-9);
	ENGINE_REQUIRE(s.end_drag());
}
ENGINE_TEST(a_drag_in_play_mode_keeps_no_history_and_can_be_cancelled) {
	EditorSession s;
	const auto id = make(s, "A");
	const auto before = s.history_position();
	ENGINE_REQUIRE(s.play());
	s.select(id);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(3, 0, 0)));
	ENGINE_CHECK_NEAR(world_x(s, id), 3.0, 1e-9);
	ENGINE_REQUIRE(s.cancel_drag());
	ENGINE_CHECK_NEAR(world_x(s, id), 0.0, 1e-9);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(4, 0, 0)));
	ENGINE_REQUIRE(s.stop()); // Stopping ends it.
	ENGINE_CHECK(!s.in_transaction());
	ENGINE_CHECK(!s.dragging());
	ENGINE_CHECK_NEAR(world_x(s, id), 0.0, 1e-9);
	ENGINE_CHECK_EQ(s.history_position(), before);
}

// ---- Selection ----
ENGINE_TEST(selection_set_keeps_a_primary_and_tells_listeners_of_real_changes) {
	SelectionSet set;
	int told = 0;
	const auto token = set.subscribe([&] { ++told; });
	set.set(EntityId{5});
	ENGINE_CHECK_EQ(set.primary(), EntityId{5});
	ENGINE_CHECK_EQ(told, 1);
	set.set(EntityId{5}); // No change.
	ENGINE_CHECK_EQ(told, 1);
	set.toggle(7);
	ENGINE_CHECK_EQ(set.primary(), EntityId{7});
	ENGINE_CHECK_EQ(set.size(), std::size_t{2});
	ENGINE_CHECK_EQ(told, 2);
	set.toggle(7);
	ENGINE_CHECK_EQ(set.primary(), EntityId{5});
	ENGINE_CHECK_EQ(told, 3);
	const EntityId many[] = {1, 2, 2, 0, 3};
	set.set(std::span<const EntityId>(many));
	ENGINE_CHECK_EQ(set.size(), std::size_t{3});
	ENGINE_CHECK_EQ(set.primary(), EntityId{3});
	ENGINE_CHECK_EQ(told, 4);
	set.retain([](EntityId id) { return id != 3; });
	ENGINE_CHECK_EQ(set.primary(), EntityId{2});
	ENGINE_CHECK_EQ(told, 5);
	set.retain([](EntityId) { return true; });
	ENGINE_CHECK_EQ(told, 5);
	set.unsubscribe(token);
	set.clear();
	ENGINE_CHECK_EQ(told, 5);
	ENGINE_CHECK_EQ(set.primary(), EntityId{0});
	ENGINE_CHECK(set.empty());
}
ENGINE_TEST(a_large_selection_keeps_its_order_and_counts_changes) {
	// contains() asks a hash set; it must say what the list holds after every kind of change.
	SelectionSet set;
	const auto agrees = [&] {
		for (EntityId id = 0; id <= 5001; ++id)
			if (set.contains(id) != (std::ranges::find(set.items(), id) != set.items().end())) return false;
		return true;
	};
	std::vector<EntityId> ids;
	for (EntityId id = 5000; id > 0; --id) ids.push_back(id);
	set.set(std::span<const EntityId>(ids));
	ENGINE_CHECK((set.items() == ids));
	ENGINE_CHECK_EQ(set.primary(), EntityId{1});
	ENGINE_CHECK_EQ(set.changes(), std::uint64_t{1});
	set.set(std::span<const EntityId>(ids)); // The same: no change.
	ENGINE_CHECK_EQ(set.changes(), std::uint64_t{1});
	set.remove(2500);
	set.remove(2500); // Gone already.
	ENGINE_CHECK_EQ(set.changes(), std::uint64_t{2});
	set.toggle(2500); // Back, at the end.
	ENGINE_CHECK_EQ(set.items().back(), EntityId{2500});
	ENGINE_CHECK_EQ(set.primary(), EntityId{2500});
	set.retain([](EntityId id) { return id % 2 == 1; });
	ENGINE_CHECK_EQ(set.size(), std::size_t{2500});
	ENGINE_CHECK_EQ(set.primary(), EntityId{1}); // The last one kept.
	ENGINE_CHECK_EQ(set.changes(), std::uint64_t{4});
	ENGINE_CHECK(agrees());
	set.clear();
	ENGINE_CHECK(agrees());
	ENGINE_CHECK_EQ(set.changes(), std::uint64_t{5});
}
ENGINE_TEST(the_selection_drops_entities_as_they_go) {
	EditorSession s;
	const auto a = make(s, "A"), b = make(s, "B"), c = make(s, "C");
	s.select_all();
	ENGINE_CHECK((s.selected().items() == std::vector<EntityId>{a, b, c}));
	const auto changes = s.selected().changes();
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{a, "Z"})); // Nothing goes: nothing is told.
	ENGINE_CHECK_EQ(s.selected().changes(), changes);
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{c}));
	ENGINE_CHECK((s.selected().items() == std::vector<EntityId>{a, b}));
	ENGINE_CHECK_EQ(s.selection(), b);
	ENGINE_CHECK_EQ(s.selected().changes(), changes + 1);
	// An entity that does not exist, selected by a caller, is dropped with the next change.
	const EntityId wrong[] = {a, 999};
	s.selection_set().set(std::span<const EntityId>(wrong));
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{a, "Y"}));
	ENGINE_CHECK((s.selected().items() == std::vector<EntityId>{a}));
	// One made in Play goes with Stop.
	ENGINE_REQUIRE(s.play());
	const auto made = make(s, "Runtime");
	ENGINE_CHECK_EQ(s.selection(), made);
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.selected().empty());
}
ENGINE_TEST(collider_outlines_of_a_large_scene_are_those_near_and_selected) {
	const auto outlined = [](const physics::DebugGeometry& g) {
		std::vector<EntityId> ids;
		for (const auto& line : g.lines) ids.push_back(line.entity);
		std::ranges::sort(ids);
		ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
		return ids;
	};
	const auto fill = [](EditorSession& s, int count) { // A row of unit boxes along X, 1 m apart.
		std::vector<commands::Command> batch;
		for (int i = 0; i < count; ++i) {
			Components parts;
			parts.colliders.push_back(ColliderComponent{});
			Transform at;
			at.position = {double(i), 0, 0};
			batch.emplace_back(commands::CreateEntity{"Box", at, 0, 0, std::move(parts)});
			if (batch.size() == 200 || i + 1 == count) { ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(batch), "Fill")); batch.clear(); }
		}
	};
	{
		EditorSession s;
		fill(s, 2000); // As many as are all outlined, however far.
		(void)s.frame(1.5);
		const auto g = s.collider_lines(true, {0, 0, 0});
		ENGINE_CHECK(!g.only_near);
		ENGINE_CHECK_EQ(outlined(g).size(), std::size_t{2000});
	}
	EditorSession s;
	fill(s, 2001);
	const auto ids = s.scene().ids();
	s.select(ids[1500]);
	(void)s.frame(1.5);
	const auto g = s.collider_lines(true, {1000, 0, 0});
	ENGINE_CHECK(g.only_near);
	const auto near_ones = outlined(g);
	// 50 m either way, and the selected one 500 m off.
	ENGINE_REQUIRE(near_ones.size() == 102);
	ENGINE_CHECK_EQ(near_ones.front(), ids[950]);
	ENGINE_CHECK_EQ(near_ones[100], ids[1050]);
	ENGINE_CHECK_EQ(near_ones.back(), ids[1500]);
	// Its box may be large: what counts is that it comes near, not where its middle is.
	ENGINE_REQUIRE(s.execute(commands::SetTransform{ids[0], Transform{{0, 0, 0}, {0, 0, 0, 1}, {2000, 1, 1}}}));
	(void)s.frame(1.5);
	ENGINE_CHECK_EQ(outlined(s.collider_lines(true, {1000, 0, 0})).front(), ids[0]);
	// Colliders off: only the selection's model shapes, of which there are none.
	ENGINE_CHECK(s.collider_lines(false, {1000, 0, 0}).lines.empty());
}
ENGINE_TEST(selecting_is_not_an_edit) {
	EditorSession s;
	const auto a = make(s, "A");
	const auto b = make(s, "B");
	s.mark_clean();
	const auto steps = s.history_position();
	const auto revision = s.commands().revision();
	s.select(a);
	s.selection_set().toggle(b);
	s.select_all();
	s.select(0);
	ENGINE_CHECK_EQ(s.history_position(), steps);
	ENGINE_CHECK_EQ(s.commands().revision(), revision);
	ENGINE_CHECK(!s.dirty());
}
ENGINE_TEST(deleted_entities_leave_the_selection) {
	EditorSession s;
	const auto a = make(s, "A");
	const auto b = make(s, "B");
	s.select_all();
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{b}));
	ENGINE_CHECK_EQ(s.selected().size(), std::size_t{1});
	ENGINE_CHECK_EQ(s.selection(), a);
	s.select(987654);
	ENGINE_CHECK_EQ(s.selection(), EntityId{0});
}
ENGINE_TEST(selection_listeners_hear_of_a_deleted_entity) {
	EditorSession s;
	const auto a = make(s, "A");
	int told = 0;
	s.selection_set().subscribe([&] { ++told; });
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{a}));
	ENGINE_CHECK_EQ(told, 1);
}
ENGINE_TEST(multi_duplicate_and_delete_are_one_step) {
	EditorSession s;
	const auto a = make(s, "A");
	make(s, "Child", a);
	make(s, "B");
	s.select_all();
	const auto steps = s.history_position();
	ENGINE_REQUIRE(s.duplicate_selection());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{6}); // A's subtree and B, each copied once.
	ENGINE_CHECK_EQ(s.selected().size(), std::size_t{2});
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	ENGINE_CHECK_EQ(std::string(s.history_names().back()), std::string("Duplicate 2 Entities"));
	ENGINE_REQUIRE(s.delete_selection());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{3});
	ENGINE_CHECK_EQ(s.history_position(), steps + 2);
	ENGINE_CHECK(s.selected().empty());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{6});
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{3});
}
ENGINE_TEST(deleting_more_than_a_batch_holds_is_one_step) {
	// Around the 256 commands of a batch, and past two of them.
	for (const std::size_t count : {std::size_t{256}, std::size_t{257}, std::size_t{600}}) {
		EditorSession s;
		commands::CreateEntities pieces; // One step: the history holds only 128.
		for (std::size_t i = 0; i < count; ++i) pieces.entities.push_back({"Piece " + std::to_string(i)});
		ENGINE_REQUIRE(s.execute(pieces));
		const auto all = s.scene().ids();
		ENGINE_REQUIRE(all.size() == count);
		make(s, "Child", all.back()); // Goes with the last one.
		const auto before = s.scene().snapshot();
		const auto steps = s.history_position();
		s.select_all();
		ENGINE_REQUIRE(s.delete_selection());
		ENGINE_CHECK_EQ(s.scene().size(), std::size_t{0});
		ENGINE_CHECK_EQ(s.history_position(), steps + 1);
		ENGINE_CHECK_EQ(std::string(s.history_names().back()), "Delete " + std::to_string(count) + " Entities");
		ENGINE_CHECK(s.selected().empty());
		ENGINE_REQUIRE(s.undo());
		const auto after = s.scene().snapshot();
		ENGINE_CHECK(after == before);
		// All but one: what is not selected stays.
		std::vector<EntityId> most(all.begin() + 1, all.end());
		s.selection_set().set(std::span<const EntityId>(most));
		ENGINE_REQUIRE(s.delete_selection());
		const auto left = s.scene().ids();
		ENGINE_CHECK((left == std::vector<EntityId>{all.front()}));
	}
}
ENGINE_TEST(deleting_a_parent_and_its_child_together_works) {
	EditorSession s;
	const auto a = make(s, "A");
	const auto child = make(s, "Child", a);
	const EntityId both[] = {child, a};
	s.selection_set().set(std::span<const EntityId>(both));
	ENGINE_REQUIRE(s.delete_selection());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t{0});
}

// ---- Property metadata ----
namespace {
// Sets every property away from its default, checks it reads back, and returns the changed value.
template<class T> T change_everything(const PropertyTable<T>& table) {
	T value{};
	for (const auto& p : table.properties) {
		ENGINE_REQUIRE(p.get && p.set);
		ENGINE_CHECK(!p.id.empty() && !p.display_name.empty() && !p.category.empty() && !p.tooltip.empty());
		const auto before = p.get(value);
		PropertyValue other = before;
		std::visit([&](auto& v) {
			using V = std::decay_t<decltype(v)>;
			if constexpr (std::is_same_v<V, bool>) v = !v;
			else if constexpr (std::is_same_v<V, double>) v = v == p.min ? (p.min < p.max ? p.max : v + 1) : (p.min < p.max ? p.min : v + 1);
			else if constexpr (std::is_same_v<V, Vec3>) v = {v.x + 1, v.y + 2, v.z + 3};
			else if constexpr (std::is_same_v<V, Quaternion>) v = {0, 1, 0, 0};
			else if constexpr (std::is_same_v<V, int>) { ENGINE_REQUIRE(p.choices.size() > 1); v = v == 0 ? 1 : 0; }
			else if constexpr (std::is_same_v<V, AssetRef>) v = {42, "models/a.glb"};
			else v = 7;
		}, other);
		const T unchanged = value;
		p.set(value, other);
		ENGINE_CHECK(!(value == unchanged));
		ENGINE_CHECK(p.get(value) == other);
	}
	return value;
}
}
ENGINE_TEST(light_table_covers_every_field) {
	const auto v = change_everything(light_properties());
	const LightComponent d;
	ENGINE_CHECK(v.type != d.type && v.color != d.color && v.intensity != d.intensity && v.range != d.range && v.inner_cone_degrees != d.inner_cone_degrees && v.outer_cone_degrees != d.outer_cone_degrees && v.cast_shadows != d.cast_shadows);
}
ENGINE_TEST(camera_table_covers_every_field) {
	const auto v = change_everything(camera_properties());
	const CameraComponent d;
	ENGINE_CHECK(v.vertical_fov_degrees != d.vertical_fov_degrees && v.near_plane != d.near_plane && v.far_plane != d.far_plane && v.primary != d.primary);
}
ENGINE_TEST(mesh_table_covers_every_field_but_the_slot_list) {
	const auto v = change_everything(mesh_properties());
	const MeshComponent d;
	ENGINE_CHECK(v.mesh != d.mesh && v.color != d.color && v.roughness != d.roughness && v.metallic != d.metallic && v.mesh_asset != d.mesh_asset && v.texture != d.texture && v.material != d.material && v.uv_scale_u != d.uv_scale_u && v.uv_scale_v != d.uv_scale_v);
}
ENGINE_TEST(body_table_covers_every_field) {
	const auto v = change_everything(body_properties());
	const RigidBodyComponent d;
	ENGINE_CHECK(v.kind != d.kind && v.linear_velocity != d.linear_velocity && v.angular_velocity != d.angular_velocity && v.linear_damping != d.linear_damping && v.angular_damping != d.angular_damping && v.gravity_scale != d.gravity_scale && v.enable_sleep != d.enable_sleep && v.is_bullet != d.is_bullet && v.lock_rotation != d.lock_rotation);
}
ENGINE_TEST(collider_table_covers_every_field) {
	const auto v = change_everything(collider_properties());
	const ColliderComponent d;
	ENGINE_CHECK(v.shape != d.shape && v.center != d.center && v.rotation != d.rotation && v.half_extents != d.half_extents && v.radius != d.radius && v.half_height != d.half_height && v.density != d.density && v.friction != d.friction && v.restitution != d.restitution && v.sensor != d.sensor && v.events != d.events && v.category != d.category && v.mask != d.mask);
}
ENGINE_TEST(environment_table_covers_every_field) {
	const auto v = change_everything(environment_properties());
	const EnvironmentComponent d;
	ENGINE_CHECK(v.source != d.source && v.image != d.image && v.sky_color != d.sky_color && v.horizon_color != d.horizon_color && v.ground_color != d.ground_color && v.intensity != d.intensity && v.rotation_degrees != d.rotation_degrees && v.show_skybox != d.show_skybox && v.ev100 != d.ev100 && v.tone_mapping != d.tone_mapping && v.shadow_quality != d.shadow_quality && v.shadow_distance != d.shadow_distance && v.ambient_occlusion != d.ambient_occlusion && v.bloom != d.bloom);
}
ENGINE_TEST(transform_table_covers_every_field) {
	const auto v = change_everything(transform_properties());
	const Transform d;
	ENGINE_CHECK(v.position != d.position && v.rotation != d.rotation && v.scale != d.scale);
}
ENGINE_TEST(conditions_follow_the_component) {
	const auto& table = light_properties();
	const auto* cone = table.find("inner_cone_degrees");
	ENGINE_REQUIRE(cone && cone->condition);
	LightComponent light;
	ENGINE_CHECK(!cone->condition(light));
	ENGINE_CHECK(cone->condition_hides);
	light.type = LightType::Spot;
	ENGINE_CHECK(cone->condition(light));
	const auto* range = table.find("range");
	ENGINE_REQUIRE(range && range->condition);
	ENGINE_CHECK(range->condition(light));
	ENGINE_CHECK(table.find("no_such_field") == nullptr);
	const auto* roughness = mesh_properties().find("roughness");
	ENGINE_REQUIRE(roughness && roughness->condition);
	ENGINE_CHECK(!roughness->condition_hides); // Greyed out, not hidden.
}
ENGINE_TEST(enum_properties_map_to_the_right_enumerators) {
	const auto* tone = environment_properties().find("tone_mapping");
	ENGINE_REQUIRE(tone);
	EnvironmentComponent e;
	ENGINE_CHECK_EQ(tone->choices[std::size_t(std::get<int>(tone->get(e)))], std::string_view("ACES"));
	tone->set(e, PropertyValue(4));
	ENGINE_CHECK(e.tone_mapping == ToneMapping::Linear);
	const auto* quality = environment_properties().find("shadow_quality");
	ENGINE_REQUIRE(quality);
	quality->set(e, PropertyValue(0));
	ENGINE_CHECK(e.shadow_quality == ShadowQuality::Off);
}

// ---- What a live drag costs on a large scene: printed, for the plan's record, and not asserted ----
ENGINE_TEST(live_drag_cost_on_ten_thousand_entities) {
	EditorSession s;
	std::vector<commands::Command> batch;
	for (int i = 0; i < 10000; ++i) {
		batch.emplace_back(commands::CreateEntity{"E" + std::to_string(i), Transform{}, 0, 0, Components{MeshComponent{}, {}, {}}});
		if (batch.size() == commands::CommandBus::max_transaction) {
			ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(batch), "Fill"));
			batch.clear();
		}
	}
	ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(batch), "Fill"));
	s.select(s.scene().snapshot().entities.front().id);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	const auto start = std::chrono::steady_clock::now();
	constexpr int steps = 20;
	for (int i = 1; i <= steps; ++i) {
		ENGINE_REQUIRE(s.update_drag(translation(i * 0.1, 0, 0)));
		(void)s.dirty();
	}
	const auto per_step = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / steps;
	ENGINE_REQUIRE(s.end_drag());
	std::cout << "10000 entities: one live drag step and dirty check take " << per_step << " ms\n";
}
namespace {
// A district's worth of pieces: a name, a mesh, a static body and a box collider each.
void fill_pieces(EditorSession& s, int count) {
	std::vector<commands::Command> batch;
	const auto fill = [&] {
		ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(batch), "Fill"));
		batch.clear();
	};
	for (int i = 0; i < count; ++i) {
		Components parts;
		parts.mesh = MeshComponent{};
		parts.body = RigidBodyComponent{};
		parts.body->kind = BodyKind::Static;
		parts.colliders.push_back(ColliderComponent{});
		Transform at;
		at.position = {double(i % 150) * 2, 0, double(i / 150) * 2};
		batch.emplace_back(commands::CreateEntity{"Piece " + std::to_string(i), at, 0, 0, std::move(parts)});
		if (batch.size() == commands::CommandBus::max_transaction) fill();
	}
	if (!batch.empty()) fill();
}
template <class Work> double ms(const Work& work) {
	const auto start = std::chrono::steady_clock::now();
	work();
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
double median(std::vector<double> values) {
	std::ranges::sort(values);
	return values[values.size() / 2];
}
}
// The same on a district's worth of pieces (Milestone 12, slice 0), with what selecting, starting and letting go cost,
// and what a click's pick costs. Printed, not asserted: the case below asserts.
ENGINE_TEST(live_drag_cost_on_twenty_thousand_pieces) {
	EditorSession s;
	fill_pieces(s, 20000);
	const auto id = s.scene().snapshot().entities[10000].id;
	const auto before = world_x(s, id);
	const auto selected = ms([&] { s.select(id); });
	const auto begun = ms([&] { ENGINE_REQUIRE(s.begin_drag("Move")); });
	constexpr int steps = 20;
	double moving = 0, checking = 0;
	for (int i = 1; i <= steps; ++i) {
		moving += ms([&] { ENGINE_REQUIRE(s.update_drag(translation(i * 0.1, 0, 0))); });
		checking += ms([&] { (void)s.dirty(); });
	}
	const auto released = ms([&] { ENGINE_REQUIRE(s.end_drag()); });
	ENGINE_CHECK_NEAR(world_x(s, id), before + steps * 0.1, 1e-9);
	const auto frame = s.frame(16.0 / 9);
	ENGINE_REQUIRE(frame);
	const auto framed = ms([&] { (void)s.frame(16.0 / 9); });
	const auto picked = ms([&] { (void)s.pick(*frame.value(), 0.1, -0.2); });
	std::cout << "20000 pieces: one live drag step and dirty check take " << (moving + checking) / steps << " ms (" << moving / steps << " and " << checking / steps
			  << "); select " << selected << ", start " << begun << ", let go " << released << ", one frame's snapshot " << framed << ", one pick " << picked << " ms\n";
}
// Milestone 12, slice 1a's times at 20,000 entities on the reference PC (5800X): an edit step (a drag's move and the
// dirty check of the window's title) under 4 ms, a pick within 2 ms. Medians; this case runs with no other beside it.
ENGINE_TEST(editing_twenty_thousand_pieces_meets_its_times) {
	EditorSession s;
	fill_pieces(s, 20000);
	const auto id = s.scene().ids()[10000];
	const auto before = world_x(s, id);
	s.mark_clean();
	s.select(id);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	std::vector<double> steps, picks, rows_kept, rows_made;
	for (int i = 1; i <= 101; ++i) {
		steps.push_back(ms([&] {
			ENGINE_REQUIRE(s.update_drag(translation(i * 0.1, 0, 0)));
			ENGINE_CHECK(s.dirty());
		}));
	}
	ENGINE_REQUIRE(s.update_drag(translation(0, 0, 0)));
	ENGINE_CHECK(!s.dirty()); // Back where it was saved.
	ENGINE_REQUIRE(s.update_drag(translation(1, 0, 0)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_NEAR(world_x(s, id), before + 1, 1e-9);
	const auto frame = s.frame(16.0 / 9);
	ENGINE_REQUIRE(frame);
	for (int i = 0; i < 21; ++i) picks.push_back(ms([&] { (void)s.pick(*frame.value(), i * 0.04, -0.2); }));
	HierarchyRows rows;
	for (int i = 0; i < 11; ++i) {
		ENGINE_REQUIRE(s.execute(commands::RenameEntity{id, "Renamed " + std::to_string(i)}));
		rows_made.push_back(ms([&] { (void)rows.update(s.scene(), s.view_state().folders, s.folders_revision(), {}); }));
		rows_kept.push_back(ms([&] { (void)rows.update(s.scene(), s.view_state().folders, s.folders_revision(), {}); }));
	}
	ENGINE_CHECK_EQ(rows.rows().size(), std::size_t(20000));
	// Quick Open's work on a frame where a letter was typed: the list ranked anew. The frames between keep the answer.
	// Opened, or after an entity came or went, the names are read again.
	FuzzyList list;
	std::vector<double> opened;
	for (int i = 0; i < 11; ++i) {
		opened.push_back(ms([&] {
			std::vector<std::string> names;
			s.scene().for_each([&](const EntityView& e) { names.emplace_back(e.name()); });
			list.assign(std::move(names));
			(void)list.rank("");
		}));
	}
	// Letter after letter, each timed by itself and the slowest one asserted. The names are those a generated district has
	// (tools/district): category, kind, number. Then a harsher list, printed and not asserted (3.4 ms on the 5800X,
	// over the 2 ms of the district's): every name begins with what is typed, so every letter ranks all 20,000.
	struct Typing { std::string query; double median_ms = 0, most = 0; };
	const auto type_out = [&](std::vector<std::string> names, std::string_view text) {
		std::vector<std::vector<double>> took(text.size());
		for (int i = 0; i < 15; ++i) {
			list.assign(names);
			(void)list.rank("");
			for (std::size_t n = 1; n <= text.size(); ++n) took[n - 1].push_back(ms([&] { (void)list.rank(text.substr(0, n)); }));
		}
		Typing slowest;
		for (std::size_t n = 1; n <= text.size(); ++n)
			if (const double middle = median(took[n - 1]); middle > slowest.median_ms) slowest = {std::string(text.substr(0, n)), middle, std::ranges::max(took[n - 1])};
		std::cout << "Quick Open ranks 20000 names, '" << names[41] << "' among them, while '" << text << "' is typed: the slowest letter gives '" << slowest.query << "', median "
				  << slowest.median_ms << " ms, most " << slowest.most << " ms\n";
		return slowest.median_ms;
	};
	std::vector<std::string> district, buildings;
	for (int i = 0; i < 20000; ++i) {
		const int kind = i * 7919 % 200, roll = kind % 10;
		const auto digits = std::to_string(1000 + kind).substr(1);
		const char* category = roll < 2 ? "building" : roll < 3 ? "wall" : roll < 8 ? "clutter" : "street";
		district.push_back(category + ("_" + digits) + "_" + std::to_string(i + 1));
		buildings.push_back("building_" + digits + "_" + std::to_string(i + 1));
	}
	double typed = 0;
	for (const auto* text : {"building_041_9", "clutter_113_1", "street_04", "tt_1", "_1_12"}) typed = std::max(typed, type_out(district, text));
	(void)type_out(buildings, "building_");
	const double step = median(steps), pick = median(picks);
	std::cout << "Quick Open reads and lists 20000 names in " << median(opened) << " ms\n";
	std::cout << "20000 pieces, medians: an edit step (update_drag and dirty) " << step << " ms, a pick " << pick << " ms, the Hierarchy's rows made " << median(rows_made)
			  << " and kept " << median(rows_kept) << " ms\n";
#ifdef NDEBUG // An unoptimized build is not what the times are for.
	ENGINE_CHECK(step < 4);
	ENGINE_CHECK(pick <= 2);
	ENGINE_CHECK(typed <= 2);
	ENGINE_CHECK(median(opened) <= 2);
#endif
}
// Milestone 12, slice 1c's times at 20,000 entities on the reference PC (5800X): one create, delete, duplicate, reparent,
// Esc on a drag, and undo or redo of one move, each under 2 ms as the editor does it; and an import of 20,000 pieces as one
// step under 1 s. Medians, asserted; then the same edits on a bus made to commit whole scenes, as all did before, printed.
ENGINE_TEST(structural_edits_of_twenty_thousand_pieces_meet_their_times) {
	const auto bulk = [](EntityId first) {
		commands::CreateEntities all;
		for (int i = 0; i < 20000; ++i) {
			Components parts;
			parts.mesh = MeshComponent{};
			parts.mesh->mesh_asset = AssetRef{0x1000 + std::uint64_t(i % 200), "Models/district/piece_" + std::to_string(i % 200) + ".glb"};
			parts.body = RigidBodyComponent{};
			parts.body->kind = BodyKind::Static;
			parts.colliders.push_back(ColliderComponent{});
			Transform at;
			at.position = {double(i % 150) * 2, 0, double(i / 150) * 2};
			all.entities.push_back({"Piece " + std::to_string(i), at, i ? first : 0, first + EntityId(i), std::move(parts)});
		}
		return all;
	};
	std::vector<double> imported, taken_away, brought_back;
	for (int i = 0; i < 5; ++i) {
		EditorSession s;
		auto all = bulk(s.scene().next_id());
		imported.push_back(ms([&] { ENGINE_REQUIRE(s.execute(std::move(all), "Import")); }));
		ENGINE_CHECK_EQ(s.scene().size(), std::size_t(20000));
		taken_away.push_back(ms([&] { ENGINE_REQUIRE(s.undo()); }));
		ENGINE_CHECK_EQ(s.scene().size(), std::size_t(0));
		brought_back.push_back(ms([&] { ENGINE_REQUIRE(s.redo()); }));
	}
	// As one transaction of batches of 256, which is what an import had to be.
	const auto batched = ms([&] {
		EditorSession s;
		ScopedTransaction whole(s, "Import");
		fill_pieces(s, 20000);
	});
	std::cout << "20000 pieces in one step, medians: made " << median(imported) << " ms, undone " << median(taken_away) << ", redone " << median(brought_back)
			  << "; made in batches of 256 in one transaction " << batched << " ms\n";

	EditorSession s;
	fill_pieces(s, 20000); // All at the root: the longest list of children there can be.
	const auto pieces = s.scene().ids();
	std::map<std::string, std::vector<double>> took;
	const auto timed = [&](const char* what, const auto& work) { took[what].push_back(ms(work)); };
	for (std::size_t i = 0; i < 41; ++i) {
		const EntityId id = pieces[1000 + i * 400], other = pieces[1200 + i * 400];
		auto t = *s.scene().local_transform(id);
		t.position.y += 1;
		ENGINE_REQUIRE(s.execute(commands::SetTransform{id, t}));
		timed("undo of a move", [&] { ENGINE_REQUIRE(s.undo()); });
		timed("redo of a move", [&] { ENGINE_REQUIRE(s.redo()); });
		timed("create", [&] { ENGINE_REQUIRE(s.create("Made")); });
		timed("duplicate", [&] { ENGINE_REQUIRE(s.duplicate(id)); });
		timed("reparent", [&] { ENGINE_REQUIRE(s.reparent(id, other)); });
		s.select(id);
		timed("delete", [&] { ENGINE_REQUIRE(s.delete_selection()); });
		timed("undo of a delete", [&] { ENGINE_REQUIRE(s.undo()); });
		s.select(id);
		ENGINE_REQUIRE(s.begin_drag("Move"));
		ENGINE_REQUIRE(s.update_drag(translation(1, 0, 0)));
		timed("Esc on a drag", [&] { ENGINE_REQUIRE(s.cancel_drag()); });
	}
	std::cout << "20000 pieces, one edit in the editor, median (most):";
	for (const auto& [what, times] : took) std::cout << ' ' << what << ' ' << median(times) << " (" << std::ranges::max(times) << ") ms;";
	std::cout << '\n';

	// What an edit leaves for the next frame: after a move nothing; after a change of the scene's structure the frame's own
	// copy of the records, its bindings and the rows of the Hierarchy are made again (for slice 2 on).
	const auto parts_after = [&](const char* what, const auto& edit) {
		s.reset_frame_timing();
		for (int i = 0; i < 11; ++i) {
			edit(i);
			ENGINE_REQUIRE(s.frame(16.0 / 9));
		}
		std::cout << "20000 pieces, building a frame after " << what << ", means:";
		double all = 0;
		for (std::size_t i = 0; i < runtime::frame_part_names.size(); ++i) {
			const double took_ms = std::chrono::duration<double, std::milli>(s.frame_timing().parts[i]).count() / 11;
			all += took_ms;
			std::cout << ' ' << runtime::frame_part_names[i] << ' ' << took_ms;
		}
		std::cout << ", together " << all << " ms\n";
	};
	ENGINE_REQUIRE(s.frame(16.0 / 9));
	parts_after("nothing", [](int) {});
	parts_after("undo or redo of a move", [&](int i) {
		if (i == 0) {
			ENGINE_REQUIRE(s.execute(commands::SetTransform{pieces[9], Transform{}}));
			s.reset_frame_timing();
		}
		ENGINE_REQUIRE(i % 2 ? s.redo() : s.undo());
	});
	parts_after("a rename", [&](int i) { ENGINE_REQUIRE(s.execute(commands::RenameEntity{pieces[9], "Renamed " + std::to_string(i)})); });

	Scene scene;
	commands::CommandBus bus(scene);
	const commands::Context context{"test", 3};
	ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, 0, commands::ReplaceScene{s.scene().snapshot()})));
	bus.commit_whole_scenes(true);
	const auto run = [&](commands::Command c) { ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), std::move(c)))); };
	const auto once = [&](const char* what, const auto& work) { std::cout << ' ' << what << ' ' << ms(work) << " ms;"; };
	std::cout << "the same committing whole scenes, once each:";
	once("create", [&] { run(commands::CreateEntity{"Made"}); });
	once("duplicate", [&] { run(commands::DuplicateEntity{pieces[5], ""}); });
	once("reparent", [&] { run(commands::SetParent{pieces[5], pieces[6]}); });
	once("delete", [&] { run(commands::DeleteEntity{pieces[7]}); });
	once("undo", [&] { ENGINE_REQUIRE(static_cast<bool>(bus.undo(context, bus.revision()))); });
	std::cout << '\n';
#ifdef NDEBUG // An unoptimized build is not what the times are for.
	ENGINE_CHECK(median(imported) < 1000);
	for (const auto& [what, times] : took)
		if (const double middle = median(times); middle >= 2) test::report_failure(__FILE__, __LINE__, what + " takes " + std::to_string(middle) + " ms");
#endif
}
// Milestone 12, criterion 10 at 20,000 entities on the reference PC (5800X): opening a scene file at or under 250 ms and
// saving it at or under 200 ms, as the editor does them, file and all. Two scenes: the audit's pieces, and the same turned
// and scaled, whose numbers nearly all take 17 digits. Medians of 9 in one round, asserted: a miss fails, whatever else the
// machine does. What the parts cost is printed; the scene's copy tells a slow machine (17 to 19 ms there) from a slow reader.
ENGINE_TEST(opening_and_saving_twenty_thousand_pieces_meets_its_times) {
	const auto folder = fresh_folder("open-save");
	for (const bool turned : {false, true}) {
		SceneSnapshot scene;
		scene.next_id = 20001;
		for (int i = 0; i < 20000; ++i) {
			EntityRecord e{EntityId(i + 1), "Piece_" + std::to_string(i), 0, {}, {}};
			e.transform.position = {double(i % 141) * 2.1, 0, double(i / 141) * 2.1};
			auto& parts = e.components;
			parts.mesh = MeshComponent{};
			parts.mesh->mesh_asset = AssetRef{0x1000 + std::uint64_t(i % 200), "Models/district/piece_" + std::to_string(i % 200) + ".glb"};
			parts.mesh->material = AssetRef{0x9000 + std::uint64_t(i % 20), "Materials/district_" + std::to_string(i % 20) + ".material"};
			parts.body = RigidBodyComponent{};
			parts.body->kind = BodyKind::Static;
			ColliderComponent box;
			box.half_extents = {double(2 + i % 7), double(3 + i % 11), double(2 + i % 5)};
			if (turned) {
				const double half = 0.1 + i * 0.00015;
				e.transform.position.y = std::sin(i * 0.7);
				e.transform.rotation = {0, std::sin(half), 0, std::cos(half)};
				e.transform.scale = {1 + i / 30001.0, 1 + i / 30011.0, 1 + i / 30013.0};
				parts.mesh->color = {i / 20011.0, i / 20021.0, i / 20023.0};
				box.center = {i / 7001.0, i / 7013.0, i / 7019.0};
				box.half_extents = {1 + i / 7027.0, 1 + i / 7039.0, 1 + i / 7043.0};
			}
			parts.colliders.push_back(std::move(box));
			scene.entities.push_back(std::move(e));
		}
		const auto file = folder / (turned ? "turned.scene" : "plain.scene");
		std::vector<double> opened, saved, read, replaced, copied, written;
		for (int i = 0; i < 9; ++i) {
			std::ostringstream out;
			written.push_back(ms([&] { ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene))); }));
			if (i == 0) std::ofstream(file, std::ios::binary) << out.view();
			std::istringstream in(out.str());
			std::optional<Result<SceneSnapshot>> back;
			read.push_back(ms([&] { back.emplace(read_scene(in)); }));
			ENGINE_REQUIRE(static_cast<bool>(*back));
			ENGINE_CHECK(back->value() == scene);
			Scene target;
			commands::CommandBus bus(target);
			replaced.push_back(ms([&] {
				ENGINE_REQUIRE(static_cast<bool>(bus.execute({"test", 3}, 0, commands::ReplaceScene{std::move(back->value())})));
			}));
			copied.push_back(ms([&] { ENGINE_CHECK_EQ(target.snapshot().entities.size(), std::size_t(20000)); }));

			EditorSession s;
			opened.push_back(ms([&] { ENGINE_REQUIRE(s.load(file)); }));
			ENGINE_CHECK_EQ(s.scene().size(), std::size_t(20000));
			const auto to = folder / "saved.scene";
			saved.push_back(ms([&] { ENGINE_REQUIRE(s.save(to)); }));
			std::ifstream stream(to, std::ios::binary);
			std::ostringstream bytes;
			bytes << stream.rdbuf();
			ENGINE_CHECK(bytes.view() == out.view());
		}
		std::cout << "20000 pieces" << (turned ? ", turned and scaled" : "") << " (" << std::filesystem::file_size(file) << " bytes), median (most): open "
				  << median(opened) << " (" << std::ranges::max(opened) << ") ms, save " << median(saved) << " (" << std::ranges::max(saved)
				  << ") ms; of these, medians: read " << median(read) << ", replace the scene " << median(replaced) << "; copy the scene " << median(copied)
				  << ", write " << median(written) << " ms\n";
#ifdef NDEBUG // An unoptimized build is not what the times are for.
		ENGINE_CHECK(median(opened) <= 250);
		ENGINE_CHECK(median(saved) <= 200);
#endif
	}
	std::error_code ignored;
	std::filesystem::remove_all(folder, ignored);
}
