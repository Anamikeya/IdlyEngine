#include "engine/net/replication.h"
#include "engine/net/byte_stream.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <utility>

namespace engine::net {

namespace {

constexpr std::size_t max_name = 32;
constexpr std::size_t max_game_name = 64;
constexpr std::size_t max_inputs_per_message = 16;
constexpr std::size_t max_game_blob = 16 * 1024;

std::int8_t stick(float v)
{
	const float c = std::clamp(std::isfinite(v) ? v : 0.0f, -1.0f, 1.0f);
	return static_cast<std::int8_t>(std::lround(c * 127.0f));
}

float unstick(std::int8_t v)
{
	return static_cast<float>(v) / 127.0f;
}

std::uint16_t angle_to_u16(float radians)
{
	constexpr double two_pi = 2.0 * std::numbers::pi;
	double r = std::isfinite(radians) ? std::fmod(static_cast<double>(radians), two_pi) : 0.0;
	if (r < 0) {
		r += two_pi;
	}
	return static_cast<std::uint16_t>(static_cast<std::uint32_t>(std::lround(r / two_pi * 65536.0)) & 0xffffu);
}

float u16_to_angle(std::uint16_t v)
{
	float a = static_cast<float>(static_cast<double>(v) / 65536.0 * 2.0 * std::numbers::pi);
	if (a > std::numbers::pi_v<float>) {
		a -= 2.0f * std::numbers::pi_v<float>;
	}
	return a;
}

float finite(float v)
{
	return std::isfinite(v) ? v : 0.0f;
}

ConnectionManagerConfig manager_config(Role role, const ReplicationConfig& config)
{
	ConnectionManagerConfig c;
	c.role = role;
	c.max_peers = config.max_players;
	// The layer's own wire version: games are told apart by name and version in the join.
	c.protocol_version = 0x4d380001u; // "M8", 1
	c.max_message_bytes = max_replication_message_bytes;
	return c;
}

void write_roster(ByteWriter& w, const std::vector<PlayerInfo>& players)
{
	w.write_u8(static_cast<std::uint8_t>(players.size()));
	for (const auto& p : players) {
		w.write_u8(p.slot);
		w.write_string(p.name);
		w.write_bool(p.local);
	}
}

} // namespace

// ---- Wire --------------------------------------------------------------------------------------------------------

void write_input(ByteWriter& w, const InputCommand& in)
{
	w.write_varuint(in.sequence);
	w.write_i8(stick(in.move_x));
	w.write_i8(stick(in.move_y));
	w.write_i8(stick(in.aim_x));
	w.write_i8(stick(in.aim_y));
	w.write_u16(in.buttons);
}

InputCommand read_input(ByteReader& r)
{
	InputCommand in;
	const std::uint64_t seq = r.read_varuint();
	if (seq > 0xffffffffull) {
		r.fail();
	}
	in.sequence = static_cast<std::uint32_t>(seq);
	in.move_x = unstick(r.read_i8());
	in.move_y = unstick(r.read_i8());
	in.aim_x = unstick(r.read_i8());
	in.aim_y = unstick(r.read_i8());
	in.buttons = r.read_u16();
	return in;
}

void write_snapshot(ByteWriter& w, const Snapshot& s)
{
	w.write_u32(s.tick);
	w.write_u32(s.input_ack);
	w.write_varuint(s.entities.size());
	for (const auto& e : s.entities) {
		w.write_varuint(e.id);
		w.write_u8(e.kind);
		w.write_u8(e.owner);
		w.write_f32(finite(e.x));
		w.write_f32(finite(e.y));
		w.write_f32(finite(e.z));
		w.write_u16(angle_to_u16(e.yaw));
		w.write_u8(e.animation);
		w.write_u16(static_cast<std::uint16_t>(std::clamp(std::lround(finite(e.animation_time) * 1000.0f), 0L, 65535L)));
		w.write_u8(e.health);
		w.write_u8(e.flags);
	}
	w.write_varuint(s.game.size());
	w.write_bytes(s.game);
}

std::optional<Snapshot> read_snapshot(ByteReader& r, std::size_t max_entities)
{
	Snapshot s;
	s.tick = r.read_u32();
	s.input_ack = r.read_u32();
	const std::uint64_t count = r.read_varuint();
	if (!r.ok() || count > max_entities) {
		return std::nullopt;
	}
	s.entities.resize(static_cast<std::size_t>(count));
	for (auto& e : s.entities) {
		const std::uint64_t id = r.read_varuint();
		if (id > 0xffffffffull) {
			return std::nullopt;
		}
		e.id = static_cast<std::uint32_t>(id);
		e.kind = r.read_u8();
		e.owner = r.read_u8();
		e.x = r.read_f32();
		e.y = r.read_f32();
		e.z = r.read_f32();
		e.yaw = u16_to_angle(r.read_u16());
		e.animation = r.read_u8();
		e.animation_time = static_cast<float>(r.read_u16()) / 1000.0f;
		e.health = r.read_u8();
		e.flags = r.read_u8();
		if (!r.ok() || !std::isfinite(e.x) || !std::isfinite(e.y) || !std::isfinite(e.z)) {
			return std::nullopt;
		}
	}
	const std::uint64_t blob = r.read_varuint();
	if (!r.ok() || blob > max_game_blob) {
		return std::nullopt;
	}
	const auto bytes = r.read_bytes(static_cast<std::size_t>(blob));
	if (!r.ok()) {
		return std::nullopt;
	}
	s.game.assign(bytes.begin(), bytes.end());
	return s;
}

// ---- Interpolation -------------------------------------------------------------------------------------------------

EntityState interpolate(const EntityState& a, const EntityState& b, float t)
{
	t = std::clamp(t, 0.0f, 1.0f);
	EntityState out = t < 0.5f ? a : b;
	out.id = b.id;
	out.x = a.x + (b.x - a.x) * t;
	out.y = a.y + (b.y - a.y) * t;
	out.z = a.z + (b.z - a.z) * t;
	constexpr float pi = std::numbers::pi_v<float>;
	float turn = std::fmod(b.yaw - a.yaw, 2 * pi);
	if (turn > pi) {
		turn -= 2 * pi;
	} else if (turn < -pi) {
		turn += 2 * pi;
	}
	out.yaw = a.yaw + turn * t;
	if (a.animation == b.animation && b.animation_time >= a.animation_time) {
		out.animation = b.animation;
		out.animation_time = a.animation_time + (b.animation_time - a.animation_time) * t;
	}
	return out;
}

SnapshotBuffer::SnapshotBuffer(int tick_rate, std::size_t capacity)
	: tick_seconds_(1.0 / std::max(1, tick_rate)), capacity_(std::max<std::size_t>(2, capacity))
{
}

void SnapshotBuffer::clear()
{
	snapshots_.clear();
	offsets_.clear();
	offset_ = 0;
}

void SnapshotBuffer::add(Snapshot snapshot, std::chrono::nanoseconds received)
{
	if (!snapshots_.empty() && snapshot.tick <= snapshots_.back().tick) {
		// Out of order: kept only if it fills a gap.
		const auto at = std::lower_bound(snapshots_.begin(), snapshots_.end(), snapshot.tick,
			[](const Snapshot& s, std::uint32_t tick) { return s.tick < tick; });
		if (at == snapshots_.begin() || (at != snapshots_.end() && at->tick == snapshot.tick)) {
			return;
		}
		snapshots_.insert(at, std::move(snapshot));
	} else {
		const double offset = std::chrono::duration<double>(received).count() - snapshot.tick * tick_seconds_;
		offsets_.push_back(offset);
		if (offsets_.size() > 40) {
			offsets_.pop_front();
		}
		// The earliest arrival of the last two seconds or so: the one least held up on the way.
		offset_ = *std::min_element(offsets_.begin(), offsets_.end());
		snapshots_.push_back(std::move(snapshot));
	}
	while (snapshots_.size() > capacity_) {
		snapshots_.pop_front();
	}
}

double SnapshotBuffer::host_tick(std::chrono::nanoseconds now) const noexcept
{
	return (std::chrono::duration<double>(now).count() - offset_) / tick_seconds_;
}

double SnapshotBuffer::sample_tick(std::chrono::nanoseconds now, std::chrono::nanoseconds delay) const noexcept
{
	return host_tick(now) - std::chrono::duration<double>(delay).count() / tick_seconds_;
}

std::optional<Snapshot> SnapshotBuffer::sample(std::chrono::nanoseconds now, std::chrono::nanoseconds delay) const
{
	if (snapshots_.empty()) {
		return std::nullopt;
	}
	const double tick = sample_tick(now, delay);
	if (tick <= snapshots_.front().tick) {
		return snapshots_.front();
	}
	if (tick >= snapshots_.back().tick) {
		return snapshots_.back();
	}
	const auto next = std::upper_bound(snapshots_.begin(), snapshots_.end(), tick,
		[](double t, const Snapshot& s) { return t < static_cast<double>(s.tick); });
	const Snapshot& b = *next;
	const Snapshot& a = *(next - 1);
	const float t = static_cast<float>((tick - a.tick) / static_cast<double>(b.tick - a.tick));
	Snapshot out;
	out.tick = a.tick;
	out.input_ack = a.input_ack;
	out.game = a.game;
	out.entities.reserve(b.entities.size());
	// Each entity of b meets the first of a with its id, looked up in a's ids sorted (id, then place): a search per
	// entity, not a pass over a, which at max_snapshot_entities was over 100 million comparisons a frame.
	std::vector<std::pair<std::uint32_t, std::uint32_t>> ids(a.entities.size());
	for (std::size_t i = 0; i < a.entities.size(); ++i) {
		ids[i] = {a.entities[i].id, static_cast<std::uint32_t>(i)};
	}
	std::sort(ids.begin(), ids.end());
	for (const auto& eb : b.entities) {
		const auto found = std::lower_bound(ids.begin(), ids.end(), std::pair<std::uint32_t, std::uint32_t>{eb.id, 0});
		out.entities.push_back(found == ids.end() || found->first != eb.id ? eb : interpolate(a.entities[found->second], eb, t));
	}
	return out;
}

// ---- Server --------------------------------------------------------------------------------------------------------

struct ReplicationServer::Slot {
	PlayerInfo info;
	ConnectionId connection; // Null for a local player.
	bool joined = false;
	std::deque<InputCommand> queue;
	InputCommand last{};
	std::uint32_t newest_received = 0;
	std::uint32_t applied = 0;
	std::uint64_t dropped = 0;
};

ReplicationServer::ReplicationServer(ITransport& transport, ReplicationConfig config)
	: config_(std::move(config)), manager_(transport, manager_config(Role::Server, config_))
{
	// Until the game hooks its own, a limit reached is at least written where a console or a log would show it.
	on_warning_ = [](std::string_view warning) {
		std::fprintf(stderr, "%.*s\n", static_cast<int>(warning.size()), warning.data());
	};
	slots_.resize(config_.max_players);
	manager_.register_handler(message_type_join, [this](ConnectionId c, ByteReader& r) { handle_join(c, r); });
	manager_.register_handler(message_type_input, [this](ConnectionId c, ByteReader& r) { handle_input(c, r); });
	manager_.on_peer_disconnected([this](ConnectionId c, const DisconnectInfo&) {
		if (Slot* s = slot_of(c)) {
			free_slot(*s);
		}
	});
}

ReplicationServer::~ReplicationServer()
{
	shutdown();
}

NetError ReplicationServer::listen(std::uint16_t port)
{
	return manager_.listen(port);
}

NetError ReplicationServer::poll(std::chrono::nanoseconds now)
{
	return manager_.poll(now);
}

void ReplicationServer::shutdown() noexcept
{
	manager_.on_peer_disconnected(nullptr);
	manager_.shutdown();
}

ReplicationServer::Slot* ReplicationServer::slot_of(ConnectionId c)
{
	for (auto& s : slots_) {
		if (s && s->connection == c) {
			return s.get();
		}
	}
	return nullptr;
}

void ReplicationServer::free_slot(Slot& slot)
{
	const PlayerInfo info = slot.info;
	const bool joined = slot.joined;
	for (auto& s : slots_) {
		if (s.get() == &slot) {
			s.reset();
		}
	}
	if (joined) {
		if (on_leave_) {
			on_leave_(info);
		}
		send_roster();
	}
}

std::optional<std::uint8_t> ReplicationServer::add_local_player(std::string name)
{
	for (std::size_t i = 0; i < slots_.size(); ++i) {
		if (!slots_[i]) {
			auto s = std::make_unique<Slot>();
			s->info = {static_cast<std::uint8_t>(i), utf8_prefix(name, max_name), true};
			s->joined = true;
			slots_[i] = std::move(s);
			if (on_join_) {
				on_join_(slots_[i]->info);
			}
			send_roster();
			return static_cast<std::uint8_t>(i);
		}
	}
	return std::nullopt;
}

void ReplicationServer::remove_local_player(std::uint8_t slot)
{
	if (slot < slots_.size() && slots_[slot] && slots_[slot]->info.local) {
		free_slot(*slots_[slot]);
	}
}

void ReplicationServer::push_local_input(std::uint8_t slot, const InputCommand& input)
{
	if (slot >= slots_.size() || !slots_[slot] || !slots_[slot]->info.local) {
		return;
	}
	Slot& s = *slots_[slot];
	InputCommand in = input;
	in.sequence = ++s.newest_received;
	s.queue.push_back(in);
	while (s.queue.size() > config_.max_queued_inputs) {
		s.queue.pop_front();
		++s.dropped;
	}
}

InputCommand ReplicationServer::next_input(std::uint8_t slot)
{
	if (slot >= slots_.size() || !slots_[slot]) {
		return {};
	}
	Slot& s = *slots_[slot];
	if (!s.queue.empty()) {
		s.last = s.queue.front();
		s.queue.pop_front();
		s.applied = s.last.sequence;
	}
	return s.last;
}

void ReplicationServer::handle_join(ConnectionId c, ByteReader& r)
{
	const std::string game = r.read_string(max_game_name);
	const std::uint32_t version = r.read_u32();
	std::string name = r.read_string(max_name);
	if (!r.fully_consumed()) {
		return; // The manager closes it as malformed.
	}
	if (slot_of(c)) {
		manager_.disconnect(c, CloseReason::ProtocolViolation, "joined twice");
		return;
	}
	if (game != config_.game || version != config_.game_version) {
		manager_.disconnect(c, CloseReason::ProtocolMismatch, "a different game or version");
		return;
	}
	const auto free = std::find_if(slots_.begin(), slots_.end(), [](const auto& s) { return !s; });
	if (free == slots_.end()) {
		manager_.disconnect(c, CloseReason::ServerFull, "every player slot is taken");
		return;
	}
	auto s = std::make_unique<Slot>();
	const auto index = static_cast<std::uint8_t>(free - slots_.begin());
	if (name.empty()) {
		name = "Player " + std::to_string(index + 1);
	}
	s->info = {index, std::move(name), false};
	s->connection = c;
	s->joined = true;
	*free = std::move(s);

	ByteWriter w;
	w.write_u8(index);
	w.write_u8(config_.max_players);
	w.write_u16(static_cast<std::uint16_t>(config_.tick_rate));
	w.write_u16(static_cast<std::uint16_t>(config_.snapshot_rate));
	manager_.send(c, message_type_welcome, w.bytes(), Delivery::Reliable);
	if (on_join_) {
		on_join_(slots_[index]->info);
	}
	send_roster();
}

void ReplicationServer::handle_input(ConnectionId c, ByteReader& r)
{
	const std::uint8_t count = r.read_u8();
	if (count == 0 || count > max_inputs_per_message) {
		r.fail();
		return;
	}
	InputCommand inputs[max_inputs_per_message];
	for (std::uint8_t i = 0; i < count; ++i) {
		inputs[i] = read_input(r);
	}
	if (!r.fully_consumed()) {
		return;
	}
	Slot* s = slot_of(c);
	if (!s) {
		return; // Input before the join was handled: ignored.
	}
	// Oldest first, each new one once.
	std::sort(inputs, inputs + count, [](const InputCommand& a, const InputCommand& b) { return a.sequence < b.sequence; });
	for (std::uint8_t i = 0; i < count; ++i) {
		if (inputs[i].sequence <= s->newest_received) {
			continue;
		}
		if (s->newest_received != 0 && inputs[i].sequence > s->newest_received + 1) {
			s->dropped += inputs[i].sequence - s->newest_received - 1; // Lost beyond the redundancy.
		}
		s->newest_received = inputs[i].sequence;
		s->queue.push_back(inputs[i]);
	}
	while (s->queue.size() > config_.max_queued_inputs) {
		s->queue.pop_front();
		++s->dropped;
	}
}

void ReplicationServer::refuse_snapshot(const std::string& why)
{
	++snapshots_refused_;
	if (!warned_ && on_warning_) {
		on_warning_(why);
	}
	warned_ = true;
}

NetError ReplicationServer::send_snapshot(const Snapshot& snapshot)
{
	// The client's limit is the host's: what is refused here is never sent, so no client sees it as malformed.
	if (snapshot.entities.size() > max_snapshot_entities) {
		refuse_snapshot("Replication: a snapshot of " + std::to_string(snapshot.entities.size()) +
			" entities was not sent: at most " + std::to_string(max_snapshot_entities) + " in one snapshot");
		return NetError::MessageTooLarge;
	}
	if (snapshot.game.size() > max_game_blob) {
		refuse_snapshot("Replication: a snapshot with " + std::to_string(snapshot.game.size()) +
			" bytes of game state was not sent: at most " + std::to_string(max_game_blob));
		return NetError::MessageTooLarge;
	}
	// Encoded once; each client's copy differs only in its input ack, the second u32 of the header.
	ByteWriter body(max_snapshot_bytes);
	write_snapshot(body, snapshot);
	if (!body.ok()) {
		refuse_snapshot("Replication: a snapshot of " + std::to_string(snapshot.entities.size()) + " entities and " +
			std::to_string(snapshot.game.size()) + " bytes of game state was not sent: over " +
			std::to_string(max_snapshot_bytes) + " bytes in one message");
		return NetError::MessageTooLarge;
	}
	const auto rest = body.bytes().subspan(8);
	NetError first = NetError::None;
	bool limited = false;
	ByteWriter w(max_snapshot_bytes);
	for (auto& s : slots_) {
		if (!s || s->info.local || !s->joined) {
			continue;
		}
		w.clear();
		w.write_u32(snapshot.tick);
		w.write_u32(s->applied);
		w.write_bytes(rest);
		if (!w.ok()) {
			return NetError::MessageTooLarge;
		}
		const NetError e = manager_.send(s->connection, message_type_snapshot, w.bytes(), Delivery::Unreliable);
		if (first == NetError::None) {
			first = e;
		}
		// The transport's own limits (its message size; over GNS its send rate and buffer, reached first on a real
		// network): this player did not get the snapshot.
		if ((e == NetError::MessageTooLarge || e == NetError::SendFailed) && !limited) {
			limited = true;
			if (!warned_ && on_warning_) {
				on_warning_("Replication: a snapshot of " + std::to_string(snapshot.entities.size()) + " entities (" +
					std::to_string(w.size() + sizeof(MessageType)) + " bytes) could not be sent to player " +
					std::to_string(s->info.slot) + ": " + to_string(e) + " (the transport's limit)");
			}
			warned_ = true;
		}
	}
	// Warned again only after a snapshot went out whole.
	if (!limited) {
		warned_ = false;
	}
	return first;
}

NetError ReplicationServer::send(std::uint8_t slot, MessageType type, std::span<const std::byte> payload, Delivery delivery)
{
	if (type < first_game_message_type) {
		return NetError::InvalidArgument;
	}
	if (slot >= slots_.size() || !slots_[slot] || slots_[slot]->info.local) {
		return NetError::InvalidConnection;
	}
	return manager_.send(slots_[slot]->connection, type, payload, delivery);
}

NetError ReplicationServer::broadcast(MessageType type, std::span<const std::byte> payload, Delivery delivery)
{
	if (type < first_game_message_type) {
		return NetError::InvalidArgument;
	}
	NetError first = NetError::None;
	for (auto& s : slots_) {
		if (s && !s->info.local && s->joined) {
			const NetError e = manager_.send(s->connection, type, payload, delivery);
			if (first == NetError::None) {
				first = e;
			}
		}
	}
	return first;
}

NetError ReplicationServer::register_handler(MessageType type, std::function<void(std::uint8_t, ByteReader&)> handler)
{
	if (type < first_game_message_type || !handler) {
		return NetError::InvalidArgument;
	}
	return manager_.register_handler(type, [this, handler = std::move(handler)](ConnectionId c, ByteReader& r) {
		if (Slot* s = slot_of(c)) {
			handler(s->info.slot, r);
		} else {
			// A game message from a connection that has not joined: read nothing, which the manager rejects.
			r.fail();
		}
	});
}

NetError ReplicationServer::kick(std::uint8_t slot, std::string_view why)
{
	if (slot >= slots_.size() || !slots_[slot]) {
		return NetError::InvalidConnection;
	}
	if (slots_[slot]->info.local) {
		remove_local_player(slot);
		return NetError::None;
	}
	return manager_.disconnect(slots_[slot]->connection, CloseReason::Kicked, why);
}

std::vector<PlayerInfo> ReplicationServer::players() const
{
	std::vector<PlayerInfo> out;
	for (const auto& s : slots_) {
		if (s && s->joined) {
			out.push_back(s->info);
		}
	}
	return out;
}

std::size_t ReplicationServer::player_count() const noexcept
{
	return static_cast<std::size_t>(std::count_if(slots_.begin(), slots_.end(), [](const auto& s) { return s && s->joined; }));
}

std::uint64_t ReplicationServer::inputs_dropped(std::uint8_t slot) const noexcept
{
	return slot < slots_.size() && slots_[slot] ? slots_[slot]->dropped : 0;
}

int ReplicationServer::ping_ms(std::uint8_t slot) const
{
	if (slot >= slots_.size() || !slots_[slot] || slots_[slot]->info.local) {
		return -1;
	}
	const auto stats = manager_.transport_stats(slots_[slot]->connection);
	return stats.ok() ? stats.value().ping_ms : -1;
}

void ReplicationServer::send_roster()
{
	ByteWriter w;
	write_roster(w, players());
	for (auto& s : slots_) {
		if (s && !s->info.local && s->joined) {
			manager_.send(s->connection, message_type_roster, w.bytes(), Delivery::Reliable);
		}
	}
}

// ---- Client --------------------------------------------------------------------------------------------------------

ReplicationClient::ReplicationClient(ITransport& transport, ReplicationConfig config, std::string name)
	: config_(std::move(config)), name_(std::move(name)),
	  manager_(transport, manager_config(Role::Client, config_)), snapshots_(config_.tick_rate)
{
	manager_.on_peer_ready([this](ConnectionId c) {
		host_ = c;
		ByteWriter w;
		w.write_string(config_.game);
		w.write_u32(config_.game_version);
		w.write_string(utf8_prefix(name_, max_name));
		manager_.send(c, message_type_join, w.bytes(), Delivery::Reliable);
	});
	manager_.on_peer_disconnected([this](ConnectionId, const DisconnectInfo& info) {
		disconnect_ = info;
		state_ = State::Disconnected;
		host_ = {};
	});
	manager_.register_handler(message_type_welcome, [this](ConnectionId, ByteReader& r) {
		const std::uint8_t slot = r.read_u8();
		const std::uint8_t max_players = r.read_u8();
		const std::uint16_t tick_rate = r.read_u16();
		const std::uint16_t snapshot_rate = r.read_u16();
		if (!r.fully_consumed() || slot >= max_players || tick_rate == 0 || snapshot_rate == 0) {
			r.fail();
			return;
		}
		slot_ = slot;
		config_.max_players = max_players;
		config_.tick_rate = tick_rate;
		config_.snapshot_rate = snapshot_rate;
		snapshots_ = SnapshotBuffer(tick_rate);
		state_ = State::Joined;
	});
	manager_.register_handler(message_type_roster, [this](ConnectionId, ByteReader& r) {
		const std::uint8_t count = r.read_u8();
		std::vector<PlayerInfo> roster;
		for (std::uint8_t i = 0; i < count && r.ok(); ++i) {
			PlayerInfo p;
			p.slot = r.read_u8();
			p.name = r.read_string(max_name);
			p.local = r.read_bool();
			roster.push_back(std::move(p));
		}
		if (!r.fully_consumed() || count > 64) {
			r.fail();
			return;
		}
		roster_ = std::move(roster);
		if (on_roster_) {
			on_roster_(roster_);
		}
	});
	manager_.register_handler(message_type_snapshot, [this](ConnectionId, ByteReader& r) {
		auto s = read_snapshot(r);
		if (!s || !r.fully_consumed()) {
			r.fail();
			return;
		}
		if (s->input_ack > input_ack_) {
			input_ack_ = s->input_ack;
			while (!sent_.empty() && sent_.front().sequence <= input_ack_) {
				sent_.pop_front();
			}
		}
		snapshots_.add(std::move(*s), now_);
	});
}

ReplicationClient::~ReplicationClient()
{
	disconnect();
}

NetError ReplicationClient::connect(std::string_view address)
{
	if (state_ == State::Connecting || state_ == State::Joined) {
		return NetError::InvalidState;
	}
	auto c = manager_.connect(address);
	if (!c) {
		return c.error();
	}
	state_ = State::Connecting;
	disconnect_ = {};
	slot_ = no_player;
	roster_.clear();
	sent_.clear();
	next_sequence_ = 1;
	input_ack_ = 0;
	snapshots_.clear();
	return NetError::None;
}

NetError ReplicationClient::poll(std::chrono::nanoseconds now)
{
	now_ = now;
	return manager_.poll(now);
}

void ReplicationClient::disconnect() noexcept
{
	if (state_ == State::Connecting || state_ == State::Joined) {
		for (const auto& p : manager_.peers()) {
			(void)manager_.disconnect(p.connection, CloseReason::Normal, "left");
		}
		disconnect_ = {CloseReason::Normal, static_cast<std::int32_t>(CloseReason::Normal), "left", true};
		state_ = State::Disconnected;
		host_ = {};
	}
}

NetError ReplicationClient::send_input(InputCommand input)
{
	if (state_ != State::Joined) {
		return NetError::InvalidState;
	}
	input.sequence = next_sequence_++;
	sent_.push_back(input);
	// Keep a bounded history: what the host has surely missed by now is of no use to it.
	while (sent_.size() > 64) {
		sent_.pop_front();
	}
	const std::size_t n = std::min({sent_.size(), std::max<std::size_t>(1, config_.input_redundancy), max_inputs_per_message});
	ByteWriter w;
	w.write_u8(static_cast<std::uint8_t>(n));
	for (std::size_t i = sent_.size() - n; i < sent_.size(); ++i) {
		write_input(w, sent_[i]);
	}
	return manager_.send(host_, message_type_input, w.bytes(), Delivery::Unreliable);
}

std::vector<InputCommand> ReplicationClient::unacknowledged_inputs() const
{
	return {sent_.begin(), sent_.end()};
}

NetError ReplicationClient::send(MessageType type, std::span<const std::byte> payload, Delivery delivery)
{
	if (type < first_game_message_type) {
		return NetError::InvalidArgument;
	}
	if (state_ != State::Joined) {
		return NetError::InvalidState;
	}
	return manager_.send(host_, type, payload, delivery);
}

NetError ReplicationClient::register_handler(MessageType type, std::function<void(ByteReader&)> handler)
{
	if (type < first_game_message_type || !handler) {
		return NetError::InvalidArgument;
	}
	return manager_.register_handler(type, [handler = std::move(handler)](ConnectionId, ByteReader& r) { handler(r); });
}

int ReplicationClient::ping_ms() const
{
	if (host_.is_null()) {
		return -1;
	}
	const auto stats = manager_.transport_stats(host_);
	return stats.ok() ? stats.value().ping_ms : -1;
}

} // namespace engine::net
