#pragma once
// The real renderer in a window that is made and never shown, with a ground and a sun, for tests that compare its pictures.
#include "engine/test/test.h"

#include <windows.h>

#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/ResourceRegistry.hpp>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace renderer_stage {
using namespace engine;
using namespace engine::renderer;

inline constexpr unsigned width = 640, height = 360;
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
inline WorldTransform to_world(const glm::dmat4& m)
{
	WorldTransform out;
	std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
	return out;
}
inline glm::dmat4 matrix(const Transform& t)
{
	return glm::translate(glm::dmat4(1), glm::dvec3(t.position.x, t.position.y, t.position.z)) *
		glm::mat4_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z)) * glm::scale(glm::dmat4(1), glm::dvec3(t.scale.x, t.scale.y, t.scale.z));
}
inline RenderCamera looking(const glm::dvec3& from, const glm::dvec3& at)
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
	// As after Android's Home: the registry stays, everything on the GPU goes with the renderer.
	void make_renderer_again()
	{
		std::destroy_at(&renderer);
		std::construct_at(&renderer, window.window, std::filesystem::path(GAMEENGINE_TEST_MATERIALS_DIR));
		renderer.resize_viewport(width, height);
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

struct Difference {
	std::size_t pixels = 0; // That differ by more than 6 of 255 in a channel.
	int most = 0;
	double block = 0;       // The most a block of 8 x 8 pixels differs by on average, in a channel.
};
inline Difference compare(const Pixels& a, const Pixels& b)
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
inline void keep(const std::string& name, const Pixels& pixels)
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
inline bool same(const Difference& found, std::size_t allowed = 400, double block = 4) { return found.pixels <= allowed && found.block < block; }
inline std::string text(const Difference& found)
{
	return std::to_string(found.pixels) + " pixels differ, by at most " + std::to_string(found.most) + ", a block by at most " + std::to_string(found.block);
}
} // namespace renderer_stage
