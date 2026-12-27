#include <engine/package/script_names.h>
#include <engine/assets/importers.h>
#include <engine/runtime/project_settings.h>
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

scripting::check::ProjectNames script_names(const std::filesystem::path &project, const assets::AssetDatabase *database,
                                            const assets::VirtualFileSystem &names, const gameplay::InputBindings &input) {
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
