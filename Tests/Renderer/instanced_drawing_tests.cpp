// Instance sets through the real renderer (Milestone 12, slice 2b): a set drawn at its placements gives the picture of the
// same pieces drawn as entities, but for the noise two pictures of one thing have (`same` below); what is out of view is not
// drawn; a set that did not change writes nothing to the GPU.
// The window is made and never shown. It needs OpenGL 4.1, as the hidden editor's and player's tests do.
#include "engine/test/test.h"

#include <windows.h>

#include <engine/assets/skeleton.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/ResourceRegistry.hpp>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::renderer;

namespace {
constexpr unsigned width = 640, height = 360;
using Pixels = std::vector<std::uint8_t>;

struct HiddenWindow {
	HWND window = nullptr;
	HiddenWindow()
	{
		WNDCLASSEXW type{sizeof(type)};
		type.style = CS_OWNDC;
		type.lpfnWndProc = DefWindowProcW;
		type.hInstance = GetModuleHandleW(nullptr);
		type.lpszClassName = L"EngineInstancedDrawingTest";
		RegisterClassExW(&type);
		window = CreateWindowExW(0, type.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, int(width), int(height), nullptr, nullptr, type.hInstance, nullptr);
	}
	~HiddenWindow() { DestroyWindow(window); }
};
struct Gui {
	Gui()
	{
		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		ImGui::GetIO().IniFilename = nullptr;
	}
	~Gui() { ImGui::DestroyContext(); }
};
WorldTransform to_world(const glm::dmat4& m)
{
	WorldTransform out;
	std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
	return out;
}
glm::dmat4 matrix(const Transform& t)
{
	return glm::translate(glm::dmat4(1), glm::dvec3(t.position.x, t.position.y, t.position.z)) *
		glm::mat4_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z)) * glm::scale(glm::dmat4(1), glm::dvec3(t.scale.x, t.scale.y, t.scale.z));
}
RenderCamera looking(const glm::dvec3& from, const glm::dvec3& at)
{
	RenderCamera camera;
	camera.lens.far_plane = 300;
	camera.lens.aspect_ratio = double(width) / height;
	const auto view = glm::lookAtRH(from, at, glm::dvec3(0, 1, 0));
	camera.view = to_world(view);
	camera.world = to_world(glm::inverse(view));
	camera.projection = to_world(glm::perspectiveRH_NO(camera.lens.vertical_fov_radians, camera.lens.aspect_ratio, camera.lens.near_plane, camera.lens.far_plane));
	return camera;
}

struct Stage {
	HiddenWindow window;
	Gui gui;
	ResourceRegistry registry;
	DesktopRenderer renderer{window.window, GAMEENGINE_TEST_MATERIALS_DIR};
	FrameSnapshot frame;
	std::uint32_t next_asset = 0;

	Stage()
	{
		renderer.resize_viewport(width, height);
		frame.stamp = {1, 1, 1};
		frame.show_grid = false;
		// Ambient occlusion turns such a nudge into a patch at the picture's edge (7 in a block); one case has it on.
		frame.environment.ambient_occlusion = false;
		frame.camera = looking({0, 7, 16}, {0, 0, 0});
		sun();
		RenderObject ground{1, builtin_plane, builtin_lit, to_world(glm::scale(glm::dmat4(1), glm::dvec3(80, 1, 80))), {}, {}, {}};
		ground.surface.linear_color = {0.4, 0.42, 0.38};
		frame.objects.push_back(ground);
	}
	void sun(bool shadows = true)
	{
		const auto down = glm::normalize(glm::dvec3(-0.55, -0.7, -0.45));
		frame.lights = {{900000, LightKind::Directional, {1, 0.96, 0.9}, 90000, 0, {}, {down.x, down.y, down.z}, 0, 0, shadows}};
	}
	void draw(int frames = 1)
	{
		for (int i = 0; i < frames; ++i) {
			auto& io = ImGui::GetIO();
			io.DisplaySize = {float(width), float(height)};
			ImGui::NewFrame();
			ImGui::Render();
			++frame.stamp.frame;
			for (int tries = 0; !renderer.render(frame, registry, ImGui::GetDrawData(), width, height) && tries < 500; ++tries) Sleep(2);
		}
	}
	Pixels picture()
	{
		draw(3);
		Pixels pixels;
		for (int tries = 0; pixels.empty() && tries < 100; ++tries) pixels = renderer.readback_viewport();
		return pixels;
	}
	assets::AssetId asset() { return assets::AssetId{++next_asset}; }
};

Transform place(double x, double y, double z, double turn = 0, Vec3 scale = {1, 1, 1})
{
	const auto q = glm::angleAxis(turn, glm::normalize(glm::dvec3(0.3, 1, 0.2)));
	return {{x, y, z}, {q.x, q.y, q.z, q.w}, scale};
}
// Placements all round the camera, so many are behind it or beside the view, and some of those shade it.
std::vector<Transform> scattered(std::size_t count, unsigned seed, double reach, bool mirrored = false)
{
	std::mt19937 random(seed);
	const auto between = [&](double low, double high) { return low + (high - low) * double(random()) / 4294967295.0; };
	std::vector<Transform> out;
	for (std::size_t i = 0; i < count; ++i) {
		auto t = place(between(-reach, reach), between(0.3, 4), between(-reach, reach), between(-3, 3), {between(0.3, 1.6), between(0.3, 3), between(0.3, 1.6)});
		if (mirrored && i % 2) t.scale.x = -t.scale.x;
		if (mirrored && i % 5 == 0) t.scale.y = -t.scale.y;
		out.push_back(t);
	}
	return out;
}
RenderObject set_of(RenderObject look, std::vector<Transform> placements, bool shadows = true)
{
	look.instances = std::make_shared<const InstanceSet>(InstanceSet{InstanceList(placements), shadows});
	return look;
}
// The same pieces, an entity each.
std::vector<RenderObject> entities_of(const RenderObject& set)
{
	std::vector<RenderObject> out;
	const auto world = glm::make_mat4(set.world.matrix.data());
	set.instances->placements.for_each([&](std::size_t i, const Transform& t) {
		auto piece = set;
		piece.instances = nullptr;
		piece.entity = 1000 + i;
		piece.world = to_world(world * matrix(t));
		out.push_back(piece);
	});
	return out;
}
struct Difference {
	std::size_t pixels = 0; // That differ by more than 6 of 255 in a channel.
	int most = 0;
	double block = 0;       // The most a block of 8 x 8 pixels differs by on average, in a channel.
};
Difference compare(const Pixels& a, const Pixels& b)
{
	Difference out;
	if (a.size() != b.size() || a.empty()) return {width * height, 255, 255};
	for (std::size_t p = 0; p < a.size(); p += 4) {
		int most = 0;
		for (std::size_t c = 0; c < 3; ++c) most = std::max(most, std::abs(int(a[p + c]) - int(b[p + c])));
		out.pixels += most > 6;
		out.most = std::max(out.most, most);
	}
	for (std::size_t y = 0; y + 8 <= height; y += 8)
		for (std::size_t x = 0; x + 8 <= width; x += 8)
			for (std::size_t c = 0; c < 3; ++c) {
				int sum = 0;
				for (std::size_t k = 0; k < 64; ++k) {
					const auto at = ((y + k / 8) * width + x + k % 8) * 4 + c;
					sum += int(a[at]) - int(b[at]);
				}
				out.block = std::max(out.block, std::abs(sum) / 64.0);
			}
	return out;
}
// For looking at, when GAMEENGINE_TEST_CAPTURES names a folder.
void keep(const std::string& name, const Pixels& pixels)
{
	std::string folder(1024, '\0');
	const auto length = GetEnvironmentVariableA("GAMEENGINE_TEST_CAPTURES", folder.data(), DWORD(folder.size()));
	if (!length || length >= folder.size() || pixels.empty()) return;
	folder.resize(length);
	std::ofstream out(std::filesystem::path(folder) / (name + ".ppm"), std::ios::binary);
	out << "P6\n" << width << ' ' << height << "\n255\n";
	for (std::size_t p = 0; p < pixels.size(); p += 4) out.write(reinterpret_cast<const char*>(pixels.data() + p), 3);
}
// The same picture, but for rounding and the renderer's own noise. Two pictures of the same entities differ in up to 200
// pixels here (2,350 with the sharp textures below), each alone, and in a block by 1.6 at most; entities moved by a few
// millionths differ in as many, and in a block by up to 5. Where a piece, its shadow or its shading is another, blocks
// differ by far more. `allowed` of 230,400 pixels. With GAMEENGINE_TEST_NOISE set, same_picture measures and prints both
// (docs/evidence/m12-instances/slice2b/picture_noise.txt).
bool same(const Difference& found, std::size_t allowed = 400, double block = 4) { return found.pixels <= allowed && found.block < block; }
std::string text(const Difference& found)
{
	return std::to_string(found.pixels) + " pixels differ, by at most " + std::to_string(found.most) + ", a block by at most " + std::to_string(found.block);
}
// Draws the objects as sets, then as entities, and wants the same picture.
void same_picture(Stage& stage, const std::string& name, const std::vector<RenderObject>& sets, std::size_t allowed = 400, double block = 4)
{
	const auto rest = stage.frame.objects;
	const auto bare = stage.picture();
	for (const auto& set : sets) stage.frame.objects.push_back(set);
	const auto instanced = stage.picture();
	const auto stats = stage.renderer.stats();
	stage.frame.objects = rest;
	for (const auto& set : sets)
		for (auto& piece : entities_of(set)) {
			piece.entity += set.entity * 100000;
			stage.frame.objects.push_back(piece);
		}
	const auto entities = stage.picture();
	if (GetEnvironmentVariableA("GAMEENGINE_TEST_NOISE", nullptr, 0)) {
		const auto again = stage.picture();
		int millionths = 0;
		for (auto i = rest.size(); i < stage.frame.objects.size(); ++i) {
			auto& at = stage.frame.objects[i].world.matrix;
			for (std::size_t axis = 12; axis < 15; ++axis) at[axis] += (++millionths % 10 + 1) * 1e-6;
		}
		printf("%s, noise: drawn again, %s\n", name.c_str(), text(compare(entities, again)).c_str());
		printf("%s, noise: moved by 1 to 10 millionths, %s\n", name.c_str(), text(compare(entities, stage.picture())).c_str());
	}
	stage.frame.objects = rest;
	keep(name + "_set", instanced);
	keep(name + "_entities", entities);
	const auto found = compare(instanced, entities), shown = compare(instanced, bare);
	const auto said = name + ": " + text(found) + "; the pieces show in " + std::to_string(shown.pixels);
	printf("%s\n", said.c_str());
	if (!same(found, allowed, block)) engine::test::report_failure(__FILE__, __LINE__, said);
	ENGINE_CHECK(shown.pixels > 2000); // Not two empty pictures.
	ENGINE_CHECK_EQ(stats.instance_sets, sets.size());
}
RenderObject cubes(Vec3 color = {0.7, 0.3, 0.2})
{
	RenderObject look{10, builtin_cube, builtin_lit, {}, {}, {}, {}};
	look.world = to_world(glm::translate(glm::dmat4(1), glm::dvec3(0.5, 0, -1)) * glm::rotate(glm::dmat4(1), 0.4, glm::dvec3(0, 1, 0)));
	look.surface.linear_color = color;
	return look;
}
TextureHandle texture(Stage& stage, bool srgb, const auto& pixel)
{
	auto data = std::make_shared<assets::TextureData>();
	data->width = data->height = 64;
	data->srgb = srgb;
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x)
			for (const int value : std::array<int, 4>(pixel(x, y))) data->pixels.push_back(std::uint8_t(value));
	return stage.registry.texture(stage.asset(), 1, data);
}
// The stage's last object, a set, as a renderer that never saw it draws it: the set is gone for two frames, and comes back.
Pixels drawn_anew(Stage& stage)
{
	const auto kept = stage.frame.objects.back();
	stage.frame.objects.pop_back();
	stage.draw(2);
	stage.frame.objects.push_back(kept);
	return stage.picture();
}
// A post of 4 sides bent by a skeleton whose rest pose is not its bind pose.
std::shared_ptr<assets::MeshData> bent_post()
{
	auto mesh = std::make_shared<assets::MeshData>();
	const float corner[4][2]{{-0.3f, -0.3f}, {0.3f, -0.3f}, {0.3f, 0.3f}, {-0.3f, 0.3f}};
	for (int side = 0; side < 4; ++side) {
		const auto* a = corner[side];
		const auto* b = corner[(side + 1) % 4];
		const float nx = (a[0] + b[0]) / 0.6f, nz = (a[1] + b[1]) / 0.6f;
		for (int level = 0; level < 5; ++level)
			for (const auto* c : {a, b}) {
				assets::MeshVertex v;
				v.position = {c[0], float(level) * 0.5f, c[1]};
				v.normal = {nx, 0, nz};
				v.tangent = {-nz, 0, nx, 1};
				mesh->vertices.push_back(v);
				assets::VertexInfluence follows;
				if (level == 2) { follows.binding = {0, 1, 0, 0}; follows.weight = {0.5f, 0.5f, 0, 0}; }
				else follows.binding = {std::uint16_t(level > 2 ? 1 : 0), 0, 0, 0};
				mesh->skin.influences.push_back(follows);
			}
		const auto first = std::uint32_t(side * 10);
		for (std::uint32_t level = 0; level < 4; ++level) {
			const auto k = first + level * 2;
			for (const auto i : {k, k + 2, k + 1, k + 1, k + 2, k + 3}) mesh->indices.push_back(i);
		}
	}
	assets::Joint low, high;
	low.name = "low";
	high.name = "high";
	high.parent = 0;
	high.translation = {0, 1, 0};
	high.rotation = {0, 0, 0.3826834f, 0.9238795f}; // Bent by 45 degrees at rest; bound straight.
	mesh->skin.joints = {low, high};
	assets::SkinBinding first, second;
	first.joint = 0;
	second.joint = 1;
	second.inverse_bind[13] = -1;
	first.bounds = {{-0.3f, 0, -0.3f}, {0.3f, 1, 0.3f}};
	second.bounds = {{-0.3f, 1, -0.3f}, {0.3f, 2, 0.3f}};
	mesh->skin.bindings = {first, second};
	mesh->bounds = {{-1.2f, 0, -0.3f}, {0.3f, 2, 0.3f}};
	assets::SubMesh part;
	part.index_count = std::uint32_t(mesh->indices.size());
	part.material.double_sided = true;
	mesh->submeshes = {part};
	return mesh;
}
} // namespace

ENGINE_TEST(a_set_looks_like_its_pieces_as_entities)
{
	Stage stage;
	auto spheres = cubes({0.2, 0.4, 0.8});
	spheres.entity = 11;
	spheres.mesh = builtin_sphere;
	spheres.surface.metallic = 1;
	spheres.surface.roughness = 0.3;
	same_picture(stage, "cubes", {set_of(cubes(), scattered(700, 1, 30)), set_of(spheres, scattered(90, 2, 14))});
	stage.frame.environment.ambient_occlusion = true;
	same_picture(stage, "ambient_occlusion", {set_of(cubes(), scattered(700, 1, 30))}, 400, 10);
	stage.frame.environment.ambient_occlusion = false;
	// The set's own transform stretched, and mirrored.
	auto stretched = cubes();
	stretched.world = to_world(glm::make_mat4(stretched.world.matrix.data()) * glm::scale(glm::dmat4(1), glm::dvec3(-1.4, 0.8, 1)));
	same_picture(stage, "stretched", {set_of(stretched, scattered(300, 3, 14))});
	// The editor's own lights, of a frame with none.
	stage.frame.lights.clear();
	same_picture(stage, "own_lights", {set_of(cubes(), scattered(300, 4, 20))});
	// Point and spot lights with shadows.
	stage.frame.lights = {{900001, LightKind::Point, {1, 0.8, 0.6}, 3000000, 18, {2, 5, 3}, {0, -1, 0}, 0, 0, true},
		{900002, LightKind::Spot, {0.6, 0.8, 1}, 6000000, 25, {-8, 9, 4}, {0.6, -0.75, -0.28}, 0.5, 0.8, true}};
	same_picture(stage, "point_and_spot", {set_of(cubes(), scattered(300, 5, 14))});
}

ENGINE_TEST(mirrored_textured_and_cut_out_sets_look_like_entities)
{
	Stage stage;
	// Their textures change colour at every edge of a texel, where rounding shows too.
	constexpr std::size_t sharp = 3500;
	MaterialDesc desc;
	desc.base_color_map = texture(stage, true, [](int x, int y) { return std::array<int, 4>{60 + x * 3, (x / 8 + y / 8) % 2 ? 200 : 60, 255 - y * 3, 255}; });
	// Slopes to both sides, so a tangent turned the wrong way shows.
	desc.normal_map = texture(stage, false, [](int x, int y) { return std::array<int, 4>{x % 16 < 8 ? 190 : 80, y % 32 < 8 ? 190 : 128, 210, 255}; });
	desc.uv_scale_u = 2;
	auto look = cubes({1, 1, 1});
	look.material = stage.registry.material(stage.asset(), desc);
	same_picture(stage, "normal_mapped", {set_of(look, scattered(300, 6, 14))}, sharp);
	same_picture(stage, "mirrored", {set_of(look, scattered(300, 7, 14, true))}, sharp);
	desc.normal_map = {};
	desc.alpha_mode = AlphaMode::Mask;
	desc.double_sided = true;
	desc.base_color_map = texture(stage, true, [](int x, int y) { return std::array<int, 4>{200, 180, 60, (x / 16 + y / 16) % 2 ? 255 : 0}; });
	look.material = stage.registry.material(stage.asset(), desc);
	same_picture(stage, "cut_out", {set_of(look, scattered(300, 8, 14))}, sharp);
}

ENGINE_TEST(a_blended_set_is_drawn_back_to_front)
{
	Stage stage;
	MaterialDesc glass;
	glass.alpha = 0.4;
	glass.alpha_mode = AlphaMode::Blend;
	// Red to blue across a pane: panes of one colour would look the same in any order.
	glass.base_color = {1, 1, 1};
	glass.base_color_map = texture(stage, true, [](int x, int y) { return std::array<int, 4>{x * 4, y * 4, 255 - x * 4, 255}; });
	auto look = cubes({1, 1, 1});
	look.mesh = builtin_plane; // One layer each, so an entity's own back faces make no difference.
	glass.double_sided = true;
	look.material = stage.registry.material(stage.asset(), glass);
	look.world = to_world(glm::dmat4(1));
	// Panes behind each other, in no order.
	std::vector<Transform> panes;
	const auto upright = glm::angleAxis(glm::radians(90.0), glm::dvec3(1, 0, 0));
	for (const int i : {4, 0, 7, 2, 5, 1, 6, 3}) panes.push_back({{i * 0.5 - 2, 2, i * -1.5 + 4}, {upright.x, upright.y, upright.z, upright.w}, {4, 1, 4}});
	same_picture(stage, "blended", {set_of(look, panes)});
	// Seen from behind they are listed the other way round.
	stage.frame.camera = looking({0, 5, -16}, {0, 1, 0});
	same_picture(stage, "blended_from_behind", {set_of(look, panes)});
}

ENGINE_TEST(a_skinned_model_in_a_set_stands_as_it_rests)
{
	Stage stage;
	auto look = cubes({0.8, 0.7, 0.3});
	look.mesh = stage.registry.mesh(stage.asset(), 1, bent_post());
	auto placements = scattered(150, 9, 9);
	same_picture(stage, "skinned", {set_of(look, placements)});
	// Its still copy goes with the last set of it.
	stage.draw();
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_sets, std::size_t(0));
	ENGINE_CHECK_EQ(stage.renderer.stats().meshes, std::size_t(0));
}

ENGINE_TEST(a_selected_set_is_outlined_as_its_pieces_are)
{
	Stage stage;
	auto look = cubes();
	look.outline = Outline::Primary;
	same_picture(stage, "outlined", {set_of(look, scattered(200, 10, 14))});
	// The outline comes and goes with the selection.
	look.outline = Outline::None;
	stage.frame.objects.push_back(set_of(look, scattered(200, 10, 14)));
	const auto plain = stage.picture();
	stage.frame.objects.back().outline = Outline::Selected;
	const auto selected = stage.picture();
	stage.frame.objects.back().outline = Outline::None;
	const auto again = stage.picture();
	ENGINE_CHECK(compare(plain, selected).pixels > 500);
	ENGINE_CHECK(same(compare(plain, again)));
}

// Milestone 12, slice 2c: what the editor marks of single placements.
ENGINE_TEST(marked_placements_are_left_out_or_outlined_one_by_one)
{
	Stage stage;
	const auto placements = scattered(700, 21, 20, true); // Several tiles, the mirrored ones apart.
	auto set = set_of(cubes(), placements);
	const auto marked = [&](const InstanceMarks& marks) {
		auto out = set;
		out.instances = std::make_shared<const InstanceSet>(InstanceSet{set.instances->placements, true, std::make_shared<const InstanceMarks>(marks)});
		return out;
	};
	InstanceMarks marks;
	for (std::uint32_t i = 0; i < 700; ++i) {
		if (i % 3 == 0) marks.hidden.push_back(i);
		if (i % 7 == 0) marks.selected.push_back(i); // Some of the hidden ones too: those get no outline.
	}
	marks.primary = 350;
	// The picture entities give: the hidden ones gone, and an outline each on the selected.
	const auto as_entities = [&](const InstanceMarks& m) {
		std::vector<RenderObject> out;
		auto all = entities_of(set);
		for (std::uint32_t i = 0; i < all.size(); ++i) {
			if (std::ranges::binary_search(m.hidden, i)) continue;
			if (std::ranges::binary_search(m.selected, i)) all[i].outline = m.primary == i ? Outline::Primary : Outline::Selected;
			out.push_back(all[i]);
		}
		return out;
	};
	const auto rest = stage.frame.objects;
	const auto wants = [&](const std::string& name, const RenderObject& object, const InstanceMarks& m, bool same_set) {
		if (!same_set) { stage.frame.objects = rest; stage.draw(2); }
		stage.frame.objects = rest;
		stage.frame.objects.push_back(object);
		const auto drawn = stage.picture();
		return [&stage, &rest, name, drawn, pieces = as_entities(m)] {
			stage.frame.objects = rest;
			for (const auto& piece : pieces) stage.frame.objects.push_back(piece);
			const auto wanted = stage.picture();
			keep(name + "_set", drawn);
			keep(name + "_entities", wanted);
			const auto found = compare(drawn, wanted);
			printf("%s: %s\n", name.c_str(), text(found).c_str());
			if (!same(found)) engine::test::report_failure(__FILE__, __LINE__, name + ": " + text(found));
			return wanted;
		};
	};
	// One set all along, whose marks come, change and go: only what changed is made again.
	const InstanceMarks none, only_hidden{marks.hidden, {}, {}}, only_selected{{}, marks.selected, marks.primary}, one{{}, {350}, 350};
	std::vector<std::function<Pixels()>> checks;
	checks.push_back(wants("no_marks", set, none, false));
	checks.push_back(wants("hidden", marked(only_hidden), only_hidden, true));
	checks.push_back(wants("hidden_and_selected", marked(marks), marks, true));
	checks.push_back(wants("selected", marked(only_selected), only_selected, true));
	checks.push_back(wants("one_selected", marked(one), one, true));
	const auto uploads = stage.renderer.stats().instance_uploads;
	stage.draw(3);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_uploads, uploads); // Nothing changed, nothing is written.
	checks.push_back(wants("unmarked", set, none, true));
	// And a set first drawn with its marks.
	checks.push_back(wants("made_marked", marked(marks), marks, false));
	std::vector<Pixels> wanted;
	for (const auto& check : checks) wanted.push_back(check());
	// They are different pictures.
	ENGINE_CHECK(compare(wanted[0], wanted[1]).pixels > 2000);
	ENGINE_CHECK(compare(wanted[0], wanted[3]).pixels > 1000);
	ENGINE_CHECK(compare(wanted[3], wanted[4]).pixels > 1000);
	// The outline of the whole set goes before those of single placements.
	auto whole = marked(only_selected);
	whole.outline = Outline::Primary;
	auto plain = set;
	plain.outline = Outline::Primary;
	stage.frame.objects = rest;
	stage.frame.objects.push_back(whole);
	const auto first = stage.picture();
	stage.frame.objects.back() = plain;
	const auto found = compare(first, stage.picture());
	if (!same(found)) engine::test::report_failure(__FILE__, __LINE__, "whole outline: " + text(found));
}

ENGINE_TEST(a_set_casts_shadows_only_when_asked)
{
	Stage stage;
	const auto placements = scattered(200, 12, 14);
	stage.frame.objects.push_back(set_of(cubes(), placements, true));
	const auto with = stage.picture();
	ENGINE_CHECK(stage.renderer.stats().instances_casting > 0);
	stage.frame.objects.back() = set_of(cubes(), placements, false);
	const auto without = stage.picture();
	ENGINE_CHECK_EQ(stage.renderer.stats().instances_casting, std::size_t(0));
	ENGINE_CHECK(compare(with, without).pixels > 2000);
	// Nothing in view but shadows of what stands outside it: they fall as an entity's do.
	stage.frame.objects.pop_back();
	const auto bare = stage.picture();
	std::vector<Transform> outside;
	const auto towards = -glm::normalize(glm::dvec3(-0.55, -0.7, -0.45));
	for (int i = -3; i <= 3; ++i) {
		const auto at = glm::dvec3(i * 3, 0, 0) + towards * 22.0;
		outside.push_back(place(at.x, at.y, at.z, 0.3));
	}
	auto look = cubes();
	look.world = to_world(glm::dmat4(1));
	stage.frame.objects.push_back(set_of(look, outside));
	const auto shaded = stage.picture();
	const auto stats = stage.renderer.stats();
	ENGINE_CHECK_EQ(stats.instances_drawn, std::size_t(0));
	ENGINE_CHECK(stats.instances_casting > 0);
	ENGINE_CHECK(compare(bare, shaded).pixels > 500);
}

ENGINE_TEST(an_edited_or_moved_set_is_drawn_where_it_is_now)
{
	Stage stage;
	auto placements = scattered(1000, 13, 25);
	stage.frame.objects.push_back(set_of(cubes(), placements));
	stage.frame.objects.back().world = to_world(glm::dmat4(1));
	stage.draw(2);
	const auto as_new = [&] { return drawn_anew(stage); };
	// A few placements set: in place, keeping the tiles.
	auto list = stage.frame.objects.back().instances->placements;
	list.set(std::vector<std::uint32_t>{5, 400, 401, 999}, std::vector<Transform>{place(0, 1, 5), place(2, 2, 4, 1), place(-3, 1, 6, 2), place(-1, 3, 3)});
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
	auto now = stage.picture();
	ENGINE_CHECK(same(compare(now, as_new())));
	// One taken far outside its tile, where nothing else is.
	list.set(std::vector<std::uint32_t>{12}, std::vector<Transform>{place(0, 2, 60)});
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
	stage.frame.camera = looking({0, 4, 50}, {0, 2, 60});
	now = stage.picture();
	ENGINE_CHECK(same(compare(now, as_new())));
	stage.draw();
	ENGINE_CHECK(stage.renderer.stats().instances_drawn > 0);
	stage.frame.camera = looking({0, 7, 16}, {0, 0, 0});
	// Many of them.
	std::vector<std::uint32_t> all;
	for (std::uint32_t i = 0; i < 600; ++i) all.push_back(i);
	auto elsewhere = scattered(600, 14, 25);
	stage.draw(2);
	list.set(all, elsewhere);
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
	now = stage.picture();
	ENGINE_CHECK(same(compare(now, as_new())));
	// One turned inside out, some added, some removed.
	list.set(std::vector<std::uint32_t>{7}, std::vector<Transform>{place(0, 2, 7, 0, {-1, 1, 1})});
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
	now = stage.picture();
	ENGINE_CHECK(same(compare(now, as_new())));
	list.append(scattered(200, 15, 10));
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
	now = stage.picture();
	ENGINE_CHECK_EQ(stage.renderer.stats().instances, std::size_t(1200));
	ENGINE_CHECK(same(compare(now, as_new())));
	// The set as a whole moved.
	stage.frame.objects.back().world = to_world(glm::translate(glm::dmat4(1), glm::dvec3(3, 0.5, -2)));
	now = stage.picture();
	ENGINE_CHECK(same(compare(now, as_new())));
	// Emptied: nothing is drawn, not even the mesh at the entity.
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>();
	const auto empty = stage.picture();
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_renderables, std::size_t(0));
	stage.frame.objects.pop_back();
	ENGINE_CHECK(same(compare(empty, stage.picture()), 5));
}

ENGINE_TEST(a_set_whose_look_changes_is_drawn_as_one_made_so)
{
	Stage stage;
	// Panes, so that the side a material leaves out shows, and what they cast on each other and on the ground.
	auto look = cubes({1, 1, 1});
	look.mesh = builtin_plane;
	auto placements = scattered(250, 17, 12);
	for (auto& t : placements) t.scale = {t.scale.x * 2, 1, t.scale.z * 2};
	const auto squares = texture(stage, true, [](int x, int y) { return std::array<int, 4>{250, 200, 60, (x / 16 + y / 16) % 2 ? 255 : 100}; });
	const auto set = set_of(look, placements);
	stage.frame.objects.push_back(set);
	MaterialDesc desc;
	Pixels before;
	const auto becomes = [&](const char* name, bool casts) {
		stage.frame.objects.back().material = stage.registry.material(stage.asset(), desc);
		const auto now = stage.picture();
		const auto stats = stage.renderer.stats();
		keep(std::string("look_") + name, now);
		const auto found = compare(now, drawn_anew(stage));
		const auto said = std::string(name) + ": " + text(found);
		printf("%s\n", said.c_str());
		if (!same(found, 1500)) engine::test::report_failure(__FILE__, __LINE__, said);
		ENGINE_CHECK_EQ(stats.instances_casting > 0, casts);
		if (!before.empty()) ENGINE_CHECK(compare(before, now).pixels > 4000); // It does look different.
		before = now;
		// As the set just drawn was made anew, the next look comes to a set that has been drawn for a while.
		stage.draw(2);
	};
	desc.base_color = {0.7, 0.2, 0.1};
	becomes("red", true);
	const auto first = before;
	desc.base_color = {0.1, 0.3, 0.8};
	desc.roughness = 0.2;
	desc.metallic = 0.7;
	becomes("blue_and_shiny", true);
	desc.double_sided = true;
	becomes("double_sided", true);
	desc.base_color_map = squares;
	desc.metallic = 0;
	desc.base_color = {1, 1, 1};
	becomes("textured", true);
	desc.alpha_mode = AlphaMode::Mask;
	becomes("cut_out", true);
	desc.alpha_cutoff = 0.2; // Below the holes' alpha: they close.
	becomes("cut_out_closed", true);
	desc.alpha_mode = AlphaMode::Blend;
	desc.alpha = 0.5;
	becomes("blended", false);
	desc = {};
	desc.base_color = {0.7, 0.2, 0.1};
	desc.double_sided = true;
	becomes("opaque_again", true);
	desc.double_sided = false;
	becomes("single_sided_again", true);
	ENGINE_CHECK(same(compare(first, before)));
}

ENGINE_TEST(a_set_without_shadows_in_the_scene_looks_like_entities)
{
	Stage stage;
	const auto set = set_of(cubes(), scattered(300, 18, 14));
	stage.frame.environment.shadow_quality = ShadowQuality::Off;
	same_picture(stage, "shadows_off", {set});
	stage.frame.objects.push_back(set);
	const auto off = stage.picture();
	ENGINE_CHECK_EQ(stage.renderer.stats().instances_casting, std::size_t(0));
	// Turned on and off under a set that stays.
	stage.frame.environment.shadow_quality = ShadowQuality::Medium;
	const auto on = stage.picture();
	ENGINE_CHECK(stage.renderer.stats().instances_casting > 0);
	ENGINE_CHECK(compare(off, on).pixels > 2000);
	ENGINE_CHECK(same(compare(on, drawn_anew(stage))));
	stage.frame.environment.shadow_quality = ShadowQuality::Off;
	ENGINE_CHECK(same(compare(off, stage.picture())));
	ENGINE_CHECK_EQ(stage.renderer.stats().instances_casting, std::size_t(0));
}

// What the frame after an edit costs the thread that draws, for the plan's record: printed, not asserted.
ENGINE_TEST(what_edits_of_large_sets_cost)
{
	Stage stage;
	const auto ground = stage.frame.objects;
	const auto measure = [&](const std::string& name, std::vector<std::vector<Transform>> placed) {
		stage.frame.objects = ground;
		for (std::size_t i = 0; i < placed.size(); ++i) {
			auto look = cubes();
			look.entity = 10 + i;
			look.world = to_world(glm::dmat4(1));
			stage.frame.objects.push_back(set_of(look, std::move(placed[i])));
		}
		stage.draw(5);
		// The set edited is the first; the first call after a change does all the work, whether or not it gets to draw.
		const auto cost = [&](const char* what, auto change) {
			std::vector<double> took;
			for (int i = 0; i < 9; ++i) {
				change(stage.frame.objects[1], i);
				auto& io = ImGui::GetIO();
				io.DisplaySize = {float(width), float(height)};
				ImGui::NewFrame();
				ImGui::Render();
				++stage.frame.stamp.frame;
				const auto began = std::chrono::steady_clock::now();
				(void)stage.renderer.render(stage.frame, stage.registry, ImGui::GetDrawData(), width, height);
				took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
				stage.draw(3);
			}
			std::ranges::sort(took);
			printf("%s, %s: median %.2f ms, most %.2f\n", name.c_str(), what, took[4], took[8]);
		};
		const auto with = [](RenderObject& object, const InstanceList& list) { object.instances = std::make_shared<const InstanceSet>(InstanceSet{list, true}); };
		cost("nothing changed", [](RenderObject&, int) {});
		cost("one moved", [&](RenderObject& object, int i) {
			auto list = object.instances->placements;
			list.set(std::vector<std::uint32_t>{7}, std::vector<Transform>{place(i, 1, 2)});
			with(object, list);
		});
		cost("one added", [&](RenderObject& object, int i) {
			auto list = object.instances->placements;
			list.append(std::vector<Transform>{place(i, 1, 4)});
			with(object, list);
		});
		cost("one removed", [&](RenderObject& object, int i) {
			auto list = object.instances->placements;
			list.remove(std::vector<std::uint32_t>{std::uint32_t(i * 5)});
			with(object, list);
		});
		cost("selected and deselected", [](RenderObject& object, int i) { object.outline = i % 2 ? Outline::None : Outline::Primary; });
		stage.frame.objects[1].outline = Outline::None;
		stage.draw();
	};
	const auto everything = scattered(65000, 19, 150);
	const auto part = [&](std::size_t first, std::size_t count) { return std::vector<Transform>(everything.begin() + std::ptrdiff_t(first), everything.begin() + std::ptrdiff_t(first + count)); };
	measure("a set of 20,000", {part(0, 20000)});
	measure("a set of 65,000", {everything});
	std::vector<std::vector<Transform>> kinds;
	for (std::size_t kind = 0; kind < 200; ++kind) kinds.push_back(part(kind * 100, 100));
	measure("a set of 100 among 200", kinds);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_sets, std::size_t(200));
	ENGINE_CHECK_EQ(stage.renderer.stats().instances, std::size_t(20000));
}

ENGINE_TEST(twenty_thousand_pieces_of_two_hundred_kinds_stay_within_four_thousand_renderables)
{
	Stage stage;
	// 200 kinds, 100 pieces each: every set is one tile as wide as the district.
	const auto everything = scattered(20000, 16, 150);
	for (std::size_t kind = 0; kind < 200; ++kind) {
		auto look = cubes({0.3 + double(kind % 7) * 0.1, 0.5, 0.3 + double(kind % 5) * 0.1});
		look.entity = 10 + kind;
		look.world = to_world(glm::dmat4(1));
		stage.frame.objects.push_back(set_of(look, {everything.begin() + std::ptrdiff_t(kind * 100), everything.begin() + std::ptrdiff_t(kind * 100 + 100)}));
	}
	stage.draw(3);
	const auto first = stage.renderer.stats();
	printf("%zu sets, %zu placements: %zu renderables, %zu drawn for the camera, %zu casting\n", first.instance_sets, first.instances, first.renderables, first.instances_drawn, first.instances_casting);
	ENGINE_CHECK_EQ(first.instances, std::size_t(20000));
	ENGINE_CHECK(first.renderables <= 4000);
	// The view is a wedge of the district: what stands elsewhere is not drawn, though every tile reaches into it.
	ENGINE_CHECK(first.instances_drawn > 0);
	ENGINE_CHECK(first.instances_drawn < 8000);
	ENGINE_CHECK(first.instances_casting < 8000);
	// Nothing changed: nothing is written.
	stage.draw(5);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_uploads, first.instance_uploads);
	// The view turned: the lists are written, in one write a frame, and no placement again.
	stage.frame.camera = looking({0, 7, 16}, {10, 0, 0});
	stage.draw();
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_uploads, first.instance_uploads + 1);
	// A look straight up at the sky draws none.
	stage.frame.camera = looking({0, 60, 0}, {0.1, 100, 0});
	stage.draw();
	ENGINE_CHECK_EQ(stage.renderer.stats().instances_drawn, std::size_t(0));
	ENGINE_CHECK_EQ(stage.renderer.stats().renderables, first.renderables);
}
