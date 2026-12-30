#pragma once
// What new projects are made from (Milestone 9, slice 1). The engine's folder holds templates; a new project is a copy of
// one, in a folder of its own anywhere, so editing the project never changes the engine.
//
//   <engine>/Templates/<id>/Template.txt
//     TEMPLATE 1
//     name "Physics Shooter"
//     description "A first-person arena with physics, ragdolls, scripts and effects."
//     project "../../Samples/PhysicsShooter"      the project folder to copy, relative to this file's folder
//     picture "picture.png"                       optional, shown by the launcher
//     order 2                                     optional, where it comes in the list (lower first)
//     start_scene "horde_arena.scene"             optional, the new project's start scene over the copied one's
//
// The copy keeps every asset's ID (the .meta files go with it), so the template's scenes still find their assets. It
// leaves out what belongs to one person or one build: Saved/, build folders, .git and *.scene.editor files. Its
// Game.project is given the new name, this engine's release and the template's ID.
//
// Every new project also gets what an assistant needs to start (Milestone 14, slice T2), from one place for all templates:
//   <engine>/Templates/Starter/      a folder without a Template.txt, so not a template itself. Its files are copied; one
//                                    named *.in loses that ending and has these words filled in: @NAME@ and @TEMPLATE@,
//                                    @ABOUT@ (the template's description), @PLAYER@ and @EDITOR@ (how PowerShell starts
//                                    engine_player and engine_editor), @DOCS@ (the engine's docs folder)
//   <engine>/docs/lua/engine.lua     as EngineApi/engine.lua, the functions a script can call
// They are read before the project is made: one that is missing makes no project. A file the template has itself is kept as it is. None of this is packed into a game: a pack holds only scenes and what
// they use from Assets.
#include <engine/core/Result.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace engine::runtime {

struct ProjectTemplate {
	std::string id;          // Its folder's name.
	std::string name;        // What the launcher calls it.
	std::string description;
	std::filesystem::path project; // The folder that is copied.
	std::filesystem::path picture; // Empty when it has none.
	int order = 100;
	std::string start_scene; // Empty: the copied project's own.
	std::filesystem::path starter; // Templates/Starter; empty when the templates' folder has none.
};

// The templates in `folder`, in their order then by name. One that cannot be read is left out, and why goes to
// `problems`.
std::vector<ProjectTemplate> find_project_templates(const std::filesystem::path &folder, std::vector<std::string> *problems = nullptr);

// Whether `name` can name a project: 1 to 64 bytes, and a folder name on every system (no / \ : * ? " < > |, no
// leading or trailing space or dot). Empty when it can, else why not.
std::string project_name_problem(const std::string &name);

// Copies the template into <parent>/<name> and makes it that project. The folder must not exist yet, or be empty.
// Returns the new project's folder.
//
// A template may carry a .mcp.json for Claude Code (Milestone 10) whose server starts `"command": "engine_mcp.exe"`,
// found on PATH. Given `mcp_relay`, the full path of this engine's engine_mcp.exe (the editor passes the one beside
// itself), the copy's .mcp.json names that file instead, so the new project's MCP server starts wherever it is made. The
// player and the editor in AGENTS.md's commands are then those beside it; without it they are names looked for on PATH.
Result<std::filesystem::path> create_project_from_template(const ProjectTemplate &, const std::filesystem::path &parent, const std::string &name,
                                                           const std::filesystem::path &mcp_relay = {});

// The text a .mcp.json's `"command": "engine_mcp.exe"` becomes for `relay`: the path with forward slashes, as JSON.
// Unchanged when it has no such command or `relay` is empty.
std::string point_mcp_config_at(std::string config, const std::filesystem::path &relay);

} // namespace engine::runtime
