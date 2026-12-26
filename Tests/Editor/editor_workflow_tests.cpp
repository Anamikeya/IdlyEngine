// Reaching things by typing, and running without leaving the editor: fuzzy matching, the console's variables and actions,
// its history, simulate and eject. Real Scene, CommandBus and EditorSession; no mocks.
#include "engine/test/test.h"

#include <engine/editor/ConsoleRegistry.hpp>
#include <engine/editor/EditorCommands.hpp>
#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/EditorSession.hpp>
#include <engine/editor/FuzzyMatch.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <process.h>
#include <string>
#include <tuple>
#include <vector>

using namespace engine;
using namespace engine::editor;

namespace {
EntityId make(EditorSession& s, const std::string& name, Components components = Components{MeshComponent{}, {}, {}}) {
	const auto created = s.execute(commands::CreateEntity{name, Transform{}, 0, 0, std::move(components)});
	ENGINE_REQUIRE(created);
	return created.value().created.front();
}
renderer::Frame frame_of(EditorSession& s) {
	const auto f = s.frame(1.5);
	ENGINE_REQUIRE(f);
	return f.value();
}
Components primary_camera() {
	Components c;
	c.camera = CameraComponent{};
	return c;
}
std::string first_of(std::string_view query, const std::vector<std::string>& texts) {
	const auto ranked = fuzzy_rank(query, texts);
	return ranked.empty() ? std::string{} : texts[ranked.front()];
}
} // namespace

// ---- Fuzzy matching ----
ENGINE_TEST(letters_must_appear_in_order) {
	ENGINE_CHECK(fuzzy_score("fcs", "Focus").has_value());
	ENGINE_CHECK(fuzzy_score("FOCUS", "focus selected").has_value()); // Case does not matter.
	ENGINE_CHECK(!fuzzy_score("sf", "focus").has_value());            // Wrong order.
	ENGINE_CHECK(!fuzzy_score("xyz", "focus").has_value());
	ENGINE_CHECK(!fuzzy_score("focused", "focus").has_value());       // Longer than the text.
	ENGINE_CHECK(!fuzzy_score("a", "").has_value());
	ENGINE_CHECK_EQ(fuzzy_score("", "anything").value_or(-1), 0);
	ENGINE_CHECK_EQ(fuzzy_score("", "").value_or(-1), 0);
}
ENGINE_TEST(a_run_of_letters_beats_scattered_ones) {
	ENGINE_CHECK(*fuzzy_score("cube", "Cube") > *fuzzy_score("cube", "Clear Up Behind Everything"));
	ENGINE_CHECK(*fuzzy_score("und", "Undo") > *fuzzy_score("und", "Unbound"));
}
ENGINE_TEST(the_start_of_a_word_counts_most) {
	ENGINE_CHECK(*fuzzy_score("fs", "Focus Selected") > *fuzzy_score("fs", "Offset"));
	ENGINE_CHECK(*fuzzy_score("t", "Top") > *fuzzy_score("t", "Cat"));
	ENGINE_CHECK(*fuzzy_score("sa", "SaveAll") > *fuzzy_score("sa", "Usage"));          // A capital starts a word.
	ENGINE_CHECK(*fuzzy_score("mod", "models/box.glb") > *fuzzy_score("mod", "a_mod"));
}
ENGINE_TEST(the_best_alignment_is_found_not_just_the_first) {
	// A greedy match would take the first f in both, and score them the same. The second f starts a word, with the o right after it.
	ENGINE_CHECK(*fuzzy_score("fo", "xf foo") > *fuzzy_score("fo", "xf xo"));
}
ENGINE_TEST(ranking_puts_the_best_first_and_drops_the_rest) {
	const std::vector<std::string> texts = {"Delete", "Duplicate", "Undo", "Redo", "Save All"};
	ENGINE_CHECK_EQ(first_of("dup", texts), std::string("Duplicate"));
	ENGINE_CHECK_EQ(first_of("sa", texts), std::string("Save All"));
	ENGINE_CHECK_EQ(fuzzy_rank("zzz", texts).size(), std::size_t{0});
	ENGINE_CHECK_EQ(fuzzy_rank("e", texts).size(), std::size_t{4}); // All but Undo.
}
namespace {
// fuzzy_score as it was before Milestone 12's slice 1a: every place of every letter tried.
std::optional<int> score_before(std::string_view query, std::string_view text) {
	const auto lower = [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); };
	const auto starts_word = [&](std::size_t at) {
		if (at == 0) return true;
		const auto before = static_cast<unsigned char>(text[at - 1]), here = static_cast<unsigned char>(text[at]);
		return !std::isalnum(before) || (std::islower(before) && std::isupper(here));
	};
	if (query.empty()) return 0;
	if (query.size() > text.size()) return std::nullopt;
	constexpr int none = -1000000;
	std::vector<int> ended(text.size(), none), next(text.size(), none);
	for (std::size_t i = 0; i < query.size(); ++i) {
		std::ranges::fill(next, none);
		int best_before = none;
		for (std::size_t j = i; j < text.size(); ++j) {
			if (j >= 2 && ended[j - 2] != none) best_before = std::max(best_before, ended[j - 2]);
			if (best_before != none) best_before -= 1;
			if (lower(query[i]) != lower(text[j])) continue;
			int score = 1 + (starts_word(j) ? 10 : 0);
			if (i == 0) score += j == 0 ? 6 : -int(std::min<std::size_t>(j, 3));
			else {
				const int previous = std::max(best_before, j >= 1 && ended[j - 1] != none ? ended[j - 1] + 8 : none);
				if (previous == none) continue;
				score += previous;
			}
			next[j] = score;
		}
		ended.swap(next);
	}
	const int best = *std::ranges::max_element(ended);
	return best == none ? std::nullopt : std::optional(best);
}
} // namespace
ENGINE_TEST(scores_are_what_trying_every_place_gives) {
	std::uint32_t seed = 99;
	const auto roll = [&](std::uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 16) % n; };
	const std::string letters = "aabbcABC_ 1/\xe9"; // Few, so that they repeat; one is outside ASCII.
	const auto word = [&](std::uint32_t longest) {
		std::string text(roll(longest + 1), ' ');
		for (auto& c : text) c = letters[roll(std::uint32_t(letters.size()))];
		return text;
	};
	int matched = 0;
	for (int i = 0; i < 200000; ++i) {
		const auto query = word(6), text = word(i % 50 ? 24 : 150); // Some longer than a name is.
		const auto now = fuzzy_score(query, text), before = score_before(query, text);
		if (now != before) test::report_failure(__FILE__, __LINE__, "\"" + query + "\" in \"" + text + "\" scores differently");
		matched += now.has_value();
	}
	ENGINE_CHECK(matched > 10000);
	ENGINE_CHECK(matched < 190000);
}
ENGINE_TEST(a_kept_list_ranks_as_a_fresh_one_while_typing) {
	std::vector<std::string> texts;
	for (int i = 0; i < 3000; ++i) texts.push_back("building_" + std::to_string(i % 97) + (i % 3 ? "_wall" : "_Window") + std::to_string(i));
	FuzzyList list;
	list.assign(texts);
	// Typed, taken back, typed over, and typed past the last match and back.
	for (const auto* typed : {"", "b", "bw", "bw1", "bw12", "bw1", "bw13", "wall7", "", "WIN", "win", "zzz", "zz", "", "building_96_window2999"}) {
		ENGINE_CHECK((list.rank(typed) == fuzzy_rank(typed, texts)));
		ENGINE_CHECK((list.rank(typed) == fuzzy_rank(typed, texts))); // The kept answer.
	}
	texts = {"Wall", "Other", "Small wall"};
	(void)list.rank("wall");
	list.assign(texts); // New texts under the same query.
	ENGINE_CHECK((list.rank("wall") == fuzzy_rank("wall", texts)));
}
ENGINE_TEST(with_nothing_typed_the_given_order_stays) {
	const std::vector<std::string> texts = {"Zebra", "Apple", "Mango"};
	const auto ranked = fuzzy_rank("", texts);
	ENGINE_REQUIRE(ranked.size() == 3);
	ENGINE_CHECK_EQ(ranked[0], std::size_t{0});
	ENGINE_CHECK_EQ(ranked[1], std::size_t{1});
	ENGINE_CHECK_EQ(ranked[2], std::size_t{2});
}
ENGINE_TEST(ties_go_to_the_shorter_text) {
	const std::vector<std::string> texts = {"Cube Long Name", "Cube"};
	ENGINE_CHECK_EQ(first_of("cube", texts), std::string("Cube"));
}
ENGINE_TEST(a_bonus_lifts_recent_things_between_equal_matches) {
	const std::vector<std::string> texts = {"Cube One", "Cube Two"};
	const std::vector<int> bonus = {0, 5};
	const auto ranked = fuzzy_rank("cube", texts, bonus);
	ENGINE_REQUIRE(!ranked.empty());
	ENGINE_CHECK_EQ(ranked.front(), std::size_t{1});
	// But not over a far better match.
	const std::vector<std::string> other = {"Cube", "Clear Up Behind Everything"};
	const std::vector<int> small = {0, 3};
	ENGINE_CHECK_EQ(std::size_t(fuzzy_rank("cube", other, small).front()), std::size_t{0});
}
ENGINE_TEST(the_real_commands_can_be_found_by_typing) {
	std::vector<std::string> labels;
	for (const auto& info : default_command_table()) labels.push_back(info.category + " " + info.label);
	const auto finds = [&](std::string_view query, std::string_view wanted) {
		const auto ranked = fuzzy_rank(query, labels);
		ENGINE_REQUIRE(!ranked.empty());
		ENGINE_CHECK_EQ(labels[ranked.front()], std::string(wanted));
	};
	finds("focus", "Viewport Focus Selected");
	finds("undo hist", "Window Undo History");
	finds("save as", "File Save As...");
	finds("palette", "Find Command Palette");
}

// ---- Console ----
ENGINE_TEST(a_variable_shows_and_sets_its_real_value) {
	ConsoleRegistry console;
	bool value = false;
	console.add_bool("r.bloom", "Glow.", [&] { return value; }, [&](bool v) { value = v; });
	const auto shown = console.execute("r.bloom");
	ENGINE_REQUIRE(shown);
	ENGINE_CHECK(shown.value().find("r.bloom = 0") != std::string::npos);
	ENGINE_CHECK(shown.value().find("Glow.") != std::string::npos);
	ENGINE_REQUIRE(console.execute("r.bloom 1"));
	ENGINE_CHECK(value);
	value = false; // Changed from elsewhere: the console sees it.
	ENGINE_CHECK(console.execute("r.bloom").value().find("= 0") != std::string::npos);
	for (const auto* on : {"on", "ON", "true", "1"}) { value = false; ENGINE_REQUIRE(console.execute(std::string("r.bloom ") + on)); ENGINE_CHECK(value); }
	for (const auto* off : {"off", "false", "0"}) { value = true; ENGINE_REQUIRE(console.execute(std::string("r.bloom ") + off)); ENGINE_CHECK(!value); }
	value = true;
	ENGINE_CHECK(!console.execute("r.bloom maybe"));
	ENGINE_CHECK(value); // Unchanged.
}
ENGINE_TEST(a_number_is_checked_before_it_is_set) {
	ConsoleRegistry console;
	double value = 4;
	console.add_number("camera.speed", "Speed.", [&] { return value; }, [&](double v) { value = v; }, 1, 10);
	ENGINE_REQUIRE(console.execute("camera.speed 7.5"));
	ENGINE_CHECK_EQ(value, 7.5);
	for (const auto* bad : {"camera.speed fast", "camera.speed 100", "camera.speed 0", "camera.speed 5x", "camera.speed nan", "camera.speed inf"}) {
		ENGINE_CHECK(!console.execute(bad));
		ENGINE_CHECK_EQ(value, 7.5);
	}
	ENGINE_CHECK(console.execute("camera.speed").value().find("default 4") != std::string::npos);
	double open = 0;
	console.add_number("any", "Any.", [&] { return open; }, [&](double v) { open = v; });
	ENGINE_REQUIRE(console.execute("any -1000"));
	ENGINE_CHECK_EQ(open, -1000.0);
}
ENGINE_TEST(an_action_gets_the_rest_of_the_line) {
	ConsoleRegistry console;
	std::string got;
	console.add_action("say", "Says.", [&](std::string_view rest) { got = std::string(rest); return std::string("said"); });
	const auto done = console.execute("  say   hello there  ");
	ENGINE_REQUIRE(done);
	ENGINE_CHECK_EQ(std::string(done.value()), std::string("said"));
	ENGINE_CHECK_EQ(got, std::string("hello there"));
	ENGINE_CHECK(console.execute("SAY again")); // Case does not matter.
}
ENGINE_TEST(the_longest_name_wins_and_a_name_must_end_at_a_space) {
	ConsoleRegistry console;
	std::string ran;
	console.add_action("stat", "All.", [&](std::string_view) { ran = "stat"; return std::string{}; });
	console.add_action("stat fps", "Frames.", [&](std::string_view) { ran = "stat fps"; return std::string{}; });
	ENGINE_REQUIRE(console.execute("stat fps"));
	ENGINE_CHECK_EQ(ran, std::string("stat fps"));
	ENGINE_REQUIRE(console.execute("stat timings"));
	ENGINE_CHECK_EQ(ran, std::string("stat"));
	ENGINE_CHECK(!console.execute("statistics"));
	ENGINE_CHECK(!console.execute("nope"));
	ENGINE_CHECK(console.execute("   ")); // Nothing to do is not an error.
}
ENGINE_TEST(registering_a_name_again_replaces_it) {
	ConsoleRegistry console;
	console.add_action("x", "First.", [](std::string_view) { return std::string("first"); });
	console.add_action("x", "Second.", [](std::string_view) { return std::string("second"); });
	ENGINE_CHECK_EQ(std::string(console.execute("x").value()), std::string("second"));
	ENGINE_CHECK_EQ(console.all().size(), std::size_t{1});
}
ENGINE_TEST(suggestions_match_what_is_typed_with_descriptions_and_values) {
	ConsoleRegistry console;
	double speed = 4;
	console.add_number("camera.speed", "How fast.", [&] { return speed; }, [&](double v) { speed = v; });
	console.add_action("clear", "Empty it.", [](std::string_view) { return std::string{}; });
	console.add_action("help", "List.", [](std::string_view) { return std::string{}; });
	const auto found = console.suggest("cam");
	ENGINE_REQUIRE(found.size() == 1);
	ENGINE_CHECK_EQ(found[0].name, std::string("camera.speed"));
	ENGINE_CHECK_EQ(found[0].description, std::string("How fast."));
	ENGINE_CHECK_EQ(found[0].value, std::string("4"));
	ENGINE_CHECK(console.suggest("cl").front().value.empty()); // An action has no value.
	ENGINE_CHECK_EQ(console.suggest("").size(), std::size_t{3});
	ENGINE_CHECK_EQ(console.suggest("", 2).size(), std::size_t{2});
	ENGINE_CHECK(console.suggest("zzz").empty());
	// While typing a value, the variable stays in view.
	const auto typing_value = console.suggest("camera.speed 12");
	ENGINE_REQUIRE(typing_value.size() == 1);
	ENGINE_CHECK_EQ(typing_value[0].name, std::string("camera.speed"));
}
ENGINE_TEST(everything_is_listed_by_name) {
	ConsoleRegistry console;
	console.add_action("b", "", [](std::string_view) { return std::string{}; });
	console.add_action("a", "", [](std::string_view) { return std::string{}; });
	const auto all = console.all();
	ENGINE_REQUIRE(all.size() == 2);
	ENGINE_CHECK_EQ(all[0].name, std::string("a"));
}
ENGINE_TEST(history_goes_back_and_comes_forward) {
	ConsoleHistory history;
	ENGINE_CHECK(history.previous().empty());
	ENGINE_CHECK(history.next().empty());
	history.add("one");
	history.add("two");
	history.add("three");
	ENGINE_CHECK_EQ(history.previous(), std::string("three"));
	ENGINE_CHECK_EQ(history.previous(), std::string("two"));
	ENGINE_CHECK_EQ(history.previous(), std::string("one"));
	ENGINE_CHECK_EQ(history.previous(), std::string("one")); // Stops at the oldest.
	ENGINE_CHECK_EQ(history.next(), std::string("two"));
	ENGINE_CHECK_EQ(history.next(), std::string("three"));
	ENGINE_CHECK(history.next().empty()); // Back at the empty line.
	ENGINE_CHECK(history.next().empty());
	ENGINE_CHECK_EQ(history.previous(), std::string("three"));
}
ENGINE_TEST(history_keeps_repeats_once_and_has_a_limit) {
	ConsoleHistory history;
	history.add("same");
	history.add("same");
	history.add("");
	ENGINE_CHECK_EQ(history.size(), std::size_t{1});
	(void)history.previous();
	history.add("new"); // A new line goes back to the end.
	ENGINE_CHECK_EQ(history.previous(), std::string("new"));
	for (int i = 0; i < 500; ++i) history.add(std::to_string(i));
	ENGINE_CHECK_EQ(history.size(), ConsoleHistory::limit);
	history.reset_cursor();
	ENGINE_CHECK_EQ(history.previous(), std::string("499"));
}

// ---- Asset types ----
ENGINE_TEST(every_asset_type_has_a_name) {
	ENGINE_CHECK_EQ(std::string(assets::to_string(assets::AssetType::Mesh)), std::string("mesh"));
	ENGINE_CHECK_EQ(std::string(assets::to_string(assets::AssetType::Texture)), std::string("texture"));
	ENGINE_CHECK_EQ(std::string(assets::to_string(assets::AssetType::Material)), std::string("material"));
	ENGINE_CHECK_EQ(std::string(assets::to_string(assets::AssetType::Environment)), std::string("environment"));
}

// ---- Settings text ----
ENGINE_TEST(settings_keep_text_as_written) {
	EditorSettings a;
	a.set_text("palette.recent", "Edit.Undo,File.Save");
	EditorSettings b;
	b.parse(a.text());
	ENGINE_CHECK_EQ(b.text_of("palette.recent"), std::string("Edit.Undo,File.Save"));
	ENGINE_CHECK(b.text_of("missing").empty());
}

// ---- Simulate and eject ----
ENGINE_TEST(simulating_runs_the_scene_with_the_editors_view) {
	EditorSession s;
	make(s, "Eye", primary_camera());
	Components falling{MeshComponent{}, {}, {}};
	falling.body = RigidBodyComponent{};
	falling.colliders.push_back(ColliderComponent{});
	const auto crate = make(s, "Crate", falling);
	s.mark_clean();
	ENGINE_REQUIRE(s.simulate());
	ENGINE_CHECK(s.simulating());
	ENGINE_CHECK(s.ejected());
	ENGINE_CHECK(s.play_state() == PlayState::Playing);
	(void)frame_of(s);
	ENGINE_CHECK_EQ(s.view_camera(), EntityId{0}); // Not through the primary camera.
	ENGINE_CHECK(frame_of(s)->show_grid);
	const auto start = s.scene().inspect(crate)->transform.position.y;
	for (int i = 0; i < 30; ++i) s.update(EditorSession::fixed_step);
	ENGINE_CHECK(s.scene().inspect(crate)->transform.position.y < start); // The world runs.
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(!s.simulating());
	ENGINE_CHECK(!s.ejected());
	ENGINE_CHECK_EQ(s.scene().inspect(crate)->transform.position.y, start); // Restored exactly.
	ENGINE_CHECK(!s.dirty());
}
ENGINE_TEST(a_second_simulate_is_refused_until_stopped) {
	EditorSession s;
	make(s, "A");
	ENGINE_REQUIRE(s.simulate());
	ENGINE_CHECK(!s.simulate());
	ENGINE_REQUIRE(s.stop());
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK(!s.simulate());
}
ENGINE_TEST(ejecting_switches_the_view_and_possessing_switches_it_back) {
	EditorSession s;
	const auto eye = make(s, "Eye", primary_camera());
	ENGINE_CHECK(!s.set_ejected(true)); // Nothing is running.
	ENGINE_REQUIRE(s.play());
	(void)frame_of(s);
	ENGINE_CHECK_EQ(s.view_camera(), eye);
	ENGINE_CHECK(!frame_of(s)->show_grid);
	ENGINE_REQUIRE(s.set_ejected(true));
	ENGINE_CHECK(s.ejected());
	ENGINE_CHECK(!s.simulating());
	(void)frame_of(s);
	ENGINE_CHECK_EQ(s.view_camera(), EntityId{0});
	ENGINE_CHECK(frame_of(s)->show_grid);
	ENGINE_REQUIRE(s.set_ejected(false));
	(void)frame_of(s);
	ENGINE_CHECK_EQ(s.view_camera(), eye);
}
ENGINE_TEST(possessing_a_simulation_makes_it_a_run) {
	EditorSession s;
	make(s, "Eye", primary_camera());
	ENGINE_REQUIRE(s.simulate());
	ENGINE_REQUIRE(s.set_ejected(false));
	ENGINE_CHECK(!s.simulating());
	ENGINE_CHECK(!s.ejected());
}
ENGINE_TEST(the_runtime_scene_can_be_edited_while_ejected_and_stop_discards_it) {
	EditorSession s;
	const auto a = make(s, "A");
	const auto before = s.editor_scene().snapshot();
	const auto steps = s.history_position();
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.set_ejected(true));
	s.select(a);
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{a, "Live"}));
	ENGINE_CHECK_EQ(std::string(s.scene().inspect(a)->name), std::string("Live"));
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.editor_scene().snapshot() == before);
	ENGINE_CHECK_EQ(s.history_position(), steps);
}
ENGINE_TEST(restart_goes_back_to_the_players_view) {
	EditorSession s;
	make(s, "A");
	ENGINE_REQUIRE(s.simulate());
	ENGINE_REQUIRE(s.restart());
	ENGINE_CHECK(!s.ejected());
	ENGINE_CHECK(!s.simulating());
}

// ---- The keys that work while the game holds the keyboard ----
ENGINE_TEST(only_the_way_out_works_while_the_game_holds_the_keyboard) {
	CommandRegistry r;
	for (auto command : default_command_table()) ENGINE_REQUIRE(r.add(std::move(command)));
	std::vector<std::string> ran;
	for (const auto& command : r.commands()) ENGINE_REQUIRE(r.bind(command.info.id, [&ran, id = command.info.id] { ran.push_back(id); }));
	const std::string_view contexts[] = {context::playing};
	InputBlock block;
	block.captured = true;
	const auto press = [&](const char* keys) { ran.clear(); r.dispatch(*parse_chord(keys), contexts, block); return ran.empty() ? std::string{} : ran.front(); };
	ENGINE_CHECK_EQ(press("Esc"), std::string("Play.Escape"));
	ENGINE_CHECK_EQ(press("F8"), std::string("Play.Eject"));
	ENGINE_CHECK_EQ(press("Shift+F1"), std::string("Play.FreeMouse"));
	ENGINE_CHECK(press("Ctrl+Z").empty());
	ENGINE_CHECK(press("Delete").empty());
	ENGINE_CHECK(press("Alt+P").empty());
	ENGINE_CHECK(press("Space").empty());
	// A text field still stops even these.
	block.text_input = true;
	ENGINE_CHECK(press("Esc").empty());
}
ENGINE_TEST(only_the_palette_keys_work_from_a_text_field) {
	CommandRegistry r;
	for (auto command : default_command_table()) ENGINE_REQUIRE(r.add(std::move(command)));
	std::vector<std::string> ran;
	for (const auto& command : r.commands()) ENGINE_REQUIRE(r.bind(command.info.id, [&ran, id = command.info.id] { ran.push_back(id); }));
	InputBlock block;
	block.text_input = true;
	const auto press = [&](const char* keys) { ran.clear(); r.dispatch(*parse_chord(keys), {}, block); return ran.empty() ? std::string{} : ran.front(); };
	ENGINE_CHECK_EQ(press("Ctrl+Shift+P"), std::string("Palette.Commands"));
	ENGINE_CHECK_EQ(press("Ctrl+P"), std::string("Palette.QuickOpen"));
	ENGINE_CHECK(press("Ctrl+Z").empty()); // The field's own undo.
	ENGINE_CHECK(press("Ctrl+D").empty());
	ENGINE_CHECK(press("Delete").empty());
	ENGINE_CHECK(press("`").empty()); // The console takes its own key from the characters.
	// A dialog still stops them.
	block.modal = true;
	ENGINE_CHECK(press("Ctrl+P").empty());
	block = {};
	block.interacting = true;
	ENGINE_CHECK(press("Ctrl+P").empty());
}
ENGINE_TEST(esc_means_stop_while_running_and_deselect_otherwise) {
	CommandRegistry r;
	for (auto command : default_command_table()) ENGINE_REQUIRE(r.add(std::move(command)));
	for (const auto* id : {"Play.Escape", "Edit.Deselect"}) ENGINE_REQUIRE(r.bind(id, [] {}));
	const std::string_view running[] = {context::playing};
	ENGINE_CHECK_EQ(std::string(r.resolve(*parse_chord("Esc"), running)->info.id), std::string("Play.Escape"));
	ENGINE_CHECK_EQ(std::string(r.resolve(*parse_chord("Esc"), {})->info.id), std::string("Edit.Deselect"));
}
ENGINE_TEST(the_requested_workflow_keys_are_registered) {
	CommandRegistry r;
	for (auto command : default_command_table()) ENGINE_REQUIRE(r.add(std::move(command)));
	const std::pair<const char*, const char*> expected[] = {
		{"Play.Play", "Alt+P"}, {"Play.Simulate", "Alt+S"}, {"Play.Eject", "F8"}, {"Play.FreeMouse", "Shift+F1"}, {"Play.Escape", "Esc"},
		{"Palette.Commands", "Ctrl+Shift+P"}, {"Palette.QuickOpen", "Ctrl+P"}, {"Console.Toggle", "`"},
	};
	for (const auto& [id, keys] : expected) ENGINE_CHECK_EQ(r.shortcut(id), std::string(keys));
}

// ---- The scene the editor starts with, and its Undo History (Milestone 11, slice 9) ----
namespace {
// A project folder of this test's own: CTest runs cases as parallel processes.
std::filesystem::path startup_project(const std::string& name) {
	const auto folder = std::filesystem::temp_directory_path() / ("editor_workflow_tests_" + name + "_" + std::to_string(_getpid()));
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder / "Assets");
	std::filesystem::create_directories(folder / "Scenes");
	return folder;
}
void write_text(const std::filesystem::path& file, const std::string& text) {
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out << text;
	ENGINE_REQUIRE(static_cast<bool>(out));
}
// A scene file of `count` cubes named "<name> 1".. in the project, written by another session.
void write_scene(const std::filesystem::path& file, const std::string& name, int count) {
	EditorSession writer;
	for (int i = 1; i <= count; ++i) make(writer, name + " " + std::to_string(i));
	ENGINE_REQUIRE(writer.save(file));
}
std::vector<std::string> names_in(const EditorSession& s) {
	std::vector<std::string> names;
	for (const auto& e : s.scene().snapshot().entities) names.push_back(e.name);
	return names;
}
} // namespace
ENGINE_TEST(the_start_scene_of_game_project_opens_with_an_empty_history) {
	const auto project = startup_project("start_scene");
	write_scene(project / "Scenes" / "level.scene", "Level", 2);
	write_text(project / "Game.project", "ENGINE_PROJECT 1\nname \"Start\"\nstart_scene \"Scenes/level.scene\"\n");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	ENGINE_CHECK_EQ(s.startup_scene_file({}, true), project / "Scenes" / "level.scene");
	const auto opened = s.open_startup_scene({}, true);
	ENGINE_CHECK(!opened.problem);
	ENGINE_CHECK_EQ(opened.scene, project / "Scenes" / "level.scene");
	ENGINE_CHECK_EQ(opened.cube, EntityId(0));
	ENGINE_CHECK((names_in(s) == std::vector<std::string>{"Level 1", "Level 2"}));
	// Nothing to undo or redo: not even the load. The document is the scene, saved as it is.
	ENGINE_CHECK(s.history_names().empty());
	ENGINE_CHECK_EQ(s.history_position(), std::size_t(0));
	ENGINE_CHECK(!s.can_undo());
	ENGINE_CHECK(!s.can_redo());
	ENGINE_CHECK(!s.undo());
	ENGINE_CHECK(!s.dirty());
	ENGINE_CHECK_EQ(s.document(), project / "Scenes" / "level.scene");
	// An edit afterwards is the first step, and undoing it goes back to the scene as opened.
	const auto revision = s.commands().revision();
	make(s, "Added");
	ENGINE_CHECK(s.dirty());
	ENGINE_CHECK_EQ(s.history_names().size(), std::size_t(1));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((names_in(s) == std::vector<std::string>{"Level 1", "Level 2"}));
	ENGINE_CHECK(!s.dirty());
	ENGINE_CHECK(s.commands().revision() > revision);
	ENGINE_CHECK(!s.undo());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK_EQ(names_in(s).size(), std::size_t(3));
	std::filesystem::remove_all(project);
}
ENGINE_TEST(a_scene_named_on_the_command_line_wins_over_the_start_scene) {
	const auto project = startup_project("scene_wins");
	write_scene(project / "Scenes" / "level.scene", "Level", 1);
	write_scene(project / "Scenes" / "other.scene", "Other", 3);
	write_text(project / "Game.project", "ENGINE_PROJECT 1\nname \"Start\"\nstart_scene \"Scenes/level.scene\"\n");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	const auto other = project / "Scenes" / "other.scene";
	for (const bool use_project_start : {true, false}) ENGINE_CHECK_EQ(s.startup_scene_file(other, use_project_start), other);
	const auto opened = s.open_startup_scene(other, true);
	ENGINE_CHECK(!opened.problem);
	ENGINE_CHECK_EQ(opened.scene, other);
	ENGINE_CHECK_EQ(opened.cube, EntityId(0));
	ENGINE_CHECK_EQ(names_in(s).size(), std::size_t(3));
	ENGINE_CHECK(s.history_names().empty());
	ENGINE_CHECK(!s.dirty());
	// Without --project (use_project_start false), --scene still opens, with the history emptied the same way.
	EditorSession t;
	ENGINE_REQUIRE(t.open_project(project));
	const auto alone = t.open_startup_scene(other, false);
	ENGINE_CHECK_EQ(alone.scene, other);
	ENGINE_CHECK(t.history_names().empty());
	std::filesystem::remove_all(project);
}
ENGINE_TEST(a_scene_alone_opens_its_own_project_and_not_under_one_that_refuses) {
	// --scene without --project: the scene's own project is opened first, as before. One saved by a newer engine refuses
	// to open; the scene is then not loaded under the project that is open (its refs would resolve there and a save could
	// lose data): the cube instead, and why.
	const auto here = startup_project("own_here");
	const auto other = startup_project("own_other");
	write_scene(other / "Scenes" / "a.scene", "Other", 2);
	write_text(other / "Game.project", "ENGINE_PROJECT 1\nname \"Other\"\nstart_scene \"Scenes/a.scene\"\n");
	const auto newer = startup_project("own_newer");
	write_scene(newer / "Scenes" / "a.scene", "Newer", 2);
	write_text(newer / "Game.project", "ENGINE_PROJECT 1\nname \"Newer\"\nstart_scene \"Scenes/a.scene\"\nengine 99999\n");
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(here));
		const auto opened = s.open_startup_scene(other / "Scenes" / "a.scene", false);
		ENGINE_CHECK(!opened.problem);
		ENGINE_CHECK_EQ(opened.project, other);
		ENGINE_CHECK_EQ(s.project(), other);
		ENGINE_CHECK_EQ(opened.scene, other / "Scenes" / "a.scene");
		ENGINE_CHECK_EQ(names_in(s).size(), std::size_t(2));
		ENGINE_CHECK(s.history_names().empty());
	}
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(here));
		const auto opened = s.open_startup_scene(newer / "Scenes" / "a.scene", false);
		ENGINE_REQUIRE(opened.problem.has_value());
		const std::string message = opened.problem->message;
		ENGINE_CHECK(message.find("newer engine") != std::string::npos);
		ENGINE_CHECK(opened.scene.empty());
		ENGINE_CHECK(opened.project.empty());
		ENGINE_CHECK_EQ(s.project(), here);
		ENGINE_CHECK(s.document().empty());
		ENGINE_CHECK(opened.cube != EntityId(0));
		ENGINE_CHECK((names_in(s) == std::vector<std::string>{"Cube"}));
		ENGINE_CHECK((s.history_names() == std::vector<std::string>{"Create Cube"}));
	}
	// With --project (use_project_start), the project named stays, whatever project the scene was saved in.
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(here));
		const auto opened = s.open_startup_scene(other / "Scenes" / "a.scene", true);
		ENGINE_CHECK(!opened.problem);
		ENGINE_CHECK(opened.project.empty());
		ENGINE_CHECK_EQ(s.project(), here);
		ENGINE_CHECK_EQ(opened.scene, other / "Scenes" / "a.scene");
	}
	for (const auto& folder : {here, other, newer}) std::filesystem::remove_all(folder);
}
ENGINE_TEST(without_a_start_scene_the_starter_cube_is_made_and_its_step_kept) {
	// What Tests/RealInput/editor_ux_phase1.ps1 starts with: --project on a folder with no Game.project. The cube is made,
	// selected, its "Create Cube" step kept (the script clicks History.0 and counts it) and the scene clean.
	const auto bare = startup_project("no_game_project");
	write_scene(bare / "Scenes" / "level.scene", "Level", 2); // A scene, but no Game.project naming it.
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(bare));
	ENGINE_CHECK(s.startup_scene_file({}, true).empty());
	const auto opened = s.open_startup_scene({}, true);
	ENGINE_CHECK(!opened.problem);
	ENGINE_CHECK(opened.scene.empty());
	ENGINE_REQUIRE(opened.cube != EntityId(0));
	ENGINE_CHECK_EQ(s.selection(), opened.cube);
	ENGINE_CHECK((names_in(s) == std::vector<std::string>{"Cube"}));
	ENGINE_CHECK((s.history_names() == std::vector<std::string>{"Create Cube"}));
	ENGINE_CHECK_EQ(s.history_position(), std::size_t(1));
	ENGINE_CHECK(!s.dirty());
	ENGINE_CHECK(s.document().empty());
	// The id is the cube's: --smoke moves it, undoes and redoes it.
	Transform moved;
	moved.position = {1.5, 0.75, 0};
	ENGINE_REQUIRE(s.execute(commands::SetTransform{opened.cube, moved}));
	ENGINE_REQUIRE(s.undo());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK_NEAR(s.scene().inspect(opened.cube)->transform.position.x, 1.5, 1e-9);

	// The cube too: a Game.project whose start scene is not there, one that cannot be read, a run without --project, and
	// no project at all.
	const auto missing = startup_project("missing_start");
	write_text(missing / "Game.project", "ENGINE_PROJECT 1\nname \"Start\"\nstart_scene \"Scenes/gone.scene\"\n");
	const auto broken = startup_project("broken_project");
	write_scene(broken / "Scenes" / "level.scene", "Level", 1);
	write_text(broken / "Game.project", "ENGINE_PROJECT 1\nname \"Start\"\nstart_scene \"Scenes/level.scene\"\nno_such_key 1\n");
	const auto named = startup_project("not_given");
	write_scene(named / "Scenes" / "level.scene", "Level", 1);
	write_text(named / "Game.project", "ENGINE_PROJECT 1\nname \"Start\"\nstart_scene \"Scenes/level.scene\"\n");
	// The first two say why the start scene was not opened; a run without --project (and --smoke) or with no project has
	// nothing to say.
	for (const auto& [folder, use_project_start, why] : {std::tuple{missing, true, std::string("Scenes/gone.scene")}, std::tuple{broken, true, std::string("cannot be read")},
			 std::tuple{named, false, std::string()}, std::tuple{std::filesystem::path{}, true, std::string()}}) {
		EditorSession u;
		if (!folder.empty()) ENGINE_REQUIRE(u.open_project(folder));
		std::optional<Error> why_not;
		ENGINE_CHECK(u.startup_scene_file({}, use_project_start, &why_not).empty());
		ENGINE_CHECK_EQ(why_not.has_value(), !why.empty());
		const auto fallback = u.open_startup_scene({}, use_project_start);
		ENGINE_CHECK_EQ(fallback.problem.has_value(), !why.empty());
		if (fallback.problem) {
			const std::string message = fallback.problem->message;
			ENGINE_CHECK(message.find(why) != std::string::npos);
		}
		ENGINE_CHECK(fallback.scene.empty());
		ENGINE_CHECK(fallback.cube != EntityId(0));
		ENGINE_CHECK((u.history_names() == std::vector<std::string>{"Create Cube"}));
		ENGINE_CHECK(!u.dirty());
	}
	for (const auto& folder : {bare, missing, broken, named}) std::filesystem::remove_all(folder);
}
ENGINE_TEST(a_scene_that_cannot_be_read_falls_back_to_the_cube_and_says_why) {
	const auto project = startup_project("unreadable");
	write_text(project / "Scenes" / "bad.scene", "ENGINE_SCENE 8 2 1\nnot a scene\n");
	for (const auto& file : {project / "Scenes" / "bad.scene", project / "Scenes" / "absent.scene"}) {
		EditorSession t;
		ENGINE_REQUIRE(t.open_project(project));
		const auto opened = t.open_startup_scene(file, true);
		ENGINE_CHECK(opened.problem.has_value());
		ENGINE_CHECK(opened.scene.empty());
		ENGINE_CHECK(opened.cube != EntityId(0));
		ENGINE_CHECK((t.history_names() == std::vector<std::string>{"Create Cube"}));
		ENGINE_CHECK(t.document().empty());
	}
	std::filesystem::remove_all(project);
}
ENGINE_TEST(no_cube_is_made_over_a_scene_already_open_or_when_none_is_wanted) {
	const auto project = startup_project("already_open");
	write_scene(project / "Scenes" / "level.scene", "Level", 2);
	// --sample loads its scene first: the start-up then adds nothing and leaves that history alone.
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	ENGINE_REQUIRE(s.load(project / "Scenes" / "level.scene"));
	const auto before = s.history_names();
	const auto opened = s.open_startup_scene({}, false);
	ENGINE_CHECK(!opened.problem);
	ENGINE_CHECK(opened.scene.empty());
	ENGINE_CHECK_EQ(opened.cube, EntityId(0));
	ENGINE_CHECK_EQ(names_in(s).size(), std::size_t(2));
	ENGINE_CHECK(s.history_names() == before);
	// The Project Browser asks for no cube: a project with no start scene gets nothing here (it starts an empty scene).
	EditorSession t;
	ENGINE_REQUIRE(t.open_project(project));
	const auto none = t.open_startup_scene({}, true, false);
	ENGINE_CHECK(!none.problem);
	ENGINE_CHECK(none.scene.empty());
	ENGINE_CHECK_EQ(none.cube, EntityId(0));
	ENGINE_CHECK(names_in(t).empty());
	ENGINE_CHECK(t.history_names().empty());
	std::filesystem::remove_all(project);
}
ENGINE_TEST(reset_history_keeps_the_scene_the_document_and_the_clean_mark) {
	const auto project = startup_project("reset");
	write_scene(project / "Scenes" / "level.scene", "Level", 1);
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	make(s, "Before");
	ENGINE_REQUIRE(s.load(project / "Scenes" / "level.scene"));
	make(s, "Edited");
	ENGINE_REQUIRE(s.undo()); // Something to redo as well.
	ENGINE_CHECK(s.can_undo());
	ENGINE_CHECK(s.can_redo());
	const auto revision = s.commands().revision();
	const auto names = names_in(s);
	ENGINE_REQUIRE(s.reset_history());
	ENGINE_CHECK(s.history_names().empty());
	ENGINE_CHECK(!s.can_undo());
	ENGINE_CHECK(!s.can_redo());
	ENGINE_CHECK_EQ(s.commands().revision(), revision);
	ENGINE_CHECK(names_in(s) == names);
	ENGINE_CHECK(!s.dirty());
	ENGINE_CHECK_EQ(s.document(), project / "Scenes" / "level.scene");
	// Reset while dirty: still dirty afterwards, so the clean mark was neither moved to now nor dropped; deleting the
	// unsaved entity (a new step) brings the scene back to the mark, and it is clean again.
	const auto unsaved = make(s, "Unsaved");
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.reset_history());
	ENGINE_CHECK(s.history_names().empty());
	ENGINE_CHECK(s.dirty());
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{unsaved}));
	ENGINE_CHECK(names_in(s) == names);
	ENGINE_CHECK(!s.dirty());
	ENGINE_REQUIRE(s.reset_history());
	// Refused while a drag is open; the drag then ends as one step.
	ENGINE_REQUIRE(s.begin_transaction("Drag"));
	make(s, "Dragged");
	ENGINE_CHECK(!s.reset_history());
	ENGINE_REQUIRE(s.end_transaction());
	ENGINE_CHECK((s.history_names() == std::vector<std::string>{"Drag"}));
	// Refused in Play, where the editor scene's history is not in use.
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK(!s.reset_history());
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK((s.history_names() == std::vector<std::string>{"Drag"}));
	std::filesystem::remove_all(project);
}
