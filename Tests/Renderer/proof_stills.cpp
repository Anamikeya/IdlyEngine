// Pictures of the interaction proof as it plays (Milestone 14, slices 1c and 2c), for somebody to look at: the game runs with a plan of
// Tests/Player/proof_player.h from a file, and is drawn in a window that is never shown. Not a test.
//   proof_stills <project folder> <sheet.png> <plan file> <first tick> <last tick> <every> <columns> <camera>...
// A camera is "game" for the game's own, or x,y,z,x,y,z: from where, to where. A sheet has a row for each camera, and goes on
// below after so many columns. What the person was doing at each picture goes to stdout.
#include "../Player/proof_player.h"

#include <windows.h>

#include <glm/glm.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <engine/remote/png.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::renderer;
namespace fs = std::filesystem;

namespace {

unsigned cell_width = 400, cell_height = 400; // 640 by 360 when every picture is the game's own.

WorldTransform to_world(const glm::dmat4& m)
{
	WorldTransform out;
	std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
	return out;
}

RenderCamera looking(const std::vector<double>& v)
{
	RenderCamera camera;
	camera.lens.vertical_fov_radians = glm::radians(45.0);
	camera.lens.aspect_ratio = double(cell_width) / cell_height;
	camera.lens.near_plane = 0.05;
	const auto view = glm::lookAtRH(glm::dvec3(v[0], v[1], v[2]), glm::dvec3(v[3], v[4], v[5]), glm::dvec3(0, 1, 0));
	camera.view = to_world(view);
	camera.world = to_world(glm::inverse(view));
	camera.projection = to_world(
		glm::perspectiveRH_NO(camera.lens.vertical_fov_radians, camera.lens.aspect_ratio, camera.lens.near_plane, camera.lens.far_plane));
	return camera;
}

std::vector<std::uint8_t> draw(DesktopRenderer& renderer, const ResourceRegistry& resources, FrameSnapshot frame)
{
	int drawn = 0;
	for (int tries = 0; drawn < 3 && tries < 1500; ++tries) {
		ImGui::GetIO().DisplaySize = {float(cell_width), float(cell_height)};
		ImGui::NewFrame();
		ImGui::Render();
		if (renderer.render(frame, resources, ImGui::GetDrawData(), cell_width, cell_height)) {
			++drawn;
		} else {
			Sleep(1);
		}
	}
	std::vector<std::uint8_t> pixels;
	for (int tries = 0; pixels.empty() && tries < 500; ++tries) {
		pixels = renderer.readback_viewport();
		if (pixels.empty()) {
			Sleep(1);
		}
	}
	return pixels;
}

int stop(const std::string& why)
{
	std::fprintf(stderr, "%s\n", why.c_str());
	return 1;
}

} // namespace

int main(int argc, char** argv)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	if (argc < 9) {
		return stop("proof_stills <project folder> <sheet.png> <plan file> <first tick> <last tick> <every> <columns> <camera>...");
	}
	auto opened = test::ProofPlayer::open(fs::path(argv[1]));
	if (!opened) {
		return stop("The project does not open");
	}
	std::ifstream in(argv[3], std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	const std::uint64_t first = std::strtoull(argv[4], nullptr, 10), last = std::strtoull(argv[5], nullptr, 10);
	const std::uint64_t every = std::max<std::uint64_t>(std::strtoull(argv[6], nullptr, 10), 1);
	const std::size_t columns = std::max<std::size_t>(std::strtoull(argv[7], nullptr, 10), 1);
	test::ProofPlayer person(std::move(opened), text.str());
	auto& game = person.game();
	std::vector<std::vector<double>> cameras; // Empty: the game's.
	for (int i = 8; i < argc; ++i) {
		std::vector<double> numbers;
		if (std::string(argv[i]) != "game") {
			std::stringstream list(argv[i]);
			for (std::string number; std::getline(list, number, ',');) {
				numbers.push_back(std::atof(number.c_str()));
			}
			if (numbers.size() != 6) {
				return stop("A camera is six numbers");
			}
		}
		cameras.push_back(numbers);
	}

	if (std::ranges::all_of(cameras, [](const auto& c) { return c.empty(); })) {
		cell_width = 640;
		cell_height = 360;
	}
	WNDCLASSW type{};
	type.style = CS_OWNDC;
	type.lpfnWndProc = DefWindowProcW;
	type.hInstance = GetModuleHandleW(nullptr);
	type.lpszClassName = L"proof_stills";
	RegisterClassW(&type);
	const HWND window = CreateWindowExW(0, type.lpszClassName, L"", WS_POPUP, 0, 0, int(cell_width), int(cell_height), nullptr, nullptr, type.hInstance, nullptr);
	ImGui::CreateContext();
	ImGui::GetIO().IniFilename = nullptr;
	int result = 0;
	try {
		DesktopRenderer renderer(window, GAMEENGINE_TEST_MATERIALS_DIR);
		renderer.set_vsync(false);
		renderer.resize_viewport(cell_width, cell_height);
		game.set_interpolation(false);
		const std::size_t pictures = (last - first) / every + 1, blocks = (pictures + columns - 1) / columns;
		const std::size_t width = std::min(columns, pictures) * cell_width, height = blocks * cameras.size() * cell_height;
		std::vector<std::uint8_t> sheet(width * height * 4, 255);
		std::size_t done = 0;
		for (std::uint64_t tick = 1; tick <= last; ++tick) {
			person.frame(person.input(), 1, false);
			const auto frame = game.frame(double(cell_width) / cell_height);
			for (const auto& message : game.take_messages()) {
				std::printf("tick %llu: %s\n", static_cast<unsigned long long>(tick), message.c_str());
			}
			if (tick < first || (tick - first) % every != 0 || !frame) {
				continue;
			}
			{
				const auto r = person.report();
				std::printf("%zu: tick %llu %s / %s, body %.3f %.3f %.3f facing %.1f, chair %.3f, drawer %.3f, door %.1f\n", done, static_cast<unsigned long long>(tick),
					r.action.c_str(), r.step.c_str(), r.body.x, r.body.y, r.body.z, glm::degrees(r.body.facing), r.chair, r.drawer, r.door);
			}
			for (std::size_t c = 0; c < cameras.size(); ++c) {
				FrameSnapshot shown = *frame.value();
				if (!cameras[c].empty()) {
					shown.camera = looking(cameras[c]);
				}
				const auto pixels = draw(renderer, game.resources(), std::move(shown));
				if (pixels.size() != std::size_t{cell_width} * cell_height * 4) {
					throw std::runtime_error("no picture");
				}
				const std::size_t top = (done / columns * cameras.size() + c) * cell_height, left = done % columns * cell_width;
				for (std::size_t y = 0; y < cell_height; ++y) {
					std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(y * cell_width * 4), (cell_width - 2) * 4,
						sheet.begin() + static_cast<std::ptrdiff_t>(((top + y) * width + left) * 4));
				}
			}
			++done;
		}
		for (std::size_t i = 3; i < sheet.size(); i += 4) {
			sheet[i] = 255;
		}
		const auto png = remote::encode_png(sheet, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
		if (!png) {
			throw std::runtime_error(png.error().message);
		}
		std::ofstream out(argv[2], std::ios::binary);
		out.write(reinterpret_cast<const char*>(png.value().data()), static_cast<std::streamsize>(png.value().size()));
	} catch (const std::exception& e) {
		result = stop(e.what());
	}
	ImGui::DestroyContext();
	DestroyWindow(window);
	return result;
}
