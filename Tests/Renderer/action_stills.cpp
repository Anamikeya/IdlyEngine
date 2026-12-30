// Pictures of the action layer (Milestone 14, slice 1b): the mannequin with its palm on grips at several heights and
// distances, and mirrored clips, each from its side and from the front. Not a test: somebody has to look at them.
//   action_stills.exe <folder> | --cost
// Writes one PNG a sheet there and prints what each picture's hand did. The window is made and never shown.
// --cost, with no window: what one character more costs a tick, walking, with an action, and with an action and a hand on a grip.
#include "../Animation/mannequin.h"

#include <windows.h>

#include <engine/remote/png.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/ResourceRegistry.hpp>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::renderer;
namespace fs = std::filesystem;

namespace {

constexpr unsigned cell_width = 380, cell_height = 460;
constexpr double tick = 1.0 / 60;

WorldTransform to_world(const glm::dmat4& m)
{
	WorldTransform out;
	std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
	return out;
}

RenderCamera looking(const glm::dvec3& from, const glm::dvec3& at)
{
	RenderCamera camera;
	camera.lens.vertical_fov_radians = glm::radians(35.0);
	camera.lens.aspect_ratio = double(cell_width) / cell_height;
	const auto view = glm::lookAtRH(from, at, glm::dvec3(0, 1, 0));
	camera.view = to_world(view);
	camera.world = to_world(glm::inverse(view));
	camera.projection = to_world(
		glm::perspectiveRH_NO(camera.lens.vertical_fov_radians, camera.lens.aspect_ratio, camera.lens.near_plane, camera.lens.far_plane));
	return camera;
}

struct Window {
	HWND handle = nullptr;
	Window()
	{
		WNDCLASSEXW type{sizeof(type)};
		type.style = CS_OWNDC;
		type.lpfnWndProc = DefWindowProcW;
		type.hInstance = GetModuleHandleW(nullptr);
		type.lpszClassName = L"EngineActionStills";
		RegisterClassExW(&type);
		handle = CreateWindowExW(0, type.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, int(cell_width), int(cell_height), nullptr, nullptr,
			type.hInstance, nullptr);
		ImGui::CreateContext();
		ImGui::GetIO().IniFilename = nullptr;
	}
	~Window()
	{
		ImGui::DestroyContext();
		DestroyWindow(handle);
	}
};

struct Shot {
	std::string name, clip;
	double touch = 0;                    // Seconds into the clip.
	animation::ActionSlot slot = animation::ActionSlot::Body;
	bool mirrored = false;
	std::optional<glm::dvec3> grip;      // The character stands at the origin and faces +Z.
	bool turned = true;                  // The hand as the grip has it.
	double roll = 0;                     // Of the grip about the way the fingers point, degrees.
	std::string under = "Idle_Loop";     // The animator's own clip.
	std::vector<glm::dvec3> from;        // Two places to look from, towards the grip; none: the side and the front.
};

class Stills {
public:
	Stills(const fs::path& folder, const test::Mannequin& who) : folder_(folder), who_(who)
	{
		renderer_.resize_viewport(cell_width, cell_height);
		mesh_ = registry_.mesh(assets::AssetId{1}, 1, who.model);
	}

	bool sheet(const std::string& file, const std::vector<Shot>& shots)
	{
		const std::size_t columns = shots.size(), width = columns * cell_width, height = 2 * cell_height;
		std::vector<std::uint8_t> all(width * height * 4, 255);
		std::printf("%s\n", file.c_str());
		for (std::size_t c = 0; c < columns; ++c) {
			const auto pose = pose_of(shots[c]);
			for (std::size_t row = 0; row < 2; ++row) {
				const double side = shots[c].mirrored ? -1 : 1;
				const auto camera = !shots[c].from.empty() ? looking(shots[c].from.at(row), {0.12, 0.6, 0.25}) : row == 0 ? looking({3.1 * side, 1.25, 0.5}, {0, 0.92, 0.25}) : looking({1.3 * side, 1.6, 3.0}, {0, 0.92, 0.1});
				const auto pixels = draw(shots[c], pose, camera);
				if (pixels.size() != std::size_t{cell_width} * cell_height * 4) {
					std::printf("no picture\n");
					return false;
				}
				for (std::size_t y = 0; y < cell_height; ++y) {
					std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(y * cell_width * 4), cell_width * 4,
						all.begin() + static_cast<std::ptrdiff_t>(((row * cell_height + y) * width + c * cell_width) * 4));
				}
			}
		}
		for (std::size_t i = 3; i < all.size(); i += 4) {
			all[i] = 255;
		}
		const auto png = remote::encode_png(all, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
		if (!png) {
			return false;
		}
		std::ofstream out(folder_ / file, std::ios::binary);
		out.write(reinterpret_cast<const char*>(png.value().data()), std::streamsize(png.value().size()));
		return static_cast<bool>(out.flush());
	}

private:
	static glm::dquat grip_turn(const Shot& shot)
	{
		// A front that faces the character: its +Z looks back at them.
		return glm::angleAxis(glm::radians(180.0), glm::dvec3(0, 1, 0)) * glm::angleAxis(glm::radians(shot.roll), glm::dvec3(0, 0, 1));
	}

	// The least distance between two bones, metres.
	static double between_bones(const animation::Pose& pose, std::size_t a, std::size_t b, std::size_t c, std::size_t d)
	{
		const auto at = [&](std::size_t j) { return glm::dvec3(glm::make_mat4(pose->at(j).data())[3]); };
		double least = 1e9;
		for (int i = 0; i <= 200; ++i) {
			const auto p = glm::mix(at(a), at(b), i / 200.0);
			const auto along = at(d) - at(c);
			const double t = std::clamp(glm::dot(p - at(c), along) / glm::dot(along, along), 0.0, 1.0);
			least = std::min(least, glm::distance(p, at(c) + along * t));
		}
		return least;
	}

	animation::Pose pose_of(const Shot& shot)
	{
		animation::AnimationSystem system;
		animation::AnimatorInput in;
		in.entity = 1;
		in.clips = who_.clips;
		in.clip = shot.under;
		system.set_animators({&in, 1});
		(void)system.set_character(1, who_.character);
		animation::ActionClip action;
		action.clip = shot.clip;
		action.mirrored = shot.mirrored;
		action.hold = true;
		(void)system.play_action(1, shot.slot, action);
		const auto hand = shot.mirrored ? animation::Hand::Right : animation::Hand::Left;
		const int ticks = static_cast<int>(shot.touch / tick + 0.5);
		for (int i = 1; i <= ticks; ++i) {
			if (shot.grip && i == std::max(1, ticks - 9)) {
				animation::HandTarget grip{{shot.grip->x, shot.grip->y, shot.grip->z}, std::nullopt};
				if (shot.turned) {
					const auto q = grip_turn(shot);
					grip.rotation = {q.x, q.y, q.z, q.w};
				}
				const auto touching = animation::clip_pose(*who_.clips, *who_.clips->find(shot.clip), shot.touch, shot.mirrored ? who_.character.get() : nullptr);
				const auto check = animation::check_reach(*who_.character, touching, animation::identity, hand, grip);
				std::printf("  %-34s %.3f of %.3f m, elbow bent %3.0f degrees, %s", shot.name.c_str(), check.distance, check.arm, check.bend,
					check.reaches ? "reaches" : "OUT OF REACH");
				(void)system.reach(1, hand, grip, 0.15);
			}
			system.update(tick);
		}
		if (shot.grip) {
			// The wrist: how far the hand points away from the forearm.
			const auto& arm = who_.character->arm(hand);
			const auto pose = system.pose(1);
			const auto joint = [&](std::size_t j) { return glm::dmat4(glm::make_mat4(pose->at(j).data())); };
			const auto fore = glm::normalize(glm::dvec3(joint(arm.hand)[3] - joint(arm.fore)[3]));
			const auto fingers = glm::normalize(glm::dvec3(joint(arm.hand)[1]));
			std::printf(", palm %.1f mm from the grip, wrist bent %.0f degrees\n", system.status(1)->hands.at(0).miss * 1000,
				glm::degrees(std::acos(std::clamp(glm::dot(fore, fingers), -1.0, 1.0))));
			if (!shot.from.empty()) {
				const auto leg = [&](const char* name) { return who_.rig->find_joint(name).value(); };
				std::printf("    forearm's bone to the left thigh's %.3f m, to the shin's %.3f m\n",
					between_bones(pose, arm.fore, arm.hand, leg("DEF-thigh.L"), leg("DEF-shin.L")),
					between_bones(pose, arm.fore, arm.hand, leg("DEF-shin.L"), leg("DEF-foot.L")));
			}
		} else {
			std::printf("  %s\n", shot.name.c_str());
		}
		return system.pose(1);
	}

	std::vector<std::uint8_t> draw(const Shot& shot, const animation::Pose& pose, const RenderCamera& camera)
	{
		FrameSnapshot frame;
		frame.stamp = {++session_, 1, 0};
		frame.show_grid = false;
		frame.camera = camera;
		const auto down = glm::normalize(glm::dvec3(-0.45, -0.75, -0.5));
		frame.lights = {{900000, LightKind::Directional, {1, 0.96, 0.9}, 70000, 0, {}, {down.x, down.y, down.z}, 0, 0, true}};
		EntityId next = 1;
		const auto box = [&](MeshHandle mesh, const glm::dmat4& at, Vec3 color) {
			RenderObject object{++next, mesh, builtin_lit, to_world(at), {}, {}, {}};
			object.surface.linear_color = color;
			frame.objects.push_back(object);
			return frame.objects.size() - 1;
		};
		box(builtin_plane, glm::scale(glm::dmat4(1), glm::dvec3(30, 1, 30)), {0.35, 0.36, 0.34});
		const auto body = box(mesh_, glm::dmat4(1), {1, 1, 1});
		frame.objects[body].pose = pose;
		if (shot.grip) {
			const auto at = glm::translate(glm::dmat4(1), *shot.grip) * glm::mat4_cast(grip_turn(shot));
			box(builtin_cube, at * glm::scale(glm::dmat4(1), glm::dvec3(0.16, 0.02, 0.02)), {0.9, 0.1, 0.05});
			// Where the front the handle is on would be, 6 cm behind it: only its lower edge, so it hides no hand.
			box(builtin_cube, glm::translate(glm::dmat4(1), glm::dvec3(shot.grip->x, shot.grip->y - 0.1, shot.grip->z + 0.07)) *
				glm::scale(glm::dmat4(1), glm::dvec3(0.3, 0.02, 0.02)), {0.1, 0.25, 0.6});
		}
		for (int i = 0; i < 4; ++i) {
			ImGui::GetIO().DisplaySize = {float(cell_width), float(cell_height)};
			ImGui::NewFrame();
			ImGui::Render();
			++frame.stamp.frame;
			for (int tries = 0; !renderer_.render(frame, registry_, ImGui::GetDrawData(), cell_width, cell_height) && tries < 500; ++tries) {
				Sleep(2);
			}
		}
		std::vector<std::uint8_t> pixels;
		for (int tries = 0; pixels.empty() && tries < 200; ++tries) {
			pixels = renderer_.readback_viewport();
			if (pixels.empty()) {
				Sleep(2);
			}
		}
		return pixels;
	}

	fs::path folder_;
	const test::Mannequin& who_;
	Window window_;
	ResourceRegistry registry_;
	DesktopRenderer renderer_{window_.handle, GAMEENGINE_TEST_MATERIALS_DIR};
	MeshHandle mesh_;
	std::uint64_t session_ = 0;
};

} // namespace

// Microseconds an update of `count` walking characters takes, each: the median of 21 runs of 200 ticks.
double cost(const test::Mannequin& who, int count, int doing)
{
	animation::AnimationSystem system;
	std::vector<animation::AnimatorInput> all;
	for (int i = 1; i <= count; ++i) {
		animation::AnimatorInput in;
		in.entity = std::uint64_t(i);
		in.clips = who.clips;
		in.clip = "Walk_Loop";
		all.push_back(in);
	}
	system.set_animators(all);
	for (int i = 1; i <= count && doing > 0; ++i) {
		animation::ActionClip action;
		action.clip = "PickUp_Table";
		action.hold = true;
		(void)system.set_character(std::uint64_t(i), who.character);
		(void)system.play_action(std::uint64_t(i), animation::ActionSlot::UpperBody, action);
		if (doing > 1) {
			(void)system.reach(std::uint64_t(i), animation::Hand::Left, {{0.05, 1.0, 0.6}, std::array<double, 4>{0, 1, 0, 0}});
		}
	}
	for (int i = 0; i < 120; ++i) {
		system.update(tick);
	}
	std::vector<double> runs;
	for (int run = 0; run < 21; ++run) {
		const auto from = std::chrono::steady_clock::now();
		for (int i = 0; i < 200; ++i) {
			system.update(tick);
		}
		runs.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count() / 200 / count);
	}
	std::ranges::sort(runs);
	return runs[runs.size() / 2];
}

int main(int argc, char** argv)
{
	if (argc < 2) {
		std::printf("action_stills <folder> | --cost\n");
		return 1;
	}
	const auto who = test::load_mannequin(GAMEENGINE_TEST_MANNEQUIN);
	if (!who) {
		std::printf("The mannequin cannot be read\n");
		return 1;
	}
	if (std::string(argv[1]) == "--cost") {
		for (const int count : {1, 16}) {
			const double walking = cost(who, count, 0), acting = cost(who, count, 1), reaching = cost(who, count, 2);
			std::printf("%2d characters, each a tick: walking %.1f us, with an upper body action %.1f, and a hand on a grip %.1f\n", count, walking, acting, reaching);
		}
		return 0;
	}
	using animation::ActionSlot;
	const std::string low = "Crouch_Idle_Loop", mid = "PickUp_Table", high = "Interact";
	const auto at = [](std::string name, std::string clip, double touch, glm::dvec3 grip, ActionSlot slot = ActionSlot::Body, bool mirrored = false,
						bool turned = true, double roll = 0) {
		return Shot{std::move(name), std::move(clip), touch, slot, mirrored, grip, turned, roll};
	};
	Stills stills(argv[1], who);
	bool fine = stills.sheet("heights.png",
		{at("0.45 m, crouched, 0.45 m off", low, 0.40, {0.15, 0.45, 0.45}), at("0.80 m, 0.60 m off", mid, 0.28, {0.05, 0.80, 0.60}),
			at("1.00 m, 0.70 m off", mid, 0.28, {0.05, 1.00, 0.70}), at("1.20 m, 0.50 m off", high, 0.83, {0.10, 1.20, 0.50}),
			at("1.50 m, 0.50 m off", high, 0.83, {0.10, 1.50, 0.50})});
	fine = stills.sheet("distances.png",
		{at("1.0 m high, 0.35 m off", mid, 0.28, {0.05, 1.00, 0.35}), at("1.0 m high, 0.50 m off", mid, 0.28, {0.05, 1.00, 0.50}),
			at("1.0 m high, 0.75 m off", mid, 0.28, {0.05, 1.00, 0.75}), at("1.0 m high, 0.95 m off: too far", mid, 0.28, {0.05, 1.00, 0.95}),
			at("1.0 m high, 0.60 m off, 0.3 m aside", mid, 0.28, {-0.30, 1.00, 0.60})}) && fine;
	fine = stills.sheet("mirrored.png",
		{Shot{"PickUp_Table", mid, 0.28, ActionSlot::Body, false, {}}, Shot{"PickUp_Table mirrored", mid, 0.28, ActionSlot::Body, true, {}},
			at("1.0 m, left", mid, 0.28, {0.05, 1.00, 0.70}), at("1.0 m, right (mirrored)", mid, 0.28, {-0.05, 1.00, 0.70}, ActionSlot::Body, true)}) && fine;
	fine = stills.sheet("turns_and_slots.png",
		{at("hand as the clip has it", mid, 0.28, {0.05, 1.00, 0.65}, ActionSlot::Body, false, false),
			at("upper body only", mid, 0.28, {0.05, 1.00, 0.65}, ActionSlot::UpperBody), at("grip rolled 90", mid, 0.28, {0.05, 1.00, 0.65}, ActionSlot::Body, false, true, 90),
			at("grip rolled -90", mid, 0.28, {0.05, 1.00, 0.65}, ActionSlot::Body, false, true, -90),
			[&] { auto s = at("seated, upper body only", mid, 0.28, {0.05, 0.85, 0.30}, ActionSlot::UpperBody); s.under = "Sitting_Idle_Loop"; return s; }()}) && fine;
	// The crouch from the inside and from above: whether the arm goes through the raised leg.
	std::vector<Shot> crouched;
	for (const auto& [name, grip] : {std::pair{"0.45 m, 0.45 m off, as in heights.png", glm::dvec3(0.15, 0.45, 0.45)}, {"0.45 m, 0.45 m off, to the middle", {0.0, 0.45, 0.45}},
			 {"0.45 m, 0.45 m off, outside the knee", {0.35, 0.45, 0.45}}, {"0.65 m, 0.45 m off", {0.15, 0.65, 0.45}}, {"0.25 m, 0.45 m off", {0.15, 0.25, 0.45}}}) {
		crouched.push_back(at(name, low, 0.40, grip));
		crouched.back().from = {{-1.6, 1.3, 1.6}, {0.9, 2.6, 0.9}};
	}
	fine = stills.sheet("crouched.png", crouched) && fine;
	return fine ? 0 : 1;
}
