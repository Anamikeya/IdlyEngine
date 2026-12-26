#include "EditorUI.hpp"
#include <algorithm>
#include <cfloat>
#include <cstring>

namespace engine::editor {
namespace {
// A small toggle at the row's right edge, drawn rather than a character, because the font has no icons.
bool row_icon(const char *id, float right_offset, bool active, bool eye, const char *tooltip) {
    const float size = ImGui::GetFrameHeight() * 0.8f;
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - right_offset);
    const auto at = ImGui::GetCursorScreenPos();
    if (eye) {
        // The leftmost of the two: what the name or its tag wrote this far right is covered, fading in over a few pixels.
        auto *under = ImGui::GetWindowDrawList();
        const ImU32 solid = ImGui::GetColorU32(ImGuiCol_WindowBg), clear = solid & ~IM_COL32_A_MASK;
        const float top = at.y - ImGui::GetStyle().FramePadding.y * 0.5f, bottom = at.y + ImGui::GetTextLineHeight() + ImGui::GetStyle().FramePadding.y * 0.5f;
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        under->AddRectFilledMultiColor({at.x - px(18), top}, {at.x - px(4), bottom}, clear, solid, solid, clear);
        under->AddRectFilled({at.x - px(4), top}, {right, bottom}, solid);
    }
    const bool clicked = ImGui::InvisibleButton(id, {size, ImGui::GetTextLineHeight()});
    ImGui::SetItemTooltip("%s", tooltip);
    const ImU32 color = ImGui::IsItemHovered() ? IM_COL32(255, 255, 255, 255) : active ? IM_COL32(170, 180, 195, 255) : IM_COL32(90, 95, 105, 255);
    auto *draw = ImGui::GetWindowDrawList();
    const ImVec2 middle{at.x + size / 2, at.y + ImGui::GetTextLineHeight() / 2};
    const float r = px(5);
    if (eye) {
        draw->AddCircle(middle, r, color, 12, px(1.2f));
        if (active) draw->AddCircleFilled(middle, r * 0.45f, color);
        else draw->AddLine({middle.x - r, middle.y + r}, {middle.x + r, middle.y - r}, color, px(1.5f));
    } else {
        draw->AddRect({middle.x - r * 0.8f, middle.y - r * 0.1f}, {middle.x + r * 0.8f, middle.y + r}, color, 0, 0, px(1.2f));
        if (active) draw->AddRectFilled({middle.x - r * 0.8f, middle.y - r * 0.1f}, {middle.x + r * 0.8f, middle.y + r}, color);
        draw->PathArcTo({middle.x, middle.y - r * 0.2f}, r * 0.55f, 3.14159f, 6.28318f, 8);
        draw->PathStroke(color, 0, px(1.2f));
    }
    return clicked;
}
}
void EditorUI::drop_onto(EntityId parent) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (const auto *payload = ImGui::AcceptDragDropPayload(entity_payload)) {
        EntityId dragged = 0; std::memcpy(&dragged, payload->Data, sizeof dragged);
        const char *done = parent ? "Reparented (world transform kept)" : "Moved to root (world transform kept)";
        if (dragged == parent) {}
        else if (session.selected().wholly(dragged) && session.selected().size() > 1) {
            // Dragging one row of a multi-selection moves all of it, or nothing if one of them cannot go there.
            const auto roots = session.selection_roots();
            ScopedTransaction transaction(session, "Reparent " + std::to_string(roots.size()) + " Entities");
            bool moved = true;
            for (const auto id : roots) {
                std::string problem;
                if (parent) { if (const auto result = session.reparent(id, parent); !result) problem = result.error().message; }
                else if (const auto filed = session.file_entity(id, 0); !filed) problem = filed.error().message;
                if (!problem.empty()) { log_error(problem); transaction.cancel(); moved = false; break; }
            }
            if (moved) log(done);
        } else if (parent) report(session.reparent(dragged, parent), done);
        else report(session.file_entity(dragged, 0), done); // The root: out of any parent and any folder.
    }
    if (const auto *payload = ImGui::AcceptDragDropPayload(folder_payload); payload && !parent) {
        std::uint64_t dragged = 0; std::memcpy(&dragged, payload->Data, sizeof dragged);
        report(session.move_folder(dragged, 0), "Folder moved");
    }
    ImGui::EndDragDropTarget();
}
// A plain click selects the row. Ctrl toggles it; Shift selects the rows from the last clicked one to this one.
void EditorUI::click_row(EntityId id) {
    const auto &io = ImGui::GetIO();
    selected_folder = 0;
    if (io.KeyCtrl) session.selection_set().toggle(id);
    else if (io.KeyShift && selection_anchor && selection_anchor != id) {
        if (auto range = tree_rows.between(selection_anchor, id); !range.empty()) {
            // The clicked row last: it becomes the primary one.
            std::erase(range, id);
            range.push_back(id);
            session.selection_set().set(std::span<const EntityId>(range));
            return;
        }
    }
    else session.select(id);
    selection_anchor = id;
}
// One entity's row. What is under it is in the rows after it, so nothing is pushed onto the tree.
void EditorUI::entity_row(const HierarchyRow row) {
    const EntityId id = row.id;
    const auto found = session.scene().inspect(id);
    // Gone since the rows were listed: a row above it deleted it this frame.
    if (!found) { ImGui::Dummy({1, ImGui::GetTextLineHeight()}); return; }
    const auto &e = *found;
    const bool renaming = rename_entity == id;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_AllowOverlap;
    if (row.leaf) flags |= ImGuiTreeNodeFlags_Leaf;
    else ImGui::SetNextItemOpen(row.open);
    if (session.selected().contains(id)) flags |= ImGuiTreeNodeFlags_Selected;
    const bool hidden_row = !playing() && session.hidden(id);
    if (hidden_row) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<uintptr_t>(id)), flags, "%s", renaming ? "" : row_label(e).c_str());
    if (hidden_row) ImGui::PopStyleColor();
    if (!row.leaf && open != row.open) tree_rows.set_open(row, open);
    mark("Row." + e.name);
    mark("RowAt." + std::to_string(row.place)); // Names repeat; a row's place in the tree does not.
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
        // A row already in a multi-selection may be the start of a drag of all of it, so a plain click waits for the release.
        if (session.selected().wholly(id) && session.selected().size() > 1 && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift) click_row_on_release = id;
        else click_row(id);
    }
    if (click_row_on_release == id && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (ImGui::IsItemHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Left) && !ImGui::GetDragDropPayload()) click_row(id);
        click_row_on_release = 0;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { session.select(id); registry.run("Viewport.FocusSelected"); }
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(entity_payload, &id, sizeof id);
        ImGui::Text("Move '%s'", e.name.c_str());
        ImGui::EndDragDropSource();
    }
    drop_onto(id);
    if (ImGui::BeginPopupContextItem()) {
        menu_row = row;
        selected_folder = 0;
        if (!session.selected().wholly(id)) session.select(id); // The row is the whole set, not some of its instances.
        if (ImGui::BeginMenu("Create child")) {
            command_item("Create.ChildEmpty", "Empty");
            command_item("Create.ChildCube", "Cube");
            command_item("Create.ChildSphere", "Sphere");
            command_item("Create.ChildPointLight", "Point Light");
            ImGui::EndMenu();
        }
        for (const auto *command : {"Edit.Rename", "Edit.Duplicate", "Edit.Copy", "Edit.Paste", "Edit.Group", "Edit.MoveToRoot", "Viewport.FocusSelected", "Assets.FindInBrowser"}) command_item(command);
        ImGui::Separator();
        for (const auto *command : {"Edit.GatherInstances", "Edit.Hide", "Edit.UnhideAll"}) command_item(command);
        ImGui::Separator();
        command_item("Edit.Delete");
        ImGui::EndPopup();
    }
    if (renaming) {
        ImGui::SameLine();
        if (rename_focus) { ImGui::SetKeyboardFocusHere(); rename_focus = false; }
        ImGui::SetNextItemWidth(-px(44));
        // As tall as the other rows: the list draws only what is in sight, which takes rows of one height.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ImGui::GetStyle().FramePadding.x, 0});
        const bool entered = ImGui::InputText("##rename", rename_text.data(), rename_text.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        mark("Rename.Field");
        const bool left = ImGui::IsItemDeactivated();
        if (entered || (left && !ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
            if (rename_text[0] && e.name != rename_text.data()) report(session.execute(commands::RenameEntity{id, rename_text.data()}, "Rename " + e.name), "Renamed");
            rename_entity = 0;
        } else if (left) rename_entity = 0;
    } else {
        const auto &c = e.components;
        if (c.light || c.camera || c.body || !c.colliders.empty()) {
            ImGui::SameLine();
            // A behavior-driven entity's tag is left off: the Inspector lists them.
            ImGui::TextDisabled("%s%s%s", c.light ? (c.light->type == LightType::Point ? " point light" : c.light->type == LightType::Spot ? " spot light" : " directional light") : "",
                                c.camera ? (c.camera->primary ? " camera (primary)" : " camera") : "",
                                c.body ? (c.body->kind == BodyKind::Dynamic ? " dynamic" : c.body->kind == BodyKind::Kinematic ? " kinematic" : " static")
                                       : !c.colliders.empty() ? " collider" : "");
        }
    }
    // Editor-only, so they have no meaning for a running copy.
    if (!playing()) {
        const float icon = ImGui::GetFrameHeight() * 0.8f;
        ImGui::PushID(reinterpret_cast<void *>(static_cast<uintptr_t>(id)));
        if (row_icon("##eye", icon * 2 + px(2), !session.hidden(id), true, session.hidden(id) ? "Hidden in the editor. Click to show." : ("Click to hide in the editor. With the selection: " + registry.shortcut("Edit.Hide")).c_str())) session.set_hidden(id, !session.hidden(id));
        mark("Eye." + e.name);
        if (row_icon("##lock", icon + px(2), session.locked(id), false, session.locked(id) ? "Locked: cannot be clicked in the viewport. Click to unlock." : "Click to stop it being clicked in the viewport.")) session.set_locked(id, !session.locked(id));
        mark("Lock." + e.name);
        ImGui::PopID();
    }
}
// One folder's row, as `entity_row`. A copy of the folder, because renaming it here replaces the session's folder list.
void EditorUI::folder_row(const HierarchyRow row, const SceneFolder folder) {
    const auto &contents = tree_rows.contents(folder.id);
    const bool renaming = rename_folder_id == folder.id;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_AllowOverlap;
    if (selected_folder == folder.id) flags |= ImGuiTreeNodeFlags_Selected;
    ImGui::SetNextItemOpen(row.open);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.8f, 0.45f, 1));
    const auto node_id = reinterpret_cast<void *>(static_cast<uintptr_t>(folder.id + 0x4000000000000000ull));
    const bool open = ImGui::TreeNodeEx(node_id, flags, "%s", renaming ? "" : folder.name.c_str());
    ImGui::PopStyleColor();
    if (open != row.open) tree_rows.set_open(row, open);
    mark("Folder." + folder.name);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) { selected_folder = folder.id; session.select(0); }
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(folder_payload, &folder.id, sizeof folder.id);
        ImGui::Text("Move folder '%s'", folder.name.c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto *payload = ImGui::AcceptDragDropPayload(entity_payload)) {
            EntityId dragged = 0; std::memcpy(&dragged, payload->Data, sizeof dragged);
            const auto moving = session.selected().wholly(dragged) ? session.selection_roots() : std::vector<EntityId>{dragged};
            ScopedTransaction transaction(session, moving.size() == 1 ? "Move to Folder " + folder.name : "Move " + std::to_string(moving.size()) + " Entities to Folder " + folder.name);
            for (const auto entity : moving) {
                const auto filed = session.file_entity(entity, folder.id);
                if (!filed) { log_error(filed.error().message); transaction.cancel(); break; }
            }
        }
        if (const auto *payload = ImGui::AcceptDragDropPayload(folder_payload)) {
            std::uint64_t dragged = 0; std::memcpy(&dragged, payload->Data, sizeof dragged);
            report(session.move_folder(dragged, folder.id), "Folder moved");
        }
        ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem()) {
        menu_row = row;
        selected_folder = folder.id;
        for (const auto *command : {"Outliner.NewFolder", "Edit.Rename", "Edit.Delete"}) command_item(command);
        ImGui::EndPopup();
    }
    if (renaming) {
        ImGui::SameLine();
        if (rename_focus) { ImGui::SetKeyboardFocusHere(); rename_focus = false; }
        ImGui::SetNextItemWidth(-px(44));
        // As tall as the other rows: the list draws only what is in sight, which takes rows of one height.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ImGui::GetStyle().FramePadding.x, 0});
        const bool entered = ImGui::InputText("##rename", rename_text.data(), rename_text.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        mark("Rename.Field");
        const bool left = ImGui::IsItemDeactivated();
        if (entered || (left && !ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
            if (rename_text[0] && folder.name != rename_text.data()) report(session.rename_folder(folder.id, rename_text.data()), "Folder renamed");
            rename_folder_id = 0;
        } else if (left) rename_folder_id = 0;
    }
    // The eye and lock act on everything inside.
    if (!playing()) {
        const float icon = ImGui::GetFrameHeight() * 0.8f;
        const bool any_shown = contents.empty() || std::ranges::any_of(contents, [&](EntityId entity) { return !session.hidden(entity); });
        const bool all_locked = !contents.empty() && std::ranges::all_of(contents, [&](EntityId entity) { return session.locked(entity); });
        ImGui::PushID(node_id);
        if (row_icon("##eye", icon * 2 + px(2), any_shown, true, "Hide or show what is in this folder")) for (const auto entity : contents) session.set_hidden(entity, any_shown);
        if (row_icon("##lock", icon + px(2), all_locked, false, "Lock or unlock what is in this folder")) for (const auto entity : contents) session.set_locked(entity, !all_locked);
        ImGui::PopID();
    }
}
void EditorUI::hierarchy() {
    if (!show_hierarchy) return;
    if (!begin_panel("Scene Hierarchy", "Scene Hierarchy", context::outliner, &show_hierarchy)) { ImGui::End(); return; }
    // ---- Search and filter ----
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##search", "Search entities", outliner_search.data(), outliner_search.size());
    mark("Outliner.Search");
    const auto chip = [this](const char *label, bool &on) {
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.5f, 0.85f, 1));
        if (tip_small_button(label, "Show only entities with the kinds chosen here")) on = !on;
        if (on) ImGui::PopStyleColor();
        mark(std::string("Outliner.Chip.") + label);
        ImGui::SameLine();
    };
    chip("Mesh", outliner_show_mesh); chip("Light", outliner_show_light); chip("Camera", outliner_show_camera); chip("Physics", outliner_show_physics);
    ImGui::TextDisabled("%zu", session.scene().size());
    ImGui::SetItemTooltip("Entities in the scene. Drag a row to reparent it, Ctrl or Shift selects several, right-click for actions.");
    // ---- The rows: made again only when the scene, the folders, the filter or what is open changed ----
    const auto &scene = session.scene();
    if (session.selection() != revealed) {
        revealed = session.selection();
        tree_rows.reveal(scene, session.view_state().folders, revealed);
    }
    const HierarchyFilter filter{outliner_search.data(), outliner_show_mesh, outliner_show_light, outliner_show_camera, outliner_show_physics};
    const auto &rows = tree_rows.update(scene, session.view_state().folders, session.folders_revision(), filter);
    if (filter.on() && rows.empty()) ImGui::TextDisabled("Nothing matches.");
    ImGui::BeginChild("##tree");
    // Only the rows in sight are drawn, and those something still needs: the one being renamed, dragged or clicked, and the
    // one whose menu is open.
    ImGuiListClipper clipper;
    clipper.Begin(int(rows.size()), ImGui::GetTextLineHeightWithSpacing());
    const auto keep = [&](std::uint64_t id, bool folder) {
        if (!id) return;
        std::size_t at = rows.size();
        if (!folder) at = tree_rows.row_of(id);
        else if (const auto found = std::ranges::find_if(rows, [&](const HierarchyRow &row) { return row.folder && row.id == id; }); found != rows.end()) at = std::size_t(found - rows.begin());
        if (at < rows.size()) clipper.IncludeItemByIndex(int(at));
    };
    keep(rename_entity, false);
    keep(rename_folder_id, true);
    keep(click_row_on_release, false);
    if (const auto open_menu = std::exchange(menu_row, std::nullopt)) keep(open_menu->id, open_menu->folder);
    if (const auto *payload = ImGui::GetDragDropPayload(); payload && (payload->IsDataType(entity_payload) || payload->IsDataType(folder_payload))) {
        std::uint64_t dragged = 0; std::memcpy(&dragged, payload->Data, sizeof dragged);
        keep(dragged, payload->IsDataType(folder_payload));
    }
    while (clipper.Step())
        for (int at = clipper.DisplayStart; at < clipper.DisplayEnd; ++at) {
            const HierarchyRow row = rows[std::size_t(at)];
            const float indent = float(row.depth) * ImGui::GetStyle().IndentSpacing;
            if (row.depth) ImGui::Indent(indent);
            if (!row.folder) entity_row(row);
            else if (const auto *folder = session.view_state().folders.find(row.id)) folder_row(row, *folder);
            else ImGui::Dummy({1, ImGui::GetTextLineHeight()}); // Deleted by a row above it.
            if (row.depth) ImGui::Unindent(indent);
        }
    // The rest of the panel is a drop zone for moving entities back to the root.
    const auto room = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##hierarchy-root", {std::max(room.x, 1.f), std::max(room.y, px(24))});
    mark("Hierarchy.Empty");
    drop_onto(0);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift) { session.select(0); selected_folder = 0; }
    if (ImGui::BeginPopupContextItem("##empty-menu")) {
        command_item("Outliner.NewFolder");
        ImGui::Separator();
        create_items();
        ImGui::Separator();
        command_item("Edit.Paste");
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::End();
}
} // namespace engine::editor
