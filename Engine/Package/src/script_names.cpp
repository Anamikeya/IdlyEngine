#include <engine/package/script_names.h>
#include <engine/assets/importers.h>
#include <engine/runtime/project_settings.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

namespace engine::package {

std::vector<FindingLine> finding_lines(std::span<const ScriptFindings> scripts, std::size_t most) {
    std::vector<FindingLine> lines;
    std::size_t left_out = 0;
    const auto add = [&](FindingLine line) {
        if (lines.size() < most) lines.push_back(std::move(line));
        else ++left_out;
    };
    for (const auto &script : scripts) {
        if (!script.checked.not_analysed.empty()) add({script.path + ": " + script.checked.not_analysed, script.path, 0, false});
        for (const auto &finding : script.checked.findings)
            add({scripting::check::located(script.path, finding), script.path, finding.line, finding.severity == scripting::check::Severity::Warning});
    }
    if (left_out) lines.push_back({"and " + std::to_string(left_out) + " more from the script checker", {}, 0, false});
    return lines;
}

namespace {
// An .object file's lines (engine/assets/object_file.h): the first words of those that name something.
void read_object(std::istream &in, ObjectNames::Found &found) {
    std::string line, word;
    while (std::getline(in, line)) {
        std::istringstream words(line.substr(0, line.find('#')));
        if (!(words >> word)) continue;
        if (word == "action" && words >> word) found.actions.insert(word);
        else if (word == "state" && words >> word) {
            found.states.insert(word);
            while (words >> word) found.values.insert(word);
        }
    }
}
// A scene's INTERACT records: the entity, the reference, `-` or an id and a path, and the key.
void read_scene(std::istream &in, ObjectNames::Found &found) {
    std::string line, word, id, path, key;
    while (std::getline(in, line)) {
        if (!line.starts_with("INTERACT ")) continue;
        std::istringstream words(line);
        if (!(words >> word >> word >> id) || (id != "-" && !(words >> std::quoted(path))) || !(words >> std::quoted(key))) continue;
        if (!key.empty()) found.keys.insert(key);
    }
}
} // namespace

bool ObjectNames::look(Files &files, const std::vector<std::filesystem::path> &now, void (*read)(std::istream &, Found &)) {
    Files made;
    bool changed = files.size() != now.size();
    for (const auto &path : now) {
        std::error_code ec;
        File file;
        file.time = std::filesystem::last_write_time(path, ec);
        if (!ec) file.size = std::filesystem::file_size(path, ec);
        const auto before = files.find(path);
        if (!ec && before != files.end() && before->second.found.whole && before->second.time == file.time && before->second.size == file.size) {
            made.emplace(path, std::move(before->second));
            continue;
        }
        changed = true;
        std::ifstream in(path, std::ios::binary);
        read(in, file.found);
        file.found.whole = !ec && in.is_open() && !in.bad();
        made.emplace(path, std::move(file));
    }
    files = std::move(made);
    return changed;
}
ObjectNames::Found ObjectNames::together(const Files &files) {
    Found all;
    for (const auto &[path, file] : files) {
        all.actions.insert(file.found.actions.begin(), file.found.actions.end());
        all.states.insert(file.found.states.begin(), file.found.states.end());
        all.values.insert(file.found.values.begin(), file.found.values.end());
        all.keys.insert(file.found.keys.begin(), file.found.keys.end());
        all.whole = all.whole && file.found.whole;
    }
    return all;
}
const ObjectNames::Found &ObjectNames::objects(const assets::AssetDatabase &database) {
    std::vector<std::filesystem::path> now;
    for (const auto &meta : database.assets())
        if (meta.type == assets::AssetType::Object) now.push_back(database.root() / std::filesystem::path(std::u8string(meta.path.begin(), meta.path.end())));
    if (look(object_files_, now, &read_object)) objects_ = together(object_files_);
    return objects_;
}
const ObjectNames::Found &ObjectNames::scenes(const std::filesystem::path &project) {
    std::vector<std::filesystem::path> now;
    for (const auto &scene : runtime::project_scene_files(project)) now.push_back(project / std::filesystem::path(std::u8string(scene.begin(), scene.end())));
    if (look(scene_files_, now, &read_scene)) scenes_ = together(scene_files_);
    return scenes_;
}

scripting::check::ProjectNames script_names(const std::filesystem::path &project, const assets::AssetDatabase *database,
                                            const assets::VirtualFileSystem &names, const gameplay::InputBindings &input,
                                            std::shared_ptr<ObjectNames> objects) {
    scripting::check::ProjectNames made;
    if (database) {
        const auto known = [database, &names](bool scripts_only) {
            return [database, &names, scripts_only] {
                std::vector<std::string> all;
                for (const auto &meta : database->assets())
                    if (!scripts_only || meta.type == assets::AssetType::Script)
                        if (auto name = names.name_of(meta.id)) all.push_back(std::move(*name));
                return all;
            };
        };
        // As require finds one (scripting::package_loader), and as an Asset is looked up: by package name, redirectors followed.
        made.scripts.has = [&names](std::string_view name) {
            const auto found = names.resolve(name);
            return found && found.value().type == assets::AssetType::Script;
        };
        made.scripts.names = known(true);
        made.assets.has = [&names](std::string_view name) { return static_cast<bool>(names.resolve(name)); };
        made.assets.names = known(false);
    }
    if (!project.empty()) {
        // As ScriptWorld::load_scene takes a name, and then the host.
        made.scenes.has = [project](std::string_view name) {
            const auto normalized = assets::normalize_asset_path(name);
            if (!normalized || normalized.value() != name || !name.ends_with(".scene")) return false;
            std::error_code ec;
            return std::filesystem::is_regular_file(project / std::filesystem::path(std::u8string(name.begin(), name.end())), ec);
        };
        made.scenes.names = [project] { return runtime::project_scene_files(project); };
    }
    if (!objects) objects = std::make_shared<ObjectNames>();
    // The files are looked at once for each list made here, at the first name asked for.
    const auto listed = [](auto files, ObjectNames::Words ObjectNames::Found::*words) {
        const auto found = std::make_shared<const ObjectNames::Found *>(nullptr);
        const auto get = [files, found]() -> const ObjectNames::Found & {
            if (!*found) *found = &files();
            return **found;
        };
        return scripting::check::NameList{[get, words](std::string_view name) { return !get().whole || (get().*words).contains(name); },
                                          [get, words] { return std::vector<std::string>((get().*words).begin(), (get().*words).end()); }};
    };
    if (database) {
        const auto files = [objects, database]() -> const ObjectNames::Found & { return objects->objects(*database); };
        made.object_actions = listed(files, &ObjectNames::Found::actions);
        made.object_states = listed(files, &ObjectNames::Found::states);
        made.object_values = listed(files, &ObjectNames::Found::values);
    }
    if (!project.empty()) made.object_keys = listed([objects, project]() -> const ObjectNames::Found & { return objects->scenes(project); }, &ObjectNames::Found::keys);
    // The fixed actions and the two move axes are there whatever the project names (gameplay::InputFrame).
    const auto bindings = gameplay::effective_bindings(input);
    made.actions.has = [bindings](std::string_view name) { return bindings->action_index(name) || gameplay::action_named(name); };
    made.actions.names = [bindings] {
        std::vector<std::string> all(gameplay::action_names.begin(), gameplay::action_names.end());
        for (const auto &action : bindings->actions) all.push_back(action.name);
        return all;
    };
    made.axes.has = [bindings](std::string_view name) { return bindings->axis_index(name) || name == "move_x" || name == "move_y"; };
    made.axes.names = [bindings] {
        std::vector<std::string> all{"move_x", "move_y"};
        for (const auto &axis : bindings->axes) all.push_back(axis.name);
        return all;
    };
    return made;
}

} // namespace engine::package
