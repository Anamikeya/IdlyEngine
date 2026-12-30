#pragma once
// What a project has, for the script checker (Milestone 13): the scripts, assets, scenes, actions and axes that a script may
// name, and what its interactive objects are called and can do (Milestone 14), each looked up as the engine looks it up when the script runs. Package Project and the editor check with it.
#include <engine/assets/asset_database.h>
#include <engine/assets/virtual_paths.h>
#include <engine/gameplay/input.h>
#include <engine/scripting/script_check.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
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

// The words of a project's .object files and the keys in its scenes, as the files are now: each is read again only when it has
// changed. A file is read for its words alone, so one with a mistake in it still gives those it has.
class ObjectNames {
public:
    using Words = std::set<std::string, std::less<>>;
    struct Found {
        Words actions, states, values, keys;
        bool whole = true; // False when a file could not be read: a word that is not here may be there.
    };
    const Found &objects(const assets::AssetDatabase &database); // actions, states and values
    const Found &scenes(const std::filesystem::path &project);   // keys

private:
    struct File {
        std::filesystem::file_time_type time{};
        std::uintmax_t size = 0;
        Found found;
    };
    using Files = std::map<std::filesystem::path, File>;
    static bool look(Files &files, const std::vector<std::filesystem::path> &now, void (*read)(std::istream &, Found &));
    static Found together(const Files &files);
    Files object_files_, scene_files_;
    Found objects_, scenes_;
};

// `names` holds `database`'s catalogue; both must outlive what is given back. Without a project folder nothing is known of
// its scenes and assets, and nothing is said about them. `input` is the project's own; none means the default bindings.
// `objects` keeps what was read of the object files and scenes for the next time; without one they are read when first needed.
scripting::check::ProjectNames script_names(const std::filesystem::path &project, const assets::AssetDatabase *database,
                                            const assets::VirtualFileSystem &names, const gameplay::InputBindings &input,
                                            std::shared_ptr<ObjectNames> objects = {});

} // namespace engine::package
