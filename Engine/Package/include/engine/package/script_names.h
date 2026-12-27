#pragma once
// What a project has, for the script checker (Milestone 13): the scripts, assets, scenes, actions and axes that a script may
// name, each looked up as the engine looks it up when the script runs. Package Project and the editor check with it.
#include <engine/assets/asset_database.h>
#include <engine/assets/virtual_paths.h>
#include <engine/gameplay/input.h>
#include <engine/scripting/script_check.h>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace engine::package {

// A script with something to say about it: a finding, or why it was not analysed.
struct ScriptFindings {
    std::string path; // Under the asset folder: "Scripts/Gate.lua".
    scripting::check::Checked checked;
};

// A line of a log for each finding, at most `most` and then one that says how many are left out.
struct FindingLine {
    std::string text;   // "Scripts/Gate.lua:12:9: engine has no 'gmae'; did you mean 'game'? (undefined-field)"
    std::string script; // The path in it; empty on the last line.
    int line = 0;       // In the script; 0 for all of it.
    bool warning = true; // False for a hint, and for a script that was not analysed.
};
std::vector<FindingLine> finding_lines(std::span<const ScriptFindings> scripts, std::size_t most);

// `names` holds `database`'s catalogue; both must outlive what is given back. Without a project folder nothing is known of
// its scenes and assets, and nothing is said about them. `input` is the project's own; none means the default bindings.
scripting::check::ProjectNames script_names(const std::filesystem::path &project, const assets::AssetDatabase *database,
                                            const assets::VirtualFileSystem &names, const gameplay::InputBindings &input);

} // namespace engine::package
