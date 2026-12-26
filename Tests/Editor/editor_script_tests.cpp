// Scripts in the editor, without a window (Milestone 6, slice 2): New Script, reading what a script declares, the
// Script component and its values with undo, values a script no longer declares, errors, saving, copy and paste,
// duplication and renames. Real Scene, CommandBus, AssetDatabase, script runtime and EditorSession.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/ScriptProfileView.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::editor;
namespace fs = std::filesystem;

namespace {

fs::path fresh_project(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-scripts-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}

const char* gate_text = R"lua(local Gate = {
	properties = {
		speed = 1.5,
		locked = false,
		message = "The gate opens",
		offset = Vec3(0, 3, 0),
		tint = Color(1, 0.5, 0),
		trigger = Entity(),
		sound = Asset(),
	},
}
function Gate:tick(dt) end
return Gate
)lua";

// Writes a script's text in place, as an editor outside the engine would, and makes sure its time moves on.
void write_script(const EditorSession& s, assets::AssetId id, const std::string& text)
{
	const auto catalogue = s.assets();
	const auto meta = std::ranges::find_if(catalogue, [&](const assets::AssetMetadata& m) { return m.id == id; });
	ENGINE_REQUIRE(meta != catalogue.end());
	const fs::path file = s.asset_folder() / meta->path;
	const auto before = fs::last_write_time(file);
	{
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << text;
	}
	if (fs::last_write_time(file) == before) fs::last_write_time(file, before + std::chrono::seconds(1));
}

// By value: the check macros keep references, which must not point into a temporary record.
ScriptComponent script_of(const EditorSession& s, EntityId id)
{
	const auto record = s.scene().inspect(id);
	ENGINE_REQUIRE(record && record->components.script);
	return *record->components.script;
}

EntityId make_entity(EditorSession& s, const std::string& name, Components components = {})
{
	const auto made = s.execute(commands::CreateEntity{name, {}, 0, 0, std::move(components)});
	ENGINE_REQUIRE(made);
	return made.value().created.front();
}

// Of the Script Performance panel (Milestone 13, slice 1c).
std::string text(const ScriptCostRow& row, ScriptColumn column) { return row.texts[std::size_t(column)]; }
double value(const ScriptCostRow& row, ScriptColumn column) { return row.values[std::size_t(column)]; }
std::vector<std::string> names(const ScriptProfileView& view)
{
	std::vector<std::string> out;
	for (const auto& row : view.rows()) out.push_back(text(row, ScriptColumn::Name));
	return out;
}
void ticks(EditorSession& s, int count)
{
	for (int i = 0; i < count; ++i) s.update(EditorSession::fixed_step);
}

struct Project {
	EditorSession s;
	assets::AssetId gate;
	explicit Project(const std::string& name)
	{
		ENGINE_REQUIRE(s.open_project(fresh_project(name)));
		const auto created = s.create_script("Gate");
		ENGINE_REQUIRE(created);
		gate = created.value();
		write_script(s, gate, gate_text);
	}
};

} // namespace

ENGINE_TEST(new_script_starts_from_a_template_that_runs)
{
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(fresh_project("template")));
	const auto created = s.create_script("Door");
	ENGINE_REQUIRE(created);
	const auto catalogue = s.assets();
	const auto meta = std::ranges::find_if(catalogue, [&](const assets::AssetMetadata& m) { return m.id == created.value(); });
	ENGINE_REQUIRE(meta != catalogue.end());
	ENGINE_CHECK_EQ(meta->path, std::string("Scripts/Door.lua"));
	ENGINE_CHECK(meta->type == assets::AssetType::Script);
	ENGINE_CHECK_EQ(s.package_name_of(created.value()), std::string("/Game/Scripts/Door"));
	const auto info = s.script_info(created.value());
	ENGINE_REQUIRE(info);
	ENGINE_CHECK_EQ(info.value().name, std::string("/Game/Scripts/Door"));
	ENGINE_REQUIRE(info.value().properties.size() == 1);
	ENGINE_CHECK_EQ(info.value().properties[0].name, std::string("speed"));
	ENGINE_CHECK(info.value().callbacks == (std::vector<std::string>{"start", "tick"}));
	// A second one gets a free name.
	const auto again = s.create_script("Door");
	ENGINE_REQUIRE(again);
	ENGINE_CHECK(again.value() != created.value());
}

ENGINE_TEST(assigning_a_script_adds_the_component_in_one_undo_step)
{
	Project p("assign");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	const auto component = script_of(p.s, gate);
	ENGINE_CHECK_EQ(component.script.id, p.gate.value);
	ENGINE_CHECK_EQ(component.script.path, std::string("Scripts/Gate.lua"));
	ENGINE_CHECK(component.properties.empty());
	ENGINE_CHECK_EQ(std::string(p.s.history_names().back()), std::string("Assign Script"));
	ENGINE_REQUIRE(p.s.undo());
	ENGINE_CHECK(!p.s.scene().inspect(gate)->components.script);
	ENGINE_REQUIRE(p.s.redo());
	ENGINE_CHECK(p.s.scene().inspect(gate)->components.script.has_value());
	// Only scripts.
	const auto material = p.s.create_material("Stone");
	ENGINE_REQUIRE(material);
	const auto refused = p.s.assign_script(gate, material.value());
	ENGINE_CHECK(!refused);
	if (!refused) ENGINE_CHECK(refused.error().code == ErrorCode::InvalidArgument);
}

ENGINE_TEST(an_entity_keeps_only_the_values_that_differ_from_the_defaults)
{
	Project p("values");
	const auto gate = make_entity(p.s, "Gate");
	const auto lever = make_entity(p.s, "Lever");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	const auto info = p.s.script_info(p.gate);
	ENGINE_REQUIRE(info);
	ENGINE_CHECK_EQ(info.value().properties.size(), std::size_t{7});

	ENGINE_REQUIRE(p.s.set_script_property(gate, "speed", 2.5));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "message", std::string("Open!")));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "offset", Vec3{0, 4, 0}));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "tint", ScriptColor{0, 1, 0, 1}));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "trigger", EntityLink{lever}));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "sound", AssetRef{p.gate.value, "Scripts/Gate.lua"}));
	auto component = script_of(p.s, gate);
	std::vector<std::string> names;
	for (const auto& property : component.properties) names.push_back(property.name);
	ENGINE_CHECK(names == (std::vector<std::string>{"message", "offset", "sound", "speed", "tint", "trigger"})); // In name order.
	ENGINE_CHECK(std::get<double>(component.find("speed")->value) == 2.5);
	ENGINE_CHECK(std::get<EntityLink>(component.find("trigger")->value).id == lever);
	ENGINE_CHECK_EQ(std::string(p.s.history_names().back()), std::string("Change sound"));

	// Back to the default: the entity no longer holds its own value, and follows the script's again.
	ENGINE_REQUIRE(p.s.set_script_property(gate, "speed", 1.5));
	ENGINE_CHECK(!script_of(p.s, gate).find("speed"));
	// The wrong type is refused.
	const auto wrong = p.s.set_script_property(gate, "speed", true);
	ENGINE_CHECK(!wrong);
	if (!wrong) ENGINE_CHECK(wrong.error().code == ErrorCode::InvalidArgument);
	// Undo brings the value back.
	ENGINE_REQUIRE(p.s.undo());
	ENGINE_CHECK(std::get<double>(script_of(p.s, gate).find("speed")->value) == 2.5);
	// The scene's values turn into what the script sees, assets by package name.
	const auto seen = p.s.script_value(script_of(p.s, gate).find("sound")->value);
	ENGINE_CHECK(std::get<scripting::AssetRef>(seen).name == "/Game/Scripts/Gate");
	ENGINE_CHECK(p.s.scene_value(scripting::AssetRef{0, "/Game/Scripts/Gate"}) == ScriptValue(AssetRef{p.gate.value, "Scripts/Gate.lua"}));
}

ENGINE_TEST(a_value_the_script_no_longer_declares_is_kept_until_removed)
{
	Project p("stale");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "speed", 4.0));
	// The script renames speed to velocity.
	std::string renamed = gate_text;
	renamed.replace(renamed.find("speed = 1.5"), 11, "velocity = 1.5");
	write_script(p.s, p.gate, renamed);
	const auto info = p.s.script_info(p.gate);
	ENGINE_REQUIRE(info);
	ENGINE_CHECK(info.value().property("velocity") != nullptr);
	ENGINE_CHECK(info.value().property("speed") == nullptr);
	ENGINE_CHECK(script_of(p.s, gate).find("speed") != nullptr); // Nothing is lost by the rename.
	ENGINE_REQUIRE(p.s.reset_script_property(gate, "speed"));
	ENGINE_CHECK(!script_of(p.s, gate).find("speed"));
	ENGINE_CHECK(!p.s.reset_script_property(gate, "speed"));
}

ENGINE_TEST(a_broken_script_says_where_and_mending_it_reads_it_again)
{
	Project p("broken");
	write_script(p.s, p.gate, "local Gate = {\n\tproperties = { speed = 1 \n}\nreturn Gate\n");
	const auto broken = p.s.script_info(p.gate);
	ENGINE_CHECK(!broken);
	if (!broken) ENGINE_CHECK(broken.error().message.find("/Game/Scripts/Gate:4:") != std::string::npos);
	write_script(p.s, p.gate, gate_text);
	const auto mended = p.s.script_info(p.gate);
	ENGINE_REQUIRE(mended);
	ENGINE_CHECK_EQ(mended.value().properties.size(), std::size_t{7});
	// A script that runs forever at its top level is stopped, and says so.
	write_script(p.s, p.gate, "while true do end\nreturn {}\n");
	const auto forever = p.s.script_info(p.gate);
	ENGINE_CHECK(!forever);
	if (!forever) ENGINE_CHECK(forever.error().message.find("took too long") != std::string::npos);
}

ENGINE_TEST(script_values_are_saved_with_the_scene)
{
	Project p("save");
	const auto lever = make_entity(p.s, "Lever");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "message", std::string("Say \"open\"")));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "trigger", EntityLink{lever}));
	const auto saved = script_of(p.s, gate);
	const fs::path file = p.s.project() / "gate.scene";
	ENGINE_REQUIRE(p.s.save(file));
	ENGINE_REQUIRE(p.s.new_scene());
	ENGINE_REQUIRE(p.s.load(file));
	ENGINE_CHECK(script_of(p.s, gate) == saved);
	std::ifstream in(file, std::ios::binary);
	const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	ENGINE_CHECK(text.rfind("ENGINE_SCENE 8 ", 0) == 0);
	ENGINE_CHECK(text.find("SCRIPT " + std::to_string(gate) + " ") != std::string::npos);
}

ENGINE_TEST(copies_point_their_links_at_the_copies)
{
	Project p("paste");
	const auto lever = make_entity(p.s, "Lever");
	const auto other = make_entity(p.s, "Other");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "trigger", EntityLink{lever}));
	// Gate and Lever copied together: the copy of Gate names the copy of Lever.
	const std::vector<EntityId> both{gate, lever};
	p.s.selection_set().set(std::span<const EntityId>(both));
	const auto text = p.s.copy_selection();
	ENGINE_REQUIRE(text);
	ENGINE_REQUIRE(p.s.paste(text.value()));
	EntityId gate_copy = 0, lever_copy = 0;
	for (const auto& e : p.s.scene().snapshot().entities) {
		if (e.id == gate || e.id == lever || e.id == other) continue;
		(e.name == "Gate" ? gate_copy : lever_copy) = e.id;
	}
	ENGINE_REQUIRE(gate_copy && lever_copy);
	ENGINE_CHECK(std::get<EntityLink>(script_of(p.s, gate_copy).find("trigger")->value).id == lever_copy);
	// Gate alone: its copy still names the Lever that is in the scene.
	p.s.select(gate);
	const auto alone = p.s.copy_selection();
	ENGINE_REQUIRE(alone);
	ENGINE_REQUIRE(p.s.paste(alone.value()));
	const EntityId pasted = p.s.selection();
	ENGINE_CHECK(std::get<EntityLink>(script_of(p.s, pasted).find("trigger")->value).id == lever);
	// Into a scene without that Lever, the link is cleared rather than left to name a stranger.
	ENGINE_REQUIRE(p.s.new_scene());
	ENGINE_REQUIRE(p.s.paste(alone.value()));
	ENGINE_CHECK(std::get<EntityLink>(script_of(p.s, p.s.selection()).find("trigger")->value).id == 0);
}

ENGINE_TEST(renaming_a_script_updates_what_names_it)
{
	Project p("rename");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "sound", AssetRef{p.gate.value, "Scripts/Gate.lua"}));
	ENGINE_REQUIRE(p.s.rename_asset(p.gate, "/Game/Logic/Portcullis"));
	const auto component = script_of(p.s, gate);
	ENGINE_CHECK_EQ(component.script.path, std::string("Logic/Portcullis.lua"));
	ENGINE_CHECK_EQ(std::get<AssetRef>(component.find("sound")->value).path, std::string("Logic/Portcullis.lua"));
	ENGINE_CHECK_EQ(p.s.package_name_of(p.gate), std::string("/Game/Logic/Portcullis"));
	const auto info = p.s.script_info(p.gate);
	ENGINE_REQUIRE(info);
	ENGINE_CHECK_EQ(info.value().name, std::string("/Game/Logic/Portcullis"));
}

ENGINE_TEST(play_runs_scripts_and_stop_puts_the_scene_back)
{
	Project p("play");
	write_script(p.s, p.gate, R"lua(local Gate = { properties = { speed = 2.0 } }
function Gate:start() print("starting", self.entity.name) end
function Gate:tick(dt) self.entity.position = self.entity.position + Vec3(0, self.speed * dt, 0) end
function Gate:on_stop() log.warn("stopping") end
return Gate
)lua");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.set_script_property(gate, "speed", 6.0));
	const auto before = p.s.scene().snapshot();
	ENGINE_CHECK(!p.s.scripts_take_input());
	ENGINE_REQUIRE(p.s.play());
	ENGINE_CHECK(p.s.script_instances() == std::vector<EntityId>{gate});
	// Scripts and no game (Milestone 10): a double-click on the view hands them the input; ejected or paused, it does not.
	ENGINE_CHECK(p.s.scripts_take_input());
	ENGINE_REQUIRE(p.s.set_ejected(true));
	ENGINE_CHECK(!p.s.scripts_take_input());
	ENGINE_REQUIRE(p.s.set_ejected(false));
	ENGINE_REQUIRE(p.s.pause());
	ENGINE_CHECK(!p.s.scripts_take_input());
	ENGINE_REQUIRE(p.s.play());
	ENGINE_CHECK(p.s.scripts_take_input());
	for (int i = 0; i < 60; ++i) p.s.update(EditorSession::fixed_step);
	const auto playing = p.s.scene().inspect(gate);
	ENGINE_REQUIRE(playing.has_value());
	ENGINE_CHECK_NEAR(playing->transform.position.y, 6.0, 1e-6); // A second at 6 m/s: the entity's own value, not 2.
	ENGINE_REQUIRE(p.s.stop());
	const auto output = p.s.take_script_output();
	ENGINE_REQUIRE(output.size() == 2);
	ENGINE_CHECK_EQ(output[0].text, std::string("starting\tGate"));
	ENGINE_CHECK_EQ(output[0].script, std::string("/Game/Scripts/Gate"));
	ENGINE_CHECK_EQ(output[0].line, 2);
	ENGINE_CHECK_EQ(output[1].text, std::string("stopping"));
	ENGINE_CHECK(output[1].warning);
	ENGINE_CHECK(p.s.scene().snapshot() == before);
	ENGINE_CHECK(p.s.script_instances().empty());
	ENGINE_CHECK(p.s.take_script_errors().empty());
}

// Milestone 6, slice 6: Simulate runs scripts as Play does, with nobody possessed, and Stop puts the scene back.
ENGINE_TEST(simulate_runs_scripts_too_and_stop_puts_the_scene_back)
{
	Project p("simulate");
	write_script(p.s, p.gate, R"lua(local Gate = { properties = { speed = 2.0 } }
function Gate:tick(dt) self.entity.position = self.entity.position + Vec3(0, self.speed * dt, 0) end
function Gate:on_stop() print("stopping") end
return Gate
)lua");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	const auto before = p.s.scene().snapshot();
	const auto revision = p.s.commands().revision();
	ENGINE_REQUIRE(p.s.simulate());
	ENGINE_CHECK(p.s.simulating());
	ENGINE_CHECK(!p.s.scripts_take_input()); // Simulating, the view stays the editor's.
	ENGINE_CHECK(p.s.script_instances() == std::vector<EntityId>{gate});
	for (int i = 0; i < 30; ++i) p.s.update(EditorSession::fixed_step);
	const auto moved = p.s.scene().inspect(gate);
	ENGINE_REQUIRE(moved.has_value());
	ENGINE_CHECK_NEAR(moved->transform.position.y, 1.0, 1e-6); // Half a second at the default 2 m/s.
	ENGINE_REQUIRE(p.s.stop());
	const auto output = p.s.take_script_output();
	ENGINE_REQUIRE(output.size() == 1);
	ENGINE_CHECK_EQ(output[0].text, std::string("stopping"));
	ENGINE_CHECK(p.s.scene().snapshot() == before);
	ENGINE_CHECK_EQ(p.s.commands().revision(), revision);
	ENGINE_CHECK(p.s.take_script_errors().empty());
}

ENGINE_TEST(a_script_error_in_play_stops_that_script_and_says_where)
{
	Project p("play-error");
	write_script(p.s, p.gate, R"lua(local Gate = {}
function Gate:tick()
	self.count = (self.count or 0) + 1
	if self.count == 3 then
		local door = nil
		door.open = true
	end
end
return Gate
)lua");
	const auto gate = make_entity(p.s, "Gate");
	const auto other = make_entity(p.s, "Other");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.assign_script(other, p.gate));
	ENGINE_REQUIRE(p.s.play());
	for (int i = 0; i < 10; ++i) p.s.update(EditorSession::fixed_step);
	const auto errors = p.s.take_script_errors();
	ENGINE_REQUIRE(errors.size() == 2); // Each entity's instance fails once, on its third tick, and stops.
	ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Gate"));
	ENGINE_CHECK_EQ(errors[0].line, 6);
	ENGINE_CHECK_EQ(errors[0].callback, std::string("tick"));
	ENGINE_CHECK_EQ(errors[0].entity, gate);
	ENGINE_CHECK_EQ(errors[1].entity, other);
	const auto count = p.s.script_field(gate, "count");
	ENGINE_REQUIRE(count.has_value());
	ENGINE_CHECK(std::get<double>(*count) == 3.0);
	ENGINE_REQUIRE(p.s.stop());
	// A script that does not load is reported when Play starts, and the rest still run.
	write_script(p.s, p.gate, "local Gate = {\n");
	ENGINE_REQUIRE(p.s.play());
	const auto load = p.s.take_script_errors();
	ENGINE_CHECK(!load.empty());
	if (!load.empty()) ENGINE_CHECK_EQ(load[0].script, std::string("/Game/Scripts/Gate"));
	ENGINE_REQUIRE(p.s.stop());
}

namespace {
std::string counter_script(int step, const char* mode)
{
	return "local C = {}\nfunction C:tick()\n\tself.count = (self.count or 0) + " + std::to_string(step) + "\n\tself.mode = \"" + mode + "\"\nend\nreturn C\n";
}
double count_of(const EditorSession& s, EntityId id)
{
	const auto value = s.script_field(id, "count");
	return value && std::holds_alternative<double>(*value) ? std::get<double>(*value) : -1;
}
} // namespace

ENGINE_TEST(saving_in_play_reloads_the_running_script_and_keeps_its_state)
{
	Project p("hot");
	write_script(p.s, p.gate, counter_script(1, "one"));
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.play());
	for (int i = 0; i < 10; ++i) p.s.update(EditorSession::fixed_step);
	ENGINE_CHECK(count_of(p.s, gate) == 10);

	// Saved from the Script Editor: the next tick runs the new code, counting on from 10.
	ENGINE_REQUIRE(p.s.save_script(p.gate, counter_script(100, "two")));
	p.s.update(EditorSession::fixed_step);
	ENGINE_CHECK(count_of(p.s, gate) == 110);
	const auto mode = p.s.script_field(gate, "mode");
	ENGINE_REQUIRE(mode.has_value());
	ENGINE_CHECK_EQ(std::get<std::string>(*mode), std::string("two"));
	const auto reloaded = p.s.take_script_output();
	ENGINE_REQUIRE(reloaded.size() == 1);
	ENGINE_CHECK(reloaded[0].text.starts_with("Reloaded"));
	ENGINE_CHECK_EQ(reloaded[0].script, std::string("/Game/Scripts/Gate"));

	// Saved broken: the file is written, the error is reported, and the last good code runs on.
	ENGINE_REQUIRE(p.s.save_script(p.gate, "local C = {\nfunction C:tick()\n"));
	const auto errors = p.s.take_script_errors();
	ENGINE_REQUIRE(errors.size() == 1);
	ENGINE_CHECK_EQ(errors[0].script, std::string("/Game/Scripts/Gate"));
	ENGINE_CHECK(errors[0].line > 0);
	p.s.update(EditorSession::fixed_step);
	ENGINE_CHECK(count_of(p.s, gate) == 210);

	// Changed by another editor: seen within half a second of play.
	write_script(p.s, p.gate, counter_script(1000, "three"));
	for (int i = 0; i < 31; ++i) p.s.update(EditorSession::fixed_step);
	ENGINE_CHECK(count_of(p.s, gate) > 1210);
	const auto later = p.s.script_field(gate, "mode");
	ENGINE_REQUIRE(later.has_value());
	ENGINE_CHECK_EQ(std::get<std::string>(*later), std::string("three"));
	ENGINE_REQUIRE(p.s.stop());
	// Saving while editing changes the file, and what Details reads from it.
	ENGINE_REQUIRE(p.s.save_script(p.gate, "return { properties = { height = 2 } }\n"));
	const auto info = p.s.script_info(p.gate);
	ENGINE_REQUIRE(info);
	ENGINE_CHECK(info.value().property("height") != nullptr);
	const auto text = p.s.script_text(p.gate);
	ENGINE_REQUIRE(text);
	ENGINE_CHECK_EQ(text.value(), std::string("return { properties = { height = 2 } }\n"));
}

ENGINE_TEST(the_script_editor_checks_text_before_it_is_saved)
{
	Project p("check");
	const auto broken = p.s.check_script(p.gate, "local Gate = {\n\tproperties = { speed = 1 }\n");
	ENGINE_CHECK(!broken);
	if (!broken) ENGINE_CHECK(broken.error().message.find("/Game/Scripts/Gate:") != std::string::npos);
	const auto typed = p.s.check_script(p.gate, "return { properties = { wobble = 0.5 } }\n");
	ENGINE_REQUIRE(typed);
	ENGINE_CHECK(typed.value().property("wobble") != nullptr);
	// Nothing was saved: the file still declares what it did.
	const auto saved = p.s.script_info(p.gate);
	ENGINE_REQUIRE(saved);
	ENGINE_CHECK(saved.value().property("wobble") == nullptr);
	ENGINE_CHECK(p.s.script_file(p.gate).filename() == fs::path("Gate.lua"));
	// The external editor's command.
	ENGINE_CHECK_EQ(EditorSession::external_command("code -g \"{file}:{line}\"", fs::path("D:/Game/Gate.lua"), 12), std::string("code -g \"D:/Game/Gate.lua:12\""));
	ENGINE_CHECK_EQ(EditorSession::external_command("", fs::path("a.lua"), 0), std::string("code -g \"a.lua:1\""));
	ENGINE_CHECK_EQ(EditorSession::external_command("notepad {file}", fs::path("b.lua"), 3), std::string("notepad b.lua"));
}

// Instances selected in a level a script loaded are that level's (Milestone 12, slice 2c): Stop and Restart must not
// take them for the open scene's, though both have a set of the same id. Back in the open scene they are the same again.
ENGINE_TEST(instances_selected_in_a_level_a_script_loaded_are_not_the_open_scenes)
{
	const auto folder = fresh_project("levels");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto onward = s.create_script("Onward");
	ENGINE_REQUIRE(onward);
	write_script(s, onward.value(), R"lua(local S = {}
function S:tick()
	if engine.ticks() == 5 then engine.game.load_scene("two.scene") end
end
return S
)lua");
	const auto back = s.create_script("Back");
	ENGINE_REQUIRE(back);
	write_script(s, back.value(), R"lua(local S = {}
function S:tick()
	if engine.ticks() == 30 then engine.game.load_scene("one.scene") end
end
return S
)lua");
	Components c;
	c.mesh = MeshComponent{};
	c.instances = InstancesComponent{InstanceCollision::None, true, InstanceList(std::vector<Transform>(6))};
	const auto set = make_entity(s, "Posts", c);
	const auto door = make_entity(s, "Door");
	ENGINE_REQUIRE(s.assign_script(door, back.value()));
	ENGINE_REQUIRE(s.save(folder / "two.scene"));
	ENGINE_REQUIRE(s.assign_script(door, onward.value()));
	ENGINE_REQUIRE(s.save(folder / "one.scene"));
	const auto run_until = [&](const std::string& scene) {
		for (int i = 0; i < 60 && s.play_scene() != scene; ++i) s.update(runtime::PlaySession::fixed_step);
		ENGINE_CHECK_EQ(s.play_scene(), scene);
	};
	const auto selected = [&] {
		const auto* some = s.selected().instances(set);
		return some ? *some : std::vector<std::uint32_t>{};
	};
	s.select_instance(set, 1);
	ENGINE_REQUIRE(s.play());
	run_until("two.scene");
	ENGINE_CHECK(s.selected().empty());
	s.select_instance(set, 2);
	ENGINE_REQUIRE(s.restart()); // The level again.
	ENGINE_CHECK_EQ(s.play_scene(), std::string("two.scene"));
	s.select_instance(set, 3);
	s.hide_selection();
	ENGINE_CHECK(s.hidden_instances(set) == nullptr);
	s.select_instance(set, 3);
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.selected().empty());
	ENGINE_REQUIRE(s.play());
	run_until("two.scene");
	run_until("one.scene");
	s.select_instance(set, 4);
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK((selected() == std::vector<std::uint32_t>{4}));
	fs::remove_all(folder);
}

// ---- What scripts cost (Milestone 13, slice 1b) ----

ENGINE_TEST(what_scripts_cost_is_kept_after_stop_until_the_next_play)
{
	Project p("costs");
	write_script(p.s, p.gate, R"lua(local Gate = {}
function Gate:tick(dt) self.sum = (self.sum or 0) + dt end
function Gate:on_stop() self.done = true end
return Gate
)lua");
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_CHECK_EQ(p.s.script_report().run, std::uint64_t{0});

	// Always recorded in Play, and what is asked for while it runs is this moment's.
	ENGINE_REQUIRE(p.s.play());
	for (int i = 0; i < 20; ++i) p.s.update(EditorSession::fixed_step);
	const auto running = p.s.script_report(5);
	ENGINE_CHECK_EQ(running.run, std::uint64_t{1});
	ENGINE_CHECK(running.state == PlayState::Playing && running.scripts && running.costs.recording);
	ENGINE_CHECK_EQ(running.costs.ticks, std::uint64_t{20});
	ENGINE_CHECK_EQ(running.costs.recent.size(), std::size_t{5});
	ENGINE_REQUIRE(running.costs.scripts.size() == 1 && running.costs.scripts[0].callbacks.size() == 1);
	ENGINE_CHECK_EQ(running.costs.scripts[0].callbacks[0].cost.calls, std::uint64_t{20});
	ENGINE_CHECK_EQ(running.names.at(gate), std::string("Gate"));
	ENGINE_CHECK(running.memory > 0 && running.limits.instructions_per_tick == 20'000'000);
	ENGINE_CHECK_EQ(p.s.run_timing().ticks, std::uint64_t{20});

	// Over: the same, with on_stop, for whoever asks later, whatever part of the last ticks it wants.
	ENGINE_REQUIRE(p.s.stop());
	const auto over = p.s.script_report(5);
	ENGINE_CHECK_EQ(over.run, std::uint64_t{1});
	ENGINE_CHECK(over.state == PlayState::Editing);
	ENGINE_CHECK_EQ(over.names.at(gate), std::string("Gate"));
	ENGINE_CHECK_EQ(over.memory > 0, true);
	ENGINE_CHECK(over.costs.recent == running.costs.recent);
	ENGINE_REQUIRE(over.costs.scripts.size() == 1 && over.costs.scripts[0].callbacks.size() == 2);
	ENGINE_CHECK(over.costs.scripts[0].callbacks[0] == running.costs.scripts[0].callbacks[0]);
	ENGINE_CHECK_EQ(over.costs.scripts[0].callbacks[1].callback, std::string("on_stop"));
	ENGINE_CHECK(over.costs.scripts[0].recent == running.costs.scripts[0].recent);
	ENGINE_CHECK(p.s.script_report().costs.recent.empty());
	ENGINE_CHECK_EQ(p.s.script_report(300).costs.recent.size(), std::size_t{20});
	ENGINE_CHECK_EQ(p.s.run_timing().ticks, std::uint64_t{20});

	// The next Play starts both again; the session's own timing goes on. Restart is another run.
	ENGINE_REQUIRE(p.s.play());
	ENGINE_CHECK_EQ(p.s.script_report().run, std::uint64_t{2});
	ENGINE_CHECK_EQ(p.s.script_report().costs.ticks, std::uint64_t{0});
	ENGINE_CHECK_EQ(p.s.run_timing().ticks, std::uint64_t{0});
	ENGINE_CHECK(p.s.run_timing().scripts.count() == 0);
	for (int i = 0; i < 3; ++i) p.s.update(EditorSession::fixed_step);
	ENGINE_CHECK_EQ(p.s.run_timing().ticks, std::uint64_t{3});
	ENGINE_CHECK_EQ(p.s.timing().ticks, std::uint64_t{23});
	ENGINE_CHECK(p.s.run_timing().scripts.count() > 0 && p.s.run_timing().scripts < p.s.timing().scripts);
	ENGINE_REQUIRE(p.s.restart());
	ENGINE_CHECK_EQ(p.s.script_report().run, std::uint64_t{3});
	ENGINE_CHECK_EQ(p.s.script_report().costs.ticks, std::uint64_t{0});
	ENGINE_REQUIRE(p.s.stop());

	// Told not to: a run with scripts and no numbers, which replaces the one before.
	p.s.set_script_recording(false);
	ENGINE_REQUIRE(p.s.play());
	p.s.update(EditorSession::fixed_step);
	ENGINE_REQUIRE(p.s.stop());
	const auto unrecorded = p.s.script_report();
	ENGINE_CHECK_EQ(unrecorded.run, std::uint64_t{4});
	ENGINE_CHECK(unrecorded.scripts && !unrecorded.costs.recording && unrecorded.costs.scripts.empty());

	// A run with no script at all does too.
	ENGINE_REQUIRE(p.s.execute(commands::DeleteEntity{gate}));
	p.s.set_script_recording(true);
	ENGINE_REQUIRE(p.s.play());
	ENGINE_REQUIRE(p.s.stop());
	ENGINE_CHECK_EQ(p.s.script_report().run, std::uint64_t{5});
	ENGINE_CHECK(!p.s.script_report().scripts);
	fs::remove_all(p.s.project());
}

ENGINE_TEST(a_scene_a_script_loads_starts_its_costs_again_in_the_same_run)
{
	Project p("costs_load");
	const auto folder = p.s.project();
	write_script(p.s, p.gate, R"lua(local S = {}
function S:tick()
	if engine.ticks() == 5 and self.entity.name == "First" then engine.game.load_scene("two.scene") end
end
return S
)lua");
	const auto door = make_entity(p.s, "Second");
	ENGINE_REQUIRE(p.s.assign_script(door, p.gate));
	ENGINE_REQUIRE(p.s.save(folder / "two.scene"));
	ENGINE_REQUIRE(p.s.execute(commands::RenameEntity{door, "First"}));
	ENGINE_REQUIRE(p.s.save(folder / "one.scene"));
	ENGINE_REQUIRE(p.s.play());
	ENGINE_CHECK_EQ(p.s.script_report().scene, std::string("one.scene"));
	for (int i = 0; i < 60 && p.s.play_scene() != "two.scene"; ++i) p.s.update(EditorSession::fixed_step);
	for (int i = 0; i < 4; ++i) p.s.update(EditorSession::fixed_step);
	ENGINE_REQUIRE(p.s.stop());
	const auto report = p.s.script_report();
	ENGINE_CHECK_EQ(report.run, std::uint64_t{1});
	ENGINE_CHECK_EQ(report.scene_loads, std::uint64_t{1});
	ENGINE_CHECK_EQ(report.scene, std::string("two.scene"));
	ENGINE_CHECK(report.costs.recording); // As the run it came from.
	ENGINE_CHECK_EQ(report.costs.ticks, std::uint64_t{4});
	ENGINE_CHECK_EQ(report.names.at(door), std::string("Second"));
	ENGINE_CHECK(p.s.run_timing().ticks > 4); // The whole Play's.
	fs::remove_all(folder);
}

// ---- The Script Performance panel, without its window (Milestone 13, slice 1c) ----

ENGINE_TEST(the_script_performance_panel_names_the_costliest_and_opens_its_row)
{
	Project p("panel");
	const auto slow = p.s.create_script("Slow");
	ENGINE_REQUIRE(slow);
	write_script(p.s, p.gate, "local Gate = {}\nfunction Gate:tick(dt) self.n = 1 end\nreturn Gate\n");
	write_script(p.s, slow.value(), R"lua(local Slow = {}
function Slow:start() self.work = self.entity.name == "Slow 6" and 20000 or 10 end
function Slow:tick(dt) for i = 1, self.work do self.sum = (self.sum or 0) + i % 7 end end
function Slow:late_tick(dt) self.late = true end
function Slow:on_stop() self.done = true end
return Slow
)lua");
	std::vector<EntityId> slows;
	ENGINE_REQUIRE(p.s.assign_script(make_entity(p.s, "Gate"), p.gate));
	for (int i = 1; i <= 7; ++i) {
		slows.push_back(make_entity(p.s, "Slow " + std::to_string(i)));
		ENGINE_REQUIRE(p.s.assign_script(slows.back(), slow.value()));
	}

	ScriptProfileView view;
	ENGINE_CHECK(view.update(p.s, 0));
	ENGINE_CHECK(view.message().find("Nothing has been played") == 0);
	ENGINE_CHECK(view.rows().empty());
	ENGINE_CHECK(!view.update(p.s, 100)); // Nothing runs: nothing to ask again.

	ENGINE_REQUIRE(p.s.play());
	ticks(p.s, 59);
	ENGINE_CHECK(view.update(p.s, 200)); // Another run.
	ENGINE_CHECK(view.message().empty());
	ENGINE_CHECK_EQ(view.rows().size(), std::size_t{5}); // A second is not over: no row opens by itself yet.
	ticks(p.s, 41);
	ENGINE_CHECK(!view.update(p.s, 200.2));
	ENGINE_CHECK(view.update(p.s, 200.25)); // Four times a second.
	const std::string headline = view.headline();
	ENGINE_CHECK(headline.find("Costliest: Slow, ") == 0);
	ENGINE_CHECK(headline.find("most in tick, most for Slow 6 (" + std::to_string(slows[5]) + ")") != std::string::npos);
	ENGINE_CHECK(view.run_line().find("Run 1, playing an unsaved scene, 100 ticks") == 0);

	// The costliest is open: its callbacks, its five heaviest entities, how many more there are; then the other script and
	// what is no script's own.
	const auto rows = view.rows();
	ENGINE_REQUIRE(rows.size() == 14);
	ENGINE_CHECK(rows[0].kind == ScriptCostRow::Kind::Script && rows[0].open);
	ENGINE_CHECK_EQ(text(rows[0], ScriptColumn::Name), std::string("Slow"));
	ENGINE_CHECK_EQ(text(rows[0], ScriptColumn::Instances), std::string("7"));
	ENGINE_CHECK_EQ(text(rows[0], ScriptColumn::Calls), std::string("14.1")); // tick and late_tick each tick, start once.
	ENGINE_CHECK_EQ(text(rows[1], ScriptColumn::Name), std::string("tick"));
	ENGINE_CHECK_EQ(text(rows[1], ScriptColumn::Calls), std::string("7"));
	for (std::size_t i = 1; i <= 3; ++i) ENGINE_CHECK(rows[i].kind == ScriptCostRow::Kind::Callback);
	ENGINE_CHECK(rows[4].kind == ScriptCostRow::Kind::Instance);
	ENGINE_CHECK_EQ(rows[4].entity, slows[5]);
	ENGINE_CHECK(rows[8].kind == ScriptCostRow::Kind::Instance);
	ENGINE_CHECK_EQ(text(rows[9], ScriptColumn::Name), std::string("and 2 more"));
	ENGINE_CHECK_EQ(text(rows[10], ScriptColumn::Name), std::string("Gate"));
	ENGINE_CHECK_EQ(text(rows[13], ScriptColumn::Name), std::string("Unexplained rest"));
	// Nothing counts twice: the scripts and the parts are the whole.
	double share = 0;
	for (const auto& row : rows)
		if (row.kind == ScriptCostRow::Kind::Script || row.kind == ScriptCostRow::Kind::Part) share += value(row, ScriptColumn::Share);
	ENGINE_CHECK_NEAR(share, 100.0, 1e-6);
	ENGINE_CHECK_NEAR(value(rows[1], ScriptColumn::Own) + value(rows[2], ScriptColumn::Own) + value(rows[3], ScriptColumn::Own), value(rows[0], ScriptColumn::Own), 1e-9);
	ENGINE_CHECK(script_row_tip(rows[1]).find("700 calls") != std::string::npos);
	ENGINE_CHECK(script_row_tip(rows[4]).find("Slow 6 (" + std::to_string(slows[5]) + ")") == 0); // The column may cut it.
	for (const auto& row : rows)
		if (row.kind != ScriptCostRow::Kind::Part) ENGINE_CHECK_EQ(text(row, ScriptColumn::Longest).ends_with("*"), row.cost.longest_freed);
	// Its graph comes with the numbers asked for since it opened.
	view.update(p.s, 200.3);
	ENGINE_CHECK_EQ(view.graph().size(), std::size_t{100});
	ENGINE_CHECK(view.graph_label().find("Slow, last 100 ticks") == 0);

	// By name, up and down; a script's own rows stay under it.
	view.sort(ScriptColumn::Name, false);
	view.toggle("/Game/Scripts/Slow");
	view.update(p.s, 200.31);
	ENGINE_CHECK((names(view) == std::vector<std::string>{"Gate", "Slow", "Applying changes", "Loading for spawns", "Unexplained rest"}));
	ENGINE_CHECK(view.graph_label().find("All scripts, last 100 ticks") == 0);
	view.sort(ScriptColumn::Name, true);
	view.toggle("/Game/Scripts/Gate");
	view.update(p.s, 200.32);
	ENGINE_CHECK((names(view) == std::vector<std::string>{"Slow", "Gate", "tick", "Gate (" + std::to_string(slows[0] - 1) + ")", "Applying changes", "Loading for spawns", "Unexplained rest"}));

	// Only the last ticks: by script, with no row under it.
	view.set_recent(true);
	ticks(p.s, 250);
	view.update(p.s, 201);
	ENGINE_CHECK((names(view) == std::vector<std::string>{"Slow", "Gate", "Applying changes", "Loading for spawns", "Unexplained rest"}));
	ENGINE_CHECK_EQ(text(view.rows()[0], ScriptColumn::Calls), std::string("14")); // start is longer ago.
	ENGINE_CHECK_EQ(view.rows()[1].cost.calls, std::uint64_t{300});
	ENGINE_CHECK(view.headline().find("Costliest: Slow, ") == 0);
	view.set_recent(false);

	// After Stop the same, with on_stop last whatever the order, and without the means a tick it has none of.
	ENGINE_REQUIRE(p.s.stop());
	view.toggle("/Game/Scripts/Slow");
	view.sort(ScriptColumn::Instructions, true);
	ENGINE_CHECK(view.update(p.s, 201.01));
	ENGINE_CHECK(view.run_line().find("Run 1, over: an unsaved scene, 350 ticks") == 0);
	const auto over = view.rows();
	ENGINE_REQUIRE(over.size() > 5);
	ENGINE_CHECK_EQ(text(over[1], ScriptColumn::Name), std::string("tick"));
	ENGINE_CHECK_EQ(text(over[4], ScriptColumn::Name), std::string("on_stop"));
	ENGINE_CHECK(over[4].outside && text(over[4], ScriptColumn::Own).empty() && text(over[4], ScriptColumn::Share).empty() && !text(over[4], ScriptColumn::Longest).empty());
	ENGINE_CHECK_EQ(over[5].entity, slows[5]);
	ENGINE_CHECK_EQ(over[5].entity_name, std::string("Slow 6"));
	ENGINE_CHECK(!view.update(p.s, 999));
	view.sort(ScriptColumn::Instructions, false);
	view.update(p.s, 999);
	const auto rising = names(view);
	const auto late = std::ranges::find(rising, "late_tick"), on_stop = std::ranges::find(rising, "on_stop");
	ENGINE_CHECK(late != rising.end() && on_stop != rising.end() && late < on_stop);
	view.set_recent(true);
	view.update(p.s, 999);
	ENGINE_CHECK_EQ(view.rows()[0].cost.calls, std::uint64_t{300});
	view.set_recent(false);

	// The next Play starts again, and one without scripts says so.
	for (const auto& entity : p.s.scene().snapshot().entities) ENGINE_REQUIRE(p.s.execute(commands::DeleteEntity{entity.id}));
	ENGINE_REQUIRE(p.s.play());
	ENGINE_CHECK(view.update(p.s, 999));
	ENGINE_CHECK(view.message().find("No entity") == 0);
	ENGINE_CHECK(view.rows().empty() && view.headline().empty() && view.graph().empty());
	fs::remove_all(p.s.project());
}

ENGINE_TEST(the_script_performance_panel_marks_reloads_coroutines_errors_and_removed_entities)
{
	Project p("panel_marks");
	const std::string gate = R"lua(local Gate = {}
function Gate:tick(dt)
	coroutine.wrap(function() end)()
	if engine.ticks() == 3 then self.entity:destroy() end
	if engine.ticks() == 2 and self.entity.name == "Wrong" then error("no") end
end
return Gate
)lua";
	write_script(p.s, p.gate, gate);
	ENGINE_REQUIRE(p.s.assign_script(make_entity(p.s, "Right"), p.gate));
	const auto wrong = make_entity(p.s, "Wrong"); // Its error switches its script off, so it stays; the other goes.
	ENGINE_REQUIRE(p.s.assign_script(wrong, p.gate));
	// Another script of the same name, in another folder: the folder tells them apart.
	const auto other = p.s.create_script("Other");
	ENGINE_REQUIRE(other);
	ENGINE_REQUIRE(p.s.rename_asset(other.value(), "Doors/Gate.lua"));
	write_script(p.s, other.value(), "local G = {}\nfunction G:tick(dt) end\nreturn G\n");
	const auto still = make_entity(p.s, "Still");
	ENGINE_REQUIRE(p.s.assign_script(still, other.value()));
	ENGINE_REQUIRE(p.s.play());
	ticks(p.s, 5);
	ScriptProfileView view;
	view.sort(ScriptColumn::Name, false);
	view.toggle("/Game/Scripts/Gate");
	view.update(p.s, 0);
	ENGINE_CHECK((names(view) == std::vector<std::string>{"Doors/Gate", "Scripts/Gate", "tick", "Wrong (" + std::to_string(wrong) + ")", "1 removed", "Applying changes", "Loading for spawns", "Unexplained rest"}));
	const auto row = view.rows()[1];
	ENGINE_CHECK_EQ(text(row, ScriptColumn::Errors), std::string("1"));
	ENGINE_CHECK_EQ(text(row, ScriptColumn::Instances), std::string("1"));
	ENGINE_CHECK(row.about && text(row, ScriptColumn::Instructions).starts_with("~"));
	ENGINE_CHECK(script_row_tip(row).find("coroutines") != std::string::npos);
	ENGINE_CHECK(!text(view.rows()[0], ScriptColumn::Instructions).starts_with("~"));

	ENGINE_REQUIRE(p.s.save_script(other.value(), "local G = {}\nfunction G:tick(dt) self.a = 1 end\nreturn G\n"));
	ticks(p.s, 5);
	view.update(p.s, 1);
	const auto reloaded = view.rows()[0];
	ENGINE_CHECK_EQ(text(reloaded, ScriptColumn::Name), std::string("Doors/Gate (reloaded)"));
	ENGINE_CHECK_EQ(text(reloaded, ScriptColumn::Calls), std::string("1")); // Of the ticks since.
	ENGINE_CHECK(script_row_tip(reloaded).find("begin after tick 5") != std::string::npos);
	view.set_recent(true);
	view.update(p.s, 1.01);
	ENGINE_CHECK_EQ(text(view.rows()[0], ScriptColumn::Calls), std::string("1"));
	ENGINE_REQUIRE(p.s.stop());
	fs::remove_all(p.s.project());
}

ENGINE_TEST(an_entity_of_the_panel_is_selected_only_while_it_is_that_entity)
{
	Project p("panel_select");
	write_script(p.s, p.gate, R"lua(local Gate = {}
function Gate:tick(dt)
	if engine.ticks() == 2 and self.entity.name == "Gate" then self.copy = engine.spawn(self.entity) end
end
return Gate
)lua");
	const std::string gate_script = "/Game/Scripts/Gate";
	const auto gate = make_entity(p.s, "Gate");
	ENGINE_REQUIRE(p.s.assign_script(gate, p.gate));
	ENGINE_REQUIRE(p.s.play());
	ticks(p.s, 5);
	const auto instances = p.s.script_instances();
	ENGINE_REQUIRE(instances.size() == 2);
	const auto copy = instances[1];
	ENGINE_REQUIRE(p.s.select_script_instance(copy, "Gate", gate_script));
	ENGINE_CHECK_EQ(p.s.selection(), copy);
	ENGINE_REQUIRE(p.s.stop());
	p.s.select(0);
	const auto gone = p.s.select_script_instance(copy, "Gate", gate_script);
	ENGINE_REQUIRE(!gone);
	ENGINE_CHECK(gone.error().message.find("not in the open scene") != std::string::npos);
	ENGINE_REQUIRE(p.s.select_script_instance(gate, "Gate", gate_script));
	ENGINE_CHECK_EQ(p.s.selection(), gate);
	// The id is given again, to something else.
	p.s.select(0);
	const auto made = make_entity(p.s, "Crate");
	ENGINE_CHECK_EQ(made, copy);
	ENGINE_CHECK(!p.s.select_script_instance(made, "Gate", gate_script));
	ENGINE_REQUIRE(p.s.execute(commands::RenameEntity{made, "Gate"}));
	ENGINE_CHECK(!p.s.select_script_instance(made, "Gate", gate_script)); // No script on it.
	const auto other = p.s.create_script("Other");
	ENGINE_REQUIRE(other);
	ENGINE_REQUIRE(p.s.assign_script(made, other.value()));
	ENGINE_CHECK(!p.s.select_script_instance(made, "Gate", gate_script)); // Another script.
	ENGINE_REQUIRE(p.s.select_script_instance(gate, "Gate", gate_script));
	fs::remove_all(p.s.project());
}

// Two scenes made from one another have the same ids, names and scripts: only the one the run ended in is meant.
ENGINE_TEST(an_entity_of_the_panel_is_not_looked_for_in_another_scene)
{
	Project p("panel_scenes");
	const auto folder = p.s.project();
	const std::string script = "/Game/Scripts/Gate";
	write_script(p.s, p.gate, R"lua(local S = {}
function S:tick()
	if engine.ticks() == 5 and engine.find("First") then engine.game.load_scene("two.scene") end
end
return S
)lua");
	const auto door = make_entity(p.s, "Door"), mark = make_entity(p.s, "Second");
	ENGINE_REQUIRE(p.s.assign_script(door, p.gate));
	ENGINE_REQUIRE(p.s.save(folder / "two.scene"));
	ENGINE_REQUIRE(p.s.execute(commands::RenameEntity{mark, "First"}));
	ENGINE_REQUIRE(p.s.save(folder / "one.scene"));
	const auto refused = [&] {
		p.s.select(0);
		const auto done = p.s.select_script_instance(door, "Door", script);
		return !done && p.s.selection() == 0 ? done.error().message : std::string("selected");
	};

	// The run goes from the open scene into the other.
	ENGINE_REQUIRE(p.s.play());
	for (int i = 0; i < 60 && p.s.play_scene() != "two.scene"; ++i) p.s.update(EditorSession::fixed_step);
	ticks(p.s, 4);
	ENGINE_CHECK_EQ(p.s.play_scene(), std::string("two.scene"));
	ENGINE_REQUIRE(p.s.select_script_instance(door, "Door", script)); // While it runs it is that scene's.
	ENGINE_REQUIRE(p.s.stop());
	const auto elsewhere = refused();
	ENGINE_CHECK(elsewhere.find("the run ended in two.scene") != std::string::npos);

	// The run stays in the open scene, and another is opened after Stop.
	ENGINE_REQUIRE(p.s.load(folder / "two.scene"));
	ENGINE_REQUIRE(p.s.play());
	ticks(p.s, 4);
	ENGINE_REQUIRE(p.s.stop());
	ENGINE_REQUIRE(p.s.select_script_instance(door, "Door", script));
	ENGINE_REQUIRE(p.s.load(folder / "one.scene"));
	const auto opened = refused();
	ENGINE_CHECK(opened.find("the run ended in two.scene") != std::string::npos);
	ENGINE_REQUIRE(p.s.undo()); // Back in the scene that ran.
	ENGINE_REQUIRE(p.s.select_script_instance(door, "Door", script));
	// Saved under another name it is still the scene that ran; what was saved over is not.
	ENGINE_REQUIRE(p.s.save(folder / "three.scene"));
	ENGINE_REQUIRE(p.s.select_script_instance(door, "Door", script));
	ENGINE_REQUIRE(p.s.load(folder / "two.scene"));
	const auto old = refused();
	ENGINE_CHECK(old.find("not in the open scene") != std::string::npos);
	fs::remove_all(folder);
}

// The panel's own part of a frame that asks again; the drawing is timed in the hidden editor (docs/evidence/m13-profile).
ENGINE_TEST(the_script_performance_panel_makes_its_rows_in_time)
{
	Project p("panel_time");
	for (int script = 0; script < 50; ++script) {
		const auto made = p.s.create_script("Worker" + std::to_string(script));
		ENGINE_REQUIRE(made);
		write_script(p.s, made.value(), "local W = {}\nfunction W:tick(dt) self.t = (self.t or 0) + dt end\nreturn W\n");
		for (int i = 0; i < 10; ++i) ENGINE_REQUIRE(p.s.assign_script(make_entity(p.s, "Worker " + std::to_string(script) + " " + std::to_string(i)), made.value()));
	}
	ENGINE_REQUIRE(p.s.play());
	ticks(p.s, 300);
	for (const bool recent : {false, true}) {
		ScriptProfileView view;
		view.set_recent(recent);
		std::vector<double> took;
		for (int i = 0; i < 41; ++i) {
			const auto began = std::chrono::steady_clock::now();
			ENGINE_CHECK(view.update(p.s, i));
			took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
		}
		ENGINE_CHECK(view.rows().size() >= 53);
		std::ranges::sort(took);
		std::printf("%s: %.3f ms a refresh (median of 41)\n", recent ? "last ticks" : "whole run", took[20]);
		ENGINE_CHECK(took[20] < 0.5);
	}
	ENGINE_REQUIRE(p.s.stop());
	fs::remove_all(p.s.project());
}
