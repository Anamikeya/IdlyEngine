#include "EditorUI.hpp"
#include <engine/editor/EditorPrefs.hpp>
#include <engine/remote/png.h>
#include <glm/gtc/quaternion.hpp>
#include <stdexcept>
#include <filesystem>
#include <algorithm>
#include <utility>

namespace engine::editor {
EditorUI::EditorUI(EditorSession &s, renderer::DesktopRenderer &r, GameInput &g, GLFWwindow *w) : session(s), renderer(r), game_input(g), window(w) {
    std::snprintf(scene_path.data(), scene_path.size(), "%s", "Untitled.scene");
    std::snprintf(new_material_name.data(), new_material_name.size(), "%s", "New Material");
    for (auto &info : default_command_table())
        if (const auto added = registry.add(std::move(info)); !added) throw std::runtime_error(added.error().message);
    bind_commands();
    bind_console();
    log("Filament OpenGL initialized. All scene edits use typed commands.");
    if (const auto missing = registry.unbound(); !missing.empty()) throw std::runtime_error("Command with no behavior: " + missing.front());
    session.on_script_texts_changed = [this] { script_debug.follow(session); }; // Before a tick runs the new text.
}
EditorUI::~EditorUI() { session.on_script_texts_changed = {}; }
void EditorUI::spawn(const char *label, Components c, Transform t, EntityId parent) {
    auto r = session.execute(commands::CreateEntity{label, t, parent, 0, std::move(c)}, std::string("Create ") + label);
    if (!r) { log_error(r.error().message); return; }
    session.select(r.value().created.front());
    log(Severity::Success, std::string("Created ") + label, LogLink::entity(r.value().created.front(), label));
}
Transform EditorUI::aimed(Vec3 position, double pitch_degrees, double yaw_degrees) {
    const glm::dquat q(glm::radians(glm::dvec3(pitch_degrees, yaw_degrees, 0)));
    return {position, {q.x, q.y, q.z, q.w}, {1,1,1}};
}
ColliderComponent EditorUI::fitted_collider(BuiltinMesh mesh) {
    ColliderComponent k;
    if (mesh == BuiltinMesh::Sphere) k.shape = ColliderShape::Sphere;
    if (mesh == BuiltinMesh::Plane) { k.half_extents = {0.5, 0.05, 0.5}; k.center = {0, -0.05, 0}; }
    return k;
}
ColliderComponent EditorUI::fitted_collider(const std::optional<MeshComponent> &mesh) {
    if (!mesh) return fitted_collider(BuiltinMesh::Cube);
    if (const auto fitted = session.model_collider(mesh->mesh_asset)) return *fitted;
    return fitted_collider(mesh->mesh_asset.empty() ? mesh->mesh : BuiltinMesh::Cube);
}
Components EditorUI::physical(BuiltinMesh mesh) {
    Components c{MeshComponent{mesh}, {}, {}};
    c.body = RigidBodyComponent{};
    c.colliders = {fitted_collider(mesh)};
    return c;
}
void EditorUI::create_items() {
    for (const auto *id : {"Create.Cube", "Create.Sphere", "Create.Plane", "Create.Empty"}) command_item(id);
    ImGui::Separator();
    for (const auto *id : {"Create.DirectionalLight", "Create.PointLight", "Create.SpotLight", "Create.Camera"}) command_item(id);
    ImGui::Separator();
    for (const auto *id : {"Create.FallingCube", "Create.FallingSphere", "Create.Floor"}) command_item(id);
    ImGui::Separator();
    command_item("Create.ParticleEmitter");
    command_item("Create.PlaceObject");
}
void EditorUI::create_menu() {
    if (!ImGui::BeginPopup("Create")) return;
    create_items();
    ImGui::EndPopup();
}
std::string EditorUI::title() const {
    std::string t = "GameEngine Editor - " + std::filesystem::path(scene_path.data()).filename().string();
    if (session.dirty()) t += '*';
    if (stopped()) return t + " [Stopped at " + session.script_stop_text() + "]";
    if (session.play_state() == editor::PlayState::Playing) t += " [Playing]";
    if (session.play_state() == editor::PlayState::Paused) t += " [Paused]";
    return t;
}
LightComponent EditorUI::point_light() const { return LightComponent{LightType::Point, {1,1,1}, editor::EditorSession::point_light_lumens(session.environment().ev100), 10}; }
void EditorUI::set_scene_path(const std::filesystem::path &path) { std::snprintf(scene_path.data(), scene_path.size(), "%s", path.string().c_str()); }
void EditorUI::load_scene(const std::filesystem::path &file, bool keep_project) {
    const auto project = keep_project ? std::filesystem::path{} : editor::EditorSession::project_of(file);
    std::error_code ec;
    const bool switching = !project.empty() && !std::filesystem::equivalent(project, session.project(), ec);
    if (switching && !report(session.open_project(project), ("Opened the project " + project.generic_string()).c_str())) return;
    announce(session.load(file), switching ? "Scene loaded, with the project it was saved in" : "Scene loaded (undoable)");
}
EntityId EditorUI::start_up(const std::filesystem::path &scene, bool use_project_start) {
    const auto opened = session.open_startup_scene(scene, use_project_start);
    if (!opened.project.empty()) notify(Severity::Success, "Opened the project " + opened.project.generic_string());
    if (opened.problem) log_error(opened.problem->message);
    if (!opened.scene.empty()) {
        set_scene_path(opened.scene);
        notify(Severity::Success, "Opened " + opened.scene.filename().string());
    } else if (!scene.empty())
        set_scene_path(scene); // Not loaded: the field still names the file asked for, as before.
    return opened.cube;
}
void EditorUI::open_sample(bool at_start) {
    if (!report(session.open_project(sample_project), "Opened the Physics Shooter sample project")) return;
    set_scene_path(sample_project / sample_scene);
    if (at_start) {
        // --sample: opened as any start-up scene is (EditorSession::open_startup_scene), with an empty Undo History.
        const auto opened = session.open_startup_scene(sample_project / sample_scene, true, false);
        if (opened.problem) log_error(opened.problem->message);
        else notify(Severity::Success, "Scene loaded. Press Play, then click the view to start.");
    } else
        announce(session.load(scene_path.data()), "Scene loaded. Press Play, then click the view to start.");
    remember_project();
}
void EditorUI::create_project(const std::filesystem::path &folder) {
    std::error_code error;
    std::filesystem::create_directories(folder / "Assets", error);
    if (error) { log_error("Cannot create the project folder: " + error.message()); return; }
    if (!report(session.open_project(folder), "Created an empty project")) return;
    if (!report(session.new_scene(), "New scene")) return;
    set_scene_path(folder / "main.scene");
    announce(session.save(scene_path.data()), "Scene saved");
    remember_project();
}
void EditorUI::open_project(const std::filesystem::path &folder) {
    enter_project(folder);
    if (!launcher_error.empty()) { log_error(launcher_error); launcher_error.clear(); }
}
void EditorUI::perform(Pending action) {
    if (action == Pending::Quit || action == Pending::OpenSample || action == Pending::NewProject || action == Pending::OpenProject || action == Pending::Browser)
        save_project_thumbnail();
    if (action == Pending::Browser) open_launcher();
    if (action == Pending::NewScene && report(session.new_scene(), "New scene"))
        std::snprintf(scene_path.data(), scene_path.size(), "%s", "Untitled.scene");
    if (action == Pending::Load) {
        const auto file = load_target.empty() ? utf8_path(scene_path.data()) : std::exchange(load_target, {});
        set_scene_path(file);
        load_scene(file);
    }
    if (action == Pending::OpenSample) open_sample();
    if (action == Pending::NewProject) create_project(utf8_path(project_path.data()));
    if (action == Pending::OpenProject) open_project(utf8_path(project_path.data()));
    if (action == Pending::Quit) quit = true;
}
void EditorUI::project_dialog() {
    if (std::exchange(project_prompt, false)) ImGui::OpenPopup("Project folder");
    if (!ImGui::BeginPopupModal("Project folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted(project_create ? "Create an empty project in this folder:" : "Open the project in this folder:");
    // The field takes the keyboard at once, and Enter accepts: a dialog with one question should not need the mouse.
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(px(480));
    const bool entered = ImGui::InputText("##project", project_path.data(), project_path.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::BeginDisabled(!project_path[0]);
    if ((ImGui::Button(project_create ? "Create" : "Open") || entered) && project_path[0]) { ImGui::CloseCurrentPopup(); request(project_create ? Pending::NewProject : Pending::OpenProject); }
    ImGui::EndDisabled();
    ImGui::SameLine(); if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
void EditorUI::request(Pending action) {
    if (action == Pending::Quit && playing()) report(session.stop(), "Stopped Play mode; runtime copy discarded");
    if (action != Pending::Quit && playing()) { log_error("Stop Play mode first"); return; }
    if (!session.dirty()) { perform(action); return; }
    pending = action; confirm_requested = true;
}
void EditorUI::confirm() {
    if (confirm_requested) { ImGui::OpenPopup("Unsaved changes"); confirm_requested = false; }
    if (!ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const char *verb = pending == Pending::Quit ? "closing" : pending == Pending::Load ? "loading" : pending == Pending::NewScene ? "starting a new scene"
                     : pending == Pending::Browser ? "leaving for the Project Browser" : "opening another project";
    // The open scene's own file; a new scene that was never saved goes to the toolbar's field, as Save does.
    const std::filesystem::path own = session.document().empty() ? utf8_path(scene_path.data()) : session.document();
    const auto own_text = own.u8string();
    ImGui::Text("The scene has unsaved changes. Save them to '%s' before %s?", reinterpret_cast<const char *>(own_text.c_str()), verb);
    Pending run = Pending::None;
    if (ImGui::Button("Save")) { if (announce(session.save(own), "Scene saved")) run = pending; pending = Pending::None; ImGui::CloseCurrentPopup(); }
    mark("Unsaved.Save");
    ImGui::SameLine(); if (ImGui::Button("Discard changes")) { run = pending; pending = Pending::None; ImGui::CloseCurrentPopup(); }
    mark("Unsaved.Discard");
    ImGui::SameLine(); if (ImGui::Button("Cancel")) { pending = Pending::None; load_target.clear(); ImGui::CloseCurrentPopup(); }
    mark("Unsaved.Cancel");
    ImGui::EndPopup();
    if (run != Pending::None) perform(run);
}
void EditorUI::docking() {
    const ImGuiID dock = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    auto *node = ImGui::DockBuilderGetNode(dock);
    if (std::exchange(layout_reset_requested, false)) {
        // Starts over: every window leaves its dock, and the code below docks it again.
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        node = ImGui::DockBuilderGetNode(dock);
    }
    if (node && !node->IsSplitNode() && node->Windows.empty()) {
        ImGuiID center = dock, left = 0, right = 0, bottom = 0, top = 0;
        ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->Size);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Up, 0.08f, &top, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.19f, &left, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.30f, &right, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.34f, &bottom, &center);
        ImGuiID assets = 0, messages_dock = 0;
        ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Left, 0.68f, &assets, &messages_dock);
        ImGui::DockBuilderDockWindow("Toolbar", top);
        ImGui::DockBuilderDockWindow("Scene Hierarchy", left);
        ImGui::DockBuilderDockWindow("Inspector", right);
        ImGui::DockBuilderDockWindow("Lighting", right);
        ImGui::DockBuilderDockWindow("Material Editor", right);
        ImGui::DockBuilderDockWindow("Effect Editor", right);
        ImGui::DockBuilderDockWindow("Script Debugger", right);
        ImGui::DockBuilderDockWindow("Interactions", right);
        ImGui::DockBuilderDockWindow("###3D Viewport", center);
        ImGui::DockBuilderDockWindow("Asset Browser", assets);
        ImGui::DockBuilderDockWindow("Script Editor", assets);
        ImGui::DockBuilderDockWindow("Message Log", messages_dock);
        ImGui::DockBuilderDockWindow("Console", messages_dock);
        ImGui::DockBuilderFinish(dock);
    }
}
void EditorUI::toolbar() {
    if (!show_toolbar) return;
    // A strip, not a tabbed panel: it has no tab or title of its own while docked.
    ImGuiWindowClass strip;
    strip.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoTabBar;
    ImGui::SetNextWindowClass(&strip);
    if (!begin_panel("Toolbar", "Toolbar", context::global, &show_toolbar, ImGuiWindowFlags_NoScrollbar)) { ImGui::End(); return; }
    const auto state = session.play_state();
    const auto divider = [] { ImGui::SameLine(0, px(10)); ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical); ImGui::SameLine(0, px(10)); };
    command_button("File.NewScene", "New");
    ImGui::SameLine(); command_button("Create.Cube", "+ Cube");
    ImGui::SameLine(); if (tip_button("Create...", "Choose what to add to the scene")) ImGui::OpenPopup("Create");
    mark("Toolbar.Create");
    create_menu();
    divider(); command_button("Edit.Duplicate");
    ImGui::SameLine(); command_button("Edit.Delete");
    ImGui::SameLine(); command_button("Viewport.FocusSelected", "Focus");
    divider(); command_button("Edit.Undo");
    ImGui::SameLine(); command_button("Edit.Redo");
    divider(); command_button("File.Save");
    ImGui::SameLine(); command_button("File.LoadFromPath");
    divider();
    ImGui::BeginDisabled(playing());
    if (tip_button("Project...", "Create or open a project folder")) ImGui::OpenPopup("Project menu");
    ImGui::EndDisabled();
    mark("Toolbar.Project");
    if (ImGui::BeginPopup("Project menu")) {
        command_item("File.OpenSample");
        ImGui::Separator();
        command_item("File.NewProject");
        command_item("File.OpenProject");
        ImGui::EndPopup();
    }
    divider();
    // Play is green while editing, and Stop red while a run can be stopped: the two that change what the editor is doing.
    ImGui::PushStyleColor(ImGuiCol_Button, state == PlayState::Editing ? ImVec4{0.16f, 0.42f, 0.24f, 1} : ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, state == PlayState::Editing ? ImVec4{0.20f, 0.54f, 0.30f, 1} : ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    if (stopped()) command_button("Play.Resume", "Continue");
    else command_button(state == PlayState::Playing ? "Play.Pause" : state == PlayState::Paused ? "Play.Resume" : "Play.Play");
    ImGui::PopStyleColor(2);
    if (state == PlayState::Editing) { ImGui::SameLine(); command_button("Play.Simulate"); }
    else { ImGui::SameLine(); command_button("Play.Eject", session.ejected() ? "Possess" : "Eject"); }
    ImGui::SameLine(); command_button("Play.Step");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, playing() ? ImVec4{0.52f, 0.18f, 0.17f, 1} : ImGui::GetStyleColorVec4(ImGuiCol_Button));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, playing() ? ImVec4{0.66f, 0.23f, 0.21f, 1} : ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
    command_button("Play.Stop");
    ImGui::PopStyleColor(2);
    ImGui::SameLine(0, px(14)); ImGui::AlignTextToFramePadding();
    if (playing()) {
        const std::string stop = stopped() ? "STOPPED at " + session.script_stop_text() : std::string();
        const char *what = stopped() ? stop.c_str() : state == PlayState::Paused ? "PAUSED" : session.simulating() ? "SIMULATING" : session.ejected() ? "EJECTED" : "PLAYING";
        ImGui::TextColored({0.45f, 0.85f, 0.45f, 1}, "%s  tick %llu", what, static_cast<unsigned long long>(session.runtime_ticks()));
    }
    else ImGui::TextDisabled("Revision %llu%s", static_cast<unsigned long long>(session.commands().revision()), session.dirty() ? "  (unsaved)" : "");
    // Second row: the scene's file, with the room the window has left after the gizmo's choices.
    ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Scene"); ImGui::SameLine();
    const float after = px(110) + px(100) + ImGui::GetFrameHeight() + ImGui::CalcTextSize("Colliders").x + ImGui::GetStyle().ItemSpacing.x * 4 + px(24);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x - after, px(160), px(640)));
    ImGui::InputText("##Scene file", scene_path.data(), scene_path.size());
    ImGui::SetItemTooltip("The file Save writes and Load reads");
    mark("Toolbar.ScenePath");
    divider(); ImGui::SetNextItemWidth(px(110)); ImGui::Combo("##operation", &operation, "Move\0Rotate\0Scale\0");
    ImGui::SameLine(); ImGui::SetNextItemWidth(px(100)); ImGui::Combo("##coordinates", &coordinates, "Local\0World\0");
    ImGui::SameLine(); command_checkbox("Viewport.ToggleColliders", "Colliders");
    ImGui::End();
}
// What scripts got wrong, with a toast, and what they printed, to the Message Log; each links to its line in the Script
// Editor. Errors also stay as markers there until the script is saved.
void EditorUI::report_scripts() {
    const auto link_to = [this](const std::string &script, int line) {
        const auto found = script.empty() ? Result<assets::PackageResolution>(fail(ErrorCode::NotFound, "")) : session.resolve_package(script);
        if (!found) return LogLink{};
        return LogLink::script(found.value().id.value, line > 0 ? script + ":" + std::to_string(line) : script, line);
    };
    for (auto &error : session.take_script_errors()) {
        std::string text = error.message;
        if (!error.callback.empty()) text += "  (in " + error.callback + ")";
        notify(Severity::Error, std::move(text), link_to(error.script, error.line));
        auto &kept = script_problems[error.script];
        kept.push_back(std::move(error));
        if (kept.size() > 8) kept.erase(kept.begin());
        script_edit.markers_stale = true;
    }
    for (const auto &line : session.take_script_output())
        log(line.warning ? Severity::Warning : Severity::Info, line.text, link_to(line.script, line.line));
}
void EditorUI::duplicate_selection() { if (session.selection()) report(session.duplicate_selection(), session.selected().instances().empty() ? "Duplicated entity subtree" : "Duplicated"); }
void EditorUI::delete_selection() { if (session.selection()) report(session.delete_selection(), session.selected().instances().empty() ? "Deleted entity subtree" : "Deleted"); }
void EditorUI::draw() {
    ui_map.begin_frame();
    if (launcher_open) {
        // The Project Browser has the window to itself; nothing else is drawn or takes keys.
        launcher();
        toast_windows();
        ui_map.flush();
        return;
    }
    hovered_context = {}; focused_context = {};
    // Claimed, so that releasing Alt after Alt+drag does not move the keyboard to the menu bar.
    if (ImGui::GetIO().KeyAlt) ImGui::SetKeyOwner(ImGuiMod_Alt, ImGui::GetID("##alt-for-viewport"));
    // The keys that finish a rebinding this frame must not also run a command.
    const bool rebinding_at_frame_start = !rebind_command.empty();
    for (const auto &file : std::exchange(dropped_files, {})) import_file(file);
    finish_imports();
    finish_package();
    report_scripts();
    // Limits reached with nothing else to show for it (the oldest undo step dropped, the horde full, slow motion...).
    for (auto &warning : session.take_warnings()) notify(Severity::Warning, std::move(warning));
    // An undone or redone scene open points the session back at the other file; Save must write there too.
    if (session.document() != shown_document) {
        shown_document = session.document();
        if (!shown_document.empty()) set_scene_path(shown_document);
    }
    watch_breakpoints();
    main_menu();
    // Before the viewport: it extracts the frame, whose handles must be those of the latest import or reload.
    // Each panel's time, for the perf log (Milestone 12, slice 0); the viewport's holds the frame it extracts.
    const auto timed = [this](std::string_view panel, auto &&draw_panel) {
        const auto began = std::chrono::steady_clock::now();
        draw_panel();
        panel_time[panel] += std::chrono::steady_clock::now() - began;
    };
    ++frames_timed;
    docking(); toolbar();
    timed("hierarchy", [this] { hierarchy(); });
    lighting(); material_editor(); effect_editor(); animation_panel(); horde_panel();
    timed("interactions", [this] { interactions_panel(); });
    place_object_dialog();
    timed("inspector", [this] { inspector(); });
    timed("asset_browser", [this] { assets(); });
    timed("script_editor", [this] { script_editor(); });
    if (show_debugger) timed("script_debugger", [this] { script_debug_panel(); });
    if (show_script_profile) timed("script_performance", [this] { script_profile_panel(); });
    timed("viewport", [this] { viewport(); });
    console_panel();
    message_log_panel();
    timed("picker", [this] { picker_window(); }); // Quick Open and the command palette.
    timed("history", [this] { history_panel(); });
    shortcuts_panel();
    project_settings_panel();
    confirm();
    project_dialog();
    scene_dialogs();
    package_dialog();
    layout_dialog();
    breakpoint_menu();
    toast_windows();
    cheat_sheet_overlay();
    if (const auto link = std::exchange(link_clicked, std::nullopt)) open_link(*link);
    route_shortcuts(rebinding_at_frame_start);
    ui_map.flush();
}
namespace {
// What the MCP tools read from the window: the Message Log, the commands, whether the user is busy.
struct UiRemoteHost final : RemoteHost {
    EditorUI &ui;
    explicit UiRemoteHost(EditorUI &u) : ui(u) {}
    const MessageLog *messages() const override { return &ui.messages; }
    const CommandRegistry *registry() const override { return &ui.registry; }
    bool busy() const override { return ui.busy_for_mcp(); }
    void log(Severity severity, std::string text, LogLink link) override { ui.log(severity, std::move(text), std::move(link)); }
    void document_changed(const std::filesystem::path &file) override { ui.set_scene_path(file); }
    void stop_logged() override { ui.stops_logged = ui.session.script_stops(); }
    std::string unsaved_script() const override { return ui.script_unsaved() ? ui.script_label(ui.script_edit.id) : std::string(); }
    std::optional<DrawnMemory> drawn_memory() const override {
        return DrawnMemory{ui.renderer.stats(), ui.renderer.largest_assets(ui.session.resources(), player::max_largest_assets), ui.renderer.texture_formats()};
    }
    // The viewport's own offscreen target, drawn again and read: no window pixels, so it works for a hidden window too.
    Result<std::vector<std::uint8_t>> capture_viewport(std::uint32_t max_width, bool with_ui) override { return with_ui ? window_part(max_width) : scene_pixels(max_width); }
    Result<std::vector<std::uint8_t>> capture_scene(std::uint32_t max_width) override {
        const auto [width, height] = ui.renderer.viewport_extent();
        if (width == 0 || height == 0) return fail(ErrorCode::InvalidState, "The viewport has not been drawn yet");
        const auto flags = ui.session.view_flags;
        ui.session.view_flags.outlines = false;
        const auto frame = ui.session.frame(double(width) / height);
        ui.session.view_flags = flags;
        if (!frame) return fail(ErrorCode::InvalidState, frame.error().message);
        int across = 0, down = 0;
        glfwGetFramebufferSize(ui.window, &across, &down);
        if (across <= 0 || down <= 0) return fail(ErrorCode::InvalidState, "The editor's window is minimized, so it draws nothing");
        // The next frame draws the editor's own view again.
        bool drawn = false;
        for (int attempt = 0; attempt < 100 && !drawn; ++attempt) drawn = ui.renderer.render(*frame.value(), ui.session.resources(), ImGui::GetDrawData(), unsigned(across), unsigned(down));
        if (!drawn) return fail(ErrorCode::InvalidState, "The graphics card is behind; try again");
        return scene_pixels(max_width);
    }

private:
    static std::vector<std::uint8_t> read(const std::function<std::vector<std::uint8_t>()> &pixels) {
        std::vector<std::uint8_t> out;
        for (int attempt = 0; attempt < 100 && out.empty(); ++attempt) out = pixels(); // Empty while the GPU is behind.
        for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255; // The target's alpha is what the passes left.
        return out;
    }
    static Result<std::vector<std::uint8_t>> as_png(const std::vector<std::uint8_t> &pixels, std::uint32_t width, std::uint32_t height, std::uint32_t max_width) {
        if (pixels.empty() || pixels.size() != std::size_t(width) * height * 4) return fail(ErrorCode::InvalidState, "The viewport could not be read back; try again");
        std::uint32_t w = 0, h = 0;
        const auto shrunk = shrink_rgba(pixels, width, height, max_width, w, h);
        return remote::encode_png(shrunk, w, h);
    }
    // The viewport's own offscreen target, drawn again and read: no window pixels, so it works for a hidden window too.
    Result<std::vector<std::uint8_t>> scene_pixels(std::uint32_t max_width) const {
        const auto [width, height] = ui.renderer.viewport_extent();
        if (width == 0 || height == 0) return fail(ErrorCode::InvalidState, "The viewport has not been drawn yet");
        return as_png(read([this] { return ui.renderer.readback_viewport(); }), width, height, max_width);
    }
    // The window as its last frame drew it, into a target of its own, and of that the viewport.
    Result<std::vector<std::uint8_t>> window_part(std::uint32_t max_width) const {
        int across = 0, down = 0;
        glfwGetFramebufferSize(ui.window, &across, &down);
        const auto scale = ImGui::GetIO().DisplayFramebufferScale;
        const int left = std::clamp(int(std::lround((ui.viewport_center.x - ui.viewport_size.x / 2) * scale.x)), 0, std::max(across, 0));
        const int top = std::clamp(int(std::lround((ui.viewport_center.y - ui.viewport_size.y / 2) * scale.y)), 0, std::max(down, 0));
        const int wide = std::min(int(std::lround(ui.viewport_size.x * scale.x)), across - left), high = std::min(int(std::lround(ui.viewport_size.y * scale.y)), down - top);
        if (wide <= 0 || high <= 0) return fail(ErrorCode::InvalidState, "The viewport is not to be seen in the editor's window");
        const auto window = read([&] { return ui.renderer.readback_with_ui(unsigned(across), unsigned(down)); });
        if (window.size() != std::size_t(across) * std::size_t(down) * 4) return fail(ErrorCode::InvalidState, "The viewport could not be read back; try again");
        std::vector<std::uint8_t> part(std::size_t(wide) * std::size_t(high) * 4);
        for (int y = 0; y < high; ++y) std::copy_n(window.data() + (std::size_t(top + y) * std::size_t(across) + std::size_t(left)) * 4, std::size_t(wide) * 4, part.data() + std::size_t(y) * std::size_t(wide) * 4);
        return as_png(part, std::uint32_t(wide), std::uint32_t(high), max_width);
    }
};
} // namespace
void EditorUI::set_mcp(bool on) {
    if (!mcp) {
        if (!on) return;
        mcp_host = std::make_unique<UiRemoteHost>(*this);
        mcp = std::make_unique<McpControl>(session, *mcp_host, [this](Severity severity, std::string text) {
            if (severity == Severity::Error) log_error(std::move(text));
            else log(severity, std::move(text));
        });
        // The pipe's thread wakes the loop, which may be waiting for events, so a call runs at once.
        mcp->set_wake([] { glfwPostEmptyEvent(); });
        mcp->discovery_folder = mcp_folder;
    }
    mcp->set(on);
}
bool EditorUI::busy_for_mcp() const {
    return last_block.any() || popup_before_frame || session.in_transaction() || session.dragging() || details_transaction || launcher_open || pending != Pending::None;
}
void EditorUI::pump_mcp() {
    if (mcp) mcp->pump();
}
} // namespace engine::editor
