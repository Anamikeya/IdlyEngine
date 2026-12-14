// The Project Browser (Milestone 9, slice 2): what the editor shows when it starts without a project. Recent projects
// on the left, with a picture of each as it was last left; a new project from a template on the right. File > Project
// Browser opens it again.
#include "EditorUI.hpp"
#include "FileDialog.hpp"

#include <engine/package/package.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include <fstream>

namespace engine::editor {

namespace {

namespace fs = std::filesystem;

std::string utf8(const fs::path &path)
{
	const auto text = path.u8string();
	return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

// A thumbnail's renderer key for a project folder: apart from asset IDs by its top bits.
std::uint64_t thumbnail_key(const fs::path &folder)
{
	return (std::hash<std::string>{}(utf8(folder.lexically_normal())) & 0x0FFFFFFFFFFFFFFFull) | 0xA000000000000000ull;
}

// A binary PPM (P6) as RGBA; empty when it does not read.
std::vector<std::uint8_t> read_ppm(const fs::path &file, unsigned &width, unsigned &height)
{
	std::ifstream in(file, std::ios::binary);
	std::string magic;
	unsigned w = 0, h = 0, top = 0;
	if (!(in >> magic >> w >> h >> top) || magic != "P6" || top != 255 || w == 0 || h == 0 || w > 4096 || h > 4096) {
		return {};
	}
	in.get();
	std::vector<std::uint8_t> rgb(std::size_t(w) * h * 3);
	if (!in.read(reinterpret_cast<char *>(rgb.data()), std::streamsize(rgb.size()))) {
		return {};
	}
	std::vector<std::uint8_t> rgba(std::size_t(w) * h * 4);
	for (std::size_t i = 0; i < std::size_t(w) * h; ++i) {
		rgba[i * 4] = rgb[i * 3];
		rgba[i * 4 + 1] = rgb[i * 3 + 1];
		rgba[i * 4 + 2] = rgb[i * 3 + 2];
		rgba[i * 4 + 3] = 255;
	}
	width = w;
	height = h;
	return rgba;
}

// A tile with a name's first letters, for what has no picture.
void letter_tile(ImDrawList *draw, ImVec2 at, ImVec2 size, const std::string &name)
{
	const auto seed = std::hash<std::string>{}(name);
	const float hue = float(seed % 360) / 360.0f;
	ImVec4 colour;
	ImGui::ColorConvertHSVtoRGB(hue, 0.45f, 0.42f, colour.x, colour.y, colour.z);
	colour.w = 1;
	draw->AddRectFilled(at, {at.x + size.x, at.y + size.y}, ImGui::GetColorU32(colour), px(4));
	std::string letters;
	bool next = true;
	for (const char c : name) {
		if (next && std::isalnum(static_cast<unsigned char>(c)) && letters.size() < 2) {
			letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		}
		next = c == ' ' || c == '-' || c == '_';
	}
	const float text_size = size.y * 0.42f;
	const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(text_size, FLT_MAX, 0, letters.c_str());
	draw->AddText(ImGui::GetFont(), text_size, {at.x + (size.x - extent.x) / 2, at.y + (size.y - extent.y) / 2}, IM_COL32(240, 244, 250, 230), letters.c_str());
}

// A row the size of `height` across the column: its background drawn first, under what the caller draws on it. True
// when clicked; the item is left for IsItemHovered and context menus.
bool card(const char *id, float height, bool selected)
{
	const ImVec2 at = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const bool clicked = ImGui::InvisibleButton(id, {width, height});
	const bool hovered = ImGui::IsItemHovered();
	if (selected || hovered) {
		const ImVec4 c = selected ? ImVec4{0.20f, 0.38f, 0.66f, hovered ? 0.62f : 0.48f} : ImVec4{1, 1, 1, 0.05f};
		ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + width, at.y + height}, ImGui::GetColorU32(c), px(5));
	}
	return clicked;
}

} // namespace

void EditorUI::open_launcher()
{
	launcher_open = true;
	launcher_error.clear();
	templates = runtime::find_project_templates(templates_folder, &launcher_problems);
	if (chosen_template >= int(templates.size())) {
		chosen_template = 0;
	}
	// The Physics Shooter first, as most people start from something that plays.
	for (int i = 0; i < int(templates.size()); ++i) {
		if (templates[std::size_t(i)].id == "PhysicsShooter" && !launcher_template_picked) {
			chosen_template = i;
		}
	}
	if (projects_folder.empty()) {
		projects_folder = default_projects_folder();
	}
	if (!new_project_parent[0]) {
		std::snprintf(new_project_parent.data(), new_project_parent.size(), "%s", utf8(projects_folder).c_str());
	}
	// A name not yet taken there.
	std::string suggested = "My Project";
	std::error_code ec;
	for (int n = 2; fs::exists(utf8_path(new_project_parent.data()) / utf8_path(suggested), ec) && n < 1000; ++n) {
		suggested = "My Project " + std::to_string(n);
	}
	std::snprintf(new_project_name.data(), new_project_name.size(), "%s", suggested.c_str());
	launcher_thumbnails_loaded.clear();
}

void EditorUI::remember_project()
{
	if (session.project().empty() || !recent_projects) {
		return;
	}
	recent_projects->opened(session.project(), session.project_settings().name, now_seconds());
	if (auto saved = recent_projects->save(); !saved) {
		log(Severity::Warning, "The recent projects could not be saved: " + saved.error().message);
	}
}

void EditorUI::save_project_thumbnail()
{
	if (session.project().empty() || frames_drawn < 3 || viewport_size.x < 64 || viewport_size.y < 64) {
		return;
	}
	int width = 0, height = 0;
	glfwGetFramebufferSize(window, &width, &height);
	if (width <= 0 || height <= 0) {
		return;
	}
	const auto pixels = renderer.readback(unsigned(width), unsigned(height));
	if (pixels.size() != std::size_t(width) * std::size_t(height) * 4) {
		return;
	}
	// The middle of the viewport at 16:9, scaled to 320x180 by nearest pixel.
	constexpr int out_w = 320, out_h = 180;
	float crop_w = viewport_size.x, crop_h = viewport_size.x * 9 / 16;
	if (crop_h > viewport_size.y) {
		crop_h = viewport_size.y;
		crop_w = crop_h * 16 / 9;
	}
	const float left = viewport_center.x - crop_w / 2, top = viewport_center.y - crop_h / 2;
	std::vector<std::uint8_t> rgb(std::size_t(out_w) * out_h * 3);
	for (int y = 0; y < out_h; ++y) {
		for (int x = 0; x < out_w; ++x) {
			const int sx = std::clamp(int(left + (float(x) + 0.5f) * crop_w / out_w), 0, width - 1);
			const int sy = std::clamp(int(top + (float(y) + 0.5f) * crop_h / out_h), 0, height - 1);
			const std::uint8_t *p = pixels.data() + (std::size_t(sy) * std::size_t(width) + std::size_t(sx)) * 4;
			std::uint8_t *q = rgb.data() + (std::size_t(y) * out_w + std::size_t(x)) * 3;
			q[0] = p[0];
			q[1] = p[1];
			q[2] = p[2];
		}
	}
	const fs::path folder = session.project() / "Saved";
	std::error_code ec;
	fs::create_directories(folder, ec);
	std::ofstream out(folder / "thumbnail.ppm", std::ios::binary | std::ios::trunc);
	out << "P6\n" << out_w << ' ' << out_h << "\n255\n";
	out.write(reinterpret_cast<const char *>(rgb.data()), std::streamsize(rgb.size()));
}

void EditorUI::enter_project(const fs::path &folder)
{
	std::error_code ec;
	if (!fs::is_directory(folder, ec)) {
		launcher_error = "The folder " + utf8(folder) + " is not there.";
		return;
	}
	if (!fs::exists(folder / "Game.project", ec) && !fs::is_directory(folder / "Assets", ec)) {
		launcher_error = utf8(folder) + " is not a project: it has neither Game.project nor an Assets folder.";
		return;
	}
	if (auto entered = session.open_project(folder); !entered) {
		launcher_error = entered.error().message;
		return;
	}
	// The start scene, opened as the command line's --project opens it (EditorSession::open_startup_scene), with an empty
	// Undo History. Without a Game.project, the scene its defaults name (the first one found); a project with no scene at
	// all gets an empty scene rather than the starter cube.
	const auto opened = session.project_settings();
	fs::path named = opened.start_scene.empty() ? fs::path{} : session.project_scene_path(opened.start_scene);
	if (!named.empty() && !fs::is_regular_file(named, ec)) named.clear();
	const auto start = session.open_startup_scene(named, true, false);
	if (!start.scene.empty()) {
		set_scene_path(start.scene);
		notify(Severity::Success, "Opened " + opened.name);
	} else if (!named.empty()) { // There, but it would not load.
		set_scene_path(named);
		if (start.problem) log_error(start.problem->message);
	} else {
		if (start.problem) log_error(start.problem->message); // A start scene named but not there.
		if (report(session.new_scene(), ("Opened " + opened.name + ", which has no start scene yet").c_str())) {
			set_scene_path(folder / "Scenes" / "main.scene");
		}
	}
	remember_project();
	launcher_open = false;
	launcher_error.clear();
}

void EditorUI::launcher()
{
	const ImGuiViewport *viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(viewport->WorkPos);
	ImGui::SetNextWindowSize(viewport->WorkSize);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(28), px(22)});
	ImGui::Begin("##project-browser", nullptr,
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
			ImGuiWindowFlags_NoBringToFrontOnFocus);
	ImGui::PopStyleVar();
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const ImVec4 muted = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);

	// ---- Heading ----
	ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.9f);
	ImGui::TextUnformatted("GameEngine");
	ImGui::PopFont();
	ImGui::TextColored(muted, "Open a project, or make a new one from a template. Each project is a folder of its own.");
	ImGui::Dummy({0, px(10)});
	if (!launcher_error.empty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.95f, 0.45f, 0.40f, 1});
		ImGui::TextWrapped("%s", launcher_error.c_str());
		ImGui::PopStyleColor();
		ImGui::Dummy({0, px(4)});
	}

	const float gap = px(28);
	const float full = ImGui::GetContentRegionAvail().x, column = (full - gap) / 2;
	const float bottom_room = ImGui::GetFrameHeightWithSpacing() + px(8);

	// ---- Recent projects ----
	ImGui::BeginChild("##recent", {column, -bottom_room}, ImGuiChildFlags_None);
	ImGui::SeparatorText("Recent projects");
	const auto now = now_seconds();
	std::optional<fs::path> open_this, forget_this;
	if (!recent_projects || recent_projects->list().empty()) {
		ImGui::Dummy({0, px(6)});
		ImGui::TextColored(muted, "Projects you open show here.");
	} else {
		ImGui::BeginChild("##recent-list", {0, 0}, ImGuiChildFlags_None);
		const ImVec2 picture{px(128), px(72)};
		const float row = picture.y + px(12);
		for (const auto &p : recent_projects->list()) {
			std::error_code ec;
			const bool there = fs::is_directory(p.folder, ec);
			const std::string folder_text = utf8(p.folder);
			ImGui::PushID(folder_text.c_str());
			const ImVec2 at = ImGui::GetCursorScreenPos();
			(void)card("##row", row, false);
			mark("Launcher.Recent." + p.name);
			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
				open_this = p.folder;
			}
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s\nDouble-click to open", folder_text.c_str());
			}
			if (ImGui::BeginPopupContextItem()) {
				if (ImGui::MenuItem("Open", "Double-click", false, there)) {
					open_this = p.folder;
				}
#ifdef _WIN32
				if (ImGui::MenuItem("Show in Explorer", nullptr, false, there)) {
					ShellExecuteW(nullptr, L"open", p.folder.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
				}
#endif
				if (ImGui::MenuItem("Remove from this list")) {
					forget_this = p.folder;
				}
				ImGui::EndPopup();
			}
			// The picture, as the project was last left, or its letters.
			const ImVec2 pic_at{at.x + px(6), at.y + px(6)};
			const auto key = thumbnail_key(p.folder);
			if (!launcher_thumbnails_loaded.contains(key)) {
				launcher_thumbnails_loaded.insert(key);
				unsigned w = 0, h = 0;
				const auto rgba = read_ppm(p.folder / "Saved" / "thumbnail.ppm", w, h);
				if (!rgba.empty()) {
					renderer.set_thumbnail_image(key, rgba, w, h);
				}
			}
			const auto thumb = renderer.thumbnail(key);
			if (thumb.texture) {
				const ImVec2 uv0 = thumb.flipped ? ImVec2{0, 1} : ImVec2{0, 0}, uv1 = thumb.flipped ? ImVec2{1, 0} : ImVec2{1, 1};
				draw->AddImageRounded(ImTextureRef(static_cast<ImTextureID>(thumb.texture)), pic_at, {pic_at.x + picture.x, pic_at.y + picture.y}, uv0, uv1,
					IM_COL32_WHITE, px(4));
			} else {
				letter_tile(draw, pic_at, picture, p.name);
			}
			const float text_x = pic_at.x + picture.x + px(14);
			ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.15f);
			draw->AddText({text_x, at.y + px(10)}, ImGui::GetColorU32(ImGuiCol_Text), p.name.c_str());
			ImGui::PopFont();
			draw->AddText({text_x, at.y + px(36)}, ImGui::GetColorU32(muted), folder_text.c_str());
			const std::string when = there ? "Opened " + when_text(p.opened, now) : "The folder is not there";
			draw->AddText({text_x, at.y + px(56)}, there ? ImGui::GetColorU32(muted) : IM_COL32(240, 190, 80, 255), when.c_str());
			ImGui::PopID();
		}
		ImGui::EndChild();
	}
	ImGui::EndChild();
	if (forget_this && recent_projects) {
		recent_projects->forget(*forget_this);
		(void)recent_projects->save();
	}

	// ---- New project ----
	ImGui::SameLine(0, gap);
	ImGui::BeginChild("##new", {column, -bottom_room}, ImGuiChildFlags_None);
	ImGui::SeparatorText("New project");
	ImGui::Dummy({0, px(2)});
	if (templates.empty()) {
		ImGui::TextColored(muted, "No templates were found in %s.", utf8(templates_folder).c_str());
	}
	for (int i = 0; i < int(templates.size()); ++i) {
		const auto &t = templates[std::size_t(i)];
		ImGui::PushID(t.id.c_str());
		const ImVec2 at = ImGui::GetCursorScreenPos();
		const float wrap = ImGui::GetContentRegionAvail().x - px(84);
		const float description_height = ImGui::CalcTextSize(t.description.c_str(), nullptr, false, wrap).y;
		const float height = std::max(px(64), px(30) + description_height + px(8));
		if (card("##template", height, chosen_template == i)) {
			chosen_template = i;
			launcher_template_picked = true;
		}
		mark("Launcher.Template." + t.id);
		letter_tile(draw, {at.x + px(6), at.y + px(6)}, {px(52), px(52)}, t.name);
		ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.1f);
		draw->AddText({at.x + px(72), at.y + px(6)}, ImGui::GetColorU32(ImGuiCol_Text), t.name.c_str());
		ImGui::PopFont();
		draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {at.x + px(72), at.y + px(30)}, ImGui::GetColorU32(muted), t.description.c_str(), nullptr, wrap);
		ImGui::PopID();
	}
	ImGui::Dummy({0, px(10)});
	const float label = px(70);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Name");
	ImGui::SameLine(label);
	ImGui::SetNextItemWidth(-FLT_MIN);
	const bool entered = ImGui::InputText("##project_name", new_project_name.data(), new_project_name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
	mark("Launcher.Name");
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Folder");
	ImGui::SameLine(label);
	ImGui::SetNextItemWidth(-px(90));
	ImGui::InputText("##parent", new_project_parent.data(), new_project_parent.size());
	mark("Launcher.Location");
	ImGui::SameLine();
	if (ImGui::Button("Browse...", {-FLT_MIN, 0})) {
		if (const auto chosen = choose_folder_dialog(window, L"Where new projects go", utf8_path(new_project_parent.data()))) {
			std::snprintf(new_project_parent.data(), new_project_parent.size(), "%s", utf8(*chosen).c_str());
		}
	}
	const std::string project_name = new_project_name.data();
	const std::string problem = runtime::project_name_problem(project_name);
	const fs::path target = utf8_path(new_project_parent.data()) / utf8_path(project_name);
	ImGui::Dummy({0, px(2)});
	if (!problem.empty()) {
		ImGui::TextColored(ImVec4{0.95f, 0.75f, 0.30f, 1}, "%s", problem.c_str());
	} else {
		ImGui::TextColored(muted, "It will be made in %s", utf8(target).c_str());
	}
	ImGui::Dummy({0, px(6)});
	const bool can_create = problem.empty() && !templates.empty() && new_project_parent[0];
	ImGui::BeginDisabled(!can_create);
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.20f, 0.38f, 0.66f, 1});
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.26f, 0.53f, 0.96f, 1});
	const bool create = ImGui::Button("Create project", {-FLT_MIN, ImGui::GetFrameHeight() * 1.4f});
	ImGui::PopStyleColor(2);
	ImGui::EndDisabled();
	mark("Launcher.Create");
	if ((create || (entered && can_create)) && can_create) {
		const auto &t = templates[std::size_t(chosen_template)];
		std::error_code ec;
		fs::create_directories(utf8_path(new_project_parent.data()), ec);
		// A template's .mcp.json is pointed at the MCP relay beside this editor (Milestone 10).
		const fs::path relay = package::program_folder() / "engine_mcp.exe";
		if (auto made = runtime::create_project_from_template(t, utf8_path(new_project_parent.data()), project_name,
		                                                      fs::is_regular_file(relay, ec) ? relay : fs::path())) {
			enter_project(made.value());
			if (!launcher_open) {
				log(Severity::Success, "Made " + project_name + " from the " + t.name + " template, in " + utf8(made.value()));
			}
		} else {
			launcher_error = made.error().message;
		}
	}
	ImGui::EndChild();

	// ---- Bottom row ----
	if (ImGui::Button("Open another folder...")) {
		if (const auto chosen = choose_folder_dialog(window, L"Open a project folder", projects_folder)) {
			open_this = *chosen;
		}
	}
	mark("Launcher.OpenFolder");
	ImGui::SameLine();
	if (!session.project().empty() && ImGui::Button("Back to the open project")) {
		launcher_open = false;
	}
	ImGui::SameLine();
	ImGui::TextColored(muted, "   Templates come from %s", utf8(templates_folder).c_str());
	ImGui::End();
	if (open_this) {
		enter_project(*open_this);
	}
}

} // namespace engine::editor
