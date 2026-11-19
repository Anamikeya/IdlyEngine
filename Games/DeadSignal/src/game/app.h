#pragma once
// Dead Signal's screens and the game behind them (Milestone 8, slice 4), the same on a phone and a PC. The host program
// (Android or Windows) owns the window, the renderer and ImGui; each frame it passes the player's controls to
// update(), builds the UI with ui() between ImGui's NewFrame and Render, and draws frame().
//
//   Title ── Solo ───────────────────────────────> Game (a lobby to walk about in, then waves, then the results)
//     ├──── Host ── the network starts ──────────> Game, others joining
//     └──── Join ── a game heard, or an address ─> Connecting ──> Game
//   From the game: the pause menu (Resume, Leave). A game that ends for this device says why, then Title.
#include "arena_view.h"
#include "bot.h"
#include "session.h"

#include <engine/net/lan_beacon.h>
#include <engine/net/transport.h>

#include <imgui.h>

#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dead_signal {

// The player's controls this frame, in the host's terms. Sticks are -1 to 1 with y down the screen.
struct Controls {
	float move_x = 0, move_y = 0;
	float aim_x = 0, aim_y = 0;
	bool fire = false;
	// Fire held with the aim stick at rest turns to the nearest zombie in sight (a touch screen's fire button).
	bool aim_assist = false;
	// A mouse: aim at the ground under this screen point instead of the aim stick.
	std::optional<std::array<float, 2>> aim_screen;
};

struct Platform {
	std::string player_name = "Player";
	bool touch = false;   // Twin sticks on the screen, bigger buttons.
	bool mobile = false;  // Draw for a phone.
	float ui_scale = 1;   // Pixels a dp.
	// The network: GNS on devices. Null: only Solo is offered.
	std::function<engine::net::NetResult<std::unique_ptr<engine::net::ITransport>>()> make_transport;
	std::function<void()> quit;
	std::function<void(const std::string &)> log;
};

class App {
public:
	static engine::Result<std::unique_ptr<App>> open(engine::player::GameFiles files, Platform platform);
	~App();

	// The network and the game, with this frame's controls. `width` and `height` are the window's, for the mouse.
	void update(std::chrono::nanoseconds now, double seconds, const Controls &controls, float width, float height);
	// The scene the renderer drew (its viewport texture), the screens and the HUD, into the current ImGui frame.
	void ui(float width, float height, std::uint64_t scene_texture);
	engine::Result<engine::renderer::Frame> frame(double aspect);
	engine::renderer::ResourceRegistry &resources() const { return view_->resources(); }

	// The game is being played: the host shows its touch sticks and takes its mouse.
	[[nodiscard]] bool controls_live() const;
	// Whether a screen point is on one of last frame's buttons or panels: a touch there is the UI's, not a stick's.
	[[nodiscard]] bool ui_at(float x, float y) const;
	// Back (Android) or Escape: closes a menu, opens the pause menu, goes back a screen.
	void back();
	// The app lost the screen (home, the screen off): a solo game pauses.
	void focus_lost();

	enum class Screen { Title, Join, Address, Connecting, Game, Paused, Ended };
	[[nodiscard]] Screen screen() const noexcept { return screen_; }
	// For automation and tests: start a solo game, host one, or join an address, as the buttons do.
	void play_solo();
	void host_game();
	void join_game(const std::string &address);
	[[nodiscard]] Session *session() const noexcept { return session_.get(); }
	// For measuring on a device: a bot plays this player, a solo lobby starts at once and a finished run restarts.
	void set_autopilot(bool on) { autopilot_ = on; }
	ArenaView &view() { return *view_; }

private:
	App() = default;
	void log(const std::string &text) const;
	void leave(std::string why = {});
	void title_ui(ImDrawList *, ImVec2 size);
	void join_ui(ImDrawList *, ImVec2 size);
	void address_ui(ImDrawList *, ImVec2 size);
	void game_ui(ImDrawList *, ImVec2 size);
	void lobby_panel(ImDrawList *, ImVec2 size);
	void results_panel(ImDrawList *, ImVec2 size);
	bool button(const char *label, ImVec2 at, ImVec2 size, bool enabled = true);

	Platform platform_;
	std::unique_ptr<ArenaView> view_;
	std::unique_ptr<Session> session_;
	std::unique_ptr<engine::net::BeaconListener> listener_;
	Screen screen_ = Screen::Title;
	std::string message_;     // Ended: why.
	std::string address_;     // Address: what is typed.
	std::chrono::nanoseconds now_{0};
	double seconds_ = 0;
	WorldView world_;
	engine::net::InputCommand input_;
	bool autopilot_ = false;

	// What the HUD animates, from one frame's view to the next.
	struct Feel {
		int health = -1;          // This player's, last frame; -1 before there is one.
		Phase phase = Phase::Lobby;
		std::uint32_t kills = 0;
		float hurt = 0;           // 1 at a hit taken, dying away: the red at the screen's edges.
		float kill_pop = 0;       // 1 at a kill, dying away: the counter swells.
		float banner = 0;         // Seconds the banner has left.
		std::string banner_text, banner_detail;
		ImU32 banner_color = 0;
		double clock = 0;         // Seconds of game UI, for pulses.
	};
	Feel feel_;
	void feel_update();
	void feel_ui(ImDrawList *, ImVec2 size);
	void edge_arrow(ImDrawList *, ImVec2 size, Vec2 at, ImU32 color, const char *label);
	Bot bot_{7};
	float width_ = 1, height_ = 1;
	std::vector<std::array<float, 4>> ui_rects_; // x0, y0, x1, y1 of last frame's buttons and panels.
};

} // namespace dead_signal
