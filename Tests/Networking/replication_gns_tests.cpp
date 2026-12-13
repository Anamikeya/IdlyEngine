// Replication over real UDP through GameNetworkingSockets (Milestone 8, slice 3): a host with its own player and
// three clients play a small simulation in real time, with GNS's simulated loss and lag; one joins late and one
// leaves. Every client's interpolated view must match what the host simulated at that moment.
//
// GAMEENGINE_NET_SOAK_SECONDS sets the run's length (default 8 s; the plan's long run is 60).

#include "engine/net/gns_transport.h"
#include "engine/net/replication.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace engine::net;
using namespace std::chrono_literals;

namespace {

std::uint16_t port_for(std::string_view test)
{
	std::uint32_t h = 2166136261u;
	for (const char ch : test) {
		h = (h ^ static_cast<unsigned char>(ch)) * 16777619u;
	}
	return static_cast<std::uint16_t>(29610 + h % 2000);
}

// The host listens on 127.0.0.1 only: a socket on every interface makes Windows Firewall ask the user about the
// test program, and tests must never put a dialog on the screen.
std::unique_ptr<GnsTransport> transport(GnsConfig config)
{
	config.listen_address = "127.0.0.1";
	auto created = GnsTransport::create(config);
	ENGINE_REQUIRE(created.ok());
	return std::move(created).value();
}

struct Position {
	float x = 0, y = 0;
};

// Each player steers in its own circle, so every one's path differs and keeps changing.
InputCommand scripted(int player, std::uint32_t tick)
{
	const double t = tick / 30.0 * (0.6 + 0.35 * player);
	InputCommand in;
	in.move_x = static_cast<float>(std::cos(t));
	in.move_y = static_cast<float>(std::sin(t));
	return in;
}

double soak_seconds()
{
	if (const char* s = std::getenv("GAMEENGINE_NET_SOAK_SECONDS")) {
		const double v = std::atof(s);
		if (v >= 4) {
			return v;
		}
	}
	return 8;
}

} // namespace

ENGINE_TEST(replication_four_players_over_gns_with_loss_and_lag)
{
	GnsConfig bad;
	bad.fake_loss_percent = 2.5f; // On send and on receive: about 5% of packets.
	bad.fake_lag_ms = 100;        // Each way.
	constexpr int tick_rate = 30;
	constexpr float speed = 3.0f; // Metres a second at full stick.
	constexpr auto delay = 100ms;
	const double seconds = soak_seconds();

	ReplicationConfig config;
	config.game = "replication soak";
	auto host_transport = transport(bad);
	ReplicationServer host(*host_transport, config);
	const std::uint16_t port = port_for(__func__);
	ENGINE_REQUIRE(host.listen(port) == NetError::None);
	std::vector<PlayerInfo> left;
	host.on_leave([&](const PlayerInfo& p) { left.push_back(p); });
	const auto host_slot = host.add_local_player("Host");
	ENGINE_REQUIRE(host_slot.has_value());

	struct Remote {
		std::unique_ptr<GnsTransport> transport;
		std::unique_ptr<ReplicationClient> client;
		int script = 0;
		bool started = false, leaving = false;
		std::size_t checks = 0;
		double worst_error = 0;
		double worst_behind = 0;
	};
	std::vector<Remote> remotes(3);
	const char* names[] = {"Ana", "Ben", "Cat"};
	for (std::size_t i = 0; i < remotes.size(); ++i) {
		remotes[i].transport = transport(bad);
		remotes[i].client = std::make_unique<ReplicationClient>(*remotes[i].transport, config, names[i]);
		remotes[i].script = static_cast<int>(i) + 1;
	}
	const std::string address = "127.0.0.1:" + std::to_string(port);
	// Ana and Ben join at once; Cat joins two seconds in; Ben leaves two seconds before the end.
	const auto join_at = [&](std::size_t i) { return i == 2 ? 2.0 : 0.0; };
	const double ben_leaves = seconds - 2.0;

	std::map<std::uint8_t, Position> world;                                  // By slot.
	std::map<std::uint32_t, std::map<std::uint32_t, Position>> history;       // Tick -> entity -> position.
	std::uint32_t tick = 0;
	const auto start = std::chrono::steady_clock::now();
	auto next_tick = start;
	const auto tick_length = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(1.0 / tick_rate));
	std::uint64_t snapshot_bytes = 0, snapshots_sent = 0;

	while (true) {
		const auto wall = std::chrono::steady_clock::now();
		const double elapsed = std::chrono::duration<double>(wall - start).count();
		if (elapsed >= seconds) {
			break;
		}
		const auto now = wall.time_since_epoch();
		for (std::size_t i = 0; i < remotes.size(); ++i) {
			Remote& r = remotes[i];
			if (!r.started && elapsed >= join_at(i)) {
				r.started = true;
				ENGINE_REQUIRE(r.client->connect(address) == NetError::None);
			}
			if (i == 1 && !r.leaving && elapsed >= ben_leaves) {
				r.leaving = true;
				r.client->disconnect();
			}
		}
		host.poll(now);
		for (auto& r : remotes) {
			r.client->poll(now);
		}

		while (std::chrono::steady_clock::now() >= next_tick) {
			next_tick += tick_length;
			// Every player's input for this tick.
			host.push_local_input(*host_slot, scripted(0, tick));
			for (auto& r : remotes) {
				if (r.client->state() == ReplicationClient::State::Joined) {
					r.client->send_input(scripted(r.script, tick));
				}
			}
			// The host's simulation.
			std::map<std::uint8_t, Position> next;
			for (const auto& p : host.players()) {
				const InputCommand in = host.next_input(p.slot);
				Position pos = world[p.slot];
				pos.x += in.move_x * speed / tick_rate;
				pos.y += in.move_y * speed / tick_rate;
				next[p.slot] = pos;
			}
			world = std::move(next);
			Snapshot s;
			s.tick = tick;
			for (const auto& [slot, pos] : world) {
				s.entities.push_back({100u + slot, 0, slot, pos.x, pos.y, 0, 0, 0, 0, 100, 0});
				history[tick][100u + slot] = pos;
			}
			if (tick % 3 != 2) { // 20 snapshots a second from 30 ticks.
				const auto before = host.connections().diagnostics().bytes_sent;
				host.send_snapshot(s);
				snapshot_bytes += host.connections().diagnostics().bytes_sent - before;
				++snapshots_sent;
			}

			// Each client's view against the host's history at the tick it shows.
			if (tick % 5 == 0) {
				const auto check_now = std::chrono::steady_clock::now().time_since_epoch();
				for (auto& r : remotes) {
					if (r.client->state() != ReplicationClient::State::Joined || r.client->snapshots().empty()) {
						continue;
					}
					const auto& buffer = r.client->snapshots();
					const auto view = buffer.sample(check_now, delay);
					ENGINE_REQUIRE(view.has_value());
					double shown = std::clamp(buffer.sample_tick(check_now, delay), static_cast<double>(view->tick),
						static_cast<double>(buffer.latest()->tick));
					r.worst_behind = std::max(r.worst_behind, static_cast<double>(tick) - shown);
					const auto lo = history.find(static_cast<std::uint32_t>(std::floor(shown)));
					const auto hi = history.find(static_cast<std::uint32_t>(std::ceil(shown)));
					if (lo == history.end() || hi == history.end()) {
						continue;
					}
					const double f = shown - std::floor(shown);
					for (const auto& e : view->entities) {
						const auto a = lo->second.find(e.id);
						const auto b = hi->second.find(e.id);
						if (a == lo->second.end() || b == hi->second.end()) {
							continue; // Joined or left right then.
						}
						const double hx = static_cast<double>(a->second.x) + static_cast<double>(b->second.x - a->second.x) * f;
						const double hy = static_cast<double>(a->second.y) + static_cast<double>(b->second.y - a->second.y) * f;
						r.worst_error = std::max(r.worst_error, std::hypot(static_cast<double>(e.x) - hx, static_cast<double>(e.y) - hy));
						++r.checks;
					}
				}
			}
			++tick;
		}
		std::this_thread::sleep_for(1ms);
	}

	// Everyone joined, Cat late; Ben left and the host saw it.
	ENGINE_CHECK(remotes[0].client->state() == ReplicationClient::State::Joined);
	ENGINE_CHECK(remotes[2].client->state() == ReplicationClient::State::Joined);
	ENGINE_CHECK(remotes[1].client->state() == ReplicationClient::State::Disconnected);
	ENGINE_REQUIRE(left.size() == 1);
	ENGINE_CHECK_EQ(left[0].name, std::string("Ben"));
	ENGINE_CHECK_EQ(host.player_count(), std::size_t{3});
	ENGINE_CHECK_EQ(remotes[0].client->roster().size(), std::size_t{3});

	for (std::size_t i = 0; i < remotes.size(); ++i) {
		const Remote& r = remotes[i];
		std::printf("[info] %s: %zu checks, worst error %.3f m, view at most %.1f ticks behind the host\n", names[i], r.checks,
			r.worst_error, r.worst_behind);
		ENGINE_CHECK(r.checks >= 20);
		// Interpolating across a skipped tick bends the path by at most a tick's travel (0.1 m).
		ENGINE_CHECK(r.worst_error < 0.12);
		// 100 ms of lag, 100 ms of delay, a snapshot's spacing and the clock estimate: well under half a second.
		ENGINE_CHECK(r.worst_behind < 15);
	}
	for (const auto& p : host.players()) {
		ENGINE_CHECK(host.inputs_dropped(p.slot) <= 10);
	}
	std::printf("[info] %u ticks, %llu snapshots, %.0f bytes per snapshot to all clients\n", tick,
		static_cast<unsigned long long>(snapshots_sent), snapshots_sent ? double(snapshot_bytes) / double(snapshots_sent) : 0.0);
}
