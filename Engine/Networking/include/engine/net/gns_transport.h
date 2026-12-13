#pragma once

// UDP transport over Valve GameNetworkingSockets. Only available when the engine is configured with
// GAMEENGINE_WITH_GNS=ON (target engine::networking_gns). No GNS type appears in this header.

#include "engine/net/transport.h"

#include <memory>
#include <string>

namespace engine::net {

struct GnsConfig {
	// Without certificates every connection is unauthenticated. Must stay true until an
	// identity/cert flow exists (see engine::online for platform identity).
	bool allow_unauthenticated = true;
	int connect_timeout_ms = 10'000;
	int connected_timeout_ms = 10'000;
	// Simulated network faults, applied by GNS to every packet sent and received: for tests and for trying a game on
	// a bad network. GNS keeps them per process, so the latest transport created sets them for all. Zero is clean.
	float fake_loss_percent = 0.0f;
	int fake_lag_ms = 0;
	// The local address listen() binds. Empty (the default) binds every interface, IPv4 and IPv6: a LAN host such as
	// Dead Signal needs that. An address such as "127.0.0.1" binds only that one; tests use it, because a listen socket
	// on a non-loopback address makes Windows Firewall ask the user about a program it has no rule for.
	std::string listen_address;
};

class GnsTransport final : public ITransport {
public:
	// The GNS library is initialized on the first create() and shut down with the last transport.
	static NetResult<std::unique_ptr<GnsTransport>> create(const GnsConfig& config = {});
	~GnsTransport() override;
	GnsTransport(const GnsTransport&) = delete;
	GnsTransport& operator=(const GnsTransport&) = delete;

	// Binds config.listen_address on the port: all interfaces (IPv4 and IPv6) when it is empty. A listen_address
	// that is not an IP address gives InvalidArgument.
	NetError listen(std::uint16_t port) override;
	// The local address and port a listen socket is bound to, as GNS reports it: "127.0.0.1:27020", or
	// "[::]:27020" for every interface. After listen() on several ports, any one of them. InvalidState before
	// listen().
	[[nodiscard]] NetResult<std::string> listen_address() const;
	// "a.b.c.d:port" or "[ipv6]:port".
	NetResult<ConnectionId> connect(std::string_view address) override;
	NetError accept(ConnectionId connection) override;
	NetError close(ConnectionId connection, std::int32_t reason_code, std::string_view debug) override;
	NetError send(ConnectionId connection, std::span<const std::byte> data, Delivery delivery) override;
	NetError poll(std::vector<TransportEvent>& events, std::vector<ReceivedMessage>& messages) override;
	[[nodiscard]] NetResult<ConnectionStats> stats(ConnectionId connection) const override;
	void shutdown() noexcept override;
	[[nodiscard]] std::size_t max_message_size() const noexcept override;

	struct Impl;

private:
	explicit GnsTransport(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

} // namespace engine::net
