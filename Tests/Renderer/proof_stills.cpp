// Pictures of the interaction proof as it plays (Milestone 14, slices 1c and 2c), for somebody to look at: the game runs with a plan of
// Tests/Player/proof_player.h from a file, and is drawn in a window that is never shown. Not a test.
//   proof_stills <project folder> <sheet.png> <plan file> <first tick> <last tick> <every> <columns> <camera>...
// A camera is "game" for the game's own, or x,y,z,x,y,z: from where, to where. A sheet has a row for each camera, and goes on
// below after so many columns. What the person was doing at each picture goes to stdout, and after them for every step of every action
// up to the last tick the worst that was measured of the body against what is drawn (PlaySession::body_fit), with the tick it was at.
//   proof_stills --record <project folder> <plan file> <input file>
// draws nothing and writes what the plan pressed as an input file of the headless player (docs/PLAYER.md), with the plan's comment
// lines and its lines `expect ...` at the ticks they are reached at: how the round in Templates/Room's whole_round.test was made.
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
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::renderer;
namespace fs = std::filesystem;

namespace {

// The worst of each kind, by action and step.
struct Worst {
	struct One {
		double much = 0;
		std::uint64_t at = 0, first = 0, last = 0; // The worst, and from when to when it was over 4 mm.
	};
	std::map<std::string, One> all;
	void look(const std::string& what, double much, std::uint64_t tick)
	{
		auto& w = all[what];
		if (much > w.much) w.much = much, w.at = tick;
		if (much > 0.004) w.first = w.first ? w.first : tick, w.last = tick;
	}
	void tick(test::ProofPlayer& person, std::uint64_t now)
	{
		auto& run = person.game().run();
		const auto fit = run.body_fit(run.game()->controlled());
		if (!fit) return;
		const auto r = person.report();
		const std::string when = (r.action.empty() ? r.posture : r.action + " / " + r.step) + ": ";
		for (std::size_t i = 0; i < 2; ++i) {
			const std::string side = i == 0 ? "left" : "right";
			if (fit->hands[i].on_grip) look(when + side + " palm off its grip", fit->hands[i].off, now);
			if (fit->feet[i]) {
				look(when + side + " foot over the floor", fit->feet[i]->above, now);
				look(when + side + " foot sunk", -fit->feet[i]->above, now);
			}
		}
		if (fit->hips) look(when + "hips over the seat", fit->hips->above, now), look(when + "hips sunk", -fit->hips->above, now);
		for (const auto& in : fit->in) {
			const auto what = run.scene().inspect(in.entity);
			look(when + in.limb + " in " + (what ? what->name : "?"), in.depth, now);
		}
	}
	void print() const
	{
		for (const auto& [what, w] : all) {
			if (w.much > 0.004) std::printf("%-72s %6.1f mm, tick %llu of %llu to %llu\n", what.c_str(), w.much * 1000, static_cast<unsigned long long>(w.at), static_cast<unsigned long long>(w.first), static_cast<unsigned long long>(w.last));
		}
	}
};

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

// The keys and the mouse of a plan, as lines of an input file.
int record(const fs::path& project, const fs::path& plan, const fs::path& to)
{
	auto opened = test::ProofPlayer::open(project);
	std::ifstream in(plan, std::ios::binary);
	if (!opened || !in) {
		return stop("The project or the plan does not open");
	}
	std::string orders;
	std::map<std::size_t, std::vector<std::string>> said; // By the number of orders before them.
	std::size_t number = 0;
	for (std::string line; std::getline(in, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.empty()) continue;
		if (line.starts_with("#") || line.starts_with("expect ")) {
			said[number].push_back(line);
		} else {
			orders += line + "\n";
			++number;
		}
	}
	test::ProofPlayer person(std::move(opened), orders);
	std::vector<std::pair<std::uint64_t, std::string>> lines;
	using Held = std::array<double, 4>; // move_x, move_y, and the look.
	Held held{};
	std::uint64_t since = 1, tick = 0;
	const auto close = [&](const Held& next) {
		if (next == held) return;
		const std::string from = "tick " + std::to_string(since) + "-" + std::to_string(tick - 1) + ": ";
		char text[96];
		if (held[0] != 0 || held[1] != 0) {
			std::snprintf(text, sizeof text, "axis move_x %.9g move_y %.9g", held[0], held[1]);
			lines.emplace_back(since, from + text);
		}
		if (held[2] != 0 || held[3] != 0) {
			std::snprintf(text, sizeof text, "look %.17g %.17g", held[2], held[3]);
			lines.emplace_back(since, from + text);
		}
		held = next;
		since = tick;
	};
	const auto tell = [&] {
		while (!said.empty() && said.begin()->first <= person.order_number()) {
			for (const auto& text : said.begin()->second) {
				lines.emplace_back(std::max<std::uint64_t>(tick, 2) - 1, text.starts_with("#") ? text : "tick " + std::to_string(std::max<std::uint64_t>(tick, 2) - 1) + ": " + text);
			}
			said.erase(said.begin());
		}
	};
	while (!person.finished()) {
		const auto input = person.input();
		++tick;
		close({input.axis("move_x").value_or(0), input.axis("move_y").value_or(0), input.look_x, input.look_y});
		tell();
		for (const char* action : {"Interact", "InteractNext", "PutDown"}) {
			if (input.went_down(action).value_or(false)) lines.emplace_back(tick, "tick " + std::to_string(tick) + ": press " + action);
		}
		person.frame(input, 1, false);
	}
	++tick;
	close({});
	if (person.gave_up()) {
		return stop("gave up at " + person.order());
	}
	std::ranges::stable_sort(lines, {}, &std::pair<std::uint64_t, std::string>::first);
	std::ofstream out(to, std::ios::binary);
	for (const auto& [at, text] : lines) out << text << "\n";
	std::printf("%llu ticks\n", static_cast<unsigned long long>(tick - 1));
	return 0;
}

} // namespace

int main(int argc, char** argv)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	if (argc == 5 && std::string(argv[1]) == "--record") {
		return record(argv[2], argv[3], argv[4]);
	}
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
		Worst worst;
		for (std::uint64_t tick = 1; tick <= last; ++tick) {
			person.frame(person.input(), 1, false);
			const auto frame = game.frame(double(cell_width) / cell_height);
			worst.tick(person, tick);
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
		worst.print();
		if (person.gave_up()) std::printf("gave up at %s\n", person.order().c_str());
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
