// The Room template (Milestone 14, slice 7): a project made from it loads, plays, passes its own script tests and packages; the
// round of plan 3.4 goes through with keys, a gamepad and a phone's screen, and so does what it leaves out, and in every action of them the
// hands are on what they touch, the feet on the floor and nothing is in the body. Walking about is measured and printed, not held to that: whoever walks
// along a wall has an elbow in it, since the walk's arms swing wider than the 0.3 m the body keeps from things.
#include "../Player/proof_player.h"
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/player/game_hud.h>
#include <engine/player/script_test.h>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/project_templates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace engine;
namespace fs = std::filesystem;
using test::ProofPlayer;

namespace {

const fs::path templates = fs::path(GAMEENGINE_TEST_TEMPLATES_DIR), room = templates / "Room" / "Project";

std::string text_of(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}
std::map<std::string, std::string> contents(const fs::path& folder)
{
	std::map<std::string, std::string> out;
	for (const auto& entry : fs::recursive_directory_iterator(folder)) {
		if (entry.is_regular_file()) out[fs::relative(entry.path(), folder).generic_string()] = text_of(entry.path());
	}
	return out;
}
// Where to go and what to press, played anew: so it finds its way with any device. Tests/whole_round.test was recorded from one.
std::string plan(const std::string& name) { return text_of(fs::path(GAMEENGINE_TEST_SOURCE_DIR) / "docs/evidence/m14-room" / (name + ".plan")); }

// What was the most of something, and when.
struct Most {
	double much = 0;
	std::string at;
	void look(double value, const std::string& when)
	{
		if (value > much) much = value, at = when;
	}
	[[nodiscard]] std::string mm() const { return std::to_string(int(std::lround(much * 10000)) / 10) + "." + std::to_string(int(std::lround(much * 10000)) % 10) + " mm (" + at + ")"; }
};

using P = std::array<double, 3>;
P moved(const std::array<double, 16>& m, const P& p)
{
	return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}
P joint(ProofPlayer& person, const std::string& name)
{
	auto& run = person.game().run();
	const auto player = person.named("Player");
	const auto pose = run.animation().pose(player);
	const auto body = run.scene().world_transform(player);
	const auto clips = run.view().clip_set(player);
	ENGINE_REQUIRE(pose != nullptr && body.has_value() && clips != nullptr);
	const auto index = clips->rig()->find_joint(name);
	ENGINE_REQUIRE(index.has_value());
	const auto& j = (*pose)[*index];
	return moved(body->matrix, {double(j[12]), double(j[13]), double(j[14])});
}
// How deep the folder, as large as it is drawn, is in the person who has it: legs, trunk and neck as the capsules of PlaySession::body_fit,
// a little thinner than they are drawn. The arms are left out: they hold it. body_fit itself says nothing of a thing in a hand.
double folder_in_body(ProofPlayer& person, const std::array<double, 16>& folder, std::string& where)
{
	const P hip[2]{joint(person, "DEF-thigh.L"), joint(person, "DEF-thigh.R")}, arm[2]{joint(person, "DEF-upper_arm.L"), joint(person, "DEF-upper_arm.R")};
	const auto mix = [](const P& a, const P& b, double t) { return P{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t}; };
	const P middle = mix(hip[0], hip[1], 0.5), chest = mix(arm[0], arm[1], 0.5);
	double most = 0;
	const auto look = [&](const char* limb, const P& a, const P& b, double thick) {
		for (int k = 0; k <= 40; ++k) {
			const P p = mix(a, b, k / 40.0);
			const double x = p[0] - folder[12], y = p[1] - folder[13], z = p[2] - folder[14];
			double off = 0;
			for (std::size_t i = 0; i < 3; ++i) { // Its axes are of length 1.
				const double d = std::max(std::abs(x * folder[4 * i] + y * folder[4 * i + 1] + z * folder[4 * i + 2]) - P{0.115, 0.01, 0.155}[i], 0.0);
				off += d * d;
			}
			if (const double deep = thick - std::sqrt(off); deep > most) most = deep, where = limb;
		}
	};
	for (std::size_t i = 0; i < 2; ++i) {
		const std::string side = i == 0 ? ".L" : ".R";
		const P knee = joint(person, "DEF-shin" + side), ankle = joint(person, "DEF-foot" + side);
		look(i == 0 ? "left thigh" : "right thigh", hip[i], knee, 0.065);
		look(i == 0 ? "left shin" : "right shin", knee, mix(knee, ankle, 0.5), 0.05);
	}
	look("trunk", mix(middle, chest, 0.35), chest, 0.09);
	return most;
}

// A plan played to its end, and the worst of every tick of it: in the actions and while seated, and, printed but held to nothing, between them.
struct Played {
	Most palm, foot, sunk, limb, jump, folder_body;
	Most walking_limb, walking_sunk, walking_folder_body;
	int folder_in = 0, walking_folder_in = 0, takes = 0, ticks = 0;
	std::map<std::string, int> done; // By what the action is called; one at the door with ", inside" when it was begun in the room.
	std::map<std::string, std::set<std::string>> hands; // Which of them touched, by action.
	std::string folder_at;
	bool finished = false;
};
constexpr double doorstep = 2.65; // x: where the floor of the room and the garden meet, both at 0.

Played play(ProofPlayer& person, const char* name)
{
	Played out;
	std::array<double, 2> before{}; // How far each palm was from its grip a tick ago; less than 0: it had none.
	std::optional<P> lay;
	bool held = false;
	std::string last;
	for (; out.ticks < 9000 && !person.finished(); ++out.ticks) {
		const double from_x = person.report().body.x;
		person.frame(person.input(), 1, false);
		(void)person.game().frame(1.0); // Which poses the body, as the next picture would show it.
		auto& run = person.game().run();
		const auto r = person.report();
		if (!r.action.empty() && r.action != last) ++out.done[r.action + (r.action.ends_with("the door") && from_x < 2.5 ? ", inside" : "")];
		last = r.action;
		const std::string when = (r.action.empty() ? r.posture : r.action + " / " + r.step) + ", tick " + std::to_string(out.ticks);
		const bool acts = !r.action.empty() || r.posture != "standing";
		const auto fit = run.body_fit(run.game()->controlled());
		ENGINE_REQUIRE(fit.has_value());
		for (std::size_t i = 0; i < 2; ++i) {
			const std::string side = i == 0 ? "left" : "right";
			if (r.touching[i] && fit->hands[i].on_grip) {
				out.palm.look(fit->hands[i].off, side + ", " + when);
				out.hands[r.action].insert(side);
			}
			if (!fit->feet[i]) continue;
			if (r.planted[i]) out.foot.look(std::abs(fit->feet[i]->above), side + ", " + when);
			// One on its way too, which may be over the floor and not in it. On the way to a thing it is the walk's.
			(acts && r.step != "walk" ? out.sunk : out.walking_sunk).look(-fit->feet[i]->above, side + ", " + when);
		}
		for (const auto& in : fit->in) {
			const auto what = run.scene().inspect(in.entity);
			const std::string thing = what ? what->name : "?";
			// A foot is in what it stands on, whose sole is flat and whose capsule is round, so body_fit leaves that out; on the doorstep it
			// stands on two things. How far it is in the floor is `sunk`.
			if ((thing == "Floor" || thing == "Garden") && in.limb.ends_with("foot") && std::abs(joint(person, in.limb.starts_with("left") ? "DEF-foot.L" : "DEF-foot.R")[0] - doorstep) < 0.25) continue;
			(acts ? out.limb : out.walking_limb).look(in.depth, in.limb + " in " + thing + ", " + when);
		}
		// The tick before the folder is in the hand the palm is where it takes it: seated too, which the report does not say.
		if (r.folder_held && !held) {
			++out.takes;
			out.palm.look(std::max(before[0], before[1]), "taking, " + when);
		}
		held = r.folder_held;
		for (std::size_t i = 0; i < 2; ++i) before[i] = fit->hands[i].on_grip ? fit->hands[i].off : -1;
		const EntityId thing = person.named("Folder");
		const auto at = run.view().drawn_world(thing);
		ENGINE_REQUIRE(at.has_value());
		const auto& m = at->matrix;
		// It never jumps: a hand moves it, 15 cm a tick at most (as they turn round at once with it, 11; the arm's length of a missed grip is 22).
		const P now{m[12], m[13], m[14]};
		if (lay) out.jump.look(std::hypot(now[0] - (*lay)[0], now[1] - (*lay)[1], now[2] - (*lay)[2]), when);
		lay = now;
		if (!r.folder_held) continue;
		std::string limb;
		const double deep = folder_in_body(person, m, limb);
		(acts ? out.folder_body : out.walking_folder_body).look(deep, limb + ", " + when);
		// In a hand or before the chest, a centimetre smaller all round: in nothing solid.
		const std::array beside{run.game()->controlled(), thing};
		const double w = std::sqrt(std::max(0.0, 1 + m[0] + m[5] + m[10])) / 2;
		if (w <= 0.05) continue;
		const physics::Pose pose{{float(m[12]), float(m[13]), float(m[14])}, {float((m[6] - m[9]) / (4 * w)), float((m[8] - m[2]) / (4 * w)), float((m[1] - m[4]) / (4 * w)), float(w)}};
		if (!run.physics().box_free(run.scene(), pose, {0.105f, 0.001f, 0.145f}, beside)) {
			++(acts ? out.folder_in : out.walking_folder_in);
			if (acts) out.folder_at = when;
		}
	}
	out.finished = person.finished() && !person.gave_up();
	if (person.gave_up()) std::fprintf(stderr, "%s gave up at %s\n", name, person.order().c_str());
	std::printf("%s: %d ticks\n  in actions: palm off its grip %s; standing foot off the floor %s; foot sunk in it %s; limb in a thing %s; folder in the body %s, in a thing for %d ticks %s; its longest way in a tick %s\n", name, out.ticks,
		out.palm.mm().c_str(), out.foot.mm().c_str(), out.sunk.mm().c_str(), out.limb.mm().c_str(), out.folder_body.mm().c_str(), out.folder_in, out.folder_at.c_str(), out.jump.mm().c_str());
	std::printf("  walking: limb in a thing %s; foot sunk %s; folder in the body %s, in a thing for %d ticks\n", out.walking_limb.mm().c_str(), out.walking_sunk.mm().c_str(), out.walking_folder_body.mm().c_str(), out.walking_folder_in);
	return out;
}
void check_fit(const Played& p)
{
	ENGINE_CHECK(p.finished);
	ENGINE_CHECK(p.palm.much < 0.005);
	ENGINE_CHECK(p.foot.much < 0.015);
	ENGINE_CHECK(p.sunk.much < 0.025); // The first tick of a step up has the walk's own foot, 21 mm down.
	ENGINE_CHECK(p.limb.much < 0.01);
	ENGINE_CHECK(p.jump.much < 0.15);
	ENGINE_CHECK(p.folder_body.much < 0.01);
	ENGINE_CHECK_EQ(p.folder_in, 0);
}
constexpr std::array devices{std::pair{"keys", ProofPlayer::Device::Keys}, std::pair{"gamepad", ProofPlayer::Device::Pad}, std::pair{"touch", ProofPlayer::Device::Touch}};

} // namespace

ENGINE_TEST(a_room_project_loads_plays_and_packages_and_its_template_is_unchanged)
{
	const auto list = runtime::find_project_templates(templates);
	const auto found = std::ranges::find(list, std::string("Room"), &runtime::ProjectTemplate::id);
	ENGINE_REQUIRE(found != list.end());
	ENGINE_CHECK_EQ(found->name, std::string("Room"));
	const auto before = contents(templates / "Room");
	const auto parent = fs::temp_directory_path() / "engine-templates-room";
	fs::remove_all(parent);
	fs::create_directories(parent);
	const auto made = runtime::create_project_from_template(*found, parent, "My House", {});
	ENGINE_REQUIRE(made);
	const auto settings = runtime::read_project_settings(made.value());
	ENGINE_REQUIRE(settings);
	ENGINE_CHECK_EQ(settings.value().template_name, std::string("Room"));

	// The keys its README names are those it is played with, and what the start screen says.
	ENGINE_CHECK_EQ(player::hud_keys(settings.value().input, false),
		std::string("W A S D move   |   Mouse look   |   E use   |   Tab next choice   |   Shift faster   |   G put down   |   Q other shoulder   |   Esc pause"));
	ENGINE_CHECK_EQ(player::hud_keys(settings.value().input, true),
		std::string("Left stick move   |   Right stick look   |   Y use   |   LB next choice   |   Left stick pressed faster   |   X put down   |   RB other shoulder"));

	// Its own tests, as a person who has just made it would run them: the recorded round is one.
	const auto tests = player::find_script_tests(made.value());
	ENGINE_REQUIRE(tests);
	ENGINE_CHECK(tests.value().size() >= 12);
	for (const auto& one : tests.value()) {
		const auto result = player::run_script_test(made.value(), one);
		if (result.outcome != player::TestOutcome::Passed) std::fprintf(stderr, "%s\n", player::result_text(result).c_str());
		ENGINE_CHECK(result.outcome == player::TestOutcome::Passed);
	}

	editor::EditorSession s;
	ENGINE_REQUIRE(s.open_project(made.value()));
	ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/room.scene")));
	ENGINE_CHECK(s.asset_problems().empty());
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK(s.game()->setup_issues().empty());
	s.game()->start();
	for (int i = 0; i < 30; ++i) s.update(runtime::PlaySession::fixed_step);
	ENGINE_CHECK(s.play_session()->issues().empty());
	ENGINE_CHECK_EQ(s.script_errors_since_play(), std::size_t(0));
	// The first thing to do is on the screen before a key is pressed.
	ENGINE_REQUIRE(s.chooser() != nullptr);
	const auto offer = s.chooser()->offer();
	ENGINE_REQUIRE(!offer.lines.empty());
	ENGINE_CHECK_EQ(offer.lines[0].text, std::string("Open the door"));
	ENGINE_REQUIRE(s.stop());
#ifdef GAMEENGINE_HAVE_PLAYER_KIT
	const auto out = parent / "Packaged";
	ENGINE_REQUIRE(s.begin_package(out));
	auto finished = s.wait_for_package();
	ENGINE_REQUIRE(finished.has_value());
	ENGINE_REQUIRE(static_cast<bool>(finished->result));
	for (const auto& problem : finished->problems) std::fprintf(stderr, "package: %s\n", problem.c_str());
	ENGINE_CHECK(finished->problems.empty());
	ENGINE_CHECK(fs::exists(out / "My House.exe") && fs::exists(out / "My House.pak"));
#endif
	ENGINE_CHECK(contents(templates / "Room") == before);
	fs::remove_all(parent);
}

ENGINE_TEST(the_whole_round_goes_through_by_every_device_with_nothing_in_the_body)
{
	for (const auto& [name, device] : devices) {
		auto game = ProofPlayer::open(room);
		ENGINE_REQUIRE(game != nullptr);
		ProofPlayer person(std::move(game), plan("whole_round"), device);
		const auto p = play(person, name);
		check_fit(p);
		ENGINE_CHECK(person.game().run().issues().empty());
		for (const char* action : {"open the door", "sit down", "get up", "take the folder", "put the folder down", "open the drawer", "close the drawer", "turn the light off", "sit on the table"}) ENGINE_CHECK(p.done.contains(action));
		const auto& things = *person.game().run().interactions();
		const auto state = [&](const char* key, const char* of) { return things.state(things.find(key), of).value_or(""); };
		ENGINE_CHECK_EQ(state("drawer", "drawer"), std::string("closed"));
		ENGINE_CHECK_EQ(state("lamp", "light"), std::string("off"));
		ENGINE_CHECK_EQ(state("folder", "pages"), std::string("shut"));
		ENGINE_CHECK(person.report().body.x > 4);
		ENGINE_CHECK_EQ(p.takes, 2);
	}
}

// The rest of plan 3.4's table, held to the same: the door from inside and from outside, with nothing in the hands and with the folder; the
// chair out and in for itself; the locked drawer; the light both ways with either hand; the folder put down standing, and out of the drawer.
ENGINE_TEST(what_the_round_leaves_out_fits_the_body_too)
{
	for (const auto& [name, device] : devices) {
		auto game = ProofPlayer::open(room);
		ENGINE_REQUIRE(game != nullptr);
		ProofPlayer person(std::move(game), plan("other_ways"), device);
		const auto p = play(person, name);
		check_fit(p);
		ENGINE_CHECK(person.game().run().issues().empty());
		for (const auto& [action, times] : std::map<std::string, int>{{"open the door", 2}, {"open the door, inside", 2}, {"close the door", 1}, {"close the door, inside", 2}, {"pull the chair out", 1}, {"push the chair in", 1},
				 {"open the drawer", 2}, {"close the drawer", 1}, {"turn the light off", 2}, {"turn the light on", 2}, {"take the folder", 3}, {"put the folder down", 2}}) {
			const auto found = p.done.find(action);
			if (found == p.done.end() || found->second != times) std::fprintf(stderr, "%s: %s %d times, not %d\n", name, action.c_str(), found == p.done.end() ? 0 : found->second, times);
			ENGINE_CHECK(found != p.done.end() && found->second == times);
		}
		for (const char* action : {"turn the light off", "turn the light on"}) ENGINE_CHECK_EQ(p.hands.at(action).size(), std::size_t(2)); // With the folder in the left, the right.
		ENGINE_CHECK_EQ(p.takes, 3);
		const auto& things = *person.game().run().interactions();
		const auto state = [&](const char* key, const char* of) { return things.state(things.find(key), of).value_or(""); };
		ENGINE_CHECK_EQ(state("door", "door"), std::string("open"));
		ENGINE_CHECK_EQ(state("chair", "spot"), std::string("tucked"));
		ENGINE_CHECK_EQ(state("drawer", "drawer"), std::string("closed"));
		ENGINE_CHECK_EQ(state("lamp", "light"), std::string("on"));
		ENGINE_CHECK(person.report().folder_held);
	}
}

// What a new player tries first: in through the door and the folder at once, the chair still pushed in before the table. A place to
// stand that the arm does not reach from is refused by the file's `reach`; this says that it is short enough, and that one is left.
ENGINE_TEST(the_folder_is_taken_from_where_it_first_lies_past_the_chair)
{
	auto game = ProofPlayer::open(room);
	ENGINE_REQUIRE(game != nullptr);
	ProofPlayer person(std::move(game), "wait 5\npress Interact\ndone\ngo 2.9 1.2\ngo 1.6 1.2\ngo -0.3 0.6\nlook 0.35 -0.3\nwait 10\npress Interact\ndone\n");
	double off = -1;
	for (int i = 0; i < 2000 && !person.finished() && !person.report().folder_held; ++i) {
		person.frame(person.input(), 1, false);
		(void)person.game().frame(1.0);
		const auto fit = person.game().run().body_fit(person.game().run().game()->controlled());
		ENGINE_REQUIRE(fit.has_value());
		if (!person.report().folder_held) off = std::max(fit->hands[0].on_grip ? fit->hands[0].off : -1, fit->hands[1].on_grip ? fit->hands[1].off : -1);
	}
	ENGINE_CHECK(person.report().folder_held);
	ENGINE_CHECK(person.report().posture == "standing");
	std::printf("the palm %.2f mm off the folder\n", off * 1000);
	ENGINE_CHECK(off >= 0 && off < 0.005);
}
