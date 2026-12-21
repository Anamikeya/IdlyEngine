#pragma once
// The AI director (LMS work): paces a horde by how hard the players are pressed, as Left 4 Dead's director does.
// It keeps an intensity from 0 to 1: damage the targets take, kills close to them and agents crowding them raise it,
// and it falls away with time. From it, the director moves through four phases:
//   build_up  spawners run at their own rate (times `build_up_rate`) until the intensity reaches `peak_at`;
//   peak      spawners run hard (times `peak_rate`) for `peak_seconds`; on entering it, a noise round every target
//             calls unaware agents in (`call_radius`);
//   fade      no spawning until the intensity falls below `relax_below`;
//   relax     no spawning for `relax_seconds`, a breather, then build_up again.
// It changes only the spawners' rates, never whether they are on, so a game or script still turns spawners on and off.
// Deterministic: no random numbers, only the horde's events and positions.
#include <engine/horde/horde.h>

#include <cstdint>
#include <vector>

namespace engine::horde {

enum class Phase : std::uint8_t { BuildUp, Peak, Fade, Relax };
const char *to_string(Phase);

struct DirectorSettings {
	float per_damage = 0.02f;       // Intensity for each point of damage a target takes (50 fills it).
	float per_kill = 0.03f;         // For each agent killed within `near_radius` of a target.
	float per_near = 0.01f;         // A second, for each living agent within `near_radius` of a target.
	float near_radius = 6;          // Metres. (Not `near`: a Windows macro.)
	float decay = 0.06f;            // Intensity lost a second.
	float peak_at = 0.8f;
	float peak_seconds = 12;
	float relax_below = 0.3f;
	float relax_seconds = 25;
	float build_up_rate = 1;        // Times each spawner's own rate.
	float peak_rate = 3;
	float call_radius = 40;         // Metres round each target the call at a peak reaches; 0: no call.
	bool call_alerts = false;       // The call makes agents aware at once instead of sending them to look.
};

struct DirectorStatus {
	Phase phase = Phase::BuildUp;
	float intensity = 0;
	float phase_seconds = 0;        // In this phase so far.
	float rate_scale = 1;           // What the spawners' own rates are multiplied by now.
	std::uint32_t peaks = 0;        // Over the run.
	std::uint32_t called = 0;       // Agents the last call reached.
};

class Director {
public:
	explicit Director(DirectorSettings settings = {});

	// After each horde step, with the events that step gave (HordeWorld::take_events, before or after the game has
	// read them): moves the intensity and the phase, and sets the spawners' rates.
	void update(HordeWorld &horde, const std::vector<Event> &events, float seconds);
	// Intensity from anything else the game knows of: a scripted scare, a player down, a car alarm.
	void add_intensity(float amount);
	// Jumps to a phase now (scripts, the editor, tests). Its timer starts again.
	void force(Phase phase);
	// A spawner's own rate, as the director scales it. Taken from the spawner the first time the director sees it;
	// give it again when the game changes a spawner's rate.
	void set_base_rate(std::uint32_t spawner, float rate);

	const DirectorStatus &status() const { return status_; }
	const DirectorSettings &settings() const { return settings_; }
	DirectorSettings &settings() { return settings_; }

private:
	void enter(Phase phase);

	DirectorSettings settings_;
	DirectorStatus status_;
	std::vector<float> base_rates_;
	bool call_pending_ = false;
};

} // namespace engine::horde
