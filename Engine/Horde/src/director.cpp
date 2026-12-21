#include <engine/horde/director.h>

#include <algorithm>

namespace engine::horde {

const char *to_string(Phase p)
{
	switch (p) {
	case Phase::BuildUp: return "build_up";
	case Phase::Peak: return "peak";
	case Phase::Fade: return "fade";
	case Phase::Relax: return "relax";
	}
	return "?";
}

Director::Director(DirectorSettings settings) : settings_(settings)
{
	status_.rate_scale = settings_.build_up_rate;
}

void Director::add_intensity(float amount)
{
	status_.intensity = std::clamp(status_.intensity + amount, 0.0f, 1.0f);
}

void Director::set_base_rate(std::uint32_t spawner, float rate)
{
	if (base_rates_.size() <= spawner) base_rates_.resize(std::size_t(spawner) + 1, -1);
	base_rates_[spawner] = rate;
}

void Director::force(Phase phase)
{
	enter(phase);
}

void Director::enter(Phase phase)
{
	status_.phase = phase;
	status_.phase_seconds = 0;
	if (phase == Phase::Peak) {
		++status_.peaks;
		call_pending_ = true; // Made on the next update, which has the horde.
	}
}

void Director::update(HordeWorld &horde, const std::vector<Event> &events, float seconds)
{
	if (seconds < 0) seconds = 0;
	// What has the players under pressure: damage they took, kills close by and agents crowding them.
	for (const auto &e : events) {
		if (e.kind == EventKind::Attacked) {
			add_intensity(e.amount * settings_.per_damage);
		} else if (e.kind == EventKind::Died) {
			if (const auto d = horde.nearest_target(e.position); d && *d <= settings_.near_radius) add_intensity(settings_.per_kill);
		}
	}
	const auto &positions = horde.positions();
	const auto &states = horde.states();
	std::uint32_t crowding = 0;
	for (std::size_t i = 0; i < positions.size(); ++i) {
		if (states[i] == State::Dying) continue;
		if (const auto d = horde.nearest_target(positions[i]); d && *d <= settings_.near_radius) ++crowding;
	}
	add_intensity(float(crowding) * settings_.per_near * seconds);
	add_intensity(-settings_.decay * seconds);

	status_.phase_seconds += seconds;
	switch (status_.phase) {
	case Phase::BuildUp:
		if (status_.intensity >= settings_.peak_at) enter(Phase::Peak);
		break;
	case Phase::Peak:
		if (status_.phase_seconds >= settings_.peak_seconds) enter(Phase::Fade);
		break;
	case Phase::Fade:
		if (status_.intensity < settings_.relax_below) enter(Phase::Relax);
		break;
	case Phase::Relax:
		if (status_.phase_seconds >= settings_.relax_seconds) enter(Phase::BuildUp);
		break;
	}

	// The call at a peak: everything unaware within reach of a target comes to look (or comes for them).
	if (call_pending_) {
		call_pending_ = false;
		status_.called = 0;
		if (settings_.call_radius > 0) {
			for (const auto &t : horde.targets()) {
				if (t.active) status_.called += horde.noise(t.position, settings_.call_radius, settings_.call_alerts);
			}
		}
	}

	status_.rate_scale = status_.phase == Phase::BuildUp ? settings_.build_up_rate : status_.phase == Phase::Peak ? settings_.peak_rate : 0.0f;
	for (std::uint32_t s = 0; s < horde.spawner_count(); ++s) {
		if (base_rates_.size() <= s) base_rates_.resize(std::size_t(s) + 1, -1);
		if (base_rates_[s] < 0) base_rates_[s] = horde.spawner(s).rate;
		horde.spawner(s).rate = base_rates_[s] * status_.rate_scale;
	}
}

} // namespace engine::horde
