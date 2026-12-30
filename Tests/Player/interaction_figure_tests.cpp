// How interactions look (Milestone 14, slice 2b): object files, a real room, the mannequin, its clips and its character file,
// measured from the posed joints as they are drawn. Feet on their place, palms on grips, nothing that slides or jumps; and the
// run the same however it is drawn. Every number is printed for docs/evidence/m14-flow/measured.txt.
#include "engine/test/test.h"
#include "flow_project.h"

#include <engine/animation/character_rig.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

using namespace engine;
using namespace engine::player;
using gameplay::InteractionStep;
using test::FlowProject;

namespace {

const std::filesystem::path proof = GAMEENGINE_PROOF_PROJECT, mannequin = GAMEENGINE_MANNEQUIN_FILE;
constexpr double degree = std::numbers::pi / 180;
using P = std::array<double, 3>;
double apart(const P& a, const P& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
P moved(const std::array<double, 16>& m, const P& p)
{
	return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}
P local_to(const std::array<double, 16>& m, const P& p)
{
	const double x = p[0] - m[12], y = p[1] - m[13], z = p[2] - m[14];
	return {m[0] * x + m[1] * y + m[2] * z, m[4] * x + m[5] * y + m[6] * z, m[8] * x + m[9] * y + m[10] * z};
}

// The game with somebody in it who is told what to do.
struct Play {
	std::unique_ptr<PlayerGame> game;
	EntityId hero = 0;
	std::shared_ptr<const animation::Rig> rig;
	std::shared_ptr<const animation::ClipSet> clips;

	explicit Play(const FlowProject& project) : Play(project.open()) {}
	explicit Play(std::unique_ptr<PlayerGame> opened) : game(std::move(opened))
	{
		ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
		for (const auto& issue : run().issues()) std::fprintf(stderr, "%s\n", issue.c_str());
		ENGINE_CHECK(run().issues().empty());
		ENGINE_REQUIRE(run().interactions() != nullptr && run().game() != nullptr);
		hero = run().game()->controlled();
		clips = run().view().clip_set(hero);
		ENGINE_REQUIRE(clips != nullptr);
		rig = clips->rig();
	}
	runtime::PlaySession& run() { return game->run(); }
	gameplay::Interactions& acts() { return *run().interactions(); }
	void use(const std::string& key, const std::string& action)
	{
		const auto answer = acts().use(hero, acts().find(key), action);
		if (!answer) std::fprintf(stderr, "refused: %s\n", answer.text.c_str());
		ENGINE_REQUIRE(static_cast<bool>(answer));
	}
	void tick() { ENGINE_REQUIRE(static_cast<bool>(headless_tick(*game, {}))); }
	bool idle() { return !acts().actor(hero).body.object && !acts().actor(hero).hands.object; }
	P joint(const std::string& name, const P& point = {0, 0, 0})
	{
		const auto pose = run().animation().pose(hero);
		const auto body = run().scene().world_transform(hero);
		const auto index = rig->find_joint(name);
		ENGINE_REQUIRE(pose != nullptr && body.has_value() && index.has_value());
		std::array<double, 16> m{};
		for (std::size_t i = 0; i < 16; ++i) m[i] = double((*pose)[*index][i]);
		return moved(body->matrix, moved(m, point));
	}
	P palm(std::size_t hand) { return joint(hand == 0 ? "DEF-hand.L" : "DEF-hand.R", {hand == 0 ? 0.032 : -0.032, 0.092, 0.005}); }
	// Until the body is in a step, or nothing is done any more.
	void until(InteractionStep step)
	{
		for (int n = 0; n < 1200 && acts().actor(hero).body.step != step; ++n) tick();
		ENGINE_REQUIRE(acts().actor(hero).body.step == step);
	}
};
// The hero elsewhere in the room.
std::function<void(SceneSnapshot&)> hero_at(double x, double z, double yaw)
{
	return [=](SceneSnapshot& scene) {
		for (auto& e : scene.entities) {
			if (e.name != "Player") continue;
			e.transform.position = {x, 0, z};
			e.transform.rotation = {0, std::sin(yaw * degree / 2), 0, std::cos(yaw * degree / 2)};
		}
	};
}
// The model of a character on a child of it, as far off and as large as `place` says. Gives the child.
EntityId model_on_a_child(SceneSnapshot& scene, const std::string& name, const Transform& place = {})
{
	const auto e = std::ranges::find(scene.entities, name, &EntityRecord::name);
	ENGINE_REQUIRE(e != scene.entities.end());
	EntityRecord model;
	model.id = scene.next_id++;
	model.name = name + " Model";
	model.parent = e->id;
	model.transform = place;
	model.components.mesh = std::exchange(e->components.mesh, std::nullopt);
	model.components.animator = std::exchange(e->components.animator, std::nullopt);
	model.components.ragdoll = std::exchange(e->components.ragdoll, std::nullopt);
	const EntityId id = model.id;
	scene.entities.push_back(std::move(model));
	return id;
}
struct Way {
	const char* name;
	const char* key;
	const char* action;
	double x, z, yaw;
};
const std::vector<Way> ways{{"chair, from the right", "chair", "sit", 1.6, 1.4, 180}, {"chair, from behind", "chair", "sit", 0.1, 2.2, 180}, {"chair, from the left", "chair", "sit", -1.8, 0.9, 90},
	{"chair, from close beside it", "chair", "sit", 0.75, 0.55, 0}, {"drawer, from in front", "drawer", "open", -1.2, 0.9, -90}, {"drawer, from the window side", "drawer", "open", -2.6, 1.2, 180},
	{"drawer, from the far corner", "drawer", "open", -1.8, -2.0, 0}};

} // namespace

// Feet within 1 cm and 1 degree of where the action wants them, and the ankles where the clip that goes on has them.
ENGINE_TEST(feet_stand_where_the_action_wants_them)
{
	double worst = 0, worst_turn = 0, ankles = 0;
	// And from all about them, turned every way.
	std::vector<std::string> names;
	auto all = ways;
	names.reserve(40);
	for (int i = 0; i < 32; ++i) {
		const double angle = i * 137.5 * degree, away = 0.75 + 0.11 * (i % 7);
		const bool chair = i % 2 == 0;
		const double x = chair ? 1.1 * away * std::sin(angle) : -1.8 + 0.8 * away * std::abs(std::sin(angle)), z = chair ? 1.3 + 0.6 * std::cos(angle) : -0.9 + 1.2 * std::cos(angle);
		if (chair && std::abs(x) < 0.56) continue;
		names.push_back(std::string(chair ? "chair" : "drawer") + ", from " + std::to_string(int(100 * x)) + " " + std::to_string(int(100 * z)) + " cm");
		all.push_back({names.back().c_str(), chair ? "chair" : "drawer", chair ? "sit" : "open", x, z, i * 77.0});
	}
	for (const auto& way : all) {
		FlowProject project("engine-flow-feet", proof, mannequin, hero_at(way.x, way.z, way.yaw));
		Play play(project);
		play.use(way.key, way.action);
		play.until(InteractionStep::Enter);
		const bool chair = std::string(way.key) == "chair";
		const auto body = play.run().scene().world_transform(play.hero);
		const P at{body->matrix[12], body->matrix[13], body->matrix[14]}, wanted = chair ? P{0, 0, 0.32} : P{-2.045, 0, -0.98};
		const double facing = std::atan2(body->matrix[8], body->matrix[10]), want = chair ? 180 : -90;
		const double off = apart(at, wanted), turn = std::abs(std::remainder(facing - want * degree, 2 * std::numbers::pi)) / degree;
		const auto clip = play.clips->find(chair ? "Sitting_Idle_Loop" : "Idle_Loop");
		ENGINE_REQUIRE(clip.has_value());
		const auto stance = animation::clip_pose(*play.clips, *clip, 0);
		double ankle = 0;
		for (const std::string foot : {"DEF-foot.L", "DEF-foot.R"}) {
			const auto& m = (*stance)[*play.rig->find_joint(foot)];
			const double a = want * degree;
			const P there{double(m[12]) * std::cos(a) + double(m[14]) * std::sin(a) + wanted[0], double(m[13]), double(m[14]) * std::cos(a) - double(m[12]) * std::sin(a) + wanted[2]};
			ankle = std::max(ankle, apart(play.joint(foot), there));
		}
		std::printf("feet: %-30s the body %.3f mm and %.4f degrees off, the ankles %.2f mm\n", way.name, off * 1000, turn, ankle * 1000);
		worst = std::max(worst, off);
		worst_turn = std::max(worst_turn, turn);
		ankles = std::max(ankles, ankle);
	}
	ENGINE_CHECK(worst < 0.01);
	ENGINE_CHECK(worst_turn < 1);
	ENGINE_CHECK(ankles < 0.01);
}

// While a hand is on a grip the palm is within 2 cm of it.
ENGINE_TEST(palms_are_on_their_grips)
{
	for (const std::string key : {"drawer", "bell"}) {
		FlowProject project("engine-flow-palms", proof, mannequin, key == "bell" ? hero_at(1.6, -1.75, 180) : hero_at(-1.2, 0.9, -90));
		Play play(project);
		play.use(key, key == "bell" ? "ring" : "open");
		const auto grip = play.acts().point(play.acts().find(key), key == "bell" ? "top" : "grip");
		ENGINE_REQUIRE(grip.has_value());
		const P to{double(grip->at.x), double(grip->at.y), double(grip->at.z)};
		const std::string state = key == "bell" ? "rung" : "drawer";
		const std::string before = play.acts().state(play.acts().find(key), state).value_or("");
		double at_touch = 1;
		int left = 0;
		for (int n = 0; n < 1200 && !play.idle(); ++n) {
			const auto was = play.acts().state(play.acts().find(key), state).value_or("");
			play.tick();
			left += play.acts().picture(play.hero).hands[0].contact;
			if (was == before && play.acts().state(play.acts().find(key), state).value_or("") != before) at_touch = apart(play.palm(0), to);
		}
		std::printf("palm: %s, %.2f mm from its grip as it changes, %d ticks held\n", key.c_str(), at_touch * 1000, left);
		ENGINE_CHECK(at_touch < 0.02);
		ENGINE_CHECK(left > 5);
	}
}

// No joint moves further in a tick, beside what the body's own step gives it, than 1.5 times the largest step inside the clips it
// is made of; and a foot that stands does not slide.
ENGINE_TEST(nothing_jumps_and_standing_feet_stay)
{
	for (const auto& way : ways) {
		FlowProject project("engine-flow-jumps", proof, mannequin, hero_at(way.x, way.z, way.yaw));
		Play play(project);
		const auto of_leg = [&](std::size_t joint) {
			const std::string name = play.rig->joint_name(joint);
			return name.starts_with("DEF-thigh") || name.starts_with("DEF-shin") || name.starts_with("DEF-foot") || name.starts_with("DEF-toe");
		};
		double inside = 0, inside_leg = 0;
		for (const std::string name : {"Idle_Loop", "Walk_Loop", "PickUp_Table", "Sitting_Enter", "Sitting_Idle_Loop", "Sitting_Exit"}) {
			const auto clip = play.clips->find(name);
			ENGINE_REQUIRE(clip.has_value());
			animation::Pose before;
			for (double t = 0; t < play.clips->duration(*clip); t += 1.0 / 60) {
				const auto pose = animation::clip_pose(*play.clips, *clip, t);
				for (std::size_t j = 0; before && j < play.rig->joint_count(); ++j) {
					auto& largest = of_leg(j) ? inside_leg : inside;
					largest = std::max(largest, std::hypot(double((*pose)[j][12] - (*before)[j][12]), double((*pose)[j][13] - (*before)[j][13]), double((*pose)[j][14] - (*before)[j][14])));
				}
				before = pose;
			}
		}
		play.use(way.key, way.action);
		std::vector<P> before;
		std::array<double, 16> body_before{};
		double most = 0, millimetres = 0, slide = 0; // `most` as a share of what the clips have.
		std::string where;
		int after = 0, sat = 0;
		std::array<P, 2> ball{};
		for (int n = 0; n < 1500 && after < 40; ++n) {
			play.tick();
			const auto actor = play.acts().actor(play.hero);
			if (actor.body.step == InteractionStep::Loop && ++sat == 60) (void)play.acts().leave(play.hero);
			after = play.idle() ? after + 1 : 0;
			const auto body = play.run().scene().world_transform(play.hero);
			const auto pose = play.run().animation().pose(play.hero);
			std::vector<P> now;
			for (std::size_t j = 0; j < play.rig->joint_count(); ++j) now.push_back(moved(body->matrix, {double((*pose)[j][12]), double((*pose)[j][13]), double((*pose)[j][14])}));
			for (std::size_t j = 0; !before.empty() && j < now.size(); ++j) {
				const double carried = apart(moved(body->matrix, local_to(body_before, before[j])), before[j]);
				const double own = apart(now[j], before[j]) - carried;
				if (const double share = own / (of_leg(j) ? inside_leg : inside); share > most) {
					most = share;
					millimetres = own * 1000;
					where = play.rig->joint_name(j) + " in " + to_string(actor.body.step) + " " + std::to_string(actor.body.ticks);
				}
			}
			before = std::move(now);
			body_before = body->matrix;
			// Seated or held with nothing to step to, both feet stand.
			const std::array<P, 2> balls{play.joint("DEF-toe.L"), play.joint("DEF-toe.R")};
			if (actor.body.step == InteractionStep::Loop || (actor.body.step == InteractionStep::Enter && actor.body.ticks > 1)) {
				for (std::size_t i = 0; i < 2; ++i) slide = std::max(slide, apart(balls[i], ball[i]));
			}
			ball = balls;
		}
		ENGINE_CHECK(after == 40);
		std::printf("joints: %-30s %.2f times the clips' largest step (%.1f mm a tick beside the body's step: %s); standing feet slide %.3f mm\n", way.name, most, millimetres, where.c_str(), slide * 1000);
		ENGINE_CHECK(most < 1.5);
		ENGINE_CHECK(slide < 0.001);
	}
}

// The hand goes from one grip straight to the next: from the folder it has just put into the drawer to the drawer's handle.
ENGINE_TEST(a_hand_goes_from_one_grip_straight_to_the_next)
{
	// Asked for once the put is done, and in the very tick the folder is out of the hand, which cuts the way back short.
	for (const bool cut : {false, true}) {
		auto files = open_game_folder(proof); // The proof itself: only it has a folder, and a drawer to put it into.
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto opened = PlayerGame::open(std::move(files.value()));
		ENGINE_REQUIRE(static_cast<bool>(opened));
		Play play(std::move(opened.value()));
		double inside = 0;
		for (const std::string name : {"Idle_Loop", "PickUp_Table"}) {
			const auto clip = play.clips->find(name);
			ENGINE_REQUIRE(clip.has_value());
			animation::Pose before;
			for (double t = 0; t < play.clips->duration(*clip); t += 1.0 / 60) {
				const auto pose = animation::clip_pose(*play.clips, *clip, t);
				for (std::size_t j = 0; before && j < play.rig->joint_count(); ++j)
					inside = std::max(inside, std::hypot(double((*pose)[j][12] - (*before)[j][12]), double((*pose)[j][13] - (*before)[j][13]), double((*pose)[j][14] - (*before)[j][14])));
				before = pose;
			}
		}
		play.use("drawer", "open");
		for (int n = 0; n < 1200 && !play.idle(); ++n) play.tick();
		const EntityId folder = play.acts().find("folder"), drawer = play.acts().find("drawer");
		ENGINE_REQUIRE(play.acts().hold(play.hero, folder, 0));
		for (int n = 0; n < 60; ++n) play.tick();
		play.use("folder", "put");
		std::vector<P> before;
		std::array<double, 16> body_before{};
		double most = 0, at_touch = 1, hand = 0;
		std::string where;
		P palm_before{};
		int between = 0;
		bool closing = false, closed = false;
		for (int n = 0; n < 1500 && !(closed && play.idle()); ++n) {
			if (!closing && !play.acts().held(folder)) { // The first tick it can.
				if (cut) (void)play.acts().cancel(play.hero);
				closing = static_cast<bool>(play.acts().use(play.hero, drawer, "close"));
				between += !closing;
			}
			const auto grip = play.acts().point(drawer, "grip");
			play.tick();
			if (!closed && play.acts().state(drawer, "drawer").value_or("") == "closed") {
				closed = true;
				at_touch = apart(play.palm(0), {double(grip->at.x), double(grip->at.y), double(grip->at.z)});
			}
			const auto body = play.run().scene().world_transform(play.hero);
			const auto pose = play.run().animation().pose(play.hero);
			std::vector<P> now;
			for (std::size_t j = 0; j < play.rig->joint_count(); ++j) now.push_back(moved(body->matrix, {double((*pose)[j][12]), double((*pose)[j][13]), double((*pose)[j][14])}));
			for (std::size_t j = 0; !before.empty() && j < now.size(); ++j) {
				const double own = apart(now[j], before[j]) - apart(moved(body->matrix, local_to(body_before, before[j])), before[j]);
				if (own / inside > most) {
					most = own / inside;
					where = play.rig->joint_name(j);
				}
			}
			if (closing && !before.empty()) hand = std::max(hand, apart(play.palm(0), palm_before));
			palm_before = play.palm(0);
			before = std::move(now);
			body_before = body->matrix;
		}
		ENGINE_CHECK(closing && closed && play.idle());
		const auto in = play.acts().lies_in(folder);
		ENGINE_REQUIRE(in.has_value());
		ENGINE_CHECK_EQ(in->object, drawer);
		std::printf("grip to grip%s: asked %d ticks after the first let go; %.2f times the clips' largest step (%s), the palm %.1f mm a tick at most and %.2f mm from the handle at the touch\n", cut ? ", the put cut short" : "", between, most, where.c_str(), hand * 1000, at_touch * 1000);
		ENGINE_CHECK(most < 1.5);
		ENGINE_CHECK(at_touch < 0.02);
		if (cut) ENGINE_CHECK_EQ(between, 0);
	}
}

// Who has no `leg` in its file, or no file that fits, does everything all the same.
ENGINE_TEST(a_character_file_without_a_leg_or_with_a_wrong_joint_still_works)
{
	for (const bool wrong : {false, true}) {
		FlowProject project("engine-flow-legless", proof, mannequin);
		{
			std::ifstream in(mannequin, std::ios::binary);
			std::string text((std::istreambuf_iterator<char>(in)), {});
			in.close();
			const auto leg = text.find("leg left");
			ENGINE_REQUIRE(leg != std::string::npos);
			if (wrong) text.replace(text.find("DEF-shin.L", leg), 10, "DEF-calf.L");
			else text.erase(leg, text.find('\n', leg) + 1 - leg);
			std::ofstream(project.folder / "Assets/Objects/mannequin.object", std::ios::binary) << text;
		}
		auto game = project.open();
		ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
		auto& things = *game->run().interactions();
		const EntityId hero = game->run().game()->controlled();
		ENGINE_REQUIRE(static_cast<bool>(things.use(hero, things.find("chair"), "sit")));
		for (int n = 0; n < 900 && things.actor(hero).body.step != InteractionStep::Loop; ++n) ENGINE_REQUIRE(static_cast<bool>(headless_tick(*game, {})));
		ENGINE_CHECK(things.actor(hero).body.step == InteractionStep::Loop);
		const auto& issues = game->run().issues();
		const auto said = std::ranges::count_if(issues, [](const std::string& i) { return i.find("no joint \"DEF-calf.L\"") != std::string::npos; });
		ENGINE_CHECK_EQ(said, wrong ? 1 : 0);
	}
}

// A grip nobody gets to from where they stand is told of at the start, and the action goes on without a palm on it.
ENGINE_TEST(a_grip_out_of_reach_is_told_of)
{
	FlowProject project("engine-flow-reach", proof, mannequin);
	std::string text = test::flow_drawer;
	text.replace(text.find("point grip at 0 0.01 0.045"), 26, "point grip at 0 0.01 -0.6 ");
	std::ofstream(project.folder / "Assets/Objects/drawer.object", std::ios::binary) << text;
	auto game = project.open();
	ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
	const auto& issues = game->run().issues();
	for (const auto& issue : issues) std::printf("%s\n", issue.c_str());
	ENGINE_CHECK(std::ranges::any_of(issues, [](const std::string& i) { return i.find("does not get to the point 'grip' of its action 'open'") != std::string::npos; }));
}

// Whether a hand gets to a grip is asked with the parts where the action finds them, not where the scene begins: 'close' is done to a drawer that is out.
ENGINE_TEST(a_grip_is_measured_where_its_action_finds_it)
{
	for (const bool pulls : {true, false}) {
		FlowProject project("engine-flow-moved", proof, mannequin, [](SceneSnapshot& scene) {
			const auto drawer = std::ranges::find(scene.entities, std::string("Drawer"), &EntityRecord::name);
			ENGINE_REQUIRE(drawer != scene.entities.end());
			EntityRecord tray;
			tray.parent = drawer->id;
			tray.id = scene.next_id++;
			tray.name = "Knob Board";
			scene.entities.push_back(tray);
		});
		std::string text = test::flow_drawer;
		const auto put = [&](std::string_view from, std::string_view to, std::size_t after = 0) {
			const auto at = text.find(from, after);
			ENGINE_REQUIRE(at != std::string::npos);
			text.replace(at, from.size(), to);
		};
		// The knob to push is 60 cm further in than one reaches; the open drawer brings it to the hand, or stays where it is.
		put("point front", std::string("part tray \"Knob Board\"\npose tray drawer closed at 0 0 0\npose tray drawer open at 0 0 ") + (pulls ? "0.6" : "0") + " time 0.4\npoint knob on tray at 0 0.01 -0.555\npoint front");
		put("hand any grip", "hand any knob", text.find("action close"));
		std::ofstream(project.folder / "Assets/Objects/drawer.object", std::ios::binary) << text;
		auto game = project.open();
		ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
		const auto& issues = game->run().issues();
		for (const auto& issue : issues) std::printf("%s\n", issue.c_str());
		ENGINE_CHECK_EQ(std::ranges::any_of(issues, [](const std::string& i) { return i.find("does not get to the point 'knob' of its action 'close'") != std::string::npos; }), !pulls);
	}
}

// Up again from a low grip: the feet stay on the floor until the crouch has gone out of the legs, for who stands and for who walks off.
ENGINE_TEST(feet_stay_on_the_floor_on_the_way_up_from_a_low_grip)
{
	FlowProject project("engine-flow-low", proof, mannequin);
	std::string text = test::flow_drawer;
	text.replace(text.find("point grip at 0 0.01 0.045"), 26, "point grip at 0 -0.43 0.045");
	text.replace(text.find("point front at 0.08 0 0.705"), 27, "point front at 0.08 0 0.605");
	std::ofstream(project.folder / "Assets/Objects/drawer.object", std::ios::binary) << text;
	for (const bool walks : {false, true}) {
		Play play(project);
		play.use("drawer", "open");
		double sunk = 0, sunk_after = 0, over = 0;
		bool crouched = false;
		int after = 0;
		for (int n = 0; n < 1200 && after < 40; ++n) {
			TickInput input;
			if (after && walks) input.input.move_y = -1;
			ENGINE_REQUIRE(static_cast<bool>(headless_tick(*play.game, input)));
			after = play.idle() ? after + 1 : 0;
			crouched = crouched || play.acts().picture(play.hero).body.name == "Crouch_Idle_Loop";
			const auto fit = play.run().body_fit(play.hero);
			ENGINE_REQUIRE(fit.has_value() && fit->feet[0].has_value() && fit->feet[1].has_value());
			for (const auto& foot : fit->feet) {
				(after ? sunk_after : sunk) = std::max(after ? sunk_after : sunk, -foot->above);
				if (after && !walks) over = std::max(over, foot->above);
			}
		}
		ENGINE_CHECK(crouched && after == 40);
		std::printf("a low grip, then %s: feet %.1f cm in the floor at most while it is done, %.1f cm after, %.1f cm over it\n", walks ? "walking off" : "standing", sunk * 100, sunk_after * 100, over * 100);
		ENGINE_CHECK(sunk < 0.02 && sunk_after < 0.02 && over < 0.005);
	}
}

// The same with frames and without, one tick a frame and three: what is drawn decides nothing.
ENGINE_TEST(the_run_is_the_same_however_it_is_drawn)
{
	const auto play = [](int ticks_a_frame, bool draw) {
		FlowProject project("engine-flow-same", proof, mannequin);
		auto game = project.open();
		ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
		auto& things = *game->run().interactions();
		const EntityId hero = game->run().game()->controlled();
		std::string states;
		for (int tick = 0; tick < 900; tick += ticks_a_frame) {
			if (tick == 30) ENGINE_REQUIRE(static_cast<bool>(things.use(hero, things.find("chair"), "sit")));
			if (tick == 450) ENGINE_CHECK(things.leave(hero));
			if (tick == 660) ENGINE_REQUIRE(static_cast<bool>(things.use(hero, things.find("drawer"), "open")));
			game->set_input({});
			game->update(runtime::PlaySession::fixed_step * ticks_a_frame);
			if (draw) (void)game->frame(16.0 / 9);
			if ((tick + ticks_a_frame) % 90 == 0) states += state_json(std::uint64_t(tick + ticks_a_frame), *game) + "\n";
		}
		return states;
	};
	const std::string first = play(1, true);
	ENGINE_CHECK(first.find("\"step\":\"loop\"") != std::string::npos);
	ENGINE_CHECK(first == play(1, true));
	ENGINE_CHECK(first == play(1, false));
	ENGINE_CHECK(first == play(3, true));
	ENGINE_CHECK(first == play(3, false));
}

// A ragdoll in the middle of an action, standing up to the chair, sitting down and seated: all is given back at once.
ENGINE_TEST(who_falls_down_in_the_middle_lets_go_of_everything)
{
	const FlowProject project("engine-flow-falls", proof, mannequin, [](SceneSnapshot& scene) {
		for (auto& e : scene.entities) {
			if (e.components.animator) e.components.ragdoll = RagdollComponent{};
		}
	});
	for (const auto step : {InteractionStep::Approach, InteractionStep::Align, InteractionStep::Enter, InteractionStep::Loop, InteractionStep::Leave}) {
		Play play(project);
		play.use("chair", "sit");
		if (step == InteractionStep::Leave) {
			play.until(InteractionStep::Loop);
			ENGINE_CHECK(play.acts().leave(play.hero));
		}
		play.until(step);
		for (int n = 0; n < 10; ++n) play.tick();
		ENGINE_REQUIRE(play.acts().actor(play.hero).body.step == step);
		const auto fell = play.run().start_ragdoll(play.hero);
		if (!fell) std::fprintf(stderr, "no ragdoll: %s\n", fell.error().message.c_str());
		ENGINE_REQUIRE(static_cast<bool>(fell));
		ENGINE_CHECK(play.idle());
		ENGINE_CHECK(play.acts().reservations().empty());
		for (int n = 0; n < 60; ++n) play.tick();
		ENGINE_CHECK(!play.acts().picture(play.hero).held);
		const auto again = play.acts().use(play.hero, play.acts().find("drawer"), "open"); // Who lies there does nothing,
		ENGINE_CHECK(!again);
		const EntityId bell = play.acts().find("bell"), ann = bell - 1;
		const auto hers = play.acts().use(ann, play.acts().find("chair"), "sit"); // and the chair is another's to use, if there is a way to it.
		if (!hers) std::printf("Ann, after a fall in %s: %s\n", gameplay::to_string(step), hers.text.c_str());
		ENGINE_CHECK(hers.refusal != gameplay::InteractionRefusal::InUse && hers.refusal != gameplay::InteractionRefusal::Busy);
	}
}

// The same when the model, and with it the ragdoll, is on a child of the character.
ENGINE_TEST(who_falls_down_lets_go_also_when_the_model_is_a_child)
{
	EntityId model = 0;
	const FlowProject project("engine-flow-falls-child", proof, mannequin, [&](SceneSnapshot& scene) {
		for (auto& e : scene.entities) {
			if (e.components.animator) e.components.ragdoll = RagdollComponent{};
		}
		model = model_on_a_child(scene, "Player");
	});
	for (const auto step : {InteractionStep::Approach, InteractionStep::Align, InteractionStep::Enter, InteractionStep::Loop, InteractionStep::Leave}) {
		auto game = project.open();
		ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
		auto& run = game->run();
		auto& acts = *run.interactions();
		const EntityId hero = run.game()->controlled();
		ENGINE_REQUIRE(static_cast<bool>(acts.use(hero, acts.find("chair"), "sit")));
		bool left = false;
		for (int n = 0; n < 1200 && acts.actor(hero).body.step != step; ++n) {
			if (step == InteractionStep::Leave && !left && acts.actor(hero).body.step == InteractionStep::Loop) left = acts.leave(hero);
			ENGINE_REQUIRE(static_cast<bool>(headless_tick(*game, {})));
		}
		ENGINE_REQUIRE(acts.actor(hero).body.step == step);
		const auto fell = run.start_ragdoll(model);
		if (!fell) std::fprintf(stderr, "no ragdoll: %s\n", fell.error().message.c_str());
		ENGINE_REQUIRE(static_cast<bool>(fell));
		ENGINE_CHECK(!acts.actor(hero).body.object);
		ENGINE_CHECK(acts.reservations().empty());
		ENGINE_CHECK(acts.use(hero, acts.find("drawer"), "open").refusal == gameplay::InteractionRefusal::Unavailable); // Not while it lies there.
		for (int n = 0; n < 30; ++n) ENGINE_REQUIRE(static_cast<bool>(headless_tick(*game, {})));
		ENGINE_CHECK_EQ(acts.actor(hero).posture, std::string("standing"));
		ENGINE_REQUIRE(static_cast<bool>(run.stop_ragdoll(model)));
		ENGINE_CHECK(acts.use(hero, acts.find("drawer"), "open").refusal != gameplay::InteractionRefusal::Unavailable);
	}
}

// Characters with the same file and model are still each their own: one is the first-person player, one is larger than another.
ENGINE_TEST(characters_with_one_file_have_a_body_each)
{
	// The player sees no body of its own, so nothing is placed for it; Ann's hand is looked at all the same.
	const FlowProject first("engine-flow-first", proof, mannequin, [](SceneSnapshot& scene) {
		const auto player = std::ranges::find(scene.entities, std::string("Player"), &EntityRecord::name);
		player->components.behaviors = {{"player", {{"walk_speed", 1.5}}}};
		for (auto& e : scene.entities) {
			if (!e.components.camera) continue;
			e.parent = player->id;
			e.transform = {};
			e.transform.position = {0, 1.62, 0};
			e.components.behaviors.clear();
		}
	});
	std::string text = test::flow_drawer;
	text.replace(text.find("point grip at 0 0.01 0.045"), 26, "point grip at 0 0.01 -0.6 ");
	std::ofstream(first.folder / "Assets/Objects/drawer.object", std::ios::binary) << text;
	auto game = first.open();
	ENGINE_REQUIRE(static_cast<bool>(begin_headless(*game)));
	ENGINE_REQUIRE(game->run().game()->player() != 0);
	const auto& issues = game->run().issues();
	const auto told = [&](const std::string& whose) { return std::ranges::count_if(issues, [&](const std::string& i) { return i.find("the hand of '" + whose + "' does not get to") != std::string::npos; }); };
	ENGINE_CHECK_EQ(told("Ann"), 2);
	ENGINE_CHECK_EQ(told("Player"), 0);

	// Both sit on the chair in turn, and each one's feet are where that one's clip has them.
	EntityId ann = 0, large = 0;
	const FlowProject two("engine-flow-two", proof, mannequin, [&](SceneSnapshot& scene) {
		Transform larger;
		larger.scale = {1.12, 1.12, 1.12};
		large = model_on_a_child(scene, "Ann", larger);
		ann = std::ranges::find(scene.entities, std::string("Ann"), &EntityRecord::name)->id;
	});
	Play play(two);
	const auto clip = play.clips->find("Sitting_Idle_Loop");
	ENGINE_REQUIRE(clip.has_value());
	const auto stance = animation::clip_pose(*play.clips, *clip, 0);
	for (const EntityId who : {play.hero, ann}) {
		const auto answer = play.acts().use(who, play.acts().find("chair"), "sit");
		if (!answer) std::fprintf(stderr, "refused: %s\n", answer.text.c_str());
		ENGINE_REQUIRE(static_cast<bool>(answer));
		for (int n = 0; n < 1200 && play.acts().actor(who).body.step != InteractionStep::Loop; ++n) play.tick();
		ENGINE_REQUIRE(play.acts().actor(who).body.step == InteractionStep::Loop);
		for (int n = 0; n < 60; ++n) play.tick();
		const EntityId shown = who == ann ? large : who;
		const auto world = play.run().scene().world_transform(shown);
		const auto pose = play.run().animation().pose(shown);
		ENGINE_REQUIRE(world.has_value() && pose != nullptr);
		double off = 0;
		for (const std::string foot : {"DEF-foot.L", "DEF-foot.R"}) {
			const auto joint = *play.rig->find_joint(foot);
			const auto at = [&](const auto& m) { return moved(world->matrix, {double(m[joint][12]), double(m[joint][13]), double(m[joint][14])}); };
			off = std::max(off, apart(at(*pose), at(*stance)));
		}
		std::printf("two of one file: %s sits with the ankles %.2f mm off their own clip's\n", who == ann ? "Ann, 1.12 times as large," : "the player", off * 1000);
		ENGINE_CHECK(off < 0.01);
		ENGINE_CHECK(play.acts().leave(who));
		for (int n = 0; n < 600 && play.acts().actor(who).body.object; ++n) play.tick();
		// Out of the way of the next.
		if (who != ann) {
			TickInput walk;
			walk.input.move_x = 1;
			for (int n = 0; n < 60; ++n) ENGINE_REQUIRE(static_cast<bool>(headless_tick(*play.game, walk)));
		}
	}
}

// What the picture of it costs, beside the flow itself: two who sit down, sit and get up. Solving the poses is not in it.
ENGINE_TEST(what_two_figures_cost)
{
	const FlowProject project("engine-flow-cost", proof, mannequin);
	Play play(project);
	const auto before = play.game->timing();
	play.use("chair", "sit");
	const EntityId ann = play.acts().find("bell") - 1;
	(void)play.acts().use(ann, play.acts().find("drawer"), "open");
	int busy = 0;
	for (int n = 0; n < 600; ++n) {
		if (n == 400) ENGINE_CHECK(play.acts().leave(play.hero));
		play.tick();
		busy += !play.idle();
	}
	const auto took = play.game->timing().since(before);
	const auto each = [&](std::chrono::nanoseconds all) { return std::chrono::duration<double, std::milli>(all).count() / double(took.ticks); };
	std::printf("600 ticks, somebody busy in %d: the flow %.4f ms a tick, the figures %.4f ms and at most %.3f ms\n", busy, each(took.interactions), each(took.interaction_figures),
		std::chrono::duration<double, std::milli>(play.game->timing().interaction_figures_max).count());
	ENGINE_CHECK_EQ(took.ticks, std::uint64_t{600});
	ENGINE_CHECK(took.interactions.count() > 0 && took.interaction_figures.count() > 0);
	ENGINE_CHECK(each(took.interactions) + each(took.interaction_figures) < 0.2);
	// A tick over the phone's millisecond is over the PC's fifth of one too.
	ENGINE_CHECK(took.interactions_over_phone <= took.interactions_over_pc && took.interactions_over_pc < took.ticks);
}
