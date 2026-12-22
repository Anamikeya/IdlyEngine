// Replication (Milestone 8, slice 3) over the in-process loopback: the wire formats, interpolation, player slots,
// joins and leaves, inputs through loss, acknowledgements, game messages, and the LAN beacon's format and socket.

#include "engine/net/lan_beacon.h"
#include "engine/net/loopback_transport.h"
#include "engine/net/replication.h"
#include "engine/test/test.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace engine::net;
using namespace std::chrono_literals;

namespace {

constexpr std::uint16_t port = 9;
constexpr MessageType ping = first_game_message_type;

ReplicationConfig game_config()
{
	ReplicationConfig c;
	c.game = "test game";
	c.game_version = 3;
	return c;
}

// A host with its own local player, and clients joining over one loopback network, on a stepped clock.
struct World {
	LoopbackNetwork net;
	LoopbackTransport host_transport;
	ReplicationServer host;
	std::vector<std::unique_ptr<LoopbackTransport>> transports;
	std::vector<std::unique_ptr<ReplicationClient>> clients;
	std::chrono::nanoseconds now{0};

	explicit World(LoopbackConfig loop = {}, ReplicationConfig config = game_config())
		: net(loop), host_transport(net), host(host_transport, config)
	{
		ENGINE_REQUIRE(host.listen(port) == NetError::None);
	}

	ReplicationClient& add_client(std::string name, ReplicationConfig config = game_config())
	{
		transports.push_back(std::make_unique<LoopbackTransport>(net));
		clients.push_back(std::make_unique<ReplicationClient>(*transports.back(), config, std::move(name)));
		ENGINE_REQUIRE(clients.back()->connect("loopback:" + std::to_string(port)) == NetError::None);
		return *clients.back();
	}

	void step(int times = 1)
	{
		for (int i = 0; i < times; ++i) {
			now += 10ms;
			host.poll(now);
			for (auto& c : clients) {
				c->poll(now);
			}
		}
	}
};

Snapshot sample_snapshot()
{
	Snapshot s;
	s.tick = 1234;
	s.input_ack = 77;
	s.entities.push_back({1, 2, 0, 1.5f, -2.25f, 30.0f, 0.5f, 4, 1.25f, 90, 3});
	s.entities.push_back({300000, 1, no_player, -100.0f, 0.0f, 7.0f, -3.0f, 0, 0.0f, 255, 0});
	s.game = {std::byte{1}, std::byte{2}, std::byte{3}};
	return s;
}

} // namespace

ENGINE_TEST(replication_input_round_trip_quantizes_sticks)
{
	InputCommand in{42, 1.0f, -0.5f, 0.25f, -1.0f, 0xbeef};
	ByteWriter w;
	write_input(w, in);
	ByteReader r(w.bytes());
	const InputCommand out = read_input(r);
	ENGINE_REQUIRE(r.fully_consumed());
	ENGINE_CHECK_EQ(out.sequence, 42u);
	ENGINE_CHECK_NEAR(out.move_x, 1.0f, 1e-6f);
	ENGINE_CHECK_NEAR(out.move_y, -0.5f, 1.0f / 127);
	ENGINE_CHECK_NEAR(out.aim_x, 0.25f, 1.0f / 127);
	ENGINE_CHECK_NEAR(out.aim_y, -1.0f, 1e-6f);
	ENGINE_CHECK_EQ(out.buttons, std::uint16_t{0xbeef});
	// Out of range and NaN sticks are clamped, not sent as garbage.
	ByteWriter w2;
	write_input(w2, {1, 5.0f, std::nanf(""), -9.0f, 0.0f, 0});
	ByteReader r2(w2.bytes());
	const InputCommand clamped = read_input(r2);
	ENGINE_CHECK_NEAR(clamped.move_x, 1.0f, 1e-6f);
	ENGINE_CHECK_NEAR(clamped.move_y, 0.0f, 1e-6f);
	ENGINE_CHECK_NEAR(clamped.aim_x, -1.0f, 1e-6f);
}

ENGINE_TEST(replication_snapshot_round_trip)
{
	const Snapshot in = sample_snapshot();
	ByteWriter w;
	write_snapshot(w, in);
	ByteReader r(w.bytes());
	const auto out = read_snapshot(r);
	ENGINE_REQUIRE(out.has_value());
	ENGINE_REQUIRE(r.fully_consumed());
	ENGINE_CHECK_EQ(out->tick, 1234u);
	ENGINE_CHECK_EQ(out->input_ack, 77u);
	ENGINE_REQUIRE(out->entities.size() == 2);
	const EntityState& a = out->entities[0];
	ENGINE_CHECK_EQ(a.id, 1u);
	ENGINE_CHECK_EQ(a.kind, std::uint8_t{2});
	ENGINE_CHECK_EQ(a.owner, std::uint8_t{0});
	ENGINE_CHECK_EQ(a.x, 1.5f);
	ENGINE_CHECK_EQ(a.y, -2.25f);
	ENGINE_CHECK_EQ(a.z, 30.0f);
	ENGINE_CHECK_NEAR(a.yaw, 0.5f, 1e-4f);
	ENGINE_CHECK_EQ(a.animation, std::uint8_t{4});
	ENGINE_CHECK_NEAR(a.animation_time, 1.25f, 1e-3f);
	ENGINE_CHECK_EQ(a.health, std::uint8_t{90});
	ENGINE_CHECK_EQ(a.flags, std::uint8_t{3});
	ENGINE_CHECK_EQ(out->entities[1].id, 300000u);
	ENGINE_CHECK_NEAR(out->entities[1].yaw, -3.0f, 1e-4f);
	ENGINE_CHECK(out->game == in.game);
}

ENGINE_TEST(replication_rejects_malformed_snapshots)
{
	ByteWriter w;
	write_snapshot(w, sample_snapshot());
	const auto bytes = w.bytes();
	// Every truncation fails.
	for (std::size_t n = 0; n < bytes.size(); ++n) {
		ByteReader r(bytes.first(n));
		const auto s = read_snapshot(r);
		ENGINE_CHECK(!s.has_value() || !r.fully_consumed());
	}
	// An entity count beyond the limit fails before anything is allocated.
	ByteWriter big;
	big.write_u32(1);
	big.write_u32(0);
	big.write_varuint(1u << 30);
	ByteReader rb(big.bytes());
	ENGINE_CHECK(!read_snapshot(rb).has_value());
	// A NaN position fails.
	Snapshot nan = sample_snapshot();
	ByteWriter wn;
	write_snapshot(wn, nan);
	auto raw = std::move(wn).take();
	// Entity 0's x sits after tick, ack, count, id, kind, owner: 4 + 4 + 1 + 1 + 1 + 1 bytes.
	const float qnan = std::nanf("");
	std::memcpy(raw.data() + 12, &qnan, 4);
	ByteReader rn(raw);
	ENGINE_CHECK(!read_snapshot(rn).has_value());
}

// LIMITS.md issue 10: the client used to decode at most 1,024 entities while the host sent up to about 11,000, so a
// host with more disconnected every client. Both now use max_snapshot_entities.
ENGINE_TEST(replication_more_than_1024_entities_reach_clients_over_loopback)
{
	World world;
	auto& ana = world.add_client("Ana");
	auto& ben = world.add_client("Ben");
	world.step(5);
	ENGINE_REQUIRE(ana.state() == ReplicationClient::State::Joined);
	ENGINE_REQUIRE(ben.state() == ReplicationClient::State::Joined);
	std::vector<std::string> warnings;
	world.host.on_warning([&](std::string_view w) { warnings.emplace_back(w); });

	for (const std::size_t count : {std::size_t{1025}, std::size_t{5000}, max_snapshot_entities}) {
		Snapshot s;
		s.tick = static_cast<std::uint32_t>(count);
		for (std::size_t i = 0; i < count; ++i) {
			// Distinct ids from 1, as a game numbers its entities: at the limit most take two bytes.
			const auto id = static_cast<std::uint32_t>(i + 1);
			s.entities.push_back({id, 1, no_player, float(i), 0.5f, -float(i) / 4, 0.25f, 2, 0.5f, 100, 0});
		}
		ENGINE_REQUIRE(world.host.send_snapshot(s) == NetError::None);
		world.step(3);
		for (ReplicationClient* client : {&ana, &ben}) {
			ENGINE_REQUIRE(client->state() == ReplicationClient::State::Joined);
			const Snapshot* got = client->snapshots().latest();
			ENGINE_REQUIRE(got != nullptr);
			ENGINE_CHECK_EQ(got->tick, s.tick);
			ENGINE_REQUIRE(got->entities.size() == count);
			const EntityState last = got->entities.back();
			ENGINE_CHECK_EQ(last.id, s.entities.back().id);
			ENGINE_CHECK_EQ(last.x, s.entities.back().x);
		}
	}
	ENGINE_CHECK(warnings.empty());
	ENGINE_CHECK_EQ(world.host.snapshots_refused(), std::uint64_t{0});
	ENGINE_CHECK_EQ(max_snapshot_entities, std::size_t{11396});
}

ENGINE_TEST(replication_host_refuses_and_warns_about_a_snapshot_clients_cannot_take)
{
	World world;
	auto& ana = world.add_client("Ana");
	world.step(5);
	ENGINE_REQUIRE(ana.state() == ReplicationClient::State::Joined);
	std::vector<std::string> warnings;
	world.host.on_warning([&](std::string_view w) { warnings.emplace_back(w); });

	Snapshot fine;
	fine.tick = 1;
	fine.entities.resize(10);
	ENGINE_REQUIRE(world.host.send_snapshot(fine) == NetError::None);
	world.step(2);

	// One entity over the limit: nothing is sent, the host is told once while it keeps trying.
	Snapshot over;
	over.tick = 2;
	over.entities.resize(max_snapshot_entities + 1);
	ENGINE_CHECK(world.host.send_snapshot(over) == NetError::MessageTooLarge);
	ENGINE_CHECK(world.host.send_snapshot(over) == NetError::MessageTooLarge);
	ENGINE_REQUIRE(warnings.size() == 1);
	ENGINE_CHECK(warnings[0].find("11397 entities") != std::string::npos);
	ENGINE_CHECK(warnings[0].find("at most 11396") != std::string::npos);
	// Within the count but not within a message: large ids take five bytes each.
	Snapshot wide;
	wide.tick = 3;
	wide.entities.resize(max_snapshot_entities);
	for (auto& e : wide.entities) e.id = 0xfffffff0u;
	ENGINE_CHECK(world.host.send_snapshot(wide) == NetError::MessageTooLarge);
	// A game blob over 16 KiB, which the client refuses.
	Snapshot blob;
	blob.tick = 4;
	blob.game.resize(16 * 1024 + 1);
	ENGINE_CHECK(world.host.send_snapshot(blob) == NetError::MessageTooLarge);
	ENGINE_CHECK_EQ(world.host.snapshots_refused(), std::uint64_t{4});
	ENGINE_CHECK_EQ(warnings.size(), std::size_t{1});
	world.step(3);
	ENGINE_REQUIRE(ana.state() == ReplicationClient::State::Joined);
	const Snapshot* got = ana.snapshots().latest();
	ENGINE_REQUIRE(got != nullptr);
	ENGINE_CHECK_EQ(got->tick, 1u);

	// A snapshot sent again; the next refusal warns again.
	fine.tick = 5;
	ENGINE_REQUIRE(world.host.send_snapshot(fine) == NetError::None);
	ENGINE_CHECK(world.host.send_snapshot(blob) == NetError::MessageTooLarge);
	ENGINE_REQUIRE(warnings.size() == 2);
	ENGINE_CHECK(warnings[1].find("16385 bytes of game state") != std::string::npos);
	world.step(3);
	ENGINE_CHECK(ana.state() == ReplicationClient::State::Joined);
	const Snapshot* latest = ana.snapshots().latest();
	ENGINE_REQUIRE(latest != nullptr);
	ENGINE_CHECK_EQ(latest->tick, 5u);
}

// Review of F4: what the host may send, the transport may still refuse (its message size here; over GNS its send rate
// and buffer). The host is warned once, and again only after a snapshot reached every player.
ENGINE_TEST(replication_host_warns_when_the_transport_cannot_send_a_snapshot)
{
	LoopbackConfig loop;
	loop.max_message_size = 64 * 1024;
	World world(loop);
	auto& ana = world.add_client("Ana");
	world.step(5);
	ENGINE_REQUIRE(ana.state() == ReplicationClient::State::Joined);
	std::vector<std::string> warnings;
	world.host.on_warning([&](std::string_view w) { warnings.emplace_back(w); });

	Snapshot big; // About 115 KB: within the layer's limits, over this transport's.
	big.tick = 1;
	for (std::uint32_t i = 0; i < 5000; ++i) {
		big.entities.push_back({i + 1, 1, no_player, float(i), 0, 0, 0, 0, 0, 100, 0});
	}
	ENGINE_CHECK(world.host.send_snapshot(big) == NetError::MessageTooLarge);
	ENGINE_CHECK(world.host.send_snapshot(big) == NetError::MessageTooLarge);
	ENGINE_REQUIRE(warnings.size() == 1);
	ENGINE_CHECK(warnings[0].find("5000 entities") != std::string::npos);
	ENGINE_CHECK(warnings[0].find("could not be sent to player") != std::string::npos);
	ENGINE_CHECK_EQ(world.host.snapshots_refused(), std::uint64_t{0}); // Not refused by the host: lost on the way.

	Snapshot fine;
	fine.tick = 2;
	fine.entities.resize(10);
	ENGINE_REQUIRE(world.host.send_snapshot(fine) == NetError::None);
	ENGINE_CHECK(world.host.send_snapshot(big) == NetError::MessageTooLarge);
	ENGINE_CHECK_EQ(warnings.size(), std::size_t{2});
	world.step(3);
	ENGINE_CHECK(ana.state() == ReplicationClient::State::Joined);
	const Snapshot* got = ana.snapshots().latest();
	ENGINE_REQUIRE(got != nullptr);
	ENGINE_CHECK_EQ(got->tick, 2u);
}

// Review of F4: a client interpolates every frame; at max_snapshot_entities each entity of the newer snapshot must
// still meet its own in the older one, in whatever order they come, and the first of a repeated id.
ENGINE_TEST(replication_snapshot_buffer_samples_max_snapshot_entities_by_id)
{
	SnapshotBuffer buffer(30);
	const std::size_t count = max_snapshot_entities;
	Snapshot a, b;
	a.tick = 0;
	b.tick = 3;
	for (std::size_t i = 0; i < count; ++i) {
		const auto id = static_cast<std::uint32_t>(i + 1);
		a.entities.push_back({id, 0, 0, float(i), 0, 0, 0, 0, 0, 0, 0});
		// b lists them backwards and moves each by 3 m along x.
		const auto back = static_cast<std::uint32_t>(count - i);
		b.entities.push_back({back, 0, 0, float(back - 1) + 3.0f, 0, 0, 0, 0, 0, 0, 0});
	}
	a.entities.push_back({1, 0, 0, 1000.0f, 0, 0, 0, 0, 0, 0, 0}); // A repeated id: the first one counts.
	b.entities.push_back({999999, 0, 0, 50.0f, 0, 0, 0, 0, 0, 0, 0}); // New in b: taken as it is.
	const auto arrival = [](int tick) {
		return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(tick / 30.0));
	};
	buffer.add(a, arrival(0));
	buffer.add(b, arrival(3));
	const auto mid = buffer.sample(arrival(3), 50ms); // Tick 1.5: halfway.
	ENGINE_REQUIRE(mid.has_value());
	ENGINE_REQUIRE(mid->entities.size() == count + 1);
	bool all = true;
	for (std::size_t i = 0; i < count; ++i) {
		const EntityState& e = mid->entities[i];
		all = all && e.id == count - i && std::abs(e.x - (float(e.id - 1) + 1.5f)) < 1e-3f;
	}
	ENGINE_CHECK(all);
	ENGINE_CHECK_NEAR(mid->entities.back().x, 50.0f, 1e-6f);
	ENGINE_CHECK_NEAR(mid->entities[count - 1].x, 1.5f, 1e-3f); // Id 1, from its first place in a.
}

ENGINE_TEST(replication_interpolates_entities_the_short_way_round)
{
	const float pi = std::numbers::pi_v<float>;
	EntityState a{7, 0, 0, 0.0f, 0.0f, 0.0f, pi - 0.1f, 1, 0.2f, 100, 0};
	EntityState b{7, 0, 0, 2.0f, 4.0f, -2.0f, -pi + 0.1f, 1, 0.4f, 50, 0};
	const EntityState m = interpolate(a, b, 0.5f);
	ENGINE_CHECK_NEAR(m.x, 1.0f, 1e-6f);
	ENGINE_CHECK_NEAR(m.y, 2.0f, 1e-6f);
	ENGINE_CHECK_NEAR(m.z, -1.0f, 1e-6f);
	// Across +-pi: through pi, not through 0.
	ENGINE_CHECK_NEAR(std::abs(m.yaw), pi, 1e-4f);
	ENGINE_CHECK_NEAR(m.animation_time, 0.3f, 1e-6f);
	ENGINE_CHECK_EQ(m.health, std::uint8_t{50});
	// A clip that restarted takes the new one's time.
	b.animation_time = 0.05f;
	ENGINE_CHECK_NEAR(interpolate(a, b, 0.25f).animation_time, a.animation_time, 1e-6f);
}

ENGINE_TEST(replication_snapshot_buffer_samples_behind_the_host)
{
	SnapshotBuffer buffer(30);
	const auto at = [](int tick) {
		Snapshot s;
		s.tick = static_cast<std::uint32_t>(tick);
		s.entities.push_back({1, 0, 0, static_cast<float>(tick), 0, 0, 0, 0, 0, 0, 0});
		return s;
	};
	// Snapshots every 3 ticks (10 per second at 30 ticks), arriving 50 ms after they were taken.
	const auto arrival = [](int tick) {
		return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(tick / 30.0 + 0.05));
	};
	for (int tick : {0, 3, 9, 12}) {
		buffer.add(at(tick), arrival(tick));
	}
	buffer.add(at(6), arrival(6) + 40ms);  // Late, but fills the gap.
	buffer.add(at(3), arrival(3) + 200ms); // Repeated: ignored.
	ENGINE_CHECK_EQ(buffer.latest()->tick, 12u);
	// At tick 12's arrival the host is at tick 12; 100 ms (3 ticks) behind is tick 9.
	ENGINE_CHECK_NEAR(buffer.host_tick(arrival(12)), 12.0, 1e-6);
	const auto behind = buffer.sample(arrival(12), 100ms);
	ENGINE_REQUIRE(behind.has_value());
	ENGINE_CHECK_NEAR(behind->entities.at(0).x, 9.0f, 1e-3f);
	// Between snapshots: tick 7.5 of 6 and 9.
	const auto between = buffer.sample(arrival(12) - 50ms, 100ms);
	ENGINE_CHECK_NEAR(between->entities.at(0).x, 7.5f, 1e-3f);
	// Past the newest it holds the newest.
	ENGINE_CHECK_NEAR(buffer.sample(arrival(12) + 1s, 100ms)->entities.at(0).x, 12.0f, 1e-6f);
}

ENGINE_TEST(replication_players_take_slots_and_a_fifth_is_turned_away)
{
	World world;
	std::vector<PlayerInfo> joined, left;
	world.host.on_join([&](const PlayerInfo& p) { joined.push_back(p); });
	world.host.on_leave([&](const PlayerInfo& p) { left.push_back(p); });
	const auto host_slot = world.host.add_local_player("Host");
	ENGINE_REQUIRE(host_slot.has_value());
	ENGINE_CHECK_EQ(*host_slot, std::uint8_t{0});

	auto& ana = world.add_client("Ana");
	auto& ben = world.add_client("Ben");
	auto& cat = world.add_client("Cat");
	world.step(5);
	ENGINE_CHECK(ana.state() == ReplicationClient::State::Joined);
	ENGINE_CHECK(ben.state() == ReplicationClient::State::Joined);
	ENGINE_CHECK(cat.state() == ReplicationClient::State::Joined);
	ENGINE_CHECK_EQ(world.host.player_count(), std::size_t{4});
	ENGINE_CHECK_EQ(ana.slot() + ben.slot() + cat.slot(), 1 + 2 + 3);
	ENGINE_CHECK_EQ(joined.size(), std::size_t{4});
	// Everyone has the same roster.
	ENGINE_REQUIRE(cat.roster().size() == 4);
	ENGINE_CHECK(ana.roster() == cat.roster());
	ENGINE_CHECK_EQ(cat.roster().at(0).name, std::string("Host"));
	ENGINE_CHECK(cat.roster().at(0).local);

	auto& dan = world.add_client("Dan");
	world.step(5);
	ENGINE_CHECK(dan.state() == ReplicationClient::State::Disconnected);
	ENGINE_CHECK(dan.disconnect_info().reason == CloseReason::ServerFull);

	// Ben leaves; his slot frees and a late joiner takes it.
	const std::uint8_t ben_slot = ben.slot();
	ben.disconnect();
	world.step(5);
	ENGINE_REQUIRE(left.size() == 1);
	ENGINE_CHECK_EQ(left[0].name, std::string("Ben"));
	ENGINE_CHECK_EQ(ana.roster().size(), std::size_t{3});
	auto& eve = world.add_client("Eve");
	world.step(5);
	ENGINE_CHECK(eve.state() == ReplicationClient::State::Joined);
	ENGINE_CHECK_EQ(eve.slot(), ben_slot);
	ENGINE_CHECK_EQ(ana.roster().size(), std::size_t{4});
}

ENGINE_TEST(replication_turns_away_another_game_or_version)
{
	World world;
	ReplicationConfig other = game_config();
	other.game_version = 4;
	auto& old = world.add_client("Old", other);
	ReplicationConfig different = game_config();
	different.game = "another game";
	auto& stranger = world.add_client("Stranger", different);
	world.step(5);
	ENGINE_CHECK(old.state() == ReplicationClient::State::Disconnected);
	ENGINE_CHECK(old.disconnect_info().reason == CloseReason::ProtocolMismatch);
	ENGINE_CHECK(stranger.disconnect_info().reason == CloseReason::ProtocolMismatch);
	ENGINE_CHECK_EQ(world.host.player_count(), std::size_t{0});
}

ENGINE_TEST(replication_inputs_survive_loss_in_order_and_are_acknowledged)
{
	LoopbackConfig lossy;
	lossy.unreliable_loss = 0.3;
	World world(lossy);
	auto& client = world.add_client("Ana");
	world.step(5);
	ENGINE_REQUIRE(client.state() == ReplicationClient::State::Joined);
	const std::uint8_t slot = client.slot();

	std::vector<std::uint32_t> applied;
	for (int tick = 0; tick < 300; ++tick) {
		InputCommand in;
		in.move_x = static_cast<float>(tick % 10) / 10.0f;
		ENGINE_REQUIRE(client.send_input(in) == NetError::None);
		world.step();
		const InputCommand next = world.host.next_input(slot);
		if (applied.empty() || next.sequence != applied.back()) {
			applied.push_back(next.sequence);
		}
		if (tick % 2 == 0) {
			Snapshot s;
			s.tick = static_cast<std::uint32_t>(tick);
			world.host.send_snapshot(s);
		}
	}
	// With four inputs in every message, 30% loss loses only runs of four (about 1 in 120), and none arrive out of
	// order. A loss can leave an input queued a tick longer, so the last few are still waiting at the end.
	for (std::size_t i = 1; i < applied.size(); ++i) {
		ENGINE_CHECK(applied[i] > applied[i - 1]);
	}
	ENGINE_CHECK(world.host.inputs_dropped(slot) <= 10);
	ENGINE_CHECK(applied.size() >= 280);
	// The ack follows the host; what is left unacknowledged is only the last few.
	for (int i = 0; i < 10; ++i) {
		Snapshot s;
		s.tick = static_cast<std::uint32_t>(300 + i);
		world.host.send_snapshot(s);
		world.step();
	}
	ENGINE_CHECK(client.input_ack() >= 280);
	ENGINE_CHECK(client.unacknowledged_inputs().size() <= 20);
	for (const auto& in : client.unacknowledged_inputs()) {
		ENGINE_CHECK(in.sequence > client.input_ack());
	}
}

ENGINE_TEST(replication_a_silent_player_keeps_the_last_input_and_the_queue_is_bounded)
{
	World world;
	auto& client = world.add_client("Ana");
	world.step(5);
	const std::uint8_t slot = client.slot();
	InputCommand forward;
	forward.move_y = 1.0f;
	client.send_input(forward);
	world.step();
	ENGINE_CHECK_NEAR(world.host.next_input(slot).move_y, 1.0f, 1e-6f);
	// Nothing new: the stick is still held.
	ENGINE_CHECK_NEAR(world.host.next_input(slot).move_y, 1.0f, 1e-6f);
	// A burst beyond the queue drops the oldest.
	for (int i = 0; i < 20; ++i) {
		client.send_input({});
	}
	world.step();
	ENGINE_CHECK(world.host.inputs_dropped(slot) >= 14 - 6);
	// A local player's inputs go through the same queue.
	const auto local = world.host.add_local_player("Host");
	InputCommand left;
	left.move_x = -1.0f;
	world.host.push_local_input(*local, left);
	ENGINE_CHECK_NEAR(world.host.next_input(*local).move_x, -1.0f, 1e-6f);
}

ENGINE_TEST(replication_game_messages_go_both_ways)
{
	World world;
	auto& client = world.add_client("Ana");
	world.step(5);
	std::vector<std::pair<std::uint8_t, std::string>> at_host;
	std::vector<std::string> at_client;
	ENGINE_REQUIRE(world.host.register_handler(ping, [&](std::uint8_t slot, ByteReader& r) {
		at_host.emplace_back(slot, r.read_string(64));
	}) == NetError::None);
	ENGINE_REQUIRE(client.register_handler(ping, [&](ByteReader& r) { at_client.push_back(r.read_string(64)); }) == NetError::None);
	// The layer's own types are not the game's to use.
	ENGINE_CHECK(world.host.register_handler(message_type_input, [](std::uint8_t, ByteReader&) {}) == NetError::InvalidArgument);

	ByteWriter hello;
	hello.write_string("revive me");
	ENGINE_REQUIRE(client.send(ping, hello.bytes(), Delivery::Reliable) == NetError::None);
	ByteWriter wave;
	wave.write_string("wave 2");
	world.step(2);
	ENGINE_REQUIRE(world.host.broadcast(ping, wave.bytes(), Delivery::Reliable) == NetError::None);
	world.step(2);
	ENGINE_REQUIRE(at_host.size() == 1);
	ENGINE_CHECK_EQ(at_host[0].first, client.slot());
	ENGINE_CHECK_EQ(at_host[0].second, std::string("revive me"));
	ENGINE_REQUIRE(at_client.size() == 1);
	ENGINE_CHECK_EQ(at_client[0], std::string("wave 2"));
}

ENGINE_TEST(replication_clients_see_the_host_world_through_snapshots)
{
	World world;
	auto& a = world.add_client("Ana");
	auto& b = world.add_client("Ben");
	world.step(5);
	for (int tick = 0; tick <= 30; tick += 3) {
		Snapshot s;
		s.tick = static_cast<std::uint32_t>(tick);
		s.entities.push_back({5, 1, a.slot(), static_cast<float>(tick) * 0.1f, 0, 0, 0, 0, 0, 100, 0});
		s.game = {std::byte{static_cast<unsigned char>(tick)}};
		world.host.send_snapshot(s);
		world.step(10); // 100 ms per 3 ticks at 30 ticks a second.
	}
	for (auto* c : {&a, &b}) {
		ENGINE_REQUIRE(c->snapshots().latest() != nullptr);
		ENGINE_CHECK_EQ(c->snapshots().latest()->tick, 30u);
		ENGINE_CHECK_NEAR(c->snapshots().latest()->entities.at(0).x, 3.0f, 1e-6f);
		ENGINE_CHECK(c->snapshots().latest()->game.at(0) == std::byte{30});
	}
}

ENGINE_TEST(beacon_round_trip_and_rejections)
{
	BeaconInfo info{"Dead Signal", 2, "Ana's game", 3, 4, 27020, true};
	const auto bytes = encode_beacon(info);
	const auto back = decode_beacon(bytes);
	ENGINE_REQUIRE(back.has_value());
	ENGINE_CHECK(*back == info);
	// Truncated, foreign and inconsistent beacons are ignored.
	for (std::size_t n = 0; n < bytes.size(); ++n) {
		ENGINE_CHECK(!decode_beacon(std::span(bytes).first(n)).has_value());
	}
	std::vector<std::byte> junk(bytes.size(), std::byte{0x41});
	ENGINE_CHECK(!decode_beacon(junk).has_value());
	BeaconInfo full = info;
	full.players = 5;
	ENGINE_CHECK(!decode_beacon(encode_beacon(full)).has_value());
}

ENGINE_TEST(beacon_heard_over_udp_on_this_machine)
{
	constexpr std::uint16_t beacon_port = 27931;
	// Both sockets on 127.0.0.1: one on every interface makes Windows Firewall ask the user about the test program.
	auto listener = BeaconListener::create(beacon_port, "127.0.0.1");
	ENGINE_REQUIRE(listener.ok());
	ENGINE_CHECK(BeaconListener::create(beacon_port, "not an address").error() == NetError::InvalidArgument);
	auto sender = BeaconSender::create(beacon_port, "127.0.0.1");
	ENGINE_REQUIRE(sender.ok());
	const BeaconInfo info{"Dead Signal", 1, "Host", 1, 4, 27020, true};
	const BeaconInfo other{"Another Game", 1, "Someone", 1, 2, 27021, true};
	std::vector<FoundGame> found;
	const auto start = std::chrono::steady_clock::now();
	while (found.empty() && std::chrono::steady_clock::now() - start < 3s) {
		ENGINE_REQUIRE(sender.value()->send(info) == NetError::None);
		ENGINE_REQUIRE(sender.value()->send(other) == NetError::None);
		std::this_thread::sleep_for(20ms);
		const auto now = std::chrono::steady_clock::now().time_since_epoch();
		listener.value()->poll(now);
		found = listener.value()->games(now, 3s, "Dead Signal");
	}
	ENGINE_REQUIRE(found.size() == 1);
	ENGINE_CHECK(found[0].info == info);
	ENGINE_CHECK_EQ(found[0].address, std::string("127.0.0.1:27020"));
	// Unheard for longer than the age: gone from the list.
	const auto later = std::chrono::steady_clock::now().time_since_epoch() + 10s;
	ENGINE_CHECK(listener.value()->games(later, 3s, "Dead Signal").empty());
}

// Milestone 12, fix F5 (LIMITS.md issue 18): names are cut to their byte limits on a UTF-8 character's edge, never
// inside one: player names at 32 bytes, beacon names at 64.
ENGINE_TEST(utf8_prefix_never_splits_a_character)
{
	ENGINE_CHECK_EQ(utf8_prefix("short", 32), std::string("short"));
	ENGINE_CHECK_EQ(utf8_prefix("abcdef", 3), std::string("abc"));
	const std::string e_acute = "\xC3\xA9", euro = "\xE2\x82\xAC", smile = "\xF0\x9F\x98\x80";
	ENGINE_CHECK_EQ(utf8_prefix("ab" + e_acute, 3), std::string("ab"));
	ENGINE_CHECK_EQ(utf8_prefix("ab" + e_acute, 4), "ab" + e_acute);
	ENGINE_CHECK_EQ(utf8_prefix("a" + euro, 3), std::string("a"));
	ENGINE_CHECK_EQ(utf8_prefix(smile + smile, 7), smile);
	ENGINE_CHECK_EQ(utf8_prefix(smile, 3), std::string());
	ENGINE_CHECK_EQ(utf8_prefix(smile, 0), std::string());
}

ENGINE_TEST(player_and_beacon_names_are_cut_on_a_character_edge)
{
	const std::string e_acute = "\xC3\xA9", euro = "\xE2\x82\xAC";
	World world;
	const std::string long_host = std::string(31, 'h') + e_acute; // 33 bytes: the e would be cut in half at 32.
	ENGINE_REQUIRE(world.host.add_local_player(long_host).has_value());
	auto& ana = world.add_client(std::string(30, 'a') + euro); // 33 bytes: the euro sign would be cut at 32.
	world.step(5);
	ENGINE_REQUIRE(ana.state() == ReplicationClient::State::Joined);
	ENGINE_REQUIRE(ana.roster().size() == 2);
	ENGINE_CHECK_EQ(ana.roster().at(0).name, std::string(31, 'h'));
	ENGINE_CHECK_EQ(ana.roster().at(1).name, std::string(30, 'a'));
	BeaconInfo info{std::string(63, 'g') + e_acute, 1, std::string(62, 's') + euro, 1, 4, 27020, true};
	const auto decoded = decode_beacon(encode_beacon(info));
	ENGINE_REQUIRE(decoded.has_value());
	ENGINE_CHECK_EQ(decoded->game, std::string(63, 'g'));
	ENGINE_CHECK_EQ(decoded->session, std::string(62, 's'));
}

// Milestone 12, fix F5 (LIMITS.md issue 19): a listener forgets a game it has not heard from for beacon_forget_after.
ENGINE_TEST(beacon_listener_forgets_games_not_heard_for_a_minute)
{
	constexpr std::uint16_t beacon_port = 27932;
	auto listener = BeaconListener::create(beacon_port, "127.0.0.1");
	ENGINE_REQUIRE(listener.ok());
	auto sender = BeaconSender::create(beacon_port, "127.0.0.1");
	ENGINE_REQUIRE(sender.ok());
	const BeaconInfo info{"Dead Signal", 1, "Host", 1, 4, 27020, true};
	std::vector<FoundGame> found;
	std::chrono::nanoseconds heard{0};
	const auto start = std::chrono::steady_clock::now();
	while (found.empty() && std::chrono::steady_clock::now() - start < 3s) {
		ENGINE_REQUIRE(sender.value()->send(info) == NetError::None);
		std::this_thread::sleep_for(20ms);
		heard = std::chrono::steady_clock::now().time_since_epoch();
		listener.value()->poll(heard);
		found = listener.value()->games(heard, 3s, "Dead Signal");
	}
	ENGINE_REQUIRE(found.size() == 1);
	// Anything still on its way is read now, as heard then, so the polls below hear nothing new.
	std::this_thread::sleep_for(50ms);
	listener.value()->poll(heard);
	const auto any_age = std::chrono::hours(24);
	// Polled within the minute (nothing new heard): kept, so a long max_age still finds it.
	listener.value()->poll(heard + 59s);
	ENGINE_CHECK_EQ(listener.value()->games(heard + 59s, any_age).size(), std::size_t(1));
	// Polled past it: forgotten, whatever max_age is asked.
	listener.value()->poll(heard + beacon_forget_after + 1s);
	ENGINE_CHECK(listener.value()->games(heard + beacon_forget_after + 1s, any_age).empty());
}

// A listener keeps at most beacon_max_games games: beacons from more addresses push out the one heard longest ago, in
// the order they came, even when they are read in the same poll (review of fix F5).
ENGINE_TEST(beacon_listener_keeps_at_most_its_cap_dropping_the_one_heard_longest_ago)
{
	constexpr std::uint16_t beacon_port = 27933;
	auto listener = BeaconListener::create(beacon_port, "127.0.0.1");
	ENGINE_REQUIRE(listener.ok());
	auto sender = BeaconSender::create(beacon_port, "127.0.0.1");
	ENGINE_REQUIRE(sender.ok());
	// Every datagram is read as heard at the same `now`, as one poll's are: only the order they came in tells them apart.
	const auto now = std::chrono::steady_clock::now().time_since_epoch();
	const auto drain = [&] {
		for (int i = 0; i < 4; ++i) {
			std::this_thread::sleep_for(10ms);
			listener.value()->poll(now);
		}
	};
	// The real game first, then 300 others from ever new ports, 20 at a time so none is lost on the way. The ports count
	// down, so the order they came in is not the order of their addresses.
	ENGINE_REQUIRE(sender.value()->send(BeaconInfo{"Dead Signal", 1, "Real", 1, 4, 27020, true}) == NetError::None);
	drain();
	ENGINE_REQUIRE(listener.value()->games(now, 1h).size() == 1);
	constexpr std::uint16_t flood = 300;
	for (std::uint16_t i = 0; i < flood; ++i) {
		ENGINE_REQUIRE(sender.value()->send(BeaconInfo{"Dead Signal", 1, "Flood", 1, 4, std::uint16_t(30000 + flood - 1 - i), true}) == NetError::None);
		if (i % 20 == 19) drain();
	}
	drain();
	const auto games = listener.value()->games(now, 1h);
	ENGINE_REQUIRE(games.size() == beacon_max_games);
	std::set<std::uint16_t> ports;
	for (const auto &game : games) ports.insert(game.info.port);
	// Kept: the newest 256, ports 30255 down to 30000; the real game and the 44 heard first (30299 to 30256) went.
	ENGINE_CHECK(!ports.contains(27020));
	ENGINE_CHECK_EQ(*ports.begin(), std::uint16_t(30000));
	ENGINE_CHECK_EQ(*ports.rbegin(), std::uint16_t(30000 + beacon_max_games - 1));
}
