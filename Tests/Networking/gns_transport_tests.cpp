// The GNS transport over real UDP on 127.0.0.1: the connection manager's handshake, reliable and unreliable
// messages, four clients at once, disconnects, and GNS's simulated loss and lag.
//
// Every listen socket here binds 127.0.0.1 (GnsConfig::listen_address): one on every interface makes Windows
// Firewall ask the user about the test program, and tests must never put a dialog on the screen.

#include "engine/net/connection_manager.h"
#include "engine/net/gns_transport.h"
#include "engine/test/test.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace engine::net;
using namespace std::chrono_literals;

namespace {

constexpr MessageType chat = first_user_message_type;

// CTest runs each test as its own process, possibly in parallel: each takes a port from its own name.
std::uint16_t port_for(std::string_view test)
{
	std::uint32_t h = 2166136261u;
	for (const char ch : test) {
		h = (h ^ static_cast<unsigned char>(ch)) * 16777619u;
	}
	return static_cast<std::uint16_t>(27610 + h % 2000);
}

std::vector<std::byte> text(std::string_view s)
{
	ByteWriter w;
	w.write_string(s);
	return std::move(w).take();
}

struct Endpoint {
	std::unique_ptr<GnsTransport> transport;
	std::unique_ptr<ConnectionManager> manager;
	std::vector<std::string> received;

	Endpoint(Role role, GnsConfig gns = {})
	{
		gns.listen_address = "127.0.0.1";
		auto created = GnsTransport::create(gns);
		ENGINE_REQUIRE(created.ok());
		transport = std::move(created).value();
		ConnectionManagerConfig cfg;
		cfg.role = role;
		manager = std::make_unique<ConnectionManager>(*transport, cfg);
		ENGINE_REQUIRE(manager->register_handler(chat, [this](ConnectionId, ByteReader& r) {
			received.push_back(r.read_string(4096));
		}) == NetError::None);
	}
};

// Polls every endpoint in real time until `done` or the deadline.
bool pump_until(std::vector<Endpoint*> endpoints, const std::function<bool()>& done,
	std::chrono::milliseconds limit = 5000ms)
{
	const auto start = std::chrono::steady_clock::now();
	while (std::chrono::steady_clock::now() - start < limit) {
		const auto now = std::chrono::steady_clock::now().time_since_epoch();
		for (Endpoint* e : endpoints) {
			e->manager->poll(now);
		}
		if (done()) {
			return true;
		}
		std::this_thread::sleep_for(2ms);
	}
	return false;
}

std::string address(std::uint16_t port)
{
	return "127.0.0.1:" + std::to_string(port);
}

} // namespace

ENGINE_TEST(gns_rejects_a_malformed_address)
{
	Endpoint client(Role::Client);
	ENGINE_CHECK(client.manager->connect("not an address").error() == NetError::InvalidArgument);
	ENGINE_CHECK(client.manager->connect("127.0.0.1").error() == NetError::InvalidArgument);
}

ENGINE_TEST(gns_listen_binds_only_the_configured_address)
{
	const std::uint16_t port = port_for(__func__);
	Endpoint server(Role::Server);
	const auto before = server.transport->listen_address();
	ENGINE_CHECK(before.error() == NetError::InvalidState);
	ENGINE_REQUIRE(server.manager->listen(port) == NetError::None);
	const auto bound = server.transport->listen_address();
	ENGINE_REQUIRE(bound.ok());
	const std::string got = bound.value();
	const std::string expected = "127.0.0.1:" + std::to_string(port);
	ENGINE_CHECK_EQ(got, expected);

	// An address that is not an IP, or one with a port of its own, is refused before any socket opens.
	for (const char* wrong : {"not an address", "127.0.0.1:5000"}) {
		GnsConfig config;
		config.listen_address = wrong;
		auto created = GnsTransport::create(config);
		ENGINE_REQUIRE(created.ok());
		auto transport = std::move(created).value();
		ENGINE_CHECK(transport->listen(port_for(wrong)) == NetError::InvalidArgument);
		const auto none = transport->listen_address();
		ENGINE_CHECK(none.error() == NetError::InvalidState);
	}
}

ENGINE_TEST(gns_handshake_and_reliable_messages_over_udp)
{
	const std::uint16_t port = port_for(__func__);
	Endpoint server(Role::Server);
	ENGINE_REQUIRE(server.manager->listen(port) == NetError::None);
	Endpoint client(Role::Client);
	ENGINE_REQUIRE(client.manager->connect(address(port)).ok());

	ENGINE_REQUIRE(pump_until({&server, &client}, [&] {
		return server.manager->ready_peer_count() == 1 && client.manager->ready_peer_count() == 1;
	}));

	const ConnectionId to_server = client.manager->peers().at(0).connection;
	for (int i = 0; i < 100; ++i) {
		const auto payload = text("message " + std::to_string(i));
		ENGINE_REQUIRE(client.manager->send(to_server, chat, payload, Delivery::Reliable) == NetError::None);
	}
	ENGINE_REQUIRE(pump_until({&server, &client}, [&] { return server.received.size() == 100; }));
	// Reliable messages arrive once each, in order.
	for (int i = 0; i < 100; ++i) {
		ENGINE_CHECK_EQ(server.received.at(static_cast<std::size_t>(i)), "message " + std::to_string(i));
	}
	const auto stats = server.manager->transport_stats(server.manager->peers().at(0).connection);
	ENGINE_REQUIRE(stats.ok());
	ENGINE_CHECK(stats.value().ping_ms >= 0);
}

ENGINE_TEST(gns_four_clients_join_and_hear_a_broadcast)
{
	const std::uint16_t port = port_for(__func__);
	Endpoint server(Role::Server);
	ENGINE_REQUIRE(server.manager->listen(port) == NetError::None);
	std::vector<std::unique_ptr<Endpoint>> clients;
	std::vector<Endpoint*> all{&server};
	for (int i = 0; i < 4; ++i) {
		clients.push_back(std::make_unique<Endpoint>(Role::Client));
		ENGINE_REQUIRE(clients.back()->manager->connect(address(port)).ok());
		all.push_back(clients.back().get());
	}
	ENGINE_REQUIRE(pump_until(all, [&] {
		for (const auto& c : clients) {
			if (c->manager->ready_peer_count() != 1) {
				return false;
			}
		}
		return server.manager->ready_peer_count() == 4;
	}));

	// Each client says hello; the server relays every line to everyone.
	for (std::size_t i = 0; i < clients.size(); ++i) {
		const auto payload = text("player " + std::to_string(i));
		ENGINE_REQUIRE(clients[i]->manager->send(clients[i]->manager->peers().at(0).connection, chat, payload,
						   Delivery::Reliable) == NetError::None);
	}
	ENGINE_REQUIRE(pump_until(all, [&] { return server.received.size() == 4; }));
	for (const std::string& line : server.received) {
		ENGINE_REQUIRE(server.manager->broadcast(chat, text(line), Delivery::Reliable) == NetError::None);
	}
	ENGINE_REQUIRE(pump_until(all, [&] {
		for (const auto& c : clients) {
			if (c->received.size() != 4) {
				return false;
			}
		}
		return true;
	}));
}

ENGINE_TEST(gns_unreliable_messages_arrive_on_a_clean_network)
{
	const std::uint16_t port = port_for(__func__);
	Endpoint server(Role::Server);
	ENGINE_REQUIRE(server.manager->listen(port) == NetError::None);
	Endpoint client(Role::Client);
	ENGINE_REQUIRE(client.manager->connect(address(port)).ok());
	ENGINE_REQUIRE(pump_until({&server, &client}, [&] { return client.manager->ready_peer_count() == 1; }));

	// A snapshot-sized message, well under GNS's MTU-sized unreliable segments once split.
	const std::string big(900, 'x');
	const ConnectionId to_server = client.manager->peers().at(0).connection;
	for (int i = 0; i < 20; ++i) {
		ENGINE_REQUIRE(client.manager->send(to_server, chat, text(big), Delivery::Unreliable) == NetError::None);
	}
	// Loopback UDP does not drop, but unreliable makes no promise: most is enough.
	ENGINE_CHECK(pump_until({&server, &client}, [&] { return server.received.size() >= 18; }, 2000ms));
}

ENGINE_TEST(gns_server_sees_a_client_leave)
{
	const std::uint16_t port = port_for(__func__);
	Endpoint server(Role::Server);
	ENGINE_REQUIRE(server.manager->listen(port) == NetError::None);
	std::vector<DisconnectInfo> left;
	server.manager->on_peer_disconnected([&](ConnectionId, const DisconnectInfo& info) { left.push_back(info); });
	auto client = std::make_unique<Endpoint>(Role::Client);
	ENGINE_REQUIRE(client->manager->connect(address(port)).ok());
	ENGINE_REQUIRE(pump_until({&server, client.get()}, [&] { return server.manager->ready_peer_count() == 1; }));

	client->manager->shutdown();
	ENGINE_REQUIRE(pump_until({&server}, [&] { return left.size() == 1; }));
	ENGINE_CHECK(!left.at(0).local);
	ENGINE_CHECK_EQ(server.manager->ready_peer_count(), 0u);
}

ENGINE_TEST(gns_reliable_messages_survive_simulated_loss_and_lag)
{
	const std::uint16_t port = port_for(__func__);
	GnsConfig bad;
	bad.fake_loss_percent = 10.0f;
	bad.fake_lag_ms = 100;
	Endpoint server(Role::Server);
	ENGINE_REQUIRE(server.manager->listen(port) == NetError::None);
	Endpoint client(Role::Client, bad);
	ENGINE_REQUIRE(client.manager->connect(address(port)).ok());
	ENGINE_REQUIRE(pump_until({&server, &client}, [&] { return client.manager->ready_peer_count() == 1; }, 10000ms));

	const ConnectionId to_server = client.manager->peers().at(0).connection;
	for (int i = 0; i < 50; ++i) {
		ENGINE_REQUIRE(client.manager->send(to_server, chat, text(std::to_string(i)), Delivery::Reliable) ==
					   NetError::None);
	}
	ENGINE_REQUIRE(pump_until({&server, &client}, [&] { return server.received.size() == 50; }, 10000ms));
	for (int i = 0; i < 50; ++i) {
		ENGINE_CHECK_EQ(server.received.at(static_cast<std::size_t>(i)), std::to_string(i));
	}
	// The lag shows in the measured round trip.
	const auto stats = client.manager->transport_stats(to_server);
	ENGINE_REQUIRE(stats.ok());
	ENGINE_CHECK(stats.value().ping_ms >= 80);
}
