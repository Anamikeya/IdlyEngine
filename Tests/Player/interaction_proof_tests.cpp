// The interaction proof (Milestone 14) against the gate of slice 1c, on object files since slice 2c: the real room, mannequin,
// physics and game, played by the keys, stick or screen a person would use, with no window. What is measured comes from the
// scene's transforms and the posed joints, not from what the engine says it did. Every number is printed for
// docs/evidence/m14-parts/measured.txt.
#include "engine/test/test.h"
#include "proof_player.h"

#include <engine/animation/character_rig.h>
#include <engine/remote/json.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <numbers>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::player;
using test::ProofPlayer;
using test::ProofReport;

namespace {

const std::filesystem::path project = GAMEENGINE_PROOF_PROJECT;
constexpr double degree = std::numbers::pi / 180;

using P = std::array<double, 3>;
double apart(const P& a, const P& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
P moved(const std::array<double, 16>& m, const P& p)
{
	return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}
// Back through a transform that only turns and moves.
P local_to(const std::array<double, 16>& m, const P& p)
{
	const double x = p[0] - m[12], y = p[1] - m[13], z = p[2] - m[14];
	return {m[0] * x + m[1] * y + m[2] * z, m[4] * x + m[5] * y + m[6] * z, m[8] * x + m[9] * y + m[10] * z};
}

std::unique_ptr<ProofPlayer> play(const std::string& plan, ProofPlayer::Device device = ProofPlayer::Device::Keys)
{
	auto game = ProofPlayer::open(project);
	ENGINE_REQUIRE(game != nullptr);
	return std::make_unique<ProofPlayer>(std::move(game), plan, device);
}
void fine(const ProofPlayer& person)
{
	if (person.gave_up()) std::fprintf(stderr, "gave up at %s\n", person.order().c_str());
	ENGINE_CHECK(!person.gave_up());
	const auto& issues = const_cast<ProofPlayer&>(person).game().run().issues();
	for (const auto& issue : issues) {
		std::fprintf(stderr, "%s\n", issue.c_str());
	}
	ENGINE_CHECK(issues.empty());
}
P where(ProofPlayer& person, const std::string& name)
{
	const auto t = person.game().run().scene().world_transform(person.named(name));
	ENGINE_REQUIRE(t.has_value());
	return {t->matrix[12], t->matrix[13], t->matrix[14]};
}
double facing(ProofPlayer& person)
{
	const auto t = person.game().run().scene().world_transform(person.named("Player"));
	ENGINE_REQUIRE(t.has_value());
	return std::atan2(t->matrix[8], t->matrix[10]);
}

const std::string to_drawer = "go 1.35 0.9\ngo -1.6 0.9\ngo -1.8 -0.5\nlook -2.7 -0.9\n";

// Everything in the room once: the runs the measures go over.
const std::string whole_round = to_drawer + "press Interact\ndone\npress Interact\ndone\n" + "go -1.4 1.2\ngo -0.2 1.4\nlook 0 0\npress Interact\ndone\nwait 20\npress Interact\ndone\nlook 0 0.8\npress InteractNext\nwait 2\npress Interact\ndone\n" +
	"go 1.0 1.0\ngo 1.3 -0.4\nlook 0.7 -0.4\npress Interact\ndone\nwait 20\npress Interact\ndone\n";
// The switch, and the door from both sides: opened from the room and shut from the hall, opened from the hall and shut from the room.
const std::string to_switch = "go 1.35 0.9\ngo 2.5 0.55\nlook 3.2 0.55\n", to_door = "go 1.35 1.2\ngo 2.4 1.3\nlook 3.3 1.3\n";
const std::string through_the_door = to_switch + "press Interact\ndone\n" + to_door + "press Interact\ndone\ngo 4.7 1.5\ngo 4.7 2.45\ngo 4.0 2.45\nlook 3.9 1.9\npress Interact\ndone\nwait 10\npress Interact\ndone\ngo 4.7 2.45\ngo 4.7 1.5\ngo 4.0 1.35\nlook 4.0 1.9\npress Interact\ndone\n" +
	to_switch + "press Interact\ndone\n";

// With the folder in the hand (slice 3a): from the sideboard all the way round and back to it; and from there into the drawer, shut
// in it, found again and put on the table.
const std::string to_folder = "go 1.6 -1.4\nlook 1.6 -2.3\npress Interact\ndone\n";
const std::string round_with_folder = to_folder + whole_round + "go 1.6 -1.4\nlook 1.6 -2.3\npress PutDown\ndone\n";
const std::string in_the_drawer = to_folder + to_drawer + "press Interact\ndone\npress PutDown\ndone\n" + "press InteractNext\nwait 2\npress Interact\ndone\npress Interact\ndone\npress InteractNext\nwait 2\npress Interact\ndone\npress Interact\ndone\n" + "go -1.4 1.2\ngo 0.45 0.7\nlook 0.45 -0.4\npress PutDown\ndone\nwait 30\n";

// Read on the chair, got up, walked off and read again while walking off with it (slice 3b).
const std::string reading_round = to_folder + "go 1.35 0.9\ngo 0.3 1.5\nlook 0 0\npress Interact\ndone\nwait 20\npress InteractNext\nwait 2\npress Interact\nwait 90\npress Interact\nwait 30\npress PutDown\nwait 90\npress Interact\ndone\nwait 20\n"
	"look -3 0.4\ngo -1.3 0.5\nwait 5\npress Interact\nwait 90\npress PutDown\nwait 60\npress Interact\nwait 90\npush 0 1\nwait 40\npush 0 0\nwait 40\n";

const std::string through_own_eyes = "press View\nwait 5\n";

// A point of a joint as it would be drawn: the pose under the entity's transform.
P joint_point(ProofPlayer& person, const std::string& name, const P& point = {0, 0, 0})
{
	auto& run = person.game().run();
	const auto player = person.named("Player");
	const auto pose = run.animation().pose(player);
	const auto body = run.scene().world_transform(player);
	const auto clips = run.view().clip_set(player);
	ENGINE_REQUIRE(pose != nullptr && body.has_value() && clips != nullptr);
	const auto joint = clips->rig()->find_joint(name);
	ENGINE_REQUIRE(joint.has_value());
	std::array<double, 16> m{};
	for (std::size_t i = 0; i < 16; ++i) {
		m[i] = double((*pose)[*joint][i]);
	}
	return moved(body->matrix, moved(m, point));
}

// The mannequin's palms, from its hands' joints (slice 1b).
P palm(ProofPlayer& person, std::size_t hand)
{
	return joint_point(person, hand == 0 ? "DEF-hand.L" : "DEF-hand.R", {hand == 0 ? 0.032 : -0.032, 0.092, 0.005});
}

// A box of the room, and what it is called when something is in it.
struct Solid {
	std::string name;
	P low, high;
};
// How far a point is from a box; below 0 inside it.
double off_box(const P& p, const Solid& b)
{
	double inside = -1e9, outside = 0;
	for (std::size_t i = 0; i < 3; ++i) {
		const double d = std::max(b.low[i] - p[i], p[i] - b.high[i]);
		inside = std::max(inside, d);
		outside += std::max(d, 0.0) * std::max(d, 0.0);
	}
	return outside > 0 ? std::sqrt(outside) : inside;
}
double off_segment(const P& p, const P& a, const P& b)
{
	const P way{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
	const double t = std::clamp(((p[0] - a[0]) * way[0] + (p[1] - a[1]) * way[1] + (p[2] - a[2]) * way[2]) / std::max(way[0] * way[0] + way[1] * way[1] + way[2] * way[2], 1e-12), 0.0, 1.0);
	return apart(p, {a[0] + way[0] * t, a[1] + way[1] * t, a[2] + way[2] * t});
}
// The parts as Samples/InteractionProof/tools/generate_project.py builds them.
std::vector<Solid> table_parts()
{
	std::vector<Solid> all{{"table top", {-0.7, 0.71, -0.8}, {0.7, 0.75, 0}}};
	for (const double x : {-0.65, 0.65}) {
		for (const double z : {-0.75, -0.05}) all.push_back({"table leg", {x - 0.025, 0, z - 0.025}, {x + 0.025, 0.71, z + 0.025}});
	}
	return all;
}
std::vector<Solid> chair_parts(double z)
{
	std::vector<Solid> all{{"seat", {-0.22, 0.42, z - 0.22}, {0.22, 0.46, z + 0.22}}, {"chair rail", {-0.2, 0.84, z + 0.19}, {0.2, 0.88, z + 0.22}}, {"chair slat", {-0.2, 0.645, z + 0.195}, {0.2, 0.715, z + 0.215}}};
	for (const double x : {-0.2, 0.2}) {
		all.push_back({"chair front leg", {x - 0.0175, 0, z - 0.2175}, {x + 0.0175, 0.42, z - 0.1825}});
		all.push_back({"chair post", {x - 0.0175, 0, z + 0.19}, {x + 0.0175, 0.88, z + 0.22}});
	}
	return all;
}
std::vector<Solid> chest_parts(double drawer)
{
	return {{"chest", {-3.2, 0, -1.3}, {-2.75, 0.85, -0.5}}, {"chest top", {-3.21, 1.09, -1.32}, {-2.745, 1.12, -0.48}}, {"drawer", {-2.77 + drawer, 0.86, -1.265}, {-2.75 + drawer, 1.08, -0.535}},
		{"drawer", {-3.15 + drawer, 0.86, -1.25}, {-2.77 + drawer, 1.025, -0.55}}, {"drawer", {-3.15 + drawer, 0.88, -1.25}, {-3.14 + drawer, 1.04, -0.55}},
		{"drawer", {-3.15 + drawer, 0.88, -1.25}, {-2.77 + drawer, 1.04, -1.24}}, {"drawer", {-3.15 + drawer, 0.88, -0.56}, {-2.77 + drawer, 1.04, -0.55}},
		{"handle", {-2.712 + drawer, 0.971, -1.0}, {-2.698 + drawer, 0.989, -0.8}}};
}

} // namespace

// Off the table's left edge, where nobody sits as long as it stands there.
static void move_cup(ProofPlayer& person)
{
	auto& run = person.game().run();
	auto t = run.scene().local_transform(person.named("Cup"));
	ENGINE_REQUIRE(t.has_value());
	t->position.x = -0.15;
	const auto done = run.bus().execute(commands::Context{"test", 3}, run.bus().revision(), commands::Command(commands::SetTransform{person.named("Cup"), *t}));
	ENGINE_REQUIRE(static_cast<bool>(done));
}

// Feet within 1 cm and 1 degree of the held point, from three starting places each; with the chair pushed in and pulled out.
ENGINE_TEST(feet_stand_on_the_held_point_from_three_places)
{
	struct Case {
		std::string name, plan, step;
		P point;
		double facing;
	};
	const std::string pull_first = "look 0 0\npress InteractNext\nwait 2\npress Interact\ndone\nwait 10\n";
	const std::vector<Case> cases{
		{"chair, pushed in, from behind", "go 0.1 1.4\nlook 0 0\npress Interact\n", "sit", {0, 0, 0.365}, 180},
		{"chair, pushed in, from the right", "go 0.9 1.1\nlook 0 0\npress Interact\n", "sit", {0, 0, 0.365}, 180},
		{"chair, pushed in, from the left", "go 1.35 1.3\ngo -0.9 1.1\nlook 0 0\npress Interact\n", "sit", {0, 0, 0.365}, 180},
		{"chair, out, from behind", "go 0.1 1.4\n" + pull_first + "press Interact\n", "sit", {0, 0, 0.365}, 180},
		{"chair, out, from the right", "go 0.4 1.4\n" + pull_first + "go 1.0 0.6\nlook 0 0.6\npress Interact\n", "sit", {0, 0, 0.365}, 180},
		{"chair, out, from the left", "go 0.4 1.4\n" + pull_first + "go -1.0 1.2\nlook 0 0.6\npress Interact\n", "sit", {0, 0, 0.365}, 180},
		{"drawer, from in front", to_drawer + "go -1.7 -0.9\nlook -2.7 -0.9\npress Interact\n", "take", {-2.045, 0, -0.98}, -90},
		{"drawer, from the window side", "go 1.35 0.9\ngo -1.6 0.9\ngo -2.3 0.4\nlook -2.6 -0.9\npress Interact\n", "take", {-2.045, 0, -0.98}, -90},
		{"drawer, from the far corner", to_drawer + "go -1.8 -1.7\nlook -2.6 -0.9\npress Interact\n", "take", {-2.045, 0, -0.98}, -90},
		{"door, from the room", to_door + "press Interact\n", "take", {3.3 - 0.48, 0, 1.9 - 0.46}, 90 + 20},
		{"door, from the room's corner", "go 1.35 1.2\ngo 2.4 2.1\nlook 3.3 1.4\npress Interact\n", "take", {3.3 - 0.48, 0, 1.9 - 0.46}, 90 + 20},
		{"switch, from the door", "go 1.35 1.2\ngo 2.6 1.2\nlook 3.2 0.55\npress Interact\n", "take", {2.62, 0, 0.55}, 90},
		{"switch, from in front", to_switch + "press Interact\n", "take", {2.62, 0, 0.55}, 90},
		{"table, right edge", "go 1.3 -0.4\nlook 0.7 -0.4\npress Interact\n", "sit", {0.8, 0, -0.4}, 90},
		{"table, back edge", "go 1.35 -1.5\ngo 0 -1.6\nlook 0 -0.8\npress Interact\n", "sit", {0, 0, -0.9}, 180},
		{"table, left edge", "go 1.35 0.9\ngo -1.4 0.9\ngo -1.4 -0.4\nlook -0.7 -0.4\npress Interact\n", "sit", {-0.8, 0, -0.4}, -90},
	};
	double worst = 0, worst_turn = 0, ankles = 0, ankle_turn = 0;
	for (const auto& c : cases) {
		auto person = play(c.plan + "done\n");
		if (c.name == "table, left edge") move_cup(*person);
		bool there = false;
		for (int tick = 0; tick < 2500 && !person->finished() && !there; ++tick) {
			const auto before = person->report();
			person->frame(person->input(), 1, false);
			there = person->report().step == c.step && before.step != c.step;
		}
		if (!there) {
			const auto r = person->report();
			std::fprintf(stderr, "%s: never got there, but to %.2f %.2f; %d; %s / %s\n", c.name.c_str(), r.body.x, r.body.z, person->gave_up(), r.action.c_str(), r.step.c_str());
			for (const auto& [key, what] : person->prompts()) std::fprintf(stderr, "  %s: %s\n", key.c_str(), what.c_str());
		}
		ENGINE_REQUIRE(there);
		const P feet = where(*person, "Player");
		// The ankles: where the clip that goes on from here has them, about the point asked for.
		auto& run = person->game().run();
		const auto clips = run.view().clip_set(person->named("Player"));
		ENGINE_REQUIRE(clips != nullptr);
		const auto clip = clips->find(c.step == "sit" ? "Sitting_Idle_Loop" : "Idle_Loop");
		ENGINE_REQUIRE(clip.has_value());
		const auto stance = animation::clip_pose(*clips, *clip, 0);
		const auto posed = run.animation().pose(person->named("Player"));
		ENGINE_REQUIRE(stance != nullptr && posed != nullptr);
		const auto about_height = [](double angle, const P& p) { return P{p[0] * std::cos(angle) + p[2] * std::sin(angle), p[1], p[2] * std::cos(angle) - p[0] * std::sin(angle)}; };
		for (const std::string foot : {"DEF-foot.L", "DEF-foot.R"}) {
			const auto joint = clips->rig()->find_joint(foot);
			ENGINE_REQUIRE(joint.has_value());
			const auto& m = (*stance)[*joint];
			const P wanted = about_height(c.facing * degree, {double(m[12]), double(m[13]), double(m[14])});
			ankles = std::max(ankles, apart(joint_point(*person, foot), {wanted[0] + c.point[0], wanted[1] + c.point[1], wanted[2] + c.point[2]}));
			// Which way the foot points: its own length, over the floor.
			const auto ahead = [&](const animation::Pose& pose, double turned_by) {
				const auto& f = (*pose)[*joint];
				const P along = about_height(turned_by, {double(f[4]), double(f[5]), double(f[6])});
				return std::atan2(along[0], along[2]);
			};
			ankle_turn = std::max(ankle_turn, std::abs(std::remainder(ahead(posed, facing(*person)) - ahead(stance, c.facing * degree), 2 * std::numbers::pi)) / degree);
		}
		const double off = apart(feet, c.point), turn = std::abs(std::remainder(facing(*person) - c.facing * degree, 2 * std::numbers::pi)) / degree;
		std::printf("feet: %-34s %.3f mm, %.4f degrees off\n", c.name.c_str(), off * 1000, turn);
		worst = std::max(worst, off);
		worst_turn = std::max(worst_turn, turn);
		fine(*person);
	}
	std::printf("feet: at most %.3f mm and %.4f degrees (targets 10 and 1)\n", worst * 1000, worst_turn);
	std::printf("feet: the ankles %.3f mm and %.4f degrees at most from the clip's stance on that point\n", ankles * 1000, ankle_turn);
	ENGINE_CHECK(worst < 0.01);
	ENGINE_CHECK(worst_turn < 1);
	ENGINE_CHECK(ankles < 0.01);
	ENGINE_CHECK(ankle_turn < 1);
}

// The palm within 2 cm of what it holds while it touches, with 1 and 3 ticks a frame: rail, handles of the drawer and of the
// door on both its sides, switch.
ENGINE_TEST(the_palm_stays_on_its_grip_while_things_move)
{
	for (const auto& [round, kinds] : {std::pair{whole_round, 4u}, std::pair{round_with_folder, 7u}, std::pair{in_the_drawer, 7u}, std::pair{through_the_door, 6u}, std::pair{to_folder + through_the_door, 8u}}) {
		for (const int ticks : {1, 3}) {
			std::map<std::string, std::pair<double, int>> worst; // By what is held and by which hand: metres, frames.
			// A frame of 3 ticks shows every third one: begun a tick later and two, the runs show them all.
			for (int late = 0; late < ticks; ++late) {
				auto person = play(round);
				int carried = 0; // Ticks it has been in the hand.
				for (int frame = 0; frame < 6000 && !person->finished(); ++frame) {
					const int now = frame < late ? 1 : ticks;
					person->frame(person->input(now), now);
					const auto r = person->report();
					carried = r.folder_held ? carried + now : 0;
					if (carried > 0) {
						const auto folder = person->game().run().view().drawn_world(person->named("Folder"));
						ENGINE_REQUIRE(folder.has_value());
						auto& w = worst["the folder, all the while it is held"];
						const P at = palm(*person, 0);
						w.first = std::max(w.first, std::min({apart(at, moved(folder->matrix, {0, 0, 0.13})), apart(at, moved(folder->matrix, {0.09, 0, 0})), apart(at, moved(folder->matrix, {-0.09, 0, 0}))}));
						++w.second;
					}
					for (std::size_t hand = 0; hand < 2; ++hand) {
						if (!r.touching[hand]) {
							continue;
						}
						P grip{};
						std::string side;
						if (r.object == "drawer") {
							const P at = where(*person, "Drawer");
							grip = {at[0] + 0.045, at[1] + 0.01, at[2]};
						} else if (r.object == "chair") {
							const P at = where(*person, "Chair");
							grip = {at[0], at[1] + 0.86, at[2] + 0.205};
						} else if (r.object == "folder") {
							// Pressed on its near edge, wherever it lies and whichever side of it that is.
							const auto folder = person->game().run().view().drawn_world(person->named("Folder"));
							ENGINE_REQUIRE(folder.has_value());
							const P near_edge = moved(folder->matrix, {0, 0, 0.13}), side_edge = moved(folder->matrix, {0.09, 0, 0}), far_side = moved(folder->matrix, {-0.09, 0, 0});
							const P at = palm(*person, hand);
							grip = apart(at, near_edge) < apart(at, side_edge) ? near_edge : side_edge;
							grip = apart(at, far_side) < apart(at, grip) ? far_side : grip;
						} else if (r.object == "switch") {
							grip = {3.09, 1.15, hand == 0 ? 0.48 : 0.62}; // With the folder in the left hand the right one does it.
						} else {
							const auto leaf = person->game().run().scene().world_transform(person->named("Leaf"));
							ENGINE_REQUIRE(leaf.has_value());
							const bool room = local_to(leaf->matrix, {r.body.x, 0, r.body.z})[2] < 0;
							grip = moved(leaf->matrix, {0.88, 1.0, room ? -0.07 : 0.07});
							side = room ? " from the room" : " from the hall";
						}
						auto& w = worst[(r.action == "sit down" ? "pull the chair out" : r.action) + side + (hand == 0 ? ", left hand" : ", right hand")];
						w.first = std::max(w.first, apart(palm(*person, hand), grip));
						++w.second;
					}
				}
				fine(*person);
			}
			for (const auto& [name, w] : worst) {
				std::printf("palm: %d tick%s a frame, %-44s %.3f mm at most in %d frames\n", ticks, ticks == 1 ? "" : "s", name.c_str(), w.first * 1000, w.second);
				ENGINE_CHECK(w.first < 0.02);
				ENGINE_CHECK(w.second >= 1);
			}
			ENGINE_CHECK_EQ(worst.size(), std::size_t{kinds});
		}
	}
}

bool of_leg(const std::string& name)
{
	return name.starts_with("DEF-thigh") || name.starts_with("DEF-shin") || name.starts_with("DEF-foot") || name.starts_with("DEF-toe");
}
// The largest step of a joint in a tick inside each clip that the proof plays: of any, and of the legs'.
std::pair<std::map<std::string, double>, std::map<std::string, double>> largest_steps(const animation::ClipSet& clips)
{
	std::map<std::string, double> inside, inside_legs;
	const auto rig = clips.rig();
	for (const std::string name : {"Idle_Loop", "Walk_Loop", "Jog_Fwd_Loop", "PickUp_Table", "Interact", "Sitting_Enter", "Sitting_Idle_Loop", "Sitting_Exit"}) {
		const auto clip = clips.find(name);
		ENGINE_REQUIRE(clip.has_value());
		animation::Pose before;
		for (double t = 0; t < clips.duration(*clip); t += 1.0 / 60) {
			const auto pose = animation::clip_pose(clips, *clip, t);
			for (std::size_t j = 0; before && j < rig->joint_count(); ++j) {
				const double step = std::hypot((*pose)[j][12] - (*before)[j][12], (*pose)[j][13] - (*before)[j][13], (*pose)[j][14] - (*before)[j][14]);
				inside[name] = std::max(inside[name], step);
				if (of_leg(rig->joint_name(j))) inside_legs[name] = std::max(inside_legs[name], step);
			}
			before = pose;
		}
	}
	return {inside, inside_legs};
}

// No joint further in a tick than 1.5 times the largest step inside the clips, beside what the body's own step and turn gives it.
ENGINE_TEST(no_joint_jumps_in_any_action)
{
	for (const auto& round : {whole_round, through_the_door, round_with_folder, in_the_drawer, to_folder + through_the_door, reading_round}) {
		const bool door = round != whole_round;
		auto person = play(round);
		auto& run = person->game().run();
		const auto player = person->named("Player");
		const auto clips = run.view().clip_set(player);
		ENGINE_REQUIRE(clips != nullptr);
		const auto rig = clips->rig();
		auto [inside, inside_legs] = largest_steps(*clips);
		for (const auto& [name, most] : inside) {
			if (!door) std::printf("inside %-18s %.1f mm a tick at most, a leg's joint %.1f\n", name.c_str(), most * 1000, inside_legs[name] * 1000);
		}
		// What a movement is held to: the clip it plays; a step the engine makes to walking; the way there to what the graph blends at
		// the person's 1.5 m/s, a little of the jog with the walk; and only what is no leg, in an action with a reach, to the clip that reaches.
		const double some_jog = (1.5 - 1.1) / (5.5 - 1.1), on_the_way = inside_legs["Walk_Loop"] * (1 - some_jog) + inside_legs["Jog_Fwd_Loop"] * some_jog;
		const auto clips_of = [&](const std::string& action, const std::string& during, bool leg) {
			if (during == "sit") return std::max(inside["Sitting_Enter"], inside["Sitting_Idle_Loop"]);
			if (during == "rise") return std::max(inside["Sitting_Exit"], inside["Sitting_Idle_Loop"]);
			if (leg) return during == "walk" || during == "afterwards" ? on_the_way : inside_legs["Walk_Loop"];
			const bool reached = action != "get up" && action != "sit on the table" && !(action == "sit down" && during == "step in");
			return std::max(inside["Walk_Loop"], !reached ? 0 : action.starts_with("turn the light") ? inside["Interact"] : inside["PickUp_Table"]);
		};
		struct Worst {
			double share = 0, step = 0, beside = 0;
			std::string joint, during;
		};
		std::map<std::string, Worst> worst, worst_leg;
		std::vector<P> before;
		std::array<double, 16> body_before{};
		std::string action;
		int after = 0;
		for (int tick = 0; tick < 6000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, false);
			const auto r = person->report();
			if (!r.action.empty()) {
				action = r.action;
				after = 30;
			} else if (after > 0) {
				--after; // The half second in which it fades away belongs to it.
			} else {
				action.clear();
			}
			const auto body = run.scene().world_transform(player);
			ENGINE_REQUIRE(body.has_value());
			const auto pose = run.animation().pose(player);
			ENGINE_REQUIRE(pose != nullptr);
			std::vector<P> now;
			for (std::size_t j = 0; j < rig->joint_count(); ++j) {
				const auto& joint = (*pose)[j];
				now.push_back(moved(body->matrix, {double(joint[12]), double(joint[13]), double(joint[14])}));
			}
			for (std::size_t j = 0; !action.empty() && !before.empty() && j < now.size(); ++j) {
				// Where the body's own movement alone would have taken it.
				const double carried = apart(moved(body->matrix, local_to(body_before, before[j])), before[j]);
				const double step = apart(now[j], before[j]);
				const bool leg = of_leg(rig->joint_name(j));
				auto& w = (leg ? worst_leg : worst)[action];
				if (const double share = (step - carried) / clips_of(action, r.step.empty() ? "afterwards" : r.step, leg); share > w.share) {
					w = {share, step, carried, rig->joint_name(j), r.step.empty() ? "afterwards" : r.step};
				}
			}
			before = std::move(now);
			body_before = body->matrix;
		}
		fine(*person);
		ENGINE_CHECK(worst.size() >= (round == whole_round || round == round_with_folder ? 6u : round == through_the_door || round == in_the_drawer ? 4u : 3u));
		for (const bool leg : {false, true}) {
			for (const auto& [name, w] : leg ? worst_leg : worst) {
				std::printf("no pop, %s: %-22s %.2f times %.1f mm: %s moved %.1f mm, the body %.1f (%s)\n", leg ? "legs" : "rest", name.c_str(), w.share,
					clips_of(name, w.during, leg) * 1000, w.joint.c_str(), w.step * 1000, w.beside * 1000, w.during.c_str());
				ENGINE_CHECK(w.share < 1.5);
			}
		}
	}
}

// A foot that stands does not slide.
ENGINE_TEST(standing_feet_do_not_slide)
{
	for (const auto& round : {whole_round, through_the_door, round_with_folder}) {
	auto person = play(round);
	std::array<P, 2> before{};
	std::array<bool, 2> stood{};
	std::array<double, 2> floor{};
	std::array<double, 2> flat{};
	double slide = 0, sunk = 0, heel = 0;
	std::string lowered, slid, risen;
	for (int tick = 0; tick < 6000 && !person->finished(); ++tick) {
		person->frame(person->input(), 1, false);
		const auto r = person->report();
		for (std::size_t i = 0; i < 2; ++i) {
			// The ball of the foot: the heel comes up where the leg is too short for it.
			const P now = joint_point(*person, i == 0 ? "DEF-toe.L" : "DEF-toe.R");
			if (r.planted[i] && stood[i] && floor[i] == 0) {
				floor[i] = now[1];
				flat[i] = joint_point(*person, i == 0 ? "DEF-foot.L" : "DEF-foot.R")[1];
			}
			if (r.planted[i] && stood[i]) {
				if (apart(now, before[i]) > slide) {
					slide = apart(now, before[i]);
					slid = r.action + " / " + r.step;
				}
				if (const double off = std::abs(now[1] - floor[i]); off > sunk) {
					sunk = off;
					lowered = r.action + " / " + r.step;
				}
				if (const double up = joint_point(*person, i == 0 ? "DEF-foot.L" : "DEF-foot.R")[1] - flat[i]; up > heel) {
					heel = up;
					risen = r.action + " / " + r.step;
				}
			}
			before[i] = now;
			stood[i] = r.planted[i];
		}
	}
	fine(*person);
	std::printf("feet: a standing foot slides %.3f mm a tick at most (%s); its ball is up to %.1f mm off its height (%s), its ankle rises %.1f mm at most (%s)\n", slide * 1000, slid.c_str(), sunk * 1000, lowered.c_str(),
		heel * 1000, risen.c_str());
	ENGINE_CHECK(slide < 0.001);
	ENGINE_CHECK(sunk < 0.005);
	ENGINE_CHECK(heel < 0.04); // A foot left behind steps before it stands on its toes.
	}
}

// Whoever opens or shuts the door goes through neither its leaf nor the wall about it, from either side; and nobody walks through
// the open one but through the opening. The hand that holds it and its forearm are not asked: they are at the handle.
ENGINE_TEST(nobody_goes_through_the_door)
{
	auto person = play(through_the_door);
	auto& run = person->game().run();
	const auto clips = run.view().clip_set(person->named("Player"));
	ENGINE_REQUIRE(clips != nullptr);
	const auto rig = clips->rig();
	const std::vector<Solid> walls{{"wall", {3.2, 0, -2.6}, {3.4, 2.5, 0.9}}, {"wall", {3.2, 0, 1.925}, {3.4, 2.5, 3.1}}, {"lintel", {3.2, 2.06, 0.9}, {3.4, 2.5, 1.925}}};
	const Solid leaf{"leaf", {0.01, 0.01, -0.02}, {0.97, 2.04, 0.02}};
	std::map<std::string, std::pair<double, std::string>> nearest;
	double most_open = 0;
	int after_action = 0; // The half second in which the hand comes back from the handle is its own.
	for (int tick = 0; tick < 6000 && !person->finished(); ++tick) {
		person->frame(person->input(), 1, false);
		const auto r = person->report();
		most_open = std::max(most_open, r.door);
		after_action = r.action.empty() ? after_action - 1 : 30;
		const auto hung = run.scene().world_transform(person->named("Leaf"));
		ENGINE_REQUIRE(hung.has_value());
		for (std::size_t j = 0; j < rig->joint_count(); ++j) {
			const std::string name = rig->joint_name(j);
			const bool arm = name.starts_with("DEF-hand") || name.starts_with("DEF-f_") || name.starts_with("DEF-thumb") || name.starts_with("DEF-forearm") || !name.starts_with("DEF-");
			if (arm && after_action > 0) continue;
			const P at = joint_point(*person, name);
			const auto look = [&](const std::string& what, double off) {
				auto& [least, when] = nearest.try_emplace(what, 9.0, "").first->second;
				if (off < least) {
					least = off;
					when = name + ", " + r.action + " / " + r.step + ", tick " + std::to_string(tick);
				}
			};
			look(arm ? "leaf, an arm" : "leaf", off_box(local_to(hung->matrix, at), leaf));
			for (const auto& wall : walls) look(arm ? wall.name + ", an arm" : wall.name, off_box(at, wall));
		}
	}
	fine(*person);
	ENGINE_CHECK_NEAR(most_open, 90.0, 0.01);
	const auto after = person->report();
	ENGINE_CHECK(!after.door_open && !after.light);
	for (const auto& [what, near_by] : nearest) {
		std::printf("door: no joint nearer to the %s than %.0f mm (%s)\n", what.c_str(), near_by.first * 1000, near_by.second.c_str());
		ENGINE_CHECK(near_by.first > 0.01);
	}
}

// Somebody stands behind the door: it waits, goes back after two seconds, and says why.
ENGINE_TEST(the_door_goes_back_when_something_stays_in_its_way)
{
	namespace fs = std::filesystem;
	const fs::path folder = fs::temp_directory_path() / "engine-proof-behind-the-door";
	fs::remove_all(folder);
	fs::copy(project, folder, fs::copy_options::recursive);
	std::ifstream in(folder / "Scenes/third_person.scene", std::ios::binary);
	auto scene = read_scene(in);
	in.close();
	ENGINE_REQUIRE(static_cast<bool>(scene));
	const auto player = std::ranges::find(scene.value().entities, "Player", &EntityRecord::name);
	ENGINE_REQUIRE(player != scene.value().entities.end());
	EntityRecord other = *player;
	other.id = scene.value().next_id++;
	other.name = "Other";
	other.transform.position = {4.2, 0, 1.98};
	for (auto& b : other.components.behaviors) b.values.emplace_back("input", 0.0);
	scene.value().entities.push_back(other);
	{
		std::ofstream out(folder / "Scenes/third_person.scene", std::ios::binary);
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, scene.value())));
	}
	auto game = ProofPlayer::open(folder);
	ENGINE_REQUIRE(game != nullptr);
	auto person = std::make_unique<ProofPlayer>(std::move(game), to_door + "press Interact\ndone\nwait 5\n");
	double most = 0;
	bool told = false, open = false;
	for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
		person->frame(person->input(), 1, false);
		most = std::max(most, person->report().door);
		open = open || person->report().door_open;
		for (const auto& [key, what] : person->prompts()) told = told || what == "Somebody is in the way";
	}
	ENGINE_CHECK(!person->gave_up());
	const auto r = person->report();
	std::printf("somebody behind the door: it went to %.0f degrees and back to %.1f\n", most, r.door);
	ENGINE_CHECK(open && told && !r.door_open);
	ENGINE_CHECK(most > 5 && most < 85);
	ENGINE_CHECK_NEAR(r.door, 0.0, 1e-6);
	person.reset();
	fs::remove_all(folder);
}

// The switch works both lamps in the tick it is pressed: what is lit is drawn, what is not is not.
ENGINE_TEST(the_switch_lights_both_lamps)
{
	auto person = play(to_switch + "press Interact\ndone\nwait 5\npress Interact\ndone\nwait 5\n");
	auto& run = person->game().run();
	const auto drawn = [&](const std::string& name) {
		int all = 0, shown = 0;
		for (const EntityId id : run.scene().ids()) {
			if (run.scene().view(id)->name() == name) ++all, shown += run.shown(id);
		}
		ENGINE_CHECK_EQ(all, 2);
		return shown;
	};
	int lit = 0, changes = 0;
	P nearest{}; // The tip of the finger that points, when it is next to the wall.
	bool before = false;
	for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
		person->frame(person->input(), 1, false);
		const auto r = person->report();
		const bool on = r.light;
		if (r.object == "switch") {
			const P tip = joint_point(*person, r.touching[0] ? "DEF-f_index.03.L" : "DEF-f_index.03.R", {0, 0.025, 0});
			if (tip[0] > nearest[0]) nearest = tip;
		}
		changes += on != before;
		before = on;
		lit += on;
		for (const char* name : {"Bulb", "Lit Shade"}) ENGINE_CHECK_EQ(drawn(name), on ? 2 : 0);
		ENGINE_CHECK_EQ(drawn("Unlit"), on ? 0 : 2);
	}
	fine(*person);
	std::printf("switch: both lamps lit for %d ticks, and out again; the fingertip %.0f mm before the wall and %.0f and %.0f mm beside the switch's middle\n", lit, (3.2 - nearest[0]) * 1000, (nearest[1] - 1.2) * 1000, (nearest[2] - 0.55) * 1000);
	ENGINE_CHECK(nearest[0] > 3.16 && nearest[0] < 3.205);
	ENGINE_CHECK(std::hypot(nearest[1] - 1.2, nearest[2] - 0.55) < 0.05);
	ENGINE_CHECK(lit > 60);
	ENGINE_CHECK_EQ(changes, 2);
}

// Nobody sits down on the cup, and who asks is told; with the cup elsewhere they do.
ENGINE_TEST(nobody_sits_on_the_cup)
{
	const std::string to_left_edge = "go 1.35 0.9\ngo -1.4 0.9\ngo -1.4 -0.4\nlook -0.7 -0.4\n";
	for (const bool away : {false, true}) {
		auto person = play(to_left_edge + "press Interact\nwait 5\ndone\nwait 5\n");
		if (away) move_cup(*person);
		bool told = false;
		for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, false);
			for (const auto& [key, what] : person->prompts()) told = told || what == "Sit on the table: Something is in the way";
		}
		fine(*person);
		const auto r = person->report();
		ENGINE_CHECK_EQ(r.posture, std::string(away ? "table" : "standing"));
		ENGINE_CHECK_EQ(told, !away);
	}
}

// Shins and feet through no part of the chair and the table, all the way in and out again, from wherever they come.
ENGINE_TEST(legs_go_through_neither_chair_nor_table)
{
	const std::string in_and_out = "press Interact\ndone\nwait 20\npress Interact\ndone\n", pulled = "look 0 0\npress InteractNext\nwait 2\npress Interact\ndone\nwait 10\n";
	const std::vector<std::pair<std::string, std::string>> ways{
		{"chair in, with the folder", to_folder + "go 1.35 0.9\ngo 0.3 1.5\nlook 0 0\n" + in_and_out},
		{"chair in, from behind on the right", "go 0.3 1.5\nlook 0 0\n" + in_and_out},
		{"chair in, from behind on the left", "go 1.35 1.4\ngo -0.4 1.4\nlook 0 0\n" + in_and_out},
		{"chair in, from the right", "go 0.9 1.1\nlook 0 0\n" + in_and_out},
		{"chair out, from the right", "go 0.4 1.4\n" + pulled + "go 1.0 0.6\nlook 0 0.6\n" + in_and_out},
		{"chair out, from close on its right", "go 0.4 1.4\n" + pulled + "go 0.9 0.8\ngo 0.6 0.62\nlook 0 0.6\n" + in_and_out},
		{"chair out, from the left", "go 0.4 1.4\n" + pulled + "go -1.0 1.2\nlook 0 0.6\n" + in_and_out},
	};
	double worst = 0;
	for (const auto& [name, plan] : ways) {
		auto person = play(plan);
		double most = -1;
		std::string where_to;
		std::map<std::string, std::pair<double, std::string>> steps; // By step, for finding out.
		for (int tick = 0; tick < 4000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, false);
			const auto r = person->report();
			if (r.action.empty()) continue;
			auto all = chair_parts(r.chair);
			const auto table = table_parts();
			all.insert(all.end(), table.begin(), table.end());
			for (const std::string side : {".L", ".R"}) {
				// A bone and how thick the limb is about it.
				const std::array<P, 4> at{joint_point(*person, "DEF-shin" + side), joint_point(*person, "DEF-foot" + side), joint_point(*person, "DEF-toe" + side), joint_point(*person, "DEF-thigh" + side)};
				for (int part = 0; part < 3; ++part) {
					const P a = part == 2 ? at[3] : at[std::size_t(part)], b = part == 2 ? at[0] : at[std::size_t(part) + 1];
					for (double t = 0; t <= 1; t += 0.05) {
						const double thick = part == 0 ? 0.05 - 0.017 * std::max(t - 0.5, 0.0) * 2 : part == 1 ? 0.03 : 0.065; // The calf is thicker than the ankle.
						const P p{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
						for (const auto& box : all) {
							if (part == 2 && box.name.find("table") == std::string::npos) continue; // Thighs rest on the seat.
							const double in = thick - off_box(p, box);
							if (auto& w = steps[r.action + " / " + r.step]; in > w.first) w = {in, std::string(part == 0 ? "shin" : part == 1 ? "foot" : "thigh") + side + " and " + box.name + ", tick " + std::to_string(tick)};
							if (in > most) {
								most = in;
								where_to = std::string(part == 0 ? "shin" : part == 1 ? "foot" : "thigh") + side + " and " + box.name + ", " + r.action + " / " + r.step + ", tick " + std::to_string(tick);
							}
						}
					}
				}
			}
		}
		fine(*person);
		if (most >= 0.01) {
			for (const auto& [step, w] : steps) {
				if (w.first > 0.005) std::printf("  %-28s %5.1f mm, %s\n", step.c_str(), w.first * 1000, w.second.c_str());
			}
		}
		std::printf("legs: %-36s %5.1f mm into it at most (%s)\n", name.c_str(), most * 1000, where_to.c_str());
		worst = std::max(worst, most);
	}
	ENGINE_CHECK(worst < 0.01);
}

// ---- Slice 3b ----

const std::string seated_with_folder = to_folder + "go 1.35 0.9\ngo 0.3 1.5\nlook 0 0\npress Interact\ndone\nwait 20\n";
const std::string standing_with_folder = to_folder + "go 1.35 0.5\nlook 1.5 3\nwait 5\n";

// Read as it is played, by keys, a gamepad and a screen: each page in turn, back, and to the end, standing and seated.
ENGINE_TEST(the_folder_is_read_standing_and_seated_by_every_device)
{
	for (const auto device : {ProofPlayer::Device::Keys, ProofPlayer::Device::Pad, ProofPlayer::Device::Touch}) {
		for (const bool seated : {false, true}) {
			const std::string begin = seated ? "press InteractNext\nwait 2\npress Interact\n" : "press Interact\n"; // Seated a press would stand up.
			auto person = play((seated ? seated_with_folder : standing_with_folder) + begin + "wait 70\npress Interact\nwait 5\npress Interact\nwait 5\npress InteractNext\nwait 5\npress Interact\nwait 5\npress Interact\nwait 70\n", device);
			std::vector<std::size_t> pages;
			std::vector<std::string> texts;
			while (!person->finished()) {
				person->frame(person->input());
				const auto& things = *person->game().run().interactions();
				const auto page = things.reading(person->named("Player"));
				const std::size_t number = page ? page->number : 0;
				if (pages.empty() || pages.back() != number) pages.push_back(number);
				if (page && std::ranges::find(texts, page->text) == texts.end()) texts.push_back(page->text);
			}
			fine(*person);
			ENGINE_CHECK((pages == std::vector<std::size_t>{0, 1, 2, 3, 2, 3, 0}));
			ENGINE_CHECK_EQ(texts.size(), std::size_t{3});
			const auto now = person->report();
			ENGINE_CHECK(now.folder_held);
			ENGINE_CHECK_EQ(now.posture, std::string(seated ? "chair" : "standing"));
			const auto pages_state = person->game().run().interactions()->state(person->named("Folder"), "pages").value_or("");
			ENGINE_CHECK_EQ(pages_state, std::string("shut"));
		}
	}
}

// Stopped early, from the first page, with a second press in haste: they sit or stand as before and still have it.
ENGINE_TEST(a_double_press_that_stops_the_reading_does_nothing_more)
{
	for (const auto device : {ProofPlayer::Device::Keys, ProofPlayer::Device::Pad, ProofPlayer::Device::Touch}) {
		for (const bool seated : {false, true}) {
			for (const int between : {4, 9}) {
				// Standing at the sideboard, where the folder could be put down.
				auto person = play((seated ? seated_with_folder + "press InteractNext\nwait 2\n" : to_folder) + "press Interact\nwait 90\npress PutDown\nwait " + std::to_string(between) + "\npress PutDown\nwait 200\n", device);
				bool read = false;
				while (!person->finished()) {
					person->frame(person->input());
					read = read || person->game().run().interactions()->reading(person->named("Player"));
				}
				fine(*person);
				ENGINE_CHECK(read);
				const auto now = person->report();
				ENGINE_CHECK(now.folder_held);
				ENGINE_CHECK_EQ(now.posture, std::string(seated ? "chair" : "standing"));
				ENGINE_CHECK(!person->game().run().interactions()->reading(person->named("Player")));
			}
		}
	}
}

// While it is read both palms are on it, it is before the chest, its page is turned to the face, and neither it nor the hands jump.
ENGINE_TEST(what_is_read_is_before_the_chest_in_both_hands)
{
	const std::string on_the_table = to_folder + "go 1.3 -0.4\nlook 0.7 -0.4\npress Interact\ndone\nwait 20\n";
	for (const char* how : {"standing", "seated", "on the table"}) {
		const bool seated = how != std::string("standing");
		auto person = play((how == std::string("seated") ? seated_with_folder : seated ? on_the_table : standing_with_folder) + (seated ? "press InteractNext\nwait 2\n" : "") + "press Interact\nwait 130\npress PutDown\nwait 100\n");
		std::array<double, 2> off{};
		double ahead_least = 9, ahead_most = 0, below_least = 9, below_most = 0, to_face = 1, step = 0, way_below = 9, corner_below = 9, from_head = 9;
		int measured = 0;
		std::optional<P> before;
		while (!person->finished()) {
			person->frame(person->input());
			const auto r = person->report();
			if (!r.folder_held || (person->order_number() + 4 < person->orders())) continue;
			const auto folder = person->game().run().view().drawn_world(person->named("Folder"));
			ENGINE_REQUIRE(folder.has_value());
			const P at = moved(folder->matrix, {0, 0, 0});
			if (before) step = std::max(step, apart(at, *before));
			before = at;
			way_below = std::min(way_below, joint_point(*person, "DEF-head")[1] - at[1]);
			// Up to the chest and back, never before the face: all of it, not only its middle. The skull is a ball of 0.1 m over its joint.
			const P skull = joint_point(*person, "DEF-head", {0, 0.1, 0});
			for (int x = -4; x <= 4; ++x) {
				for (int z = -5; z <= 5; ++z) {
					const P on = moved(folder->matrix, {0.115 * x / 4, 0, 0.155 * z / 5});
					corner_below = std::min(corner_below, skull[1] - on[1]);
					from_head = std::min(from_head, apart(on, skull));
				}
			}
			const auto actor = person->game().run().interactions()->actor(person->named("Player"));
			if (!person->game().run().interactions()->reading(person->named("Player")) || actor.hands.ticks < 60) continue;
			++measured;
			const std::array<P, 2> grips{moved(folder->matrix, {-0.095, -0.022, 0.03}), moved(folder->matrix, {0.095, -0.022, 0.03})};
			for (std::size_t h = 0; h < 2; ++h) off[h] = std::max(off[h], apart(palm(*person, h), grips[h]));
			const P head = joint_point(*person, "DEF-head");
			const P up = moved(folder->matrix, {0, 1, 0});
			const P normal{up[0] - at[0], up[1] - at[1], up[2] - at[2]}, to_head{head[0] - at[0], head[1] - at[1], head[2] - at[2]};
			to_face = std::min(to_face, (normal[0] * to_head[0] + normal[1] * to_head[1] + normal[2] * to_head[2]) / std::hypot(to_head[0], to_head[1], to_head[2]));
			const double ahead = std::hypot(at[0] - head[0], at[2] - head[2]);
			ahead_least = std::min(ahead_least, ahead), ahead_most = std::max(ahead_most, ahead);
			below_least = std::min(below_least, head[1] - at[1]), below_most = std::max(below_most, head[1] - at[1]);
		}
		fine(*person);
		std::printf("read %s: palms %.3f and %.3f mm off over %d ticks; %.0f to %.0f mm before the head and %.0f to %.0f mm below it, the page %.0f degrees from the face, %.1f mm at most in a tick on the way\n", how, off[0] * 1000, off[1] * 1000, measured,
			ahead_least * 1000, ahead_most * 1000, below_least * 1000, below_most * 1000, std::acos(std::min(to_face, 1.0)) / degree, step * 1000);
		std::printf("on the way its middle is never less than %.0f mm below the head, its highest corner %.0f mm below the skull's middle, and no point of it nearer to that than %.0f mm\n", way_below * 1000, corner_below * 1000, from_head * 1000);
		ENGINE_CHECK(measured > 20);
		ENGINE_CHECK(off[0] < 0.02 && off[1] < 0.02);
		ENGINE_CHECK(ahead_least > 0.15 && ahead_most < 0.6 && below_least > 0.1 && below_most < 0.6);
		ENGINE_CHECK(to_face > std::cos(40 * degree));
		ENGINE_CHECK(step < 0.07);
		ENGINE_CHECK(way_below > 0.1);
		ENGINE_CHECK(corner_below > 0.13); // Its highest corner stays below the chin,
		ENGINE_CHECK(from_head > 0.17);    // and none of it comes beside the cheek.
	}
}

// Kept in one run and put back into another: the same JSON for every object, also when it was kept in the middle of reading.
ENGINE_TEST(what_is_remembered_gives_the_same_json_in_another_run)
{
	const auto json = [](player::PlayerGame& game, const std::string& part) {
		const auto text = state_json(0, game);
		const auto parsed = remote::parse_json(text);
		ENGINE_REQUIRE(static_cast<bool>(parsed));
		const auto* things = parsed.value().find("interactions");
		ENGINE_REQUIRE(things != nullptr && things->find(part) != nullptr);
		return remote::to_json(*things->find(part));
	};
	struct Moment {
		const char* name;
		std::string plan, after; // Until it is remembered, and until what goes on then is over.
	};
	const std::string read = "press InteractNext\nwait 2\npress Interact\nwait 70\n";
	for (const auto& [name, plan, after] : {Moment{"reading, seated", seated_with_folder + read + "press Interact\nwait 5\n", "press PutDown\nwait 60\npress Interact\ndone\nwait 90\n"}, Moment{"reading, standing", standing_with_folder + "press Interact\nwait 70\n", "press PutDown\nwait 60\n"},
			 Moment{"the way to reading", standing_with_folder + "press Interact\nwait 12\n", "wait 60\npress PutDown\nwait 60\n"}, Moment{"the folder shut in the drawer", to_folder + to_drawer + "press Interact\ndone\npress PutDown\ndone\npress InteractNext\nwait 2\npress Interact\ndone\n", "wait 90\n"},
			 Moment{"the folder on the table, the door open, the light on", in_the_drawer + to_switch + "press Interact\ndone\n" + to_door + "press Interact\ndone\n", "wait 90\n"}}) {
		auto person = play(plan + after);
		std::optional<gameplay::InteractionMemory> kept;
		const std::size_t until = std::size_t(std::ranges::count(plan, '\n'));
		while (!person->finished()) {
			if (!kept && person->order_number() >= until) kept = person->game().run().interactions()->remember();
			person->frame(person->input());
		}
		fine(*person);
		ENGINE_REQUIRE(kept.has_value());
		ENGINE_CHECK(!kept->values.empty());
		auto other = ProofPlayer::open(project);
		ENGINE_REQUIRE(other != nullptr);
		(void)other->choose(player::Choice::Play);
		other->run().interactions()->recall(kept->values);
		const std::string was = json(person->game(), "objects"), now = json(*other, "objects"), kept_was = json(person->game(), "remembered"), kept_now = json(*other, "remembered");
		if (was != now || kept_was != kept_now) std::fprintf(stderr, "%s:\n%s\n%s\n%s\n%s\n", name, was.c_str(), now.c_str(), kept_was.c_str(), kept_now.c_str());
		ENGINE_CHECK(was == now);
		ENGINE_CHECK(kept_was == kept_now);
		const auto lies = other->run().interactions()->lies_in(other->run().interactions()->find("folder"));
		const std::string where = lies ? lies->place : std::string();
		ENGINE_CHECK_EQ(where, std::string(std::string_view(name).starts_with("the folder shut") ? "inside" : std::string_view(name).starts_with("the folder on") ? "top" : ""));
		std::printf("remembered at \"%s\": %s\n", name, kept_now.c_str());
	}
}

// The folder goes through no furniture, seen from outside and through one's own eyes, and not through the legs of who carries it.
ENGINE_TEST(the_folder_goes_through_nothing)
{
	// The door's, in its own space: the hinge is its zero.
	const std::vector<Solid> leaf{{"door", {0.01, 0.01, -0.02}, {0.97, 2.04, 0.02}}, {"door handle", {0.802, 0.991, -0.078}, {0.928, 1.009, -0.02}}, {"door handle", {0.802, 0.991, 0.02}, {0.928, 1.009, 0.078}}};
	for (const bool first_person : {false, true}) {
		for (const auto& round : {round_with_folder, in_the_drawer, to_folder + through_the_door, reading_round}) {
			auto person = play((first_person ? through_own_eyes : "") + round);
			std::map<std::string, std::pair<double, std::string>> deepest; // By what it is in: metres, and when.
			double leg = 1;
			std::string leg_when;
			int ticks = 0;
			for (int tick = 0; tick < 6000 && !person->finished(); ++tick) {
				person->frame(person->input(), 1, false);
				const auto r = person->report();
				const auto folder = person->game().run().view().drawn_world(person->named("Folder")); // In the hand, or before the eyes.
				ENGINE_REQUIRE(folder.has_value());
				std::vector<Solid> all{{"sideboard", {1.0, 0, -2.6}, {2.2, 0.80, -2.2}}, {"floor", {-3.2, -0.2, -2.6}, {3.2, 0, 2.6}}, {"back wall", {-3.4, 0, -2.8}, {3.4, 2.5, -2.6}}, {"left wall", {-3.4, 0, -2.6}, {-3.2, 2.5, 2.6}},
					{"front wall", {-3.4, 0, 2.6}, {3.4, 2.5, 2.8}}, {"right wall", {3.2, 0, -2.6}, {3.4, 2.5, 0.9}}, {"right wall", {3.2, 0, 1.925}, {3.4, 2.5, 3.1}}, {"lintel", {3.2, 2.06, 0.9}, {3.4, 2.5, 1.925}},
					{"hall floor", {3.4, -0.2, 0.1}, {5.8, 0, 3.1}}, {"hall wall", {3.4, 0, 0.1}, {5.8, 2.5, 0.3}}, {"hall wall", {3.4, 0, 2.9}, {5.8, 2.5, 3.1}}, {"hall wall", {5.6, 0, 0.3}, {5.8, 2.5, 2.9}},
					{"chest side", {-3.2, 0.85, -1.3}, {-2.75, 1.09, -1.27}}, {"chest side", {-3.2, 0.85, -0.53}, {-2.75, 1.09, -0.5}},
					{"lamp", {2.8375, 0, -2.2625}, {2.8625, 1.55, -2.2375}}, {"lamp", {2.71, 0, -2.39}, {2.99, 0.03, -2.11}}, {"lamp", {2.7, 1.42, -2.4}, {3.0, 1.68, -2.1}}, {"hall lamp", {4.45, 1.92, 1.45}, {4.75, 2.5, 1.75}}};
				const P cup = where(*person, "Cup");
				all.push_back({"cup", {cup[0] - 0.035, cup[1] - 0.05, cup[2] - 0.035}, {cup[0] + 0.07, cup[1] + 0.05, cup[2] + 0.035}});
				for (const auto& more : {table_parts(), chair_parts(r.chair), chest_parts(r.drawer)}) all.insert(all.end(), more.begin(), more.end());
				const auto hung = person->game().run().scene().world_transform(person->named("Leaf"));
				ENGINE_REQUIRE(hung.has_value());
				std::array<P, 6> legs{};
				const bool carried = r.folder_held && !first_person;
				if (carried) {
					legs = {joint_point(*person, "DEF-thigh.L"), joint_point(*person, "DEF-shin.L"), joint_point(*person, "DEF-foot.L"), joint_point(*person, "DEF-thigh.R"), joint_point(*person, "DEF-shin.R"), joint_point(*person, "DEF-foot.R")};
				}
				ticks += r.folder_held;
				for (double u = -1; u <= 1; u += 0.125) {
					for (double v = -1; v <= 1; v += 0.125) {
						const P p = moved(folder->matrix, {0.115 * u, 0, 0.155 * v});
						const auto look = [&](const P& at, const Solid& box) {
							auto& [most, when] = deepest[box.name];
							if (const double in = -off_box(at, box); in > most) {
								most = in;
								when = r.action + " / " + r.step + ", tick " + std::to_string(tick);
							}
						};
						for (const auto& box : all) look(p, box);
						const P on_leaf = local_to(hung->matrix, p);
						for (const auto& box : leaf) look(on_leaf, box);
						for (std::size_t i = 0; carried && i < 6; ++i) {
							if (i == 2 || i == 5) continue;
							if (const double off = off_segment(p, legs[i], legs[i + 1]); off < leg) {
								leg = off;
								leg_when = r.action + " / " + r.step + ", tick " + std::to_string(tick);
							}
						}
					}
				}
			}
			fine(*person);
			const char* where_to = round == in_the_drawer ? "into the drawer" : round == round_with_folder ? "all the way round" : round == reading_round ? "read" : "through the door";
			ENGINE_CHECK(ticks > (round == in_the_drawer ? 600 : 1000));
			double most = 0;
			for (const auto& [name, in] : deepest) {
				most = std::max(most, in.first);
				if (in.first > 0) std::printf("folder, %s person, %s: %.1f mm inside the %s (%s)\n", first_person ? "first" : "third", where_to, in.first * 1000, name.c_str(), in.second.c_str());
			}
			std::printf("folder, %s person, %s: %.1f mm at most inside the furniture, over %d ticks\n", first_person ? "first" : "third", where_to, most * 1000, ticks);
			ENGINE_CHECK(most < 0.01);
			if (!first_person) {
				std::printf("folder: never nearer to the bones of a leg than %.1f mm (%s)\n", leg * 1000, leg_when.c_str());
				ENGINE_CHECK(leg > 0.07);
			}
		}
	}
}

// The use key pressed while the person still walks: it goes through and is not left at once, with keys, a pad and the screen.
// The push goes on for two seconds after they sit; only a new one gets them up.
ENGINE_TEST(use_pressed_while_walking_goes_through)
{
	for (const auto device : {ProofPlayer::Device::Keys, ProofPlayer::Device::Pad, ProofPlayer::Device::Touch}) {
		auto person = play("go 0.2 1.4\nlook 0 0\npush 0 1\nwait 6\npress Interact\ndone\nwait 120\npush 0 0\nwait 10\npush 0 1\nwait 5\ndone\npush 0 0\n", device);
		int seated = 0, left_early = 0; // Ticks since the seat was taken, with the push still on.
		bool pushed_anew = false;
		for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
			const auto input = person->input();
			person->frame(input, 1, false);
			const auto r = person->report();
			if (r.posture == "chair" && !pushed_anew) {
				if (input.forward() > 0.5) ++seated;
				else pushed_anew = true; // Let go of; what comes after is a new push.
			}
			if (seated > 0 && !pushed_anew && (r.posture != "chair" || r.action == "get up")) ++left_early;
		}
		std::printf("use while walking, %s: seated for %d ticks with the push still on\n", device == ProofPlayer::Device::Keys ? "keys" : device == ProofPlayer::Device::Pad ? "pad" : "touch", seated);
		ENGINE_CHECK(seated >= 180);
		ENGINE_CHECK_EQ(left_early, 0);
		ENGINE_CHECK(pushed_anew);
		const auto up = person->report();
		ENGINE_CHECK_EQ(up.posture, std::string("standing"));
		fine(*person);
	}
}

// Every action can be left on the way: a new push ends the approach with nothing changed; a drawer that is in hand is finished.
ENGINE_TEST(every_action_can_be_left)
{
	const std::vector<std::pair<std::string, std::string>> approaches{
		{"chair", "go 0.6 1.4\nlook 0 0\npress Interact\nwait 12\npush 0 -1\nwait 4\npush 0 0\nwait 40\n"},
		{"drawer", to_drawer + "press Interact\nwait 25\npush 1 0\nwait 4\npush 0 0\nwait 40\n"},
		{"door", "go 1.35 1.2\ngo 2.0 1.2\nlook 3.3 1.3\npress Interact\nwait 25\npush -1 0\nwait 4\npush 0 0\nwait 40\n"},
		{"switch", "go 1.35 0.9\ngo 1.9 0.55\nlook 3.2 0.55\npress Interact\nwait 25\npush -1 0\nwait 4\npush 0 0\nwait 40\n"},
		{"folder", "go 1.4 -1.2\nlook 1.6 -2.3\npress Interact\nwait 25\npush -1 0\nwait 4\npush 0 0\nwait 40\n"},
		{"table", "go 1.5 -0.4\nlook 0.7 -0.4\npress Interact\nwait 30\npush 0 -1\nwait 4\npush 0 0\nwait 40\n"},
	};
	for (const auto& [name, plan] : approaches) {
		auto person = play(plan);
		bool began = false;
		for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, false);
			began = began || !person->report().action.empty();
		}
		const auto r = person->report();
		if (!r.action.empty()) std::fprintf(stderr, "%s goes on: %s / %s\n", name.c_str(), r.action.c_str(), r.step.c_str());
		ENGINE_CHECK(began);
		ENGINE_CHECK(r.action.empty());
		ENGINE_CHECK(!r.chair_out && !r.drawer_open && !r.door_open && !r.light && !r.folder_held);
		const auto status = person->game().game()->character_status(person->named("Player"));
		ENGINE_REQUIRE(status.has_value());
		ENGINE_CHECK(status->control == gameplay::CharacterControl::Free);
		fine(*person);
	}
	// While sitting down: down first, then up again by itself.
	auto person = play("go 1.3 -0.4\nlook 0.7 -0.4\npress Interact\nwait 110\npush 0 1\nwait 4\npush 0 0\nwait 1\ndone\nwait 5\ndone\nwait 5\n");
	bool sat = false;
	for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
		person->frame(person->input(), 1, false);
		sat = sat || person->report().posture == "table";
	}
	const auto r = person->report();
	ENGINE_CHECK(sat);
	ENGINE_CHECK_EQ(r.posture, std::string("standing"));
	fine(*person);
}

// Asked to stop while the chair comes out, by a push or by E: it comes out, and nobody sits down. Asked while they step in between
// the chair and the table, where there is no room to let them go: they step back out. While they sit down: up again from there.
ENGINE_TEST(sitting_down_can_be_left_all_the_way)
{
	struct Case {
		std::string name, during, ask;
		bool sits;
		int most; // Ticks until they are free.
		int after = 6; // Ticks into the step.
	};
	const std::string push = "push 0 -1\nwait 4\npush 0 0\n";
	const std::vector<Case> cases{
		{"while the hand takes the chair, a push", "take", push, false, 20},
		{"while the chair comes out, a push", "pull", push, false, 80},
		{"while the chair comes out, E", "pull", "press Interact\n", false, 80},
		{"while the chair is let go, a push", "let go", push, false, 60},
		{"as they begin to step in, a push", "step in", push, false, 30},
		{"while they step in, a push", "step in", push, false, 160, 40},
		{"while they step in, E", "step in", "press Interact\n", false, 160, 40},
		{"while they sit down, a push", "sit", push, true, 140},
	};
	for (const bool first_person : {false, true}) {
		for (const auto& c : cases) {
			if (first_person && c.during == "let go") continue; // Without legs to be seen nobody waits for them: the next step is there at once.
			auto person = play((first_person ? through_own_eyes : "") + "go 0.3 1.5\nlook 0 0\npress Interact\nwait 2000\n");
			bool sat = false, noted = false, told = true;
			int asked = -1, free = -1, tick = 0;
			for (; tick < 2000 && free < 0; ++tick) {
				auto input = person->input();
				const auto before = person->report();
				if (asked < 0 && before.step == c.during) {
					asked = tick;
				}
				if (asked >= 0 && tick - asked >= c.after && tick - asked < c.after + 4) {
					if (c.ask == push) input.move_y = -1;
					else if (tick - asked == c.after) input.pressed[std::size_t(gameplay::Action::Interact)] = true;
				}
				person->frame(input, 1, false);
				const auto r = person->report();
				sat = sat || r.posture == "chair";
				const auto prompts = person->prompts();
				told = told && (!prompts.empty() || (r.action.empty() && r.posture == "standing")); // Walking about, nothing near may be of use.
				for (const auto& [key, what] : prompts) noted = noted || what == "Stopping" || what == "Getting up";
				if (asked >= 0 && tick > asked + c.after && r.action.empty() && r.posture == "standing") free = tick - asked;
			}
			std::printf("leaving, %s person, %s: free after %d ticks, sat down: %s\n", first_person ? "first" : "third", c.name.c_str(), free, sat ? "yes" : "no");
			ENGINE_CHECK(asked >= 0 && free >= 0 && free <= c.most);
			ENGINE_CHECK_EQ(sat, c.sits);
			ENGINE_CHECK(told);
			ENGINE_CHECK(noted || free - c.after <= 24); // From the press: so soon that nothing need be said.
			const auto status = person->game().game()->character_status(person->named("Player"));
			ENGINE_REQUIRE(status.has_value());
			ENGINE_CHECK(status->control == gameplay::CharacterControl::Free);
			ENGINE_CHECK(!person->gave_up());
		}
	}
}

// Left in the middle, at any moment of it: while the hand is on its way nothing has changed and nothing does; while they sit down
// they come up from as low as they are. In no more ticks than said, with no joint further in a tick than the clips' own and the
// walk's steps allow, and with the thing in a state it stays in.
ENGINE_TEST(leaving_at_any_moment_shows_no_jump_and_leaves_the_thing_right)
{
	struct Case {
		std::string name, plan, during;
		int last;                          // The last tick of the step it is tried in.
		std::string object, state, stands; // What it must be afterwards.
		int most;                          // Ticks until they are free.
	};
	const std::vector<Case> cases{
		{"the hand on its way to the chair", "go 0.3 1.5\nlook 0 0\npress Interact\nwait 900\n", "take", 14, "chair", "spot", "tucked", 20},
		{"the hand on its way to the drawer", to_drawer + "press Interact\nwait 900\n", "take", 14, "drawer", "drawer", "closed", 20},
		{"the hand on its way to the door", to_door + "press Interact\nwait 900\n", "take", 14, "door", "door", "closed", 20},
		{"sitting down on the chair", "go 0.3 1.5\nlook 0 0\npress Interact\nwait 900\n", "sit", 76, "chair", "spot", "out", 190},
		{"sitting down on the table", "go 1.3 -0.4\nlook 0.7 -0.4\npress Interact\nwait 900\n", "sit", 76, "", "", "", 190},
	};
	for (const auto& c : cases) {
		double worst = 0;
		int longest = 0, longest_at = 0, shortest = 1000;
		std::string worst_at;
		for (int at = 1; at <= c.last; at += c.last > 20 ? 5 : 3) {
			auto person = play(c.plan);
			auto& run = person->game().run();
			const auto player = person->named("Player");
			const auto clips = run.view().clip_set(player);
			ENGINE_REQUIRE(clips != nullptr);
			const auto rig = clips->rig();
			auto [inside, inside_legs] = largest_steps(*clips);
			const double legs = (inside_legs["Walk_Loop"] * 4.0 + inside_legs["Jog_Fwd_Loop"] * 0.4) / 4.4; // As the graph blends them at 1.5 m/s.
			const double sit = std::max(inside["Sitting_Enter"], inside["Sitting_Exit"]);
			int in_step = 0, asked = -1, free = -1;
			std::vector<P> before;
			std::array<double, 16> body_before{};
			for (int tick = 0; tick < 1500 && (free < 0 || tick < asked + free + 30); ++tick) {
				auto input = person->input();
				in_step += person->report().step == c.during;
				if (asked < 0 && in_step == at) asked = tick;
				if (asked >= 0 && tick < asked + 4) input.move_y = -1;
				person->frame(input, 1, false);
				const auto body = run.scene().world_transform(player);
				const auto pose = run.animation().pose(player);
				ENGINE_REQUIRE(body.has_value() && pose != nullptr);
				std::vector<P> now;
				for (std::size_t j = 0; j < rig->joint_count(); ++j) now.push_back(moved(body->matrix, {double((*pose)[j][12]), double((*pose)[j][13]), double((*pose)[j][14])}));
				for (std::size_t j = 0; asked >= 0 && !before.empty() && j < now.size(); ++j) {
					const double carried = apart(moved(body->matrix, local_to(body_before, before[j])), before[j]);
					const double allowed = of_leg(rig->joint_name(j)) ? legs : c.during == "sit" ? std::max(sit, inside["Walk_Loop"]) : std::max(inside["Walk_Loop"], inside["PickUp_Table"]);
					if (const double share = (apart(now[j], before[j]) - carried) / allowed; share > worst) {
						worst = share;
						worst_at = rig->joint_name(j) + ", asked in tick " + std::to_string(at) + ", " + std::to_string(tick - asked) + " after";
					}
				}
				before = std::move(now);
				body_before = body->matrix;
				const auto r = person->report();
				if (asked >= 0 && free < 0 && r.action.empty() && r.posture == "standing") free = tick - asked;
			}
			ENGINE_CHECK(asked >= 0 && free >= 0 && free <= c.most);
			if (free > longest) {
				longest = free;
				longest_at = at;
			}
			shortest = std::min(shortest, free);
			for (int tick = 0; tick < 60; ++tick) person->frame({}, 1, false);
			if (!c.object.empty()) {
				const auto& things = *run.interactions();
				const std::string stands = things.state(things.find(c.object), c.state).value_or("");
				ENGINE_CHECK_EQ(stands, c.stands);
				ENGINE_CHECK(things.reservations().empty());
			}
			const auto status = person->game().game()->character_status(player);
			ENGINE_REQUIRE(status.has_value());
			ENGINE_CHECK(status->control == gameplay::CharacterControl::Free);
			fine(*person);
		}
		std::printf("left at any moment, %s: free after %d to %d ticks (longest asked in tick %d), a joint %.2f times its clip's largest step (%s)\n", c.name.c_str(), shortest, longest, longest_at, worst, worst_at.c_str());
		ENGINE_CHECK(worst < 1.5);
	}
}

// The hints never go away while the game runs, and in an action they say what E does or what is being done.
ENGINE_TEST(the_hints_say_something_at_every_moment)
{
	for (const bool first_person : {false, true}) {
		auto person = play((first_person ? through_own_eyes : "") + round_with_folder);
		int silent = 0;
		std::string when;
		std::map<std::string, int> said;
		for (int tick = 0; tick < 6000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, false);
			const auto r = person->report();
			const auto prompts = person->prompts();
			const bool walking = r.action.empty() && r.posture == "standing"; // With nothing near there is nothing to say.
			if (std::ranges::any_of(prompts, [](const auto& p) { return p.second.empty(); }) || (prompts.empty() && !walking)) {
				++silent;
				when = r.action + " / " + r.step;
			}
			for (const auto& [key, what] : prompts) {
				if (!r.action.empty()) ++said[key.empty() ? what : key + ": " + what];
			}
		}
		fine(*person);
		for (const auto& [what, ticks] : said) std::printf("hints, %s person, in an action: %4d ticks \"%s\"\n", first_person ? "first" : "third", ticks, what.c_str());
		if (silent) std::fprintf(stderr, "no hint for %d ticks, last in %s\n", silent, when.c_str());
		ENGINE_CHECK_EQ(silent, 0);
		ENGINE_CHECK(said.contains("Interact: Stop") && said.contains("Interact: Get up again") && said.contains("Getting up"));
	}
}

// With things put on both sides of the chair there is no room to get up: said, and still seated; with one side free, up on that one.
ENGINE_TEST(getting_up_needs_room_and_takes_the_free_side)
{
	for (const bool both : {true, false}) {
		auto person = play("go 0.3 1.5\nlook 0 0\npress Interact\ndone\nwait 5\npress Interact\nwait 3\ndone\nwait 5\n");
		bool blocked = false, told = false;
		double came_from = 0;
		for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, false);
			const auto r = person->report();
			if (r.step == "step in" && came_from == 0) came_from = r.body.x;
			if (r.posture == "chair" && r.action.empty() && !blocked) {
				auto& run = person->game().run();
				std::vector<commands::Command> all;
				for (const auto& [name, x] : {std::pair{std::string("Sideboard"), came_from < 0 ? -0.75 : 0.75}, std::pair{std::string("Chest"), came_from < 0 ? 0.75 : -0.75}}) {
					if (name == "Chest" && !both) continue;
					auto t = run.scene().local_transform(person->named(name));
					ENGINE_REQUIRE(t.has_value());
					t->position.x = x;
					t->position.z = 0.5;
					all.push_back(commands::SetTransform{person->named(name), *t});
				}
				const auto done = run.bus().execute(commands::Context{"test", 3}, run.bus().revision(), all);
				if (!done) std::fprintf(stderr, "%s\n", done.error().message.c_str());
				ENGINE_REQUIRE(static_cast<bool>(done));
				blocked = true;
			}
			for (const auto& [key, what] : person->prompts()) told = told || what == "No room to get up";
		}
		const auto r = person->report();
		ENGINE_CHECK(blocked);
		ENGINE_CHECK_EQ(told, both);
		ENGINE_CHECK_EQ(r.posture, std::string(both ? "chair" : "standing"));
		if (!both) ENGINE_CHECK(r.body.x * came_from < 0);
	}
}

// The same input twice gives the same state, with and without frames, and with 1 tick or 3 a frame.
// In third person, and in first person, where the engine turns and tips the view within the tick.
ENGINE_TEST(the_same_input_gives_the_same_state)
{
	for (const bool first_person : {false, true}) {
	// The view is changed a tick a frame: loading a scene ends its frame, as it always has, and drops what ticks were left of it.
	const auto in_view = [&](const std::string& plan) {
		auto person = play((first_person ? through_own_eyes : "wait 5\n") + plan);
		for (int tick = 0; tick < 5; ++tick) person->frame(person->input(), 1, false);
		return person;
	};
	std::vector<gameplay::InputFrame> inputs;
	std::string first;
	{
		auto person = in_view(whole_round + through_the_door + in_the_drawer);
		while (!person->finished() && inputs.size() < 5000) {
			inputs.push_back(person->input(3));
			person->frame(inputs.back(), 3, true);
		}
		fine(*person);
		first = state_json(5 + inputs.size() * 3, person->game());
	}
	ENGINE_REQUIRE(inputs.size() > 300);
	const auto replay = [&](int ticks_a_frame, bool draw) {
		auto person = in_view("");
		for (const auto& input : inputs) {
			auto given = input;
			for (int tick = 0; tick < 3; tick += ticks_a_frame) {
				person->frame(given, ticks_a_frame, draw);
				given.pressed = {};
				std::fill(given.named_pressed.begin(), given.named_pressed.end(), std::uint8_t{0});
				given.look_x = given.look_y = 0;
				given.use_motion();
			}
		}
		return state_json(5 + inputs.size() * 3, person->game());
	};
	const auto again = replay(3, true), blind = replay(3, false), single = replay(1, true), single_blind = replay(1, false);
	for (const auto* other : {&again, &blind, &single, &single_blind}) {
		if (const auto at = std::mismatch(first.begin(), first.end(), other->begin(), other->end()).first - first.begin(); *other != first) {
			const auto from = std::size_t(std::max<std::ptrdiff_t>(at - 60, 0));
			std::fprintf(stderr, "not the same: ...%s\n          and ...%s\n", first.substr(from, 160).c_str(), other->substr(from, 160).c_str());
		}
	}
	ENGINE_CHECK(first == again);
	ENGINE_CHECK(first == blind);
	ENGINE_CHECK(first == single);
	ENGINE_CHECK(first == single_blind);
	ENGINE_CHECK(first.find("\"interactions\"") != std::string::npos);
	ENGINE_CHECK((first.find("first_person.scene") != std::string::npos) == first_person);
	std::printf("same input, %s person: %zu ticks, the same %zu bytes of state in 5 runs\n", first_person ? "first" : "third", inputs.size() * 3, first.size());
	}
}

// The view key keeps everything: where the person is, what is open, what is lit, standing and seated, both ways.
ENGINE_TEST(the_other_view_keeps_everything)
{
	auto person = play(to_switch + "press Interact\ndone\n" + to_folder + to_drawer + "press Interact\ndone\npress View\nwait 5\npress View\nwait 5\n" + "go -1.4 1.2\ngo -0.2 1.4\nlook 0 0\npress Interact\ndone\nwait 5\npress View\nwait 20\npress View\nwait 20\npress View\nwait 20\npress Interact\ndone\n");
	ProofReport before;
	std::string scene = person->game().scene_name();
	int switches = 0;
	for (int tick = 0; tick < 5000 && !person->finished(); ++tick) {
		before = person->report();
		person->frame(person->input(), 1, true);
		if (person->game().scene_name() == scene) continue;
		scene = person->game().scene_name();
		++switches;
		const auto after = person->report();
		ENGINE_CHECK(after.drawer_open && after.light && after.folder_held);
		ENGINE_CHECK_EQ(after.posture, before.posture);
		ENGINE_CHECK_EQ(after.chair_out, before.chair_out);
		ENGINE_CHECK_NEAR(after.chair, before.chair, 1e-6);
		ENGINE_CHECK_NEAR(after.body.x, before.body.x, 0.03);
		ENGINE_CHECK_NEAR(after.body.z, before.body.z, 0.03);
	}
	ENGINE_CHECK_EQ(switches, 5);
	const auto r = person->report();
	ENGINE_CHECK_EQ(r.posture, std::string("standing"));
	fine(*person);
	// Restart begins afresh.
	person->game().escape();
	ENGINE_REQUIRE(static_cast<bool>(person->game().choose(Choice::Restart)));
	person->frame({}, 1);
	const auto fresh = person->report();
	ENGINE_CHECK(!fresh.drawer_open && !fresh.light && !fresh.chair_out && !fresh.folder_held);
}

// First person: while the engine turns the person and the mouse moves too, the drawn view goes round evenly at any frame rate.
ENGINE_TEST(the_drawn_first_person_view_turns_evenly)
{
	for (const double rate : {60.0, 144.0, 41.0}) {
		auto person = play("press View\nwait 5\n" + to_drawer + "look -1.8 -3\npress Interact\n");
		auto& game = person->game();
		for (int tick = 0; tick < 3000 && !person->finished(); ++tick) {
			person->frame(person->input(), 1, true);
		}
		fine(*person);
		game.set_interpolation(true);
		double before = 1e9, most = 0, back = 0, turned = 0;
		const auto elapsed = std::chrono::nanoseconds(std::int64_t(1e9 / rate));
		for (int frame = 0; frame < int(rate * 1.5); ++frame) {
			if (person->report().step.empty()) {
				break;
			}
			// A mouse that trembles up and down: it must not disturb the turn.
			game.game()->look(0, frame % 2 == 0 ? 1.0 : -1.0);
			game.set_input({});
			game.update(elapsed);
			game.game()->update_view();
			const auto drawn = game.frame(1.6);
			ENGINE_REQUIRE(static_cast<bool>(drawn));
			const auto& m = drawn.value()->camera.world.matrix;
			const double yaw = std::atan2(m[8], m[10]);
			if (before < 1e8) {
				const double step = std::remainder(yaw - before, 2 * std::numbers::pi) * rate / degree;
				most = std::max(most, std::abs(step));
				back = std::max(back, -step);
				turned += step / rate;
			}
			before = yaw;
		}
		std::printf("first person view at %.0f frames a second: turned %.1f degrees, at most %.0f degrees a second as drawn, %.1f backwards\n", rate, turned, most, back);
		ENGINE_CHECK(std::abs(turned) > 45);
		ENGINE_CHECK(most < 200);
		ENGINE_CHECK(back < 1); // Degrees a second: nothing but rounding.
	}
}
