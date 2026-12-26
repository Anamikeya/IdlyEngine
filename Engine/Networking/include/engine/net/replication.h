#pragma once

// Host-authoritative replication for small games (Milestone 8, D3), on top of ConnectionManager.
//
//   The host (ReplicationServer) runs the simulation. It gives every player a slot, 0 to max_players - 1; the host's
//   own player, if it has one, is a local slot. Each client (ReplicationClient) sends its input commands at the
//   simulation's tick rate, unreliably and with the last few repeated, so a lost packet costs nothing; the host takes
//   one per tick per player. The host sends snapshots (every replicated entity's state, plus an opaque game blob such
//   as the wave and score) at the snapshot rate, unreliably, each carrying the newest input it applied for that
//   client. Clients keep the snapshots and draw a moment behind the newest, interpolating between two
//   (SnapshotBuffer). A client may predict its own player from the inputs the host has not applied yet.
//   Joins, the roster and the game's own events are reliable.
//
// Message types first_user_message_type .. first_game_message_type - 1 belong to this layer; games register theirs
// from first_game_message_type through register_handler().

#include "engine/net/connection_manager.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::net {

inline constexpr MessageType message_type_join = first_user_message_type;          // client -> host, reliable
inline constexpr MessageType message_type_welcome = first_user_message_type + 1;   // host -> client, reliable
inline constexpr MessageType message_type_roster = first_user_message_type + 2;    // host -> all, reliable
inline constexpr MessageType message_type_input = first_user_message_type + 3;     // client -> host, unreliable
inline constexpr MessageType message_type_snapshot = first_user_message_type + 4;  // host -> client, unreliable
inline constexpr MessageType first_game_message_type = first_user_message_type + 16;

inline constexpr std::uint8_t no_player = 0xff;

// The size of one message of this layer, its type included (the ConnectionManager's limit for it).
inline constexpr std::size_t max_replication_message_bytes = 256 * 1024;
// A snapshot's payload: one such message less its type.
inline constexpr std::size_t max_snapshot_bytes = max_replication_message_bytes - sizeof(MessageType);
// Host and client share one entity limit, 11,396: as many entities as always fit in one snapshot message when their
// ids are below 16,384 (23 bytes each: 21 of state and a two-byte id; after the 8-byte header, the count and the
// game blob's size, with no game blob). Ids of 16,384 and up, or a game blob, take more room: such a snapshot may stop
// fitting below the count. A client decodes every snapshot a host can send; the host refuses a larger one in
// send_snapshot, sends nothing and warns.
inline constexpr std::size_t snapshot_entity_bytes = 23;
inline constexpr std::size_t max_snapshot_entities = (max_snapshot_bytes - 8 - 3 - 1) / snapshot_entity_bytes;
static_assert(max_snapshot_entities == 11396);

struct ReplicationConfig {
	// The game's name and version: a client of another game or version is turned away.
	std::string game = "game";
	std::uint32_t game_version = 1;
	std::uint8_t max_players = 4;
	// Simulation ticks a second (inputs come at this rate) and snapshots a second.
	int tick_rate = 30;
	int snapshot_rate = 20;
	// Inputs a player may have waiting at the host; older ones are dropped beyond this, so lag cannot pile up.
	std::size_t max_queued_inputs = 6;
	// How many of its newest inputs a client repeats in every input message.
	std::size_t input_redundancy = 4;
};

// One tick of a player's controls. Sticks are -1 to 1 (sent to 1/127); buttons are the game's bits.
struct InputCommand {
	std::uint32_t sequence = 0; // Set by ReplicationClient::send_input; 1, 2, 3, ...
	float move_x = 0, move_y = 0;
	float aim_x = 0, aim_y = 0;
	std::uint16_t buttons = 0;

	friend bool operator==(const InputCommand&, const InputCommand&) = default;
};

struct EntityState {
	std::uint32_t id = 0;
	std::uint8_t kind = 0;            // The game's: survivor, zombie, ...
	std::uint8_t owner = no_player;   // The slot that controls it, or no_player.
	float x = 0, y = 0, z = 0;
	float yaw = 0;                    // Radians.
	std::uint8_t animation = 0;       // The game's clip index.
	float animation_time = 0;         // Seconds into the clip (sent to the millisecond, up to 65 s).
	std::uint8_t health = 0;
	std::uint8_t flags = 0;

	friend bool operator==(const EntityState&, const EntityState&) = default;
};

struct Snapshot {
	std::uint32_t tick = 0;          // The host's simulation tick it was taken at.
	std::uint32_t input_ack = 0;     // The newest input sequence the host applied for the receiving client.
	std::vector<EntityState> entities;
	std::vector<std::byte> game;     // The game's own state: wave, score, ...
};

struct PlayerInfo {
	std::uint8_t slot = no_player;
	std::string name;
	bool local = false; // On the host: a player on the host's own device.

	friend bool operator==(const PlayerInfo&, const PlayerInfo&) = default;
};

// Wire encodings, public for tests. Decoders return nullopt for anything malformed.
void write_input(ByteWriter&, const InputCommand&);
InputCommand read_input(ByteReader&);
void write_snapshot(ByteWriter&, const Snapshot&);
std::optional<Snapshot> read_snapshot(ByteReader&, std::size_t max_entities = max_snapshot_entities);

// Interpolation of snapshots on a client. The host's clock is estimated from when snapshots arrive (the earliest
// arrival seen, so delays only ever make the estimate later, not earlier); the view is drawn `delay` behind it.
class SnapshotBuffer {
public:
	explicit SnapshotBuffer(int tick_rate = 30, std::size_t capacity = 32);

	// Older and repeated ticks are ignored. `received` is the local monotonic time it arrived.
	void add(Snapshot snapshot, std::chrono::nanoseconds received);
	void clear();
	[[nodiscard]] bool empty() const noexcept { return snapshots_.empty(); }
	[[nodiscard]] const Snapshot* latest() const noexcept { return snapshots_.empty() ? nullptr : &snapshots_.back(); }
	// The host tick estimated for local time `now`, as a fraction of ticks.
	[[nodiscard]] double host_tick(std::chrono::nanoseconds now) const noexcept;
	// The world `delay` behind the host at `now`: entities interpolated between the two snapshots around that time
	// (held at the newest when there is none newer). The game blob and input_ack are the older snapshot's.
	[[nodiscard]] std::optional<Snapshot> sample(std::chrono::nanoseconds now, std::chrono::nanoseconds delay) const;
	// The tick of the view `sample` would give, fractional.
	[[nodiscard]] double sample_tick(std::chrono::nanoseconds now, std::chrono::nanoseconds delay) const noexcept;

private:
	double tick_seconds_;
	std::size_t capacity_;
	std::deque<Snapshot> snapshots_;
	std::deque<double> offsets_; // Arrival time minus the tick's host time, seconds: the newest few.
	double offset_ = 0;
};

// Entity state between a and b, t from 0 to 1. Yaw takes the short way round.
EntityState interpolate(const EntityState& a, const EntityState& b, float t);

class ReplicationServer {
public:
	using JoinHandler = std::function<void(const PlayerInfo&)>;
	using LeaveHandler = std::function<void(const PlayerInfo&)>;

	ReplicationServer(ITransport& transport, ReplicationConfig config);
	~ReplicationServer();
	ReplicationServer(const ReplicationServer&) = delete;
	ReplicationServer& operator=(const ReplicationServer&) = delete;

	NetError listen(std::uint16_t port);
	NetError poll(std::chrono::nanoseconds now);
	void shutdown() noexcept;

	// A player on the host's device (no connection). nullopt when every slot is taken.
	std::optional<std::uint8_t> add_local_player(std::string name);
	void remove_local_player(std::uint8_t slot);
	// The host's own player's input for the next tick, as a client's would arrive.
	void push_local_input(std::uint8_t slot, const InputCommand& input);
	// Once per simulation tick per player: the next input, or the last one again when none has come (a held stick
	// stays held through a lost packet).
	InputCommand next_input(std::uint8_t slot);

	// To every remote player; each gets its own input_ack. A snapshot of more than max_snapshot_entities entities, or
	// a game blob over 16 KiB, or one that does not fit in a message (many entities with large ids), is not sent to
	// anyone: MessageTooLarge, counted in snapshots_refused(). Clients stay connected and keep the last snapshot they
	// had. That, and a player the transport could not send it to (MessageTooLarge or SendFailed: its message size, or
	// over GNS its send rate and buffer), is told to the warning handler, once until a snapshot reaches every player.
	NetError send_snapshot(const Snapshot& snapshot);
	// The warning handler; by default warnings are written to stderr. An empty handler turns them off.
	using WarningHandler = std::function<void(std::string_view)>;
	void on_warning(WarningHandler handler) { on_warning_ = std::move(handler); }
	[[nodiscard]] std::uint64_t snapshots_refused() const noexcept { return snapshots_refused_; }
	// A game message (type >= first_game_message_type).
	NetError send(std::uint8_t slot, MessageType type, std::span<const std::byte> payload, Delivery delivery);
	NetError broadcast(MessageType type, std::span<const std::byte> payload, Delivery delivery);
	// Handlers get the sender's slot.
	NetError register_handler(MessageType type, std::function<void(std::uint8_t slot, ByteReader&)> handler);
	NetError kick(std::uint8_t slot, std::string_view why = {});

	void on_join(JoinHandler handler) { on_join_ = std::move(handler); }
	void on_leave(LeaveHandler handler) { on_leave_ = std::move(handler); }

	[[nodiscard]] std::vector<PlayerInfo> players() const;
	[[nodiscard]] std::size_t player_count() const noexcept;
	[[nodiscard]] const ReplicationConfig& config() const noexcept { return config_; }
	[[nodiscard]] ConnectionManager& connections() noexcept { return manager_; }
	// Diagnostics: inputs dropped as too old or as overflow, per slot.
	[[nodiscard]] std::uint64_t inputs_dropped(std::uint8_t slot) const noexcept;
	// Network round trip to a remote player, in ms; -1 for a local one or when unknown.
	[[nodiscard]] int ping_ms(std::uint8_t slot) const;

	struct Slot;

private:
	void handle_join(ConnectionId, ByteReader&);
	void handle_input(ConnectionId, ByteReader&);
	void send_roster();
	Slot* slot_of(ConnectionId);
	void free_slot(Slot&);
	void refuse_snapshot(const std::string& why);

	ReplicationConfig config_;
	ConnectionManager manager_;
	std::vector<std::unique_ptr<Slot>> slots_;
	JoinHandler on_join_;
	LeaveHandler on_leave_;
	WarningHandler on_warning_;
	std::uint64_t snapshots_refused_ = 0;
	bool warned_ = false; // Since the last snapshot that reached every player.
};

class ReplicationClient {
public:
	enum class State : std::uint8_t { Idle, Connecting, Joined, Disconnected };
	using RosterHandler = std::function<void(const std::vector<PlayerInfo>&)>;

	ReplicationClient(ITransport& transport, ReplicationConfig config, std::string name);
	~ReplicationClient();
	ReplicationClient(const ReplicationClient&) = delete;
	ReplicationClient& operator=(const ReplicationClient&) = delete;

	NetError connect(std::string_view address);
	NetError poll(std::chrono::nanoseconds now);
	void disconnect() noexcept;

	// One tick's input: numbered and sent with the few before it. Only once Joined.
	NetError send_input(InputCommand input);
	// The newest input the host has applied, and the ones it has not yet (oldest first), for prediction.
	[[nodiscard]] std::uint32_t input_ack() const noexcept { return input_ack_; }
	[[nodiscard]] std::vector<InputCommand> unacknowledged_inputs() const;

	NetError send(MessageType type, std::span<const std::byte> payload, Delivery delivery);
	NetError register_handler(MessageType type, std::function<void(ByteReader&)> handler);
	void on_roster(RosterHandler handler) { on_roster_ = std::move(handler); }

	[[nodiscard]] State state() const noexcept { return state_; }
	[[nodiscard]] std::uint8_t slot() const noexcept { return slot_; }
	[[nodiscard]] const std::vector<PlayerInfo>& roster() const noexcept { return roster_; }
	[[nodiscard]] const SnapshotBuffer& snapshots() const noexcept { return snapshots_; }
	[[nodiscard]] const DisconnectInfo& disconnect_info() const noexcept { return disconnect_; }
	[[nodiscard]] const ReplicationConfig& config() const noexcept { return config_; }
	[[nodiscard]] ConnectionManager& connections() noexcept { return manager_; }
	[[nodiscard]] int ping_ms() const;

private:
	ReplicationConfig config_;
	std::string name_;
	ConnectionManager manager_;
	State state_ = State::Idle;
	ConnectionId host_;
	std::uint8_t slot_ = no_player;
	std::vector<PlayerInfo> roster_;
	std::deque<InputCommand> sent_; // Not yet acknowledged, oldest first.
	std::uint32_t next_sequence_ = 1;
	std::uint32_t input_ack_ = 0;
	SnapshotBuffer snapshots_;
	std::chrono::nanoseconds now_{0};
	DisconnectInfo disconnect_;
	RosterHandler on_roster_;
};

} // namespace engine::net
