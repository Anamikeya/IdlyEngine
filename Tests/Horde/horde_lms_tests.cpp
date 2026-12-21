// Hordes for larger levels (LMS work): agents that start unaware and notice targets by sight, by noise or by being
// hit, and lose them again; limbs that come off and agents that crawl; a flow field that stops at a range so a level
// hundreds of metres across stays cheap; agents found by id in constant time.
#include "engine/test/test.h"

#include <engine/horde/horde.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace engine::horde;

namespace {

constexpr float step = 1.0f / 30;

// An open 60 x 60 m level.
HordeWorld open_level(Settings s = {})
{
	HordeWorld w(s);
	w.set_level({{-30, -30}, {30, 30}}, {});
	return w;
}

// A kind that notices: 12 m of sight, standing still while unaware so tests can tell where it went.
AgentKind watcher()
{
	AgentKind k;
	k.sight_range = 12;
	k.wander_speed = 0;
	k.speed_min = k.speed_max = 1.5f;
	return k;
}

void run(HordeWorld &w, float seconds, std::vector<Event> *events = nullptr)
{
	for (int i = 0; i < int(seconds / step); ++i) {
		w.step(step);
		auto e = w.take_events();
		if (events) events->insert(events->end(), e.begin(), e.end());
	}
}

bool has(const std::vector<Event> &events, EventKind kind, std::uint32_t agent)
{
	return std::any_of(events.begin(), events.end(), [&](const Event &e) { return e.kind == kind && e.agent == agent; });
}

} // namespace

ENGINE_TEST(an_agent_with_no_sight_range_is_aware_as_before)
{
	auto w = open_level();
	w.set_targets({{1, {0, 20}, 0.4f, true}});
	const auto id = w.spawn(AgentKind{}, {0, -20});
	ENGINE_REQUIRE(id.has_value());
	ENGINE_CHECK(w.states()[0] == State::Chase);
	ENGINE_CHECK(w.aware(0));
	run(w, 2);
	ENGINE_CHECK(w.positions()[0].z > -19); // On its way from the first step.
}

ENGINE_TEST(an_unaware_agent_waits_until_a_target_comes_into_sight)
{
	auto w = open_level();
	w.set_targets({{1, {0, 25}, 0.4f, true}}); // 25 m off: beyond its 12 m of sight.
	const auto id = w.spawn(watcher(), {0, 0});
	ENGINE_REQUIRE(id.has_value());
	ENGINE_CHECK(w.states()[0] == State::Idle);
	std::vector<Event> events;
	run(w, 3, &events);
	ENGINE_CHECK(w.states()[0] == State::Idle);
	ENGINE_CHECK(!w.aware(0));
	ENGINE_CHECK(w.positions()[0].z < 0.5f); // It has not gone for the target.
	ENGINE_CHECK(!has(events, EventKind::Alerted, *id));
	// The target walks up to 8 m, in front of it or behind it: it turns to face it within a look or two.
	w.set_targets({{1, {0, 8}, 0.4f, true}});
	const float yaw = w.yaws()[0];
	const Vec2 ahead{-std::sin(yaw), -std::cos(yaw)};
	const bool in_front = ahead.z > std::cos(70.0f * 3.14159265f / 180);
	run(w, 1, &events);
	if (in_front) {
		ENGINE_CHECK(has(events, EventKind::Alerted, *id));
		ENGINE_CHECK(w.aware(0));
		ENGINE_CHECK(w.states()[0] == State::Chase);
	} else {
		ENGINE_CHECK(!w.aware(0)); // Behind it and out of touch: not seen.
	}
}

ENGINE_TEST(a_target_close_enough_to_touch_is_noticed_from_behind)
{
	auto w = open_level();
	AgentKind k = watcher();
	k.sight_angle = 10; // Nearly blind to the sides.
	const auto id = w.spawn(k, {0, 0});
	ENGINE_REQUIRE(id.has_value());
	const float yaw = w.yaws()[0];
	const Vec2 behind{std::sin(yaw) * 1.2f, std::cos(yaw) * 1.2f};
	w.set_targets({{7, behind, 0.4f, true}});
	std::vector<Event> events;
	run(w, 0.6f, &events);
	ENGINE_CHECK(w.aware(0));
	bool seen_seven = false;
	for (const auto &e : events) seen_seven |= e.kind == EventKind::Alerted && e.target == 7;
	ENGINE_CHECK(seen_seven);
}

ENGINE_TEST(a_wall_hides_a_target_in_range)
{
	HordeWorld w;
	// A wall between the agent at z = -4 and the target at z = 4.
	w.set_level({{-30, -30}, {30, 30}}, {{{-10, -1}, {10, 1}}});
	AgentKind k = watcher();
	k.sight_angle = 360;
	w.set_targets({{1, {0, 4}, 0.4f, true}});
	ENGINE_REQUIRE(w.spawn(k, {0, -4}).has_value());
	run(w, 2);
	ENGINE_CHECK(!w.aware(0));
	// The wall gone, it sees straight across.
	w.set_level({{-30, -30}, {30, 30}}, {});
	run(w, 0.5f);
	ENGINE_CHECK(w.aware(0));
}

ENGINE_TEST(a_noise_sends_unaware_agents_to_look_and_alert_makes_them_chase)
{
	auto w = open_level();
	w.set_targets({{1, {25, 25}, 0.4f, true}}); // Far off and out of sight.
	AgentKind k = watcher();
	ENGINE_REQUIRE(w.spawn(k, {-10, 0}).has_value());
	ENGINE_REQUIRE(w.spawn(k, {-20, 20}).has_value());
	// A shot at (0, 0) heard 15 m round: the first agent is 10 m off, the second 28 m.
	ENGINE_CHECK_EQ(w.noise({0, 0}, 15), 1u);
	ENGINE_CHECK(w.states()[0] == State::Investigate);
	ENGINE_CHECK(w.states()[1] == State::Idle);
	const float before = length(w.positions()[0]);
	run(w, 3);
	ENGINE_CHECK(length(w.positions()[0]) < before - 3); // It walked towards the noise.
	run(w, 10);
	ENGINE_CHECK(w.states()[0] == State::Idle); // Got there, found nothing, gave up.
	// An alert reaches the second and makes it chase at once.
	ENGINE_CHECK_EQ(w.noise({-20, 20}, 5, true), 1u);
	ENGINE_CHECK(w.aware(1));
	ENGINE_CHECK(w.states()[1] == State::Chase);
}

ENGINE_TEST(a_hit_makes_an_unaware_agent_turn_on_the_nearest_target)
{
	auto w = open_level();
	w.set_targets({{3, {0, 25}, 0.4f, true}});
	const auto id = w.spawn(watcher(), {0, 0});
	ENGINE_REQUIRE(id.has_value());
	ENGINE_CHECK(!w.aware(0));
	std::vector<Event> events;
	w.damage(*id, 5);
	for (const auto &e : w.take_events()) events.push_back(e);
	ENGINE_CHECK(w.aware(0));
	ENGINE_CHECK(has(events, EventKind::Alerted, *id));
	run(w, 2);
	ENGINE_CHECK(w.positions()[0].z > 1.5f); // Coming for it.
}

ENGINE_TEST(an_agent_that_loses_its_target_goes_to_where_it_last_saw_it)
{
	auto w = open_level();
	AgentKind k = watcher();
	k.sight_angle = 360;
	k.forget_seconds = 1.5f;
	w.set_targets({{1, {0, 8}, 0.4f, true}});
	ENGINE_REQUIRE(w.spawn(k, {0, 0}).has_value());
	run(w, 0.5f);
	ENGINE_REQUIRE(w.aware(0));
	// The target vanishes (gone round a corner, into a car): after `forget_seconds` it goes to look where it was.
	w.set_targets({{1, {25, -25}, 0.4f, false}});
	run(w, 2);
	ENGINE_CHECK(!w.aware(0));
	ENGINE_CHECK(w.states()[0] == State::Investigate || w.states()[0] == State::Idle);
	run(w, 8);
	ENGINE_CHECK(length(w.positions()[0] - Vec2{0, 8}) < 2.5f);
}

ENGINE_TEST(unaware_agents_shuffle_about_but_keep_out_of_walls)
{
	HordeWorld w;
	w.set_level({{-10, -10}, {10, 10}}, {{{-1, -1}, {1, 1}}});
	AgentKind k;
	k.sight_range = 5;
	k.wander_speed = 0.6f;
	for (int i = 0; i < 20; ++i) ENGINE_REQUIRE(w.spawn(k, {float(i % 5) * 3 - 6, float(i / 5) * 3 - 6}).has_value());
	const auto start = w.positions();
	for (int i = 0; i < 30 * 20; ++i) {
		w.step(step);
		for (const auto &p : w.positions()) ENGINE_CHECK(!w.blocked(p));
	}
	int moved = 0;
	for (std::size_t i = 0; i < start.size(); ++i) moved += length(w.positions()[i] - start[i]) > 0.5f;
	ENGINE_CHECK(moved > 10);
	ENGINE_CHECK_EQ(w.alive(), std::size_t(20));
}

ENGINE_TEST(parts_are_found_from_where_a_hit_lands)
{
	ENGINE_CHECK(part_at(0.95f, 0) == Part::Head);
	ENGINE_CHECK(part_at(0.7f, 0) == Part::Body);
	ENGINE_CHECK(part_at(0.7f, -0.8f) == Part::LeftArm);
	ENGINE_CHECK(part_at(0.6f, 0.9f) == Part::RightArm);
	ENGINE_CHECK(part_at(0.2f, -0.1f) == Part::LeftLeg);
	ENGINE_CHECK(part_at(0.3f, 0.4f) == Part::RightLeg);
	ENGINE_CHECK_EQ(std::string(to_string(Part::LeftLeg)), std::string("left_leg"));
	ENGINE_CHECK_EQ(std::string(to_string(State::Investigate)), std::string("investigate"));
}

ENGINE_TEST(a_head_shot_takes_more)
{
	HordeWorld w;
	AgentKind k;
	k.health = 60;
	k.head_multiplier = 3;
	const auto a = w.spawn(k, {0, 0}), b = w.spawn(k, {5, 0});
	ENGINE_REQUIRE(a.has_value() && b.has_value());
	ENGINE_CHECK(!w.damage_part(*a, Part::Body, 25));
	ENGINE_CHECK(w.damage_part(*b, Part::Head, 25)); // 75 of 60.
	bool died_by_head = false;
	for (const auto &e : w.take_events()) died_by_head |= e.kind == EventKind::Died && e.agent == *b && e.part == Part::Head;
	ENGINE_CHECK(died_by_head);
}

ENGINE_TEST(a_leg_that_comes_off_makes_a_crawler)
{
	auto w = open_level();
	w.set_targets({{1, {0, 25}, 0.4f, true}});
	AgentKind k;
	k.health = 200;
	k.limb_health = 20;
	k.limb_share = 0.5f;
	k.crawl_speed = 0.5f;
	k.speed_min = k.speed_max = 1.6f;
	const auto id = w.spawn(k, {0, -20});
	ENGINE_REQUIRE(id.has_value());
	run(w, 2);
	ENGINE_CHECK(w.speeds()[0] > 1.3f);
	ENGINE_CHECK(!w.crawling(0));
	// 15 does not take it off; 10 more does. The agent loses half of each.
	ENGINE_CHECK(!w.damage_part(*id, Part::LeftLeg, 15));
	ENGINE_CHECK_EQ(w.lost_parts()[0], std::uint8_t(0));
	ENGINE_CHECK(!w.damage_part(*id, Part::LeftLeg, 10));
	ENGINE_CHECK(w.crawling(0));
	ENGINE_CHECK_EQ(w.lost_parts()[0], bit(Part::LeftLeg));
	ENGINE_CHECK_NEAR(w.healths()[0], 200.0f - 12.5f, 1e-3f);
	std::uint32_t off = 0;
	for (const auto &e : w.take_events()) off += e.kind == EventKind::Dismembered && e.part == Part::LeftLeg;
	ENGINE_CHECK_EQ(off, 1u);
	// A leg off once is off: more hits there come off nothing.
	w.damage_part(*id, Part::LeftLeg, 30);
	for (const auto &e : w.take_events()) ENGINE_CHECK(e.kind != EventKind::Dismembered);
	ENGINE_CHECK_EQ(w.stats().dismembered, 1u);
	run(w, 2);
	ENGINE_CHECK(w.speeds()[0] < 0.55f);
	ENGINE_CHECK(w.speeds()[0] > 0.2f); // Still coming.
	// Both legs: half the crawl.
	w.damage_part(*id, Part::RightLeg, 25);
	run(w, 2);
	ENGINE_CHECK(w.speeds()[0] < 0.3f);
}

ENGINE_TEST(an_agent_with_no_arms_hits_half_as_hard)
{
	HordeWorld w;
	w.set_level({{-10, -10}, {10, 10}}, {});
	w.set_targets({{1, {0, 0}, 0.4f, true}});
	AgentKind k;
	k.health = 500;
	k.limb_health = 10;
	k.attack_damage = 20;
	k.attack_interval = 0.5f;
	const auto id = w.spawn(k, {0, 1});
	ENGINE_REQUIRE(id.has_value());
	w.damage_part(*id, Part::LeftArm, 10);
	w.damage_part(*id, Part::RightArm, 10);
	ENGINE_CHECK_EQ(w.lost_parts()[0], std::uint8_t(bit(Part::LeftArm) | bit(Part::RightArm)));
	std::vector<Event> events;
	run(w, 3, &events);
	int attacks = 0;
	for (const auto &e : events) {
		if (e.kind != EventKind::Attacked) continue;
		++attacks;
		ENGINE_CHECK_NEAR(e.amount, 10.0f, 1e-4f);
	}
	ENGINE_CHECK(attacks > 0);
}

ENGINE_TEST(limbs_that_never_come_off)
{
	HordeWorld w;
	AgentKind k;
	k.limb_health = 0;
	k.health = 1000;
	const auto id = w.spawn(k, {0, 0});
	ENGINE_REQUIRE(id.has_value());
	for (int i = 0; i < 20; ++i) w.damage_part(*id, Part::RightLeg, 40);
	ENGINE_CHECK_EQ(w.lost_parts()[0], std::uint8_t(0));
}

ENGINE_TEST(agents_are_found_by_id_after_others_are_removed)
{
	Settings s;
	s.death_seconds = 0.1f;
	HordeWorld w(s);
	std::vector<std::uint32_t> ids;
	for (int i = 0; i < 50; ++i) ids.push_back(*w.spawn(AgentKind{}, {float(i % 10) - 5, float(i / 10) - 2}));
	// Every third dies and is removed; the rest are swapped round in the arrays.
	for (std::size_t i = 0; i < ids.size(); i += 3) w.damage(ids[i], 1e6f);
	run(w, 0.5f);
	for (std::size_t i = 0; i < ids.size(); ++i) {
		const auto index = w.index_of(ids[i]);
		if (i % 3 == 0) {
			ENGINE_CHECK(!index.has_value());
		} else {
			ENGINE_REQUIRE(index.has_value());
			ENGINE_CHECK_EQ(w.ids()[*index], ids[i]);
		}
	}
	ENGINE_CHECK(!w.index_of(9999).has_value());
}

ENGINE_TEST(a_flow_field_with_a_range_stops_there)
{
	Settings s;
	s.flow_range = 20;
	HordeWorld w(s);
	w.set_level({{-200, -200}, {200, 200}}, {{{-50, 10}, {50, 12}}});
	w.set_targets({{1, {0, 0}, 0.4f, true}});
	const auto near_ = w.distance_to_target({0, 15}); // Round the wall's end is far over 20 m.
	const auto close = w.distance_to_target({5, 5});
	const auto far_ = w.distance_to_target({100, 100});
	ENGINE_CHECK(close.has_value());
	ENGINE_CHECK(!near_.has_value());
	ENGINE_CHECK(!far_.has_value());
	// About pi * 20^2 cells of 0.5 m reached, less what the wall cuts off: not the level's 640,000.
	ENGINE_CHECK(w.stats().flow_cells < 6000u);
	ENGINE_CHECK(w.stats().flow_cells > 3000u);
	// An agent beyond the range still heads for the target, straight.
	const auto id = w.spawn(AgentKind{}, {80, -80});
	ENGINE_REQUIRE(id.has_value());
	const float before = length(w.positions()[0]);
	run(w, 3);
	ENGINE_CHECK(length(w.positions()[0]) < before - 2);
}

ENGINE_TEST(a_district_sized_level_stays_cheap_with_a_range)
{
	// 400 x 400 m with a city block every 20 m, 2,000 agents unaware across it and 4 players: the cost a district
	// level of Last Man Standing has. Timings are printed, not checked, so a slow machine does not fail it.
	Settings s;
	s.flow_range = 40;
	s.max_agents = 4096;
	HordeWorld w(s);
	std::vector<Box> blocks;
	for (int x = -200; x < 200; x += 20) {
		for (int z = -200; z < 200; z += 20) blocks.push_back({{float(x) + 4, float(z) + 4}, {float(x) + 16, float(z) + 16}});
	}
	w.set_level({{-200, -200}, {200, 200}}, std::move(blocks));
	w.set_targets({{1, {0, 0}, 0.4f, true}, {2, {2, 0}, 0.4f, true}, {3, {0, 2}, 0.4f, true}, {4, {2, 2}, 0.4f, true}});
	AgentKind k;
	k.sight_range = 20;
	for (int i = 0; i < 2000; ++i) {
		const float x = -198 + float((i * 37) % 396), z = -198 + float((i * 91) % 396);
		ENGINE_REQUIRE(w.spawn(k, {x, z}).has_value());
	}
	double worst = 0, total = 0, flow = 0;
	for (int i = 0; i < 90; ++i) {
		w.step(step);
		total += w.stats().step_ms;
		worst = std::max(worst, w.stats().step_ms);
		flow = std::max(flow, w.stats().flow_ms);
		w.take_events();
	}
	std::printf("district, 2000 agents: %.3f ms a step on average, %.3f ms at worst; flow field %.3f ms over %u cells\n",
				total / 90, worst, flow, w.stats().flow_cells);
	ENGINE_CHECK(w.stats().flow_cells < 30000u); // Of 640,000.
	std::size_t unaware = 0;
	for (std::size_t i = 0; i < w.size(); ++i) unaware += !w.aware(i);
	ENGINE_CHECK(unaware > 1800); // Most of the district has not noticed anyone.
}
