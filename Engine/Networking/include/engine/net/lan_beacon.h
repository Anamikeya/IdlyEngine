#pragma once

// Finding games on the local network (Milestone 8, D4). A host sends a small UDP datagram, the beacon, about once a
// second to the network's broadcast address; players' Join screens listen on the beacon port and list what they
// hear, with the address the beacon came from. Beacons carry no secrets and grant nothing: joining still goes
// through the game's own connection and handshake. Networks that block broadcast need the address typed instead.

#include "engine/net/types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::net {

inline constexpr std::uint16_t default_beacon_port = 27031;
// A listener forgets a game it has not heard from for this long (each poll), so asking games() for an older max_age
// finds nothing older than this.
inline constexpr std::chrono::nanoseconds beacon_forget_after = std::chrono::seconds(60);
// The most games a listener keeps at once, should beacons come from more addresses than any network has games: past it
// the one heard longest ago goes. A bound on memory only, not a defence against a flood.
inline constexpr std::size_t beacon_max_games = 256;

struct BeaconInfo {
	std::string game;          // Which game; listeners show only their own.
	std::uint32_t game_version = 0;
	std::string session;       // What the Join screen shows: usually the host player's name.
	std::uint8_t players = 0;
	std::uint8_t max_players = 0;
	std::uint16_t port = 0;    // The game's connection port on the host.
	bool open = true;          // False once the game started and no longer takes players.

	friend bool operator==(const BeaconInfo&, const BeaconInfo&) = default;
};

std::vector<std::byte> encode_beacon(const BeaconInfo&);
std::optional<BeaconInfo> decode_beacon(std::span<const std::byte>);

// Sends beacons. `target` is "255.255.255.255" (the default: every device on the local network) or any IPv4 address.
// A loopback target (127.x.x.x) also binds the sending socket to 127.0.0.1, so nothing opens on a network interface.
class BeaconSender {
public:
	static NetResult<std::unique_ptr<BeaconSender>> create(std::uint16_t beacon_port = default_beacon_port,
		std::string_view target = "255.255.255.255");
	~BeaconSender();
	BeaconSender(const BeaconSender&) = delete;
	BeaconSender& operator=(const BeaconSender&) = delete;

	NetError send(const BeaconInfo&);

	struct Impl;

private:
	explicit BeaconSender(std::unique_ptr<Impl>) noexcept;
	std::unique_ptr<Impl> impl_;
};

struct FoundGame {
	BeaconInfo info;
	std::string address; // "a.b.c.d:port": the beacon's sender and the game's port, ready for connect().
	std::chrono::nanoseconds last_heard{0};
};

// Listens for beacons. Several listeners can share the port on one machine. `bind_address` empty (the default) binds
// every IPv4 interface, which broadcasts need; "127.0.0.1" hears only this machine and keeps Windows Firewall from
// asking the user about the program (tests). Another string that is not an IPv4 address gives InvalidArgument.
class BeaconListener {
public:
	static NetResult<std::unique_ptr<BeaconListener>> create(std::uint16_t beacon_port = default_beacon_port,
		std::string_view bind_address = {});
	~BeaconListener();
	BeaconListener(const BeaconListener&) = delete;
	BeaconListener& operator=(const BeaconListener&) = delete;

	// Reads every datagram waiting; never blocks. `now` is the caller's monotonic time.
	void poll(std::chrono::nanoseconds now);
	// The games heard within `max_age` of `now`, newest first; only those whose game matches when `game` is given. A game
	// not heard for beacon_forget_after is forgotten at the next poll.
	[[nodiscard]] std::vector<FoundGame> games(std::chrono::nanoseconds now,
		std::chrono::nanoseconds max_age = std::chrono::seconds(3), std::string_view game = {}) const;

	struct Impl;

private:
	explicit BeaconListener(std::unique_ptr<Impl>) noexcept;
	std::unique_ptr<Impl> impl_;
};

// This device's IPv4 address on the network it would reach others through ("192.168.1.20"), for a host to show so
// others can type it; empty when there is none. Sends nothing: it asks the system which interface a UDP socket aimed at
// a public address would use.
std::string local_ipv4_address();

} // namespace engine::net
