// Interactive objects in the editor's windows (Milestone 14, slice 5a; plan 2.9): the Interactions panel, an object's points in the
// viewport and their gizmo, Place Object, and the Inspector's Interactive Object section. What they show is made without a window
// by InteractionView, and what they change goes through EditorSession.
#include "EditorUI.hpp"

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace engine::editor {
namespace {
const ImVec4 amber{0.95f, 0.75f, 0.3f, 1};
ImU32 color_of(SpotMarker::Kind kind, int alpha) {
    switch (kind) {
    case SpotMarker::Kind::Stand: return IM_COL32(105, 215, 130, alpha);
    case SpotMarker::Kind::Body: return IM_COL32(110, 190, 255, alpha);
    case SpotMarker::Kind::Hand: return IM_COL32(255, 160, 80, alpha);
    case SpotMarker::Kind::Look: return IM_COL32(225, 215, 110, alpha);
    case SpotMarker::Kind::Place: return IM_COL32(205, 145, 255, alpha);
    default: return IM_COL32(170, 170, 170, alpha);
    }
}
void warning(const std::string &text) {
    ImGui::PushStyleColor(ImGuiCol_Text, amber);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}
void quiet(const std::string &text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}
std::string file_of(const std::string &path) { return path.substr(path.rfind('/') + 1); }
std::string field(std::string text) {
    std::ranges::replace(text, ' ', '|');
    return text.empty() ? "-" : text;
}
} // namespace

// ---- The panel ----
void EditorUI::preview_controls() {
    const auto *preview = interactions.shown_preview();
    if (!preview) return;
    const auto row = std::ranges::find(interactions.actions(), preview->action, &InteractionView::Row::id);
    ImGui::SeparatorText(("Preview: " + (row == interactions.actions().end() ? preview->action : row->title)).c_str());
    if (preview->frames.empty()) {
        warning("It cannot be done here. " + preview->problem);
        if (tip_button("Close Preview", "Show the scene as it is again")) interactions.stop_preview(session);
        mark("Interactions.Close");
        return;
    }
    if (tip_button(interactions.running() ? "Stop" : "Run", "Play it from here at its own speed")) interactions.run(!interactions.running());
    mark("Interactions.Run");
    ImGui::SameLine();
    int tick = int(interactions.time());
    char shown[64];
    std::snprintf(shown, sizeof shown, "%.2f s", tick / 60.0);
    const float close = ImGui::CalcTextSize("Close Preview").x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(std::max(px(60), ImGui::GetContentRegionAvail().x - close));
    if (ImGui::SliderInt("##time", &tick, 0, int(preview->frames.size()) - 1, shown)) interactions.set_time(std::size_t(std::max(tick, 0)));
    ImGui::SetItemTooltip("Drag to see any moment of it");
    mark("Interactions.Time");
    ImGui::SameLine();
    if (tip_button("Close Preview", "Show the scene as it is again")) { interactions.stop_preview(session); return; }
    mark("Interactions.Close");
    // Its steps, to go to.
    const float edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const auto now = interactions.phase();
    for (std::size_t i = 0; i < preview->phases.size(); ++i) {
        const auto &phase = preview->phases[i];
        if (i) {
            ImGui::SameLine();
            if (ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize(phase.name.c_str()).x + ImGui::GetStyle().FramePadding.x * 2 > edge) ImGui::NewLine();
        }
        const bool here = phase.from <= interactions.time() && (i + 1 == preview->phases.size() || preview->phases[i + 1].from > interactions.time());
        if (here) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        ImGui::PushID(int(i));
        if (ImGui::SmallButton(phase.name.c_str())) interactions.set_time(phase.from);
        ImGui::PopID();
        if (here) ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Go to where this begins");
        mark("Interactions.Phase." + std::to_string(i));
    }
    if (!preview->note.empty()) quiet(preview->note);
}

void EditorUI::make_interactive(EntityId id) {
    struct Kind { ObjectStarter starter; const char *label, *what; };
    static constexpr Kind kinds[] = {
        {ObjectStarter::Seat, "Something to Sit On", "A chair, a sofa, a bed's edge. Its front is the blue Z axis: people sit facing that way."},
        {ObjectStarter::Carry, "Something to Carry", "A book, a cup: it is taken into the hand and put down again."},
        {ObjectStarter::Switch, "A Switch", "Something pressed or turned that is then on or off. Other objects can follow it."},
    };
    ImGui::TextWrapped("Make '%s':", session.scene().inspect(id)->name.c_str());
    for (const auto &kind : kinds) {
        if (tip_button(kind.label, kind.what) && report(session.make_object(id, kind.starter), "Made interactive: drag its points in the view to fit them")) interactions.select_spot(std::nullopt);
        mark(std::string("Interactions.Make.") + (kind.starter == ObjectStarter::Seat ? "Seat" : kind.starter == ObjectStarter::Carry ? "Carry" : "Switch"));
    }
    quiet("Its points are placed by the model's size, in a new object file. Then drag them in the view until the preview looks right.");
}

void EditorUI::interactions_panel() {
    if (!show_interactions) return;
    // A layout from before this panel has no place for it.
    if (const auto *beside = ImGui::FindWindowByName("Inspector"); beside && beside->DockId) ImGui::SetNextWindowDockID(beside->DockId, ImGuiCond_FirstUseEver);
    if (std::exchange(focus_interactions, false)) ImGui::SetNextWindowFocus();
    if (!begin_panel("Interactions", "Interactions", context::details, &show_interactions)) { ImGui::End(); return; }
    const EntityId id = interactions.object();
    const auto record = id ? session.scene().inspect(id) : std::nullopt;
    if (!record || !record->components.interact) {
        // ---- Nothing selected that has any: the scene's ----
        const auto selected = session.selection();
        if (selected && !playing()) {
            make_interactive(selected);
            ImGui::Spacing();
        }
        ImGui::SeparatorText("In this scene");
        std::size_t shown = 0;
        for (const auto each : session.scene().with<InteractComponent>()) {
            const auto view = session.scene().view(each);
            const auto wrong = std::ranges::count(interactions.findings(), each, &gameplay::InteractionProblem::entity);
            ++shown;
            if (ImGui::Selectable((std::string(view->name()) + "##object-" + std::to_string(each)).c_str(), false)) session.select(each);
            if (ui_map.enabled()) mark("Interactions.Object." + std::string(view->name()));
            ImGui::SameLine();
            ImGui::TextDisabled("%s", file_of(view->get<InteractComponent>()->object.path).c_str());
            if (wrong) { ImGui::SameLine(); ImGui::TextColored(amber, "%d to mend", int(wrong)); }
        }
        if (!shown) quiet("None yet. Select a model to make it something to sit on, to carry or to switch, or place an object from its file.");
        command_button("Create.PlaceObject", "Place Object...");
        mark("Interactions.Place");
        for (const auto &f : interactions.findings())
            if (!f.entity) warning(f.what);
        ImGui::End();
        return;
    }
    const auto &interact = *record->components.interact;
    const auto data = session.object_data(id);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", record->name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", interact.object.empty() ? "no object file" : file_of(interact.object.path).c_str());
    ImGui::SetItemTooltip("What is said here is in the object file. Every object that names it changes with it, in every scene.");
    if (!interact.object.empty()) {
        const float width = ImGui::CalcTextSize("Open File").x + ImGui::GetStyle().FramePadding.x * 2;
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - width);
        if (tip_button("Open File", "Open the object file as text in the Script Editor")) open_script(assets::AssetId{interact.object.id});
        mark("Interactions.OpenFile");
    }
    if (!interactions.file_problem().empty()) warning(interactions.file_problem());
    if (interact.object.empty() && !playing()) make_interactive(id);
    if (data && data->character) quiet("A character: its file says where its hands and joints are and how it reaches. Select an object to see what this character can do with it.");
    for (const auto &problem : interactions.problems()) warning("To mend: " + problem);
    preview_controls();
    // ---- Actions ----
    if (!interactions.actions().empty()) ImGui::SeparatorText("What one can do with it");
    const float button = ImGui::CalcTextSize("Preview").x + ImGui::GetStyle().FramePadding.x * 2;
    std::string asked; // The list is made again by it.
    for (const auto &action : interactions.actions()) {
        ImGui::PushID(action.id.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::BulletText("%s", action.title.c_str());
        ImGui::SetItemTooltip("In the file: action %s", action.id.c_str());
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - button);
        ImGui::BeginDisabled(playing());
        if (tip_button("Preview", playing() ? "Stop the game to preview" : "Show the character doing it, here in the scene, without Play")) asked = action.id;
        ImGui::EndDisabled();
        mark("Interactions.Preview." + action.id);
        ImGui::Indent();
        quiet(action.text);
        for (const auto &problem : action.problems) warning("To mend: " + problem);
        ImGui::Unindent();
        ImGui::PopID();
    }
    // ---- Points ----
    if (!interactions.markers().empty()) {
        ImGui::SeparatorText("Its points");
        quiet(interactions.selected_spot() ? "Drag its arrows in the view, or the square between two of them. W moves it, E turns it, Ctrl+Z puts it back (after Stop, while the game runs). A click beside it lets it go." : "Click one here or in the view, then drag it there.");
    }
    if (!interactions.markers().empty() && ImGui::BeginTable("##points", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("##color", ImGuiTableColumnFlags_WidthFixed, ImGui::GetTextLineHeight());
        ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("##meaning", ImGuiTableColumnFlags_WidthStretch);
        std::optional<SpotRef> chosen;
        for (const auto &m : interactions.markers()) {
            ImGui::PushID((m.spot.place ? "place-" + m.spot.name : m.spot.name).c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const auto at = ImGui::GetCursorScreenPos();
            const float r = ImGui::GetTextLineHeight() / 2;
            ImGui::GetWindowDrawList()->AddCircleFilled({at.x + r, at.y + r}, r * 0.7f, color_of(m.kind, 255));
            ImGui::Dummy({r * 2, r * 2});
            ImGui::TableNextColumn();
            if (ImGui::Selectable(m.spot.name.c_str(), interactions.selected_spot() == m.spot, ImGuiSelectableFlags_SpanAllColumns)) chosen = m.spot;
            mark("Interactions.Point." + m.spot.name);
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", m.text.c_str());
            for (const auto &problem : interactions.problems_of(m)) warning("To mend: " + problem);
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (chosen) interactions.select_spot(chosen);
    }
    if (!asked.empty()) interactions.preview(session, asked);
    ImGui::End();
}

// ---- In the picture ----
std::optional<SpotRef> EditorUI::spot_overlay(ImVec2 origin, ImVec2 size) {
    std::optional<SpotRef> hovered;
    if (!show_markers || interactions.markers().empty()) return hovered;
    auto *draw = ImGui::GetWindowDrawList();
    const auto mouse = ImGui::GetIO().MousePos;
    const bool inside = ImGui::IsWindowHovered();
    float nearest = px(12);
    struct Named { ImVec2 at; const SpotMarker *marker; };
    std::vector<Named> names;
    for (const auto &m : interactions.markers()) {
        const bool chosen = interactions.selected_spot() == m.spot;
        const ImU32 color = color_of(m.kind, chosen ? 255 : 190);
        for (const auto &[a, b] : m.lines) {
            const auto from = project({a.x, a.y, a.z}, origin, size), to = project({b.x, b.y, b.z}, origin, size);
            if (!from || !to) continue;
            draw->AddLine(*from, *to, IM_COL32(0, 0, 0, chosen ? 150 : 90), px(chosen ? 4.5f : 3.5f)); // Readable over any wall.
            draw->AddLine(*from, *to, color, px(chosen ? 2.5f : 1.5f));
        }
        const auto &w = m.world.matrix;
        const auto at = project({w[12], w[13], w[14]}, origin, size);
        if (!at) continue;
        draw->AddCircleFilled(*at, px(6), IM_COL32(0, 0, 0, 170));
        draw->AddCircleFilled(*at, px(4.5f), color);
        if (chosen) draw->AddCircle(*at, px(9), IM_COL32(255, 255, 255, 255), 0, px(2));
        if (ui_map.enabled()) ui_map.mark("Spot." + m.spot.name, {at->x - 1, at->y - 1}, {at->x + 1, at->y + 1});
        names.push_back({*at, &m});
        if (const float away = std::hypot(mouse.x - at->x, mouse.y - at->y); inside && away < nearest) {
            nearest = away;
            hovered = m.spot;
        }
    }
    // Names last, over all lines, each moved down until it covers no other.
    std::ranges::sort(names, {}, [](const Named &n) { return n.at.y; });
    std::vector<ImRect> taken;
    for (const auto &n : names) {
        const bool chosen = interactions.selected_spot() == n.marker->spot;
        const std::string text = n.marker->spot.name + ": " + n.marker->label;
        const auto extent = ImGui::CalcTextSize(text.c_str());
        ImRect box({n.at.x + px(10), n.at.y - extent.y / 2 - px(1)}, {n.at.x + px(18) + extent.x, n.at.y + extent.y / 2 + px(1)});
        for (std::size_t i = 0; i < taken.size(); ++i)
            if (taken[i].Overlaps(box)) {
                box.Translate({0, taken[i].Max.y - box.Min.y + px(1)});
                i = std::size_t(-1); // Again from the first.
            }
        taken.push_back(box);
        draw->AddRectFilled(box.Min, box.Max, IM_COL32(10, 14, 20, chosen ? 230 : 165), px(3));
        draw->AddText({box.Min.x + px(4), box.Min.y + px(1)}, chosen ? IM_COL32(255, 255, 255, 255) : color_of(n.marker->kind, 255), text.c_str());
    }
    if (hovered && !gizmo_active)
        for (const auto &m : interactions.markers())
            if (m.spot == *hovered) ImGui::SetTooltip("%s", m.text.c_str());
    return hovered;
}

bool EditorUI::spot_gizmo(ImVec2 origin, ImVec2 size) {
    const auto &spot = interactions.selected_spot();
    const auto world = spot ? session.spot_world(*spot) : std::nullopt;
    if (!world || possessed() || game_view || stopped()) {
        if (spot_dragged) {
            session.cancel_spot_drag();
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            spot_dragged = gizmo_active = false;
        }
        return false;
    }
    if (gizmo_active && !spot_dragged) return false; // The entity is on its way.
    if (ui_map.enabled())
        if (const auto center = project({world->matrix[12], world->matrix[13], world->matrix[14]}, origin, size))
            ui_map.mark("Gizmo.Center", {center->x - 1, center->y - 1}, {center->x + 1, center->y + 1});
    float view[16], projection[16];
    gizmo_camera(view, projection);
    if (!gizmo_active)
        for (int i = 0; i < 16; ++i) gizmo_matrix[i] = float(world->matrix[i]);
    float before[16];
    std::copy_n(gizmo_matrix, 16, before);
    const auto marker = std::ranges::find(interactions.markers(), *spot, &SpotMarker::spot);
    const bool upright = marker != interactions.markers().end() && (marker->kind == SpotMarker::Kind::Stand || marker->kind == SpotMarker::Kind::Body);
    const bool flat = upright && marker->kind == SpotMarker::Kind::Stand; // It is on the floor wherever it is.
    const bool turns = operation == 1; // A point has no scale: it is moved then.
    const auto step = float(turns ? snap.rotation_step : snap.grid_size);
    const float steps[3] = {step, step, step};
    const bool changed = ImGuizmo::Manipulate(view, projection, !turns ? (flat ? ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Z : ImGuizmo::TRANSLATE) : upright ? ImGuizmo::ROTATE_Y : ImGuizmo::ROTATE, coordinates == 0 ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                                              gizmo_matrix, nullptr, (turns ? snap.rotation : snap.grid) ? steps : nullptr);
    const bool using_now = ImGuizmo::IsUsing();
    if (using_now && !gizmo_active) {
        std::copy_n(before, 16, gizmo_start.begin());
        gizmo_start_world = *world;
        gizmo_cancelled = false;
        drag_error.clear();
        spot_dragged = true;
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        if (const auto begun = session.begin_spot_drag(*spot); !begun) log_error(begun.error().message);
    }
    if (using_now && session.dragging_spot() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        gizmo_cancelled = true;
        session.cancel_spot_drag();
        log("Drag cancelled");
    }
    if (gizmo_cancelled) std::copy_n(gizmo_start.begin(), 16, gizmo_matrix);
    if (using_now && changed && session.dragging_spot()) {
        // From where it began, in the precision it has: a point is known to the millimetre far from the world's middle too.
        const auto delta = glm::make_mat4(gizmo_matrix) * glm::inverse(glm::make_mat4(gizmo_start.data()));
        WorldTransform moved;
        const glm::dmat4 to = glm::dmat4(delta) * glm::make_mat4(gizmo_start_world.matrix.data());
        std::copy_n(glm::value_ptr(to), 16, moved.matrix.begin());
        for (int axis = 0; axis < 3; ++axis) moved.matrix[std::size_t(12 + axis)] = gizmo_start_world.matrix[std::size_t(12 + axis)] + double(gizmo_matrix[12 + axis]) - double(gizmo_start[std::size_t(12 + axis)]);
        if (const auto updated = session.update_spot_drag(moved); !updated) drag_error = updated.error().message;
    }
    if (gizmo_active && !using_now) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        if (session.dragging_spot()) {
            const auto ended = session.end_spot_drag();
            if (!drag_error.empty()) log_error(drag_error);
            else report(ended, ("Point '" + spot->name + "' saved in its object file. Ctrl+Z puts it back" + (session.play_session() ? " after Stop" : "")).c_str());
        }
        spot_dragged = false;
    }
    gizmo_active = using_now;
    return true;
}

// ---- Place Object ----
void EditorUI::place_object_dialog() {
    if (std::exchange(place_object_prompt, false)) ImGui::OpenPopup("Place Object");
    ImGui::SetNextWindowSize({px(420), 0});
    if (!ImGui::BeginPopupModal("Place Object", nullptr, ImGuiWindowFlags_NoResize)) return;
    ImGui::TextWrapped("An object file says what one thing is and what can be done with it. Choose one to put into the scene.");
    assets::AssetId chosen;
    bool any = false;
    if (ImGui::BeginChild("##files", {0, px(220)}, ImGuiChildFlags_Borders)) {
        for (const auto &meta : session.assets()) {
            if (meta.type != assets::AssetType::Object) continue;
            const auto data = session.object_data(AssetRef{meta.id.value, meta.path});
            if (data && data->character) continue;
            any = true;
            ImGui::BeginDisabled(!data);
            if (ImGui::Selectable(((data ? data->name : meta.path) + "##" + meta.path).c_str(), selected_asset == meta.id)) chosen = meta.id;
            ImGui::EndDisabled();
            mark("PlaceObject." + meta.path);
            ImGui::SameLine();
            ImGui::TextDisabled("%s", data ? meta.path.c_str() : "its file has a mistake");
        }
        if (!any) ImGui::TextWrapped("The project has none yet. Put a model into the scene, select it, and make it one in the Interactions panel.");
    }
    ImGui::EndChild();
    if (!chosen.is_null()) {
        const auto point = frame ? session.ray_hit(*frame, 0, 0) : std::nullopt; // What the view looks at.
        if (report(session.place_asset_at(chosen, point.value_or(Vec3{})), "Object placed")) {
            const auto data = session.object_data(session.selection());
            if (data && std::ranges::none_of(data->parts, [](const assets::ObjectPart &p) { return !p.model.empty(); }))
                notify(Severity::Warning, "The file of '" + data->name + "' names no model, so there is nothing to see yet: put its model under the new entity");
            show_interactions = focus_interactions = true;
        }
        ImGui::CloseCurrentPopup();
    }
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    mark("PlaceObject.Cancel");
    ImGui::EndPopup();
}

// ---- The Inspector's section ----
void EditorUI::interact_section() {
    if (!std::ranges::all_of(details_targets, [](const EntityRecord &r) { return r.components.interact.has_value(); })) return;
    const auto &primary = details_targets.back();
    const auto &component = *primary.components.interact;
    const bool same = std::ranges::all_of(details_targets, [&](const EntityRecord &r) { return r.components.interact->object == component.object; });
    if (details_search[0] || details_only_modified) {
        std::string wanted(details_search.data()), all = "interactive object file key state " + component.key + " " + component.object.path;
        std::ranges::transform(wanted, wanted.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        std::ranges::transform(all, all.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (all.find(wanted) == std::string::npos) return;
    }
    ImGui::PushID("InteractiveObject");
    const std::string key = "details.open.InteractiveObject";
    ImGui::SetNextItemOpen(settings.flag(key, true), ImGuiCond_Once);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4{0.200f, 0.212f, 0.240f, 1});
    const bool open = ImGui::TreeNodeEx("Interactive Object", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_NoTreePushOnOpen);
    ImGui::PopStyleColor();
    if (ImGui::IsItemToggledOpen()) { settings.set(key, open); save_settings(); }
    ImGui::SetItemTooltip("What a person in the game can do with it, by an object file (.object) that many objects can share");
    mark("Header.InteractiveObject");
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize("Remove").x - ImGui::GetStyle().FramePadding.x * 2);
    if (tip_small_button("Remove", "Take this component off everything selected. The object file stays")) {
        std::vector<commands::Command> edits;
        for (const auto &record : details_targets) edits.emplace_back(commands::SetInteract{record.id, std::nullopt});
        details_apply("Remove Interactive Object", std::move(edits));
    }
    mark("Remove.InteractiveObject");
    if (!open) { ImGui::PopID(); return; }
    const auto apply = [&](const std::string &label, const std::function<void(InteractComponent &)> &change) {
        std::vector<commands::Command> edits;
        for (const auto &record : details_targets) {
            auto interact = *record.components.interact;
            change(interact);
            if (interact != *record.components.interact) edits.emplace_back(commands::SetInteract{record.id, std::move(interact)});
        }
        details_apply(label, std::move(edits));
    };
    const auto data = same ? session.object_data(primary.id) : nullptr;
    const auto name_cell = [&](const std::string &name, const char *tip) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Indent(ImGui::GetFrameHeight() * 0.7f);
        ImGui::TextUnformatted(name.c_str());
        ImGui::Unindent(ImGui::GetFrameHeight() * 0.7f);
        ImGui::SetItemTooltip("%s", tip);
        ImGui::TableNextColumn();
    };
    if (ImGui::BeginTable("##rows", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch, 0.42f);
        ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 0.58f);
        name_cell("Object File", "Says what this kind of thing is: its states, its points and what can be done with it");
        ImGui::PushID("##asset");
        AssetRef chosen = component.object;
        if (asset_field("object", chosen, !same)) {
            const bool alone = details_targets.size() == 1 && !chosen.empty();
            if (alone) report(session.assign_object(primary.id, assets::AssetId{chosen.id}), "Object file given");
            else apply("Assign Object File", [&](InteractComponent &c) { c.object = chosen; });
        }
        ImGui::PopID();
        mark("Details.InteractiveObject.File");
        if (details_targets.size() == 1 && !(data && data->character)) {
            name_cell("Key", "Its own name in this scene, for saved games, scripts and links. Letters, digits and _, and no other object has it. Empty: nothing about it is remembered");
            if (interact_key_of != primary.id || !ImGui::IsAnyItemActive()) {
                std::snprintf(interact_key.data(), interact_key.size(), "%s", component.key.c_str());
                interact_key_of = primary.id;
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##key", "none: not remembered", interact_key.data(), interact_key.size());
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const std::string typed(interact_key.data());
                if (!typed.empty() && !valid_interact_name(typed)) log_error("A key is letters, digits and _, not beginning with a digit: \"" + typed + "\" is none");
                else apply("Change Key", [&](InteractComponent &c) { c.key = typed; });
            }
            mark("Details.InteractiveObject.Key");
        }
        for (const auto &state : data ? data->states : std::vector<assets::ObjectState>{}) {
            // One choice: a value it starts with, or another object's state it follows.
            const auto now = [&](const InteractComponent &c) {
                if (const auto link = std::ranges::find(c.links, state.name, &ObjectLink::state); link != c.links.end()) return "as " + link->key + ": " + link->other;
                const auto own = std::ranges::find(c.states, state.name, &ObjectStateValue::state);
                return own == c.states.end() ? state.values.front() : own->value;
            };
            const auto current = now(component);
            const bool mixed = std::ranges::any_of(details_targets, [&](const EntityRecord &r) { return now(*r.components.interact) != current; });
            name_cell(state.name, "The state it is in when the scene starts, or another object's state that it follows, as a lamp follows its switch");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo(("##" + state.name).c_str(), mixed ? "Multiple Values" : current.c_str())) {
                const auto set = [&](const std::string &label, const std::function<void(InteractComponent &)> &give) {
                    apply(label, [&](InteractComponent &c) {
                        std::erase_if(c.states, [&](const ObjectStateValue &v) { return v.state == state.name; });
                        std::erase_if(c.links, [&](const ObjectLink &l) { return l.state == state.name; });
                        give(c);
                    });
                };
                for (const auto &value : state.values) {
                    if (ImGui::Selectable(value.c_str(), !mixed && current == value))
                        set("Change " + state.name, [&](InteractComponent &c) { if (value != state.values.front()) c.states.push_back({state.name, value}); });
                    mark("Details.InteractiveObject." + state.name + "." + value);
                }
                bool first = true;
                for (const auto other : session.scene().with<InteractComponent>()) {
                    const auto &its = *session.scene().view(other)->get<InteractComponent>();
                    const auto of = its.key.empty() || std::ranges::any_of(details_targets, [&](const EntityRecord &r) { return r.id == other; }) ? nullptr : session.object_data(other);
                    for (const auto &there : of ? of->states : std::vector<assets::ObjectState>{}) {
                        if (!std::ranges::all_of(there.values, [&](const std::string &v) { return state.has(v); })) continue;
                        if (std::exchange(first, false)) ImGui::SeparatorText("The same as");
                        const auto label = "as " + its.key + ": " + there.name;
                        if (ImGui::Selectable(label.c_str(), !mixed && current == label)) set("Link " + state.name, [&](InteractComponent &c) { c.links.push_back({state.name, its.key, there.name}); });
                        mark("Details.InteractiveObject." + state.name + "." + its.key + "." + there.name);
                    }
                }
                ImGui::EndCombo();
            }
            mark("Details.InteractiveObject." + state.name);
        }
        ImGui::EndTable();
    }
    if (details_targets.size() == 1) {
        std::string why;
        if (!component.object.empty() && !session.object_data(primary.id, &why)) warning(why);
        if (component.object.empty()) quiet("Choose an object file, or let the Interactions panel make one for this model.");
        const auto wrong = std::ranges::count(interactions.findings(), primary.id, &gameplay::InteractionProblem::entity);
        if (wrong) warning(std::to_string(wrong) + (wrong == 1 ? " thing to mend: see the Interactions panel" : " things to mend: see the Interactions panel"));
        if (tip_button("Points and Actions...", "Open the Interactions panel: its points, what can be done with it, and a preview")) show_interactions = focus_interactions = true;
        mark("Details.InteractiveObject.Open");
    }
    ImGui::PopID();
}

std::string EditorUI::interaction_fields() const {
    const auto *preview = interactions.shown_preview();
    std::string object = "-";
    if (interactions.object())
        if (const auto view = session.scene().view(interactions.object())) object = std::string(view->name());
    return " interactions_panel=" + std::to_string(show_interactions ? 1 : 0) + " object=" + field(object) + " object_points=" + std::to_string(interactions.markers().size()) +
           " object_problems=" + (interactions.findings_known() ? std::to_string(interactions.findings().size()) : std::string("?")) +
           " object_point=" + (interactions.selected_spot() ? interactions.selected_spot()->name : std::string("-")) +
           " preview=" + (!preview ? "-" : preview->frames.empty() ? "none" : preview->action) + " preview_phase=" + field(interactions.phase()) +
           " object_check_ms=" + std::to_string(int(std::lround(interactions.findings_ms()))) + " undo_step=" + field(session.history_position() ? session.history_names()[session.history_position() - 1] : std::string());
}
} // namespace engine::editor
