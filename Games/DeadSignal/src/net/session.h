#pragma once
// A game of Dead Signal from one device's side (Milestone 8, slice 4): alone, hosting, or joined to a host.
//
//   Solo    the simulation runs here, with only this player; nothing goes on the network, and it can pause
//   Host    the simulation runs here; others join through the transport and the LAN beacon announces the game
//   Client  the host runs it; this sends its input 30 times a second and draws the host's snapshots 100 ms behind,
//           its own survivor predicted from the inputs the host has not applied yet
//
// Every mode answers view() the same way, so the screens and the renderer never ask which it is. Owner thread only;
// update() does the network and the ticks, from the host's monotonic clock.
#include "dead_signal_sim.h"

#include <engine/net/lan_beacon.h>
#include <engine/net/replication.h>
#include <engine/net/transport.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dead_signal {

inline constexpr const char *game_name = "Dead Signal";
inline constexpr std::uint32_t game_version = 1;
inline constexpr std::uint16_t default_port = 27020;

enum class Mode : std::uint8_t { Solo, Host, Client };

// What a frame shows: the world as interpolated, the newest game state, who this player is.
struct WorldView {
	engine::net::Snapshot world;          // Entities as drawn now; this player's survivor where it is predicted.
	GameState state;                      // The newest: HUD values, without waiting for the interpolation.
	std::uint8_t me = engine::net::no_player;
	std::optional<Vec2> me_at;            // This player's survivor, if it has one.
	std::vector<Shot> new_shots;          // Fired since the last view(): for tracers, each once.
	std::vector<engine::net::PlayerInfo> roster;
};

class Session {
public:
	enum class Status : std::uint8_t { Connecting, Playing, Ended };

	// `transport` is the network (GNS on devices, the loopback in tests); a solo game has none.
	static std::unique_ptr<Session> solo(Arena arena, std::string name);
	static engine::net::NetResult<std::unique_ptr<Session>> host(Arena arena, std::string name,
		std::unique_ptr<engine::net::ITransport> transport, std::uint16_t port = default_port, bool announce = true);
	static engine::net::NetResult<std::unique_ptr<Session>> join(Arena arena, std::string name,
		std::unique_ptr<engine::net::ITransport> transport, std::string address);
	~Session();
	Session(const Session &) = delete;
	Session &operator=(const Session &) = delete;

	// The network, then as many ticks as the time since the last call holds (at most five), each with `input` as this
	// player's. Clients send it once a tick.
	void update(std::chrono::nanoseconds now, const engine::net::InputCommand &input);
	WorldView view(std::chrono::nanoseconds now);

	[[nodiscard]] Mode mode() const noexcept { return mode_; }
	[[nodiscard]] Status status() const noexcept { return status_; }
	// Why the game ended for this device: the host left, it was full, a different version...
	[[nodiscard]] const std::string &ended_because() const noexcept { return ended_; }
	[[nodiscard]] bool is_host() const noexcept { return mode_ != Mode::Client; }
	[[nodiscard]] Phase phase() const;
	// The host's address for others to type (Host only).
	[[nodiscard]] const std::string &address() const noexcept { return address_; }
	[[nodiscard]] int ping_ms() const;

	// The host's controls: start a run from the lobby, go back to the lobby once it is over. Nothing on a client.
	void start();
	void restart();
	// Solo only: the game stands still.
	void set_paused(bool paused);
	[[nodiscard]] bool paused() const noexcept { return paused_; }
	void leave();

	// For tests and bots: the host's simulation (null on a client).
	[[nodiscard]] const Simulation *simulation() const noexcept { return sim_.get(); }
	[[nodiscard]] const engine::net::ReplicationServer *server() const noexcept { return server_.get(); }
	[[nodiscard]] const engine::net::ReplicationClient *client() const noexcept { return client_.get(); }

private:
	Session(Mode mode, Arena arena, std::string name);
	void host_tick(const engine::net::InputCommand &input);

	Mode mode_;
	Arena arena_;
	Tuning tuning_;
	std::string name_;
	Status status_ = Status::Playing;
	std::string ended_;
	std::string address_;
	std::unique_ptr<engine::net::ITransport> transport_;
	std::unique_ptr<Simulation> sim_;
	std::unique_ptr<engine::net::ReplicationServer> server_;
	std::unique_ptr<engine::net::ReplicationClient> client_;
	std::unique_ptr<engine::net::BeaconSender> beacon_;
	std::uint8_t local_slot_ = engine::net::no_player;
	engine::net::SnapshotBuffer local_; // The host's own ticks, drawn a tick behind.
	std::optional<std::chrono::nanoseconds> last_;
	std::chrono::nanoseconds accumulated_{0};
	std::chrono::nanoseconds next_beacon_{0};
	std::chrono::nanoseconds now_{0};
	std::uint32_t ticks_ = 0;
	std::uint32_t last_shot_tick_ = 0;
	bool paused_ = false;
};

} // namespace dead_signal
