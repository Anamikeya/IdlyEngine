// Instance sets through the real renderer (Milestone 12, slice 2b): a set drawn at its placements gives the picture of the
// same pieces drawn as entities, but for the noise two pictures of one thing have (`same` below); what is out of view is not
// drawn; a set that did not change writes nothing to the GPU.
// The window is made and never shown. It needs OpenGL 4.1, as the hidden editor's and player's tests do.
#include "engine/test/test.h"

#include <windows.h>

#include <engine/assets/importers.h>
#include <engine/assets/skeleton.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/LevelsOfDetail.hpp>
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
		// Into variables, in MSVC's order: within one call's arguments each compiler chooses its own.
		const Vec3 scale{between(0.3, 1.6), between(0.3, 3), between(0.3, 1.6)};
		const double yaw = between(-3, 3), z = between(-reach, reach), y = between(0.3, 4), x = between(-reach, reach);
		auto t = place(x, y, z, yaw, scale);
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
// A page that is a picture (Milestone 14, slice 3b): ready at once, kept through frames that do not show it in the scene, and given
// back when another is asked for or none.
ENGINE_TEST(a_picture_for_the_screen_is_kept_until_another)
{
	Stage stage;
	const auto one = texture(stage, true, [](int, int) { return std::array{200, 40, 40, 255}; }), two = texture(stage, true, [](int, int) { return std::array{40, 200, 40, 255}; });
	const auto shown = stage.renderer.ui_picture(one, stage.registry);
	ENGINE_CHECK(shown.texture != 0 && shown.width == 64 && shown.height == 64);
	const auto draw = [&](const DesktopRenderer::UiPicture& picture) {
		auto& io = ImGui::GetIO();
		io.DisplaySize = {float(width), float(height)};
		ImGui::NewFrame();
		ImGui::GetForegroundDrawList()->AddImage(ImTextureRef(ImTextureID(picture.texture)), {10, 10}, {100, 100});
		ImGui::Render();
		++stage.frame.stamp.frame;
		for (int tries = 0; !stage.renderer.render(stage.frame, stage.registry, ImGui::GetDrawData(), width, height) && tries < 500; ++tries) Sleep(2);
	};
	for (int i = 0; i < 6; ++i) {
		const auto again = stage.renderer.ui_picture(one, stage.registry);
		ENGINE_CHECK_EQ(again.texture, shown.texture);
		draw(again);
	}
	for (int i = 0; i < 6; ++i) {
		const auto other = stage.renderer.ui_picture(two, stage.registry);
		ENGINE_CHECK(other.texture != 0);
		draw(other);
	}
	const auto none = stage.renderer.ui_picture({}, stage.registry);
	ENGINE_CHECK_EQ(none.texture, std::uint64_t{0});
	const auto held = stage.renderer.stats().texture_bytes;
	stage.draw(4);
	ENGINE_CHECK(held > 0);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, std::size_t{0});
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
namespace {
// A cube with one level of detail, itself again: what choosing levels costs, and nothing else.
std::shared_ptr<assets::MeshData> small_level_mesh()
{
	auto mesh = std::make_shared<assets::MeshData>();
	for (std::uint32_t axis = 0; axis < 3; ++axis)
		for (const float side : {-0.5f, 0.5f}) {
			const auto first = std::uint32_t(mesh->vertices.size());
			for (const auto& [u, v] : {std::pair{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}}) {
				assets::MeshVertex corner;
				corner.position[axis] = side;
				corner.position[(axis + 1) % 3] = side > 0 ? u : v;
				corner.position[(axis + 2) % 3] = side > 0 ? v : u;
				corner.normal[axis] = side * 2;
				corner.tangent = {0, 0, 0, 1};
				corner.tangent[(axis + 1) % 3] = 1;
				mesh->vertices.push_back(corner);
			}
			for (const std::uint32_t i : {0, 1, 2, 0, 2, 3}) mesh->indices.push_back(first + i);
		}
	mesh->bounds = {{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
	mesh->levels.push_back({mesh->indices, {{0, std::uint32_t(mesh->indices.size())}}, 0.01f});
	return mesh;
}
} // namespace

ENGINE_TEST(what_edits_of_large_sets_cost)
{
	Stage stage;
	const auto ground = stage.frame.objects;
	const auto measure = [&](const std::string& name, std::vector<std::vector<Transform>> placed, MeshHandle mesh = builtin_cube) {
		stage.frame.objects = ground;
		for (std::size_t i = 0; i < placed.size(); ++i) {
			auto look = cubes();
			look.entity = 10 + i;
			look.mesh = mesh;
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
	measure("a set of 20,000 with levels", {part(0, 20000)}, stage.registry.mesh(stage.asset(), 1, small_level_mesh()));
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

// Levels of detail (Milestone 12, slice 3).
namespace {
// A ball `radius` metres across the middle, dented all over, in two colours; with `levels` in all.
std::shared_ptr<assets::MeshData> dented_ball(double radius, std::uint32_t levels, bool two_parts = true)
{
	auto mesh = std::make_shared<assets::MeshData>();
	constexpr std::uint32_t slices = 48, stacks = 24;
	const auto point = [&](std::uint32_t i, std::uint32_t j) {
		const double theta = glm::pi<double>() * i / stacks, phi = glm::two_pi<double>() * (j % slices) / slices;
		const double r = i == 0 || i == stacks ? radius : radius * (1 + 0.01 * std::sin(6 * phi) * std::sin(5 * theta));
		return glm::dvec3(r * std::sin(theta) * std::cos(phi), r * std::cos(theta), r * std::sin(theta) * std::sin(phi));
	};
	for (std::uint32_t half = 0; half < (two_parts ? 2u : 1u); ++half) {
		const std::uint32_t from = half * stacks / 2, rows = two_parts ? stacks / 2 : stacks;
		const auto first = std::uint32_t(mesh->vertices.size());
		assets::SubMesh part;
		part.first_index = std::uint32_t(mesh->indices.size());
		for (std::uint32_t i = from; i <= from + rows; ++i)
			for (std::uint32_t j = 0; j < slices; ++j) {
				const auto p = point(i, j);
				const auto n = glm::normalize(p);
				assets::MeshVertex v;
				v.position = {float(p.x), float(p.y), float(p.z)};
				v.normal = {float(n.x), float(n.y), float(n.z)};
				v.tangent = {float(-n.z), 0, float(n.x), 1};
				if (i == 0 || i == stacks) v.tangent = {1, 0, 0, 1};
				mesh->vertices.push_back(v);
			}
		for (std::uint32_t i = 0; i < rows; ++i)
			for (std::uint32_t j = 0; j < slices; ++j) {
				const auto a = first + i * slices + j, b = first + i * slices + (j + 1) % slices;
				if (i + from != 0) for (const std::uint32_t k : {a, b, a + slices}) mesh->indices.push_back(k);
				if (i + from != stacks - 1) for (const std::uint32_t k : {b, b + slices, a + slices}) mesh->indices.push_back(k);
			}
		part.index_count = std::uint32_t(mesh->indices.size()) - part.first_index;
		part.material.base_color = half ? std::array<float, 4>{0.5f, 0.6f, 1, 1} : std::array<float, 4>{1, 1, 1, 1};
		mesh->submeshes.push_back(part);
	}
	const auto r = float(radius * 1.02);
	mesh->bounds = {{-r, -r, -r}, {r, r, r}};
	assets::ImportSettings settings;
	settings.lod_count = levels;
	settings.lod_ratio = 0.4f;
	settings.lod_error = 0.1f;
	assets::make_mesh_levels(*mesh, settings);
	return mesh;
}
struct Pop {
	double mean = 0;  // Of all channels, of 255.
	double share = 0; // Of the pixels that differ by more than 16 in a channel.
};
// Over the whole picture, or only over what the object covers: `shape`, its pixels by a picture without it.
Pop pop(const Pixels& a, const Pixels& b, const Pixels* empty = nullptr)
{
	Pop out;
	std::size_t pixels = 0, sum = 0, far_off = 0;
	for (std::size_t p = 0; p < a.size(); p += 4) {
		int most = 0, covered = empty ? 0 : 255;
		for (std::size_t c = 0; c < 3; ++c) {
			if (empty) covered = std::max(covered, std::abs(int(a[p + c]) - int((*empty)[p + c])));
			most = std::max(most, std::abs(int(a[p + c]) - int(b[p + c])));
		}
		if (covered <= 6) continue;
		++pixels;
		for (std::size_t c = 0; c < 3; ++c) sum += std::size_t(std::abs(int(a[p + c]) - int(b[p + c])));
		far_off += most > 16;
	}
	if (pixels) out = {double(sum) / double(pixels * 3), double(far_off) / double(pixels)};
	return out;
}
// How far from its box something `longest` metres long is when it takes so many pixels.
double distance_for(const RenderCamera& camera, double longest, double pixels)
{
	return longest * level_view(camera, height, default_level_bias).pixels / pixels;
}
// Backs away from the model and takes a picture a millimetre before and after each of its levels comes in, then on the way
// back; the slice's bound on each pair. As one entity, or as a set of one.
void no_pop(Stage& stage, const std::string& name, const std::shared_ptr<const assets::MeshData>& mesh, bool as_set)
{
	RenderObject look{10, stage.registry.mesh(stage.asset(), 1, mesh), builtin_lit, {}, {}, {}, {}};
	look.surface.linear_color = {0.75, 0.7, 0.6};
	glm::dvec3 low, high;
	for (int a = 0; a < 3; ++a) {
		low[a] = mesh->bounds.min[std::size_t(a)];
		high[a] = mesh->bounds.max[std::size_t(a)];
	}
	const auto middle = (low + high) * 0.5, half = (high - low) * 0.5;
	const double longest = 2 * std::max({half.x, half.y, half.z}), up = half.y - middle.y;
	look.world = to_world(glm::translate(glm::dmat4(1), glm::dvec3(0, up, 0)));
	auto shown = look;
	if (as_set) { shown = set_of(look, {Transform{}}); }
	std::vector<double> errors;
	for (const auto& level : mesh->levels) errors.push_back(level.error);
	const auto thresholds = level_thresholds(errors);
	ENGINE_REQUIRE(!thresholds.empty());
	const auto ground = stage.frame.objects;
	const auto at = [&](double distance) {
		// Along +x, the box's near face on x = half.x: the nearest point is straight ahead.
		const glm::dvec3 eye(middle.x + half.x + distance, up + middle.y, middle.z);
		stage.frame.camera = looking(eye, {middle.x, up + middle.y, middle.z});
		stage.frame.camera.lens.far_plane = 5000;
		stage.frame.camera.projection = to_world(glm::perspectiveRH_NO(stage.frame.camera.lens.vertical_fov_radians, stage.frame.camera.lens.aspect_ratio, 0.1, 5000.0));
	};
	const auto triangles = [&] { const auto s = stage.renderer.stats(); return as_set ? s.instance_triangles : s.object_triangles - 2; };
	const auto pair = [&](const char* way, std::size_t level, double from, double to, std::size_t was, std::size_t is) {
		stage.frame.objects = ground;
		at(from);
		const auto empty = stage.picture();
		stage.frame.objects.push_back(shown);
		// It comes to `from` from the side it was on.
		at(from > to ? from * 1.25 : from * 0.8);
		stage.draw(2);
		at(from);
		const auto before = stage.picture();
		const auto count_before = triangles();
		at(to);
		const auto after = stage.picture();
		const auto count_after = triangles();
		const auto count = [&](std::size_t k) { return k ? mesh->levels[k - 1].indices.size() / 3 : mesh->indices.size() / 3; };
		ENGINE_CHECK_EQ(std::size_t(count_before), count(was));
		ENGINE_CHECK_EQ(std::size_t(count_after), count(is));
		const auto whole = pop(before, after), object = pop(before, after, &empty);
		char said[256];
		snprintf(said, sizeof(said), "%s, %s at %.2f m, %zu to %zu triangles: mean %.4f of 255, %.3f %% of pixels over 16; of the object's own, %.2f and %.1f %%", name.c_str(), way,
			from, count(was), count(is), whole.mean, whole.share * 100, object.mean, object.share * 100);
		printf("%s\n", said);
		keep(name + "_" + std::to_string(level) + "_" + way + "_before", before);
		keep(name + "_" + std::to_string(level) + "_" + way + "_after", after);
		if (whole.mean > 2 || whole.share > 0.005) engine::test::report_failure(__FILE__, __LINE__, said);
	};
	std::size_t finer_level = 0;
	for (std::size_t k = 0; k < thresholds.size(); ++k) {
		if (k + 1 < thresholds.size() && thresholds[k + 1] == thresholds[k]) continue; // Passed over: the next is as good.
		const double coarser = distance_for(stage.frame.camera, longest, thresholds[k] * (1 - level_hysteresis)), finer = distance_for(stage.frame.camera, longest, thresholds[k]);
		pair("coarser", k + 1, coarser - 0.001, coarser + 0.001, finer_level, k + 1);
		pair("finer", k + 1, finer + 0.001, finer - 0.001, k + 1, finer_level);
		finer_level = k + 1;
	}
	stage.frame.objects = ground;
	stage.draw();
}
} // namespace

ENGINE_TEST(a_level_comes_in_without_a_pop)
{
	Stage stage;
	const auto ball = dented_ball(3, 4);
	ENGINE_REQUIRE(ball->levels.size() == 3);
	no_pop(stage, "ball_entity", ball, false);
	no_pop(stage, "ball_set", ball, true);
	// Two of the generated district's models, those whose switch changes the picture most (models/README.txt). With
	// GAMEENGINE_TEST_MODELS naming a folder, all of its .glb files instead (docs/evidence/m12-lod).
	std::string folder(1024, '\0');
	const auto length = GetEnvironmentVariableA("GAMEENGINE_TEST_MODELS", folder.data(), DWORD(folder.size()));
	if (!length || length >= folder.size()) folder = GAMEENGINE_TEST_MODELS_DIR;
	else folder.resize(length);
	std::size_t tried = 0;
	const auto read = [](const std::filesystem::path& path) {
		std::ifstream in(path, std::ios::binary);
		return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	};
	for (const auto& entry : std::filesystem::directory_iterator(folder)) {
		if (entry.path().extension() != ".glb") continue;
		const auto text = read(entry.path().string() + ".meta");
		const auto meta = assets::parse_meta(std::string(text.begin(), text.end()));
		ENGINE_REQUIRE(meta);
		const auto mesh = assets::import_glb(read(entry.path()), meta.value().settings);
		ENGINE_REQUIRE(mesh);
		if (mesh.value().levels.empty()) continue;
		no_pop(stage, entry.path().stem().string(), std::make_shared<assets::MeshData>(mesh.value()), true);
		++tried;
	}
	ENGINE_CHECK(tried >= 2);
}

ENGINE_TEST(a_level_never_drawn_takes_no_renderables)
{
	// Two levels that stray as much come in at one size, so only the coarser is ever drawn: the other is not uploaded.
	Stage stage;
	const auto needs = [&](std::shared_ptr<const assets::MeshData> mesh) {
		auto look = cubes();
		look.mesh = stage.registry.mesh(stage.asset(), 1, std::move(mesh));
		stage.frame.objects.push_back(set_of(look, scattered(100, 23, 30)));
		stage.draw(2);
		const auto stats = stage.renderer.stats();
		stage.frame.objects.pop_back();
		stage.draw(2);
		return std::pair(stats.material_instances, stats.instance_triangles);
	};
	const auto all = dented_ball(1.5, 4);
	ENGINE_REQUIRE(all->levels.size() == 3);
	auto twice = std::make_shared<assets::MeshData>(*all), without = std::make_shared<assets::MeshData>(*all);
	twice->levels[0].error = twice->levels[1].error;
	without->levels.erase(without->levels.begin());
	const auto of_all = needs(all), of_twice = needs(twice), of_without = needs(without);
	printf("material instances: %zu with 3 levels, %zu with one of them never drawn, %zu without it\n", of_all.first, of_twice.first, of_without.first);
	ENGINE_CHECK(of_twice == of_without);
	ENGINE_CHECK(of_twice.first < of_all.first);
}

ENGINE_TEST(marked_placements_are_outlined_in_the_level_they_are_drawn_in)
{
	// As the same pieces as entities, whose outlines follow their levels: near, far and at the coarsest level up close,
	// where an outline of the full model would stand off what is seen.
	Stage stage;
	stage.frame.camera = looking({0, 7, 14}, {0, 2, 0});
	auto look = cubes({0.75, 0.7, 0.6});
	look.world = to_world(glm::dmat4(1));
	look.mesh = stage.registry.mesh(stage.asset(), 1, dented_ball(3, 4));
	const auto set = set_of(look, {place(-4, 3, 0), place(4, 3, 0), place(0, 3, -60), place(9, 3, -40)});
	const auto marks = std::make_shared<const InstanceMarks>(InstanceMarks{{}, {0, 2, 3}, 0});
	auto marked = set;
	marked.instances = std::make_shared<const InstanceSet>(InstanceSet{set.instances->placements, true, marks});
	auto pieces = entities_of(set);
	for (const std::size_t i : {0, 2, 3}) pieces[i].outline = i == 0 ? Outline::Primary : Outline::Selected;
	const auto rest = stage.frame.objects;
	std::vector<Pixels> pictures;
	for (const double bias : {0.0, 64.0, default_level_bias}) { // One set all along: its outlines change level with it.
		stage.renderer.set_level_bias(bias);
		stage.frame.objects = rest;
		stage.frame.objects.push_back(marked);
		pictures.push_back(stage.picture());
		keep("marked_level_" + std::to_string(int(bias)) + "_set", pictures.back());
	}
	for (std::size_t i = 0; i < pictures.size(); ++i) {
		stage.renderer.set_level_bias(std::array{0.0, 64.0, default_level_bias}[i]);
		stage.frame.objects = rest;
		stage.frame.objects.insert(stage.frame.objects.end(), pieces.begin(), pieces.end());
		const auto wanted = stage.picture();
		keep("marked_level_" + std::to_string(i) + "_entities", wanted);
		const auto found = compare(pictures[i], wanted);
		printf("bias %d: %s\n", int(std::array{0.0, 64.0, default_level_bias}[i]), text(found).c_str());
		ENGINE_CHECK(same(found));
	}
	ENGINE_CHECK(compare(pictures[0], pictures[1]).pixels > 4000);
}

ENGINE_TEST(an_edit_leaves_the_levels_of_the_other_placements_alone)
{
	// A crowd of pieces inside the hysteresis band, drawn in the finer level because they come from nearer by. Cutting the
	// set anew must not let them all jump to the coarser one at once.
	Stage stage;
	const auto ball = dented_ball(1, 3);
	auto look = cubes();
	look.world = to_world(glm::dmat4(1));
	look.mesh = stage.registry.mesh(stage.asset(), 1, ball);
	std::vector<Transform> placements;
	for (int i = 0; i < 200; ++i) placements.push_back(place(-0.5 + 0.005 * i, 0.01 * (i % 7), 0)); // As far off as each other, by their boxes.
	const double far_enough = distance_for(stage.frame.camera, 2.04, level_thresholds(std::vector<double>{double(ball->levels[0].error)})[0]);
	const auto at = [&](double share) { stage.frame.camera = looking({0, 0, 1.02 + far_enough * share}, {0, 0, 0}); };
	const auto show = [&](const InstanceList& list) {
		stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
		stage.draw(2);
	};
	const auto full = std::uint64_t(ball->indices.size() / 3), coarser = std::uint64_t(ball->levels[0].indices.size() / 3);
	at(0.95);
	stage.frame.objects.push_back(set_of(look, placements));
	stage.draw(2);
	at(1.05);
	stage.draw(2);
	ENGINE_REQUIRE(stage.renderer.stats().instance_triangles == 200 * full);
	const auto switches = stage.renderer.stats().level_switches;
	auto list = stage.frame.objects.back().instances->placements;
	list.append(std::vector<Transform>{place(0.5, 0.5, 0)}); // New, so in the coarser one.
	show(list);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, 200 * full + coarser);
	list.remove(std::vector<std::uint32_t>{0, 3, 150}); // Those after them are others by index.
	show(list);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, 197 * full + coarser);
	std::vector<std::uint32_t> moved;
	std::vector<Transform> to;
	for (std::uint32_t i = 0; i < 150; ++i) { // So many that the set is cut anew.
		moved.push_back(i);
		to.push_back(list[i]);
		to.back().position.y += 0.01;
	}
	list.set(moved, to);
	show(list);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, 197 * full + coarser);
	ENGINE_CHECK_EQ(stage.renderer.stats().level_switches, switches);
	// One that came back in the middle, as an undo brings it, is the only new one.
	std::vector<Transform> undone;
	list.for_each([&](std::size_t, const Transform& t) { undone.push_back(t); });
	undone.insert(undone.begin() + 100, place(0.7, 0.4, 0));
	show(InstanceList(undone));
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, 197 * full + 2 * coarser);
	// Gone again, it takes the coarser level with it: no other piece had been given it.
	undone.erase(undone.begin() + 100);
	show(InstanceList(undone));
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, 197 * full + coarser);
	// The band is what they were held by: a set made there has the coarser level throughout.
	(void)drawn_anew(stage);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, 198 * coarser);
}

ENGINE_TEST(sets_and_entities_are_drawn_in_the_same_levels)
{
	Stage stage;
	stage.frame.camera = looking({0, 12, 40}, {0, 0, 0});
	auto look = cubes({0.8, 0.5, 0.3});
	// Not turned: a box in the space of a turned set is another one, and a piece at a threshold might get another level.
	look.world = to_world(glm::translate(glm::dmat4(1), glm::dvec3(0.5, 0, -1)));
	look.mesh = stage.registry.mesh(stage.asset(), 1, dented_ball(1.5, 4));
	const auto set = set_of(look, scattered(500, 21, 45, true));
	same_picture(stage, "levels", {set}, 600);
	auto outlined = set;
	outlined.outline = Outline::Primary;
	same_picture(stage, "levels_outlined", {outlined}, 600);

	stage.frame.objects.push_back(set);
	stage.draw(2);
	const auto stats = stage.renderer.stats();
	printf("%zu drawn, %zu casting, %zu renderables: %llu and %llu triangles, in full %llu and %llu\n", stats.instances_drawn, stats.instances_casting, stats.instance_renderables,
		(unsigned long long)stats.instance_triangles, (unsigned long long)stats.instance_shadow_triangles, (unsigned long long)stats.instance_triangles_full, (unsigned long long)stats.instance_shadow_triangles_full);
	const auto full = std::uint64_t(dented_ball(1.5, 1)->indices.size() / 3);
	ENGINE_CHECK_EQ(stats.instance_triangles_full, stats.instances_drawn * full);
	ENGINE_CHECK_EQ(stats.instance_shadow_triangles_full, stats.instances_casting * full);
	ENGINE_CHECK(stats.instance_triangles < stats.instance_triangles_full);
	ENGINE_CHECK(stats.instance_shadow_triangles < stats.instance_shadow_triangles_full); // Shadows too.
	// Drawn again: nothing is chosen anew, nothing written.
	const auto picture = stage.picture();
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_uploads, stats.instance_uploads);
	ENGINE_CHECK_EQ(stage.renderer.stats().level_switches, stats.level_switches);
	// In full detail when asked, and back: the picture hardly changes, and what is counted does.
	stage.renderer.set_level_bias(0);
	const auto in_full = stage.picture();
	const auto all = stage.renderer.stats();
	ENGINE_CHECK_EQ(all.instance_triangles, all.instance_triangles_full);
	ENGINE_CHECK_EQ(all.instance_shadow_triangles, all.instance_shadow_triangles_full);
	ENGINE_CHECK_EQ(all.instances_drawn, stats.instances_drawn);
	const auto differs = pop(in_full, picture);
	printf("levels against full detail: mean %.4f of 255, %.3f %% of pixels over 16\n", differs.mean, differs.share * 100);
	ENGINE_CHECK(differs.mean <= 2);
	ENGINE_CHECK(differs.share <= 0.05); // All pieces at once, not one level coming in.
	// Asked for levels again they come a little later than in a new set, which has no level to keep.
	stage.renderer.set_level_bias(default_level_bias);
	stage.draw(2);
	const auto again = stage.renderer.stats().instance_triangles;
	ENGINE_CHECK(again >= stats.instance_triangles);
	ENGINE_CHECK(again < all.instance_triangles / 2);
	(void)drawn_anew(stage);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, stats.instance_triangles);
}

ENGINE_TEST(a_changed_level_is_what_is_drawn)
{
	// The coarsest level of a large ball shows its corners: one drawn in another level cannot pass for it. A level changed to
	// is drawn as by a renderer that had it from the start, in colour, shadow and outline.
	Stage stage;
	auto ball = dented_ball(3, 4);
	RenderObject look{10, stage.registry.mesh(stage.asset(), 1, ball), builtin_lit, {}, {}, {}, {}};
	look.world = to_world(glm::translate(glm::dmat4(1), glm::dvec3(0, 3, 0)));
	look.surface.linear_color = {0.75, 0.7, 0.6};
	look.outline = Outline::Primary;
	stage.frame.camera = looking({0, 7, 14}, {0, 2, 0});
	for (const bool as_set : {false, true}) {
		stage.renderer.set_level_bias(0);
		stage.frame.objects.push_back(as_set ? set_of(look, {Transform{}}) : look);
		const auto full = stage.picture();
		stage.renderer.set_level_bias(64);
		const auto coarse = stage.picture();
		const auto shown = stage.renderer.stats();
		const auto anew = drawn_anew(stage);
		stage.renderer.set_level_bias(0);
		const auto again = stage.picture();
		keep(as_set ? "changed_set" : "changed_entity", coarse);
		const auto changed = compare(full, coarse);
		printf("%s: a change of level, %s; against one drawn so from the start, %s\n", as_set ? "set" : "entity", text(changed).c_str(), text(compare(coarse, anew)).c_str());
		ENGINE_CHECK_EQ(std::size_t(as_set ? shown.instance_triangles : shown.object_triangles - 2), ball->levels.back().indices.size() / 3);
		ENGINE_CHECK(changed.pixels > 4000);
		ENGINE_CHECK(same(compare(coarse, anew)));
		ENGINE_CHECK(same(compare(full, again)));
		stage.frame.objects.pop_back();
		stage.draw(2);
	}
}

ENGINE_TEST(a_level_does_not_flicker_at_its_threshold)
{
	Stage stage;
	const auto ball = dented_ball(1, 3);
	RenderObject look{10, stage.registry.mesh(stage.asset(), 1, ball), builtin_lit, {}, {}, {}, {}};
	look.world = to_world(glm::dmat4(1));
	const double far_enough = distance_for(stage.frame.camera, 2.04, level_thresholds(std::vector<double>{double(ball->levels[0].error)})[0]);
	for (const bool as_set : {false, true}) {
		stage.frame.objects.push_back(as_set ? set_of(look, {Transform{}}) : look);
		const auto at = [&](double share) {
			stage.frame.camera = looking({0, 0, 1.02 + far_enough * share}, {0, 0, 0});
			stage.draw();
		};
		at(0.99);
		printf("%.2f m, threshold at %.2f m, %llu triangles\n", 1.02 + far_enough * 0.99, 1.02 + far_enough, (unsigned long long)(stage.renderer.stats().object_triangles + stage.renderer.stats().instance_triangles));
		const auto before = stage.renderer.stats().level_switches;
		for (int i = 0; i < 20; ++i) at(i % 2 ? 0.98 : 1.09); // Both sides of the threshold, within the band.
		ENGINE_CHECK_EQ(stage.renderer.stats().level_switches, before);
		at(1.13);
		ENGINE_CHECK_EQ(stage.renderer.stats().level_switches, before + 1);
		for (int i = 0; i < 20; ++i) at(i % 2 ? 1.02 : 1.13);
		ENGINE_CHECK_EQ(stage.renderer.stats().level_switches, before + 1);
		at(0.98);
		ENGINE_CHECK_EQ(stage.renderer.stats().level_switches, before + 2);
		stage.frame.objects.pop_back();
		stage.draw();
	}
}

ENGINE_TEST(sets_with_levels_follow_edits_marks_and_their_look)
{
	Stage stage;
	stage.frame.camera = looking({0, 12, 40}, {0, 0, 0});
	auto look = cubes({0.4, 0.6, 0.8});
	look.mesh = stage.registry.mesh(stage.asset(), 1, dented_ball(1.5, 4));
	auto placements = scattered(400, 22, 40);
	placements[6] = place(-9, 3, 14, 0, {0.1, 0.1, 0.1});
	stage.frame.objects.push_back(set_of(look, placements));
	stage.draw(3);
	// One moved up close and one grown: each takes the level it now needs.
	const auto near_by = place(1, 9, 30);
	placements[5] = near_by;
	placements[6] = place(-9, 3, 14, 0, {2.5, 2.5, 2.5});
	auto list = stage.frame.objects.back().instances->placements;
	list.set(std::vector<std::uint32_t>{5, 6}, std::vector<Transform>{placements[5], placements[6]});
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{list, true});
	const auto edited = stage.picture();
	const auto stats = stage.renderer.stats();
	const auto anew = drawn_anew(stage);
	const auto found = compare(edited, anew);
	printf("edited: %s\n", text(found).c_str());
	ENGINE_CHECK(same(found, 600));
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, stats.instance_triangles);
	// The whole set moved away: all coarser.
	auto moved = stage.frame.objects.back();
	moved.world = to_world(glm::translate(glm::dmat4(1), glm::dvec3(0, 0, -120)) * glm::make_mat4(moved.world.matrix.data()));
	std::swap(stage.frame.objects.back(), moved);
	stage.draw(2);
	const auto away = stage.renderer.stats();
	ENGINE_CHECK(away.instance_triangles * stats.instance_triangles_full < stats.instance_triangles * away.instance_triangles_full);
	std::swap(stage.frame.objects.back(), moved);
	stage.draw(2);
	// Blended: drawn back to front by one list, so in full detail.
	MaterialDesc glass;
	glass.alpha_mode = AlphaMode::Blend;
	glass.alpha = 0.5;
	stage.frame.objects.back().material = stage.registry.material(stage.asset(), glass);
	const auto blended = stage.picture();
	const auto through = stage.renderer.stats();
	ENGINE_CHECK_EQ(through.instance_triangles, through.instance_triangles_full);
	ENGINE_CHECK(same(compare(blended, drawn_anew(stage)), 1500));
	stage.frame.objects.back().material = builtin_lit;
	const auto opaque = stage.picture();
	ENGINE_CHECK(stage.renderer.stats().instance_triangles < stage.renderer.stats().instance_triangles_full);
	ENGINE_CHECK(same(compare(opaque, anew), 600));
	// Gone, with its meshes.
	stage.frame.objects.pop_back();
	stage.draw(3);
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_renderables, std::size_t(0));
	ENGINE_CHECK_EQ(stage.renderer.stats().instance_triangles, std::uint64_t(0));
}

// Milestone 14, slice 0: the bytes the renderer counts are the sizes worked out by hand here, by kind; an image used as a
// colour and as data is there twice; the largest come first; and what goes takes its bytes with it.
ENGINE_TEST(the_bytes_counted_are_those_worked_out_by_hand)
{
	Stage stage;
	stage.draw(2);
	const auto before = stage.renderer.stats();
	ENGINE_CHECK_EQ(before.texture_bytes, std::size_t(0));
	ENGINE_CHECK_EQ(before.mesh_bytes, std::size_t(0));
	// The viewport and the outline's mask, each 4 bytes of colour and 4 of depth a pixel; the preview's 256 x 256 the
	// same; the thumbnails' depth of 128 x 128.
	constexpr std::size_t targets = 640 * 360 * (4 + 4) * 2 + 256 * 256 * (4 + 4) + 128 * 128 * 4;
	ENGINE_CHECK_EQ(before.target_bytes, targets);
	ENGINE_CHECK(before.other_bytes > 512 * 512 * 4 * 6); // The sky's cube alone.

	const auto image = [](std::uint32_t w, std::uint32_t h) {
		return std::make_shared<const assets::TextureData>(assets::TextureData{w, h, assets::TextureFormat::Rgba8, true, std::vector<std::uint8_t>(std::size_t(w) * h * 4, 200)});
	};
	// 256 x 256 with its mips: 65536 + 16384 + 4096 + 1024 + 256 + 64 + 16 + 4 + 1 texels of 4 bytes. 64 x 16: 1024 + 256 + 64 +
	// 16 (8 x 2) + 4 (4 x 1) + 2 + 1.
	constexpr std::size_t square = 87381 * 4, strip = 1367 * 4;
	// A triangle and a second level of detail are 3 vertices of 52 bytes and 6 indices of 4; with a 64 x 16 image inside it.
	auto model = std::make_shared<assets::MeshData>();
	model->vertices.resize(3);
	model->vertices[1].position = {1, 0, 0};
	model->vertices[2].position = {0, 1, 0};
	for (auto& v : model->vertices) v.normal = {0, 0, 1};
	model->indices = {0, 1, 2};
	model->bounds = {{0, 0, 0}, {1, 1, 0}};
	model->images.push_back(image(64, 16));
	assets::SubMesh whole;
	whole.index_count = 3;
	whole.material.image = 0;
	model->submeshes.push_back(whole);
	model->levels.push_back({{0, 1, 2}, {{0, 3}}, 0.01f});
	constexpr std::size_t geometry = 3 * 52 + 6 * 4;

	const auto model_id = stage.asset(), once_id = stage.asset(), twice_id = stage.asset();
	const auto mesh = stage.registry.mesh(model_id, 1, model);
	const auto once = stage.registry.texture(once_id, 1, image(256, 256)), twice = stage.registry.texture(twice_id, 1, image(256, 256));
	MaterialDesc material;
	material.base_color_map = twice;
	material.normal_map = once;
	material.occlusion_map = twice; // Data now, so a second copy.
	material.metallic_roughness_map = twice;
	const auto handle = stage.registry.material(stage.asset(), material);
	stage.frame.objects.push_back({2, mesh, builtin_lit, to_world(glm::dmat4(1)), {}, {}, {}});
	stage.frame.objects.push_back({3, builtin_cube, handle, to_world(glm::translate(glm::dmat4(1), glm::dvec3(3, 1, 0))), {}, {}, {}});
	stage.draw(2);
	const auto held = stage.renderer.stats();
	ENGINE_CHECK_EQ(held.texture_bytes, 3 * square + strip);
	ENGINE_CHECK_EQ(held.mesh_bytes, geometry);
	ENGINE_CHECK_EQ(held.target_bytes, targets);
	ENGINE_CHECK_EQ(held.other_bytes, before.other_bytes);
	ENGINE_CHECK_EQ(held.gpu_bytes(), 3 * square + strip + geometry + targets + before.other_bytes);
	const auto largest = stage.renderer.largest_assets(stage.registry, 10);
	ENGINE_REQUIRE(largest.size() == 3);
	ENGINE_CHECK(largest[0].id == twice_id && largest[0].bytes == 2 * square && largest[0].type == assets::AssetType::Texture);
	ENGINE_CHECK(largest[1].id == once_id && largest[1].bytes == square);
	ENGINE_CHECK(largest[2].id == model_id && largest[2].bytes == geometry + strip && largest[2].type == assets::AssetType::Mesh);
	ENGINE_CHECK_EQ(stage.renderer.largest_assets(stage.registry, 1).size(), std::size_t(1));
	// Decoded, in main memory: 48 bytes a vertex, and no mips.
	assets::HeldBytes decoded;
	stage.registry.count_held(decoded);
	stage.registry.count_held(decoded); // Counted once, whoever holds it.
	ENGINE_CHECK_EQ(decoded.textures, std::size_t(2 * 256 * 256 * 4 + 64 * 16 * 4));
	ENGINE_CHECK_EQ(decoded.meshes, 3 * sizeof(assets::MeshVertex) + 6 * 4 + sizeof(assets::SubMesh) + sizeof(assets::IndexRange));

	// A placed set of it: 5 placements take a row of 15 texels of 16 bytes, and its list a row of 1024 of 4.
	auto placements = std::vector<Transform>(5);
	for (std::size_t i = 0; i < placements.size(); ++i) placements[i].position.x = double(i);
	stage.frame.objects.push_back({4, builtin_cube, builtin_lit, to_world(glm::dmat4(1)), {}, {}, {}});
	stage.frame.objects.back().instances = std::make_shared<const InstanceSet>(InstanceSet{InstanceList(placements), true});
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().other_bytes, before.other_bytes + 15 * 16 + 1024 * 4);

	stage.frame.objects.resize(1);
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().texture_bytes, std::size_t(0));
	ENGINE_CHECK_EQ(stage.renderer.stats().mesh_bytes, std::size_t(0));
	stage.renderer.resize_viewport(320, 180);
	ENGINE_CHECK_EQ(stage.renderer.stats().target_bytes, targets - (640 * 360 - 320 * 180) * 16);
}

// The kinds the case above has not: a skinned model, its copy at rest for a set, a crowd with its baked animation, particles.
ENGINE_TEST(the_bytes_of_skins_crowds_and_particles_are_counted_too)
{
	Stage stage;
	stage.draw(2);
	const auto before = stage.renderer.stats();
	const auto post = bent_post(); // 40 vertices, 96 indices.
	const auto id = stage.asset();
	const auto mesh = stage.registry.mesh(id, 1, post);
	// A vertex is 52 bytes, and 24 more for its four bones (2 bytes each) and weights (4 each).
	constexpr std::size_t skinned = 40 * (52 + 24) + 96 * 4, at_rest = 40 * 52 + 96 * 4;
	stage.frame.objects.push_back({2, mesh, builtin_lit, to_world(glm::dmat4(1)), {}, {}, {}});
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().mesh_bytes, skinned);
	ENGINE_CHECK_EQ(stage.renderer.stats().other_bytes, before.other_bytes);

	// In a set it is drawn as it rests, from a second copy without bones; the set's own textures are as in the case above.
	stage.frame.objects.push_back(set_of({3, mesh, builtin_lit, to_world(glm::dmat4(1)), {}, {}, {}}, {place(2, 0, 0), place(4, 0, 0)}));
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().mesh_bytes, skinned + at_rest);
	const auto largest = stage.renderer.largest_assets(stage.registry, 10);
	ENGINE_REQUIRE(largest.size() == 1);
	ENGINE_CHECK(largest[0].id == id && largest[0].bytes == skinned + at_rest);
	stage.frame.objects.pop_back();
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().mesh_bytes, skinned);
	const auto without = stage.renderer.stats().other_bytes; // The sets' shared list keeps its row.

	// Two baked frames of 40 vertices: a position of 8 bytes and a normal of 4 each. The crowd's places: 64 at the least, of 64 bytes.
	auto baked = std::make_shared<VertexAnimation>();
	baked->id = 77;
	baked->vertex_count = baked->width = 40;
	baked->rows_per_frame = 1;
	baked->frames = 2;
	baked->positions.resize(2 * 40 * 4);
	baked->normals.resize(2 * 40 * 4);
	auto crowd = std::make_shared<Crowd>();
	crowd->animation = baked;
	crowd->instances.resize(3);
	stage.frame.objects.push_back({4, mesh, builtin_lit, to_world(glm::dmat4(1)), {}, {}, {}});
	stage.frame.objects.back().crowd = crowd;
	stage.draw(2);
	constexpr std::size_t crowded = 2 * 40 * (8 + 4) + 64 * 64;
	ENGINE_CHECK_EQ(stage.renderer.stats().crowds, std::size_t(1));
	ENGINE_CHECK_EQ(stage.renderer.stats().other_bytes, without + crowded);

	// Particles have room for 64 at the least: 4 corners of 36 bytes and 6 indices of 4 each.
	RenderParticles sparks;
	sparks.key = 5;
	sparks.particles.resize(3);
	for (auto& p : sparks.particles) p.size = 0.1f;
	stage.frame.particles.push_back(sparks);
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().other_bytes, without + crowded + 64 * (4 * 36 + 6 * 4));

	stage.frame.particles.clear();
	stage.frame.objects.resize(1);
	stage.draw(2);
	ENGINE_CHECK_EQ(stage.renderer.stats().mesh_bytes, std::size_t(0));
	ENGINE_CHECK_EQ(stage.renderer.stats().other_bytes, without);
}

// The pictures timed offscreen take time and leave the renderer as it was: the next picture is the same.
ENGINE_TEST(pictures_are_timed_offscreen_and_change_nothing)
{
	Stage stage;
	for (int i = 0; i < 20; ++i)
		stage.frame.objects.push_back({EntityId(10 + i), builtin_sphere, builtin_lit, to_world(glm::translate(glm::dmat4(1), glm::dvec3(i - 10, 1, i % 5))), {}, {}, {}});
	const auto before = stage.picture();
	const auto time = [&](const FrameSnapshot& frame, PicturePart part, unsigned count) {
		ImGui::NewFrame();
		ImGui::Render();
		return stage.renderer.time_pictures(frame, stage.registry, ImGui::GetDrawData(), width, height, part, count);
	};
	auto outlined = stage.frame;
	outlined.objects.back().outline = Outline::Primary;
	for (const auto part : {PicturePart::Scene, PicturePart::Whole})
		for (const auto* frame : {&stage.frame, &outlined}) {
			const auto batch = time(*frame, part, 8);
			ENGINE_CHECK(batch.seconds > 0);
			ENGINE_CHECK(batch.thread_seconds >= 0);
		}
	const auto none = time(stage.frame, PicturePart::Whole, 0);
	ENGINE_CHECK_EQ(none.seconds, 0.0);
	// Its own targets are counted: 8 bytes of colour and 4 of depth a pixel, and the window's 4. They go when the timing ends.
	constexpr std::size_t targets = 640 * 360 * 16 + 256 * 256 * 8 + 128 * 128 * 4;
	ENGINE_CHECK_EQ(stage.renderer.stats().target_bytes, targets + 640 * 360 * 16);
	stage.renderer.end_timing();
	ENGINE_CHECK_EQ(stage.renderer.stats().target_bytes, targets);
	ENGINE_CHECK(same(compare(before, stage.picture()), 600));
	const auto formats = describe(stage.renderer.texture_formats());
	printf("%s\n", formats.c_str());
	ENGINE_CHECK(formats.starts_with("ASTC "));
}
