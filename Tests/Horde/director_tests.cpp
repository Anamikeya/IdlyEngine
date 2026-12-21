// The AI director (LMS work): intensity from damage, kills close by and crowding; build up, peak, fade and relax; the
// spawners' rates follow the phase, and a peak calls unaware agents in.
#include "engine/test/test.h"

#include <engine/horde/director.h>

#include <string>

using namespace engine::horde;

namespace {

constexpr float step = 1.0f / 30;

struct Rig {
	HordeWorld horde;
	Director director;
	std::uint32_t spawner = 0;

	explicit Rig(DirectorSettings settings = {}) : director(settings)
	{
		horde.set_level({{-40, -40}, {40, 40}}, {});
		horde.set_targets({{1, {0, 0}, 0.4f, true}});
		Spawner s;
		s.points = {{30, 30}};
		s.rate = 2;
		s.max_alive = 1000;
		spawner = horde.add_spawner(s);
	}

	void run(float seconds)
	{
		for (int i = 0; i < int(seconds / step); ++i) {
			horde.step(step);
			director.update(horde, horde.take_events(), step);
		}
	}
};

} // namespace

ENGINE_TEST(the_director_starts_building_up_at_the_spawners_own_rate)
{
	Rig rig;
	rig.run(0.1f);
	ENGINE_CHECK(rig.director.status().phase == Phase::BuildUp);
	ENGINE_CHECK_NEAR(rig.horde.spawner(rig.spawner).rate, 2.0f, 1e-6f);
	ENGINE_CHECK_EQ(std::string(to_string(Phase::Relax)), std::string("relax"));
}

ENGINE_TEST(intensity_rises_with_damage_and_falls_with_time)
{
	DirectorSettings s;
	s.per_damage = 0.02f;
	s.decay = 0.1f;
	Rig rig(s);
	std::vector<Event> hurt{{EventKind::Attacked, 1, {0, 1}, 1, 10}, {EventKind::Attacked, 2, {1, 0}, 1, 10}};
	rig.director.update(rig.horde, hurt, 0);
	ENGINE_CHECK_NEAR(rig.director.status().intensity, 0.4f, 1e-5f);
	rig.director.update(rig.horde, {}, 1);
	ENGINE_CHECK_NEAR(rig.director.status().intensity, 0.3f, 1e-5f);
	rig.director.update(rig.horde, {}, 10);
	ENGINE_CHECK_NEAR(rig.director.status().intensity, 0.0f, 1e-6f);
}

ENGINE_TEST(kills_near_a_target_count_and_far_ones_do_not)
{
	DirectorSettings s;
	s.decay = 0;
	s.per_near = 0;
	s.per_kill = 0.1f;
	s.near_radius = 6;
	Rig rig(s);
	std::vector<Event> kills{{EventKind::Died, 1, {3, 0}, 0, 60}, {EventKind::Died, 2, {30, 0}, 0, 60}};
	rig.director.update(rig.horde, kills, 0);
	ENGINE_CHECK_NEAR(rig.director.status().intensity, 0.1f, 1e-5f);
}

ENGINE_TEST(a_crowd_round_a_target_builds_intensity)
{
	DirectorSettings s;
	s.decay = 0;
	s.per_near = 0.01f;
	Rig rig(s);
	rig.horde.spawner(rig.spawner).active = false;
	for (int i = 0; i < 10; ++i) rig.horde.spawn(AgentKind{}, {float(i % 5) - 2, 3});
	rig.director.update(rig.horde, {}, 1);
	ENGINE_CHECK_NEAR(rig.director.status().intensity, 0.1f, 1e-4f);
}

ENGINE_TEST(the_director_peaks_then_fades_then_relaxes_then_builds_again)
{
	DirectorSettings s;
	s.peak_at = 0.8f;
	s.peak_seconds = 2;
	s.relax_below = 0.3f;
	s.relax_seconds = 3;
	s.decay = 0.25f;
	s.per_near = 0;
	s.build_up_rate = 1;
	s.peak_rate = 4;
	s.call_radius = 0;
	Rig rig(s);
	rig.director.add_intensity(0.9f);
	rig.run(step);
	ENGINE_CHECK(rig.director.status().phase == Phase::Peak);
	ENGINE_CHECK_EQ(rig.director.status().peaks, 1u);
	ENGINE_CHECK_NEAR(rig.horde.spawner(rig.spawner).rate, 8.0f, 1e-5f);
	rig.run(2.1f);
	ENGINE_CHECK(rig.director.status().phase == Phase::Fade);
	ENGINE_CHECK_NEAR(rig.horde.spawner(rig.spawner).rate, 0.0f, 1e-6f);
	// 0.9 - 0.25 a second for 2.1 s leaves about 0.37: fade until under 0.3, then relax.
	rig.run(0.5f);
	ENGINE_CHECK(rig.director.status().phase == Phase::Relax);
	const auto alive = rig.horde.spawned_from(rig.spawner);
	rig.run(2.5f);
	ENGINE_CHECK(rig.director.status().phase == Phase::Relax);
	ENGINE_CHECK_EQ(rig.horde.spawned_from(rig.spawner), alive); // No spawning in a breather.
	rig.run(1);
	ENGINE_CHECK(rig.director.status().phase == Phase::BuildUp);
	ENGINE_CHECK_NEAR(rig.horde.spawner(rig.spawner).rate, 2.0f, 1e-6f);
}

ENGINE_TEST(a_peak_calls_unaware_agents_in)
{
	DirectorSettings s;
	s.call_radius = 25;
	Rig rig(s);
	rig.horde.spawner(rig.spawner).active = false;
	AgentKind k;
	k.sight_range = 5;
	k.wander_speed = 0;
	k.speed_min = k.speed_max = 1.5f; // Looking at 1.2 m a second, it covers the 15 m in about 13 s.
	ENGINE_REQUIRE(rig.horde.spawn(k, {15, 0}).has_value()); // Within the call.
	ENGINE_REQUIRE(rig.horde.spawn(k, {35, 35}).has_value()); // Beyond it.
	rig.director.force(Phase::Peak);
	rig.run(step);
	ENGINE_CHECK_EQ(rig.director.status().called, 1u);
	ENGINE_CHECK(rig.horde.states()[0] == State::Investigate);
	ENGINE_CHECK(rig.horde.states()[1] == State::Idle);
	rig.run(14);
	ENGINE_CHECK(rig.horde.aware(0)); // Came close enough to see the target.
	ENGINE_CHECK(!rig.horde.aware(1));
}

ENGINE_TEST(a_base_rate_given_again_is_scaled_from_then_on)
{
	DirectorSettings s;
	s.peak_rate = 2;
	s.call_radius = 0;
	Rig rig(s);
	rig.run(step);
	rig.director.set_base_rate(rig.spawner, 5);
	rig.director.force(Phase::Peak);
	rig.run(step);
	ENGINE_CHECK_NEAR(rig.horde.spawner(rig.spawner).rate, 10.0f, 1e-5f);
}
