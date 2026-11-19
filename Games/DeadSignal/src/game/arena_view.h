#pragma once
// How Dead Signal is drawn (Milestone 8, slice 4): the arena scene as the engine draws any scene, and over it the
// survivors and zombies of a WorldView as copies of the scene's looks ("Survivor Look 1" to "4" by player, "Zombie
// Look", "Zombie Runner Look", and "Hurt Look" for the flash of a hit), posed from the clip and time each snapshot
// carries, with tracers, muzzle flashes and hits as particles. A camera above and
// behind follows this player's survivor. Host, clients and the editor's scene all look alike: they draw the same
// snapshot the same way.
#include "session.h"

#include <engine/animation/animation.h>
#include <engine/player/player_game.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dead_signal {

class ArenaView {
public:
	// The game's content and its start scene, the arena read from it. `mobile` draws for a phone: no ambient occlusion,
	// no bloom.
	static engine::Result<std::unique_ptr<ArenaView>> open(engine::player::GameFiles files, bool mobile);
	~ArenaView();

	[[nodiscard]] const Arena &arena() const noexcept { return arena_; }
	// The most a phone affords under what the scene asks for: the best shadows, and how far from the camera they reach.
	void set_shadow_limits(engine::ShadowQuality quality, double distance)
	{
		max_shadows_ = quality;
		max_shadow_distance_ = distance;
	}
	// A jolt to the camera, 0 to 1, that dies away in a fraction of a second: a hit taken, a shot fired.
	void shake(float amount) { shake_ = std::min(1.0f, std::max(shake_, amount)); }
	// What the scene lacks or the content could not give, for the log.
	std::vector<std::string> take_problems();

	// The frame for `view`, `seconds` after the last one (effects and the camera move by it).
	engine::Result<engine::renderer::Frame> frame(const WorldView &view, double aspect, double seconds);
	engine::renderer::ResourceRegistry &resources() const { return content_.resources(); }
	// Where a world point is on a screen of this size in the last frame; nothing behind the camera.
	[[nodiscard]] std::optional<std::array<float, 2>> to_screen(float x, float y, float z, float width, float height) const;
	// Where a screen point lands on the ground (y = 0) in the last frame.
	[[nodiscard]] std::optional<Vec2> to_ground(float sx, float sy, float width, float height) const;

	// A survivor's color, by slot, in sRGB for the HUD.
	static std::array<float, 3> player_color(std::uint8_t slot);

private:
	ArenaView() = default;
	void add_effects(const WorldView &view);
	std::vector<engine::renderer::RenderParticles> particles(double seconds);

	engine::player::GameFiles files_;
	mutable engine::runtime::GameContent content_;
	std::unique_ptr<engine::runtime::PlaySession> run_;
	std::vector<engine::EntityRecord> entities_;
	Arena arena_;
	std::array<engine::EntityId, 4> survivor_looks_{};
	engine::EntityId zombie_look_ = 0, runner_look_ = 0, hurt_look_ = 0;
	std::shared_ptr<const engine::animation::ClipSet> survivor_clips_, zombie_clips_;
	engine::animation::AnimationSystem animation_;
	bool mobile_ = false;
	engine::ShadowQuality max_shadows_ = engine::ShadowQuality::High;
	double max_shadow_distance_ = 0;
	std::vector<std::string> problems_;
	std::uint64_t frames_ = 0;
	Vec2 focus_{};
	float shake_ = 0;
	double shake_time_ = 0;
	bool focused_ = false;
	engine::renderer::Frame last_;

	struct Particle {
		std::array<float, 3> position{}, velocity{};
		float life = 0, max_life = 0, size = 0;
		std::array<float, 4> color{};
		int batch = 0; // 0 tracers, 1 flashes, 2 blood
	};
	std::vector<Particle> particles_;
	std::uint32_t effect_seed_ = 12345;
};

} // namespace dead_signal
