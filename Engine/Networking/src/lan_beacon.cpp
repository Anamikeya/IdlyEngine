#include "engine/net/lan_beacon.h"

#include "engine/net/byte_stream.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <type_traits>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace engine::net {

namespace {

constexpr std::uint32_t beacon_magic = 0x4e434542u; // "BECN"
constexpr std::uint8_t beacon_format = 1;
constexpr std::size_t max_beacon = 512;

#ifdef _WIN32
using Socket = SOCKET;
using Length = int; // Winsock's buffer lengths.
constexpr Socket no_socket = INVALID_SOCKET;
void close_socket(Socket s) { closesocket(s); }

// Winsock is started once per socket and stopped with it; WSAStartup counts.
struct Winsock {
	bool ok = false;
	Winsock()
	{
		WSADATA data{};
		ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
	}
	~Winsock()
	{
		if (ok) {
			WSACleanup();
		}
	}
};
bool set_nonblocking(Socket s)
{
	u_long on = 1;
	return ioctlsocket(s, FIONBIO, &on) == 0;
}
#else
using Socket = int;
using Length = std::size_t;
constexpr Socket no_socket = -1;
void close_socket(Socket s) { ::close(s); }
struct Winsock {
	bool ok = true;
};
bool set_nonblocking(Socket s)
{
	const int flags = fcntl(s, F_GETFL, 0);
	return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

struct UdpSocket {
	Winsock winsock;
	Socket socket = no_socket;
	~UdpSocket()
	{
		if (socket != no_socket) {
			close_socket(socket);
		}
	}
};

bool set_flag(Socket s, int level, int option)
{
	const int on = 1;
	return setsockopt(s, level, option, reinterpret_cast<const char*>(&on), sizeof(on)) == 0;
}

} // namespace

std::vector<std::byte> encode_beacon(const BeaconInfo& info)
{
	ByteWriter w(max_beacon);
	w.write_u32(beacon_magic);
	w.write_u8(beacon_format);
	w.write_string(utf8_prefix(info.game, 64));
	w.write_u32(info.game_version);
	w.write_string(utf8_prefix(info.session, 64));
	w.write_u8(info.players);
	w.write_u8(info.max_players);
	w.write_u16(info.port);
	w.write_bool(info.open);
	return std::move(w).take();
}

std::optional<BeaconInfo> decode_beacon(std::span<const std::byte> data)
{
	if (data.size() > max_beacon) {
		return std::nullopt;
	}
	ByteReader r(data);
	if (r.read_u32() != beacon_magic || r.read_u8() != beacon_format) {
		return std::nullopt;
	}
	BeaconInfo info;
	info.game = r.read_string(64);
	info.game_version = r.read_u32();
	info.session = r.read_string(64);
	info.players = r.read_u8();
	info.max_players = r.read_u8();
	info.port = r.read_u16();
	info.open = r.read_bool();
	if (!r.fully_consumed() || info.port == 0 || info.players > info.max_players) {
		return std::nullopt;
	}
	return info;
}

// ---- Sender --------------------------------------------------------------------------------------------------------

struct BeaconSender::Impl {
	UdpSocket udp;
	sockaddr_in target{};
};

BeaconSender::BeaconSender(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
BeaconSender::~BeaconSender() = default;

NetResult<std::unique_ptr<BeaconSender>> BeaconSender::create(std::uint16_t beacon_port, std::string_view target)
{
	auto impl = std::make_unique<Impl>();
	if (!impl->udp.winsock.ok) {
		return NetError::InitializationFailed;
	}
	impl->target.sin_family = AF_INET;
	impl->target.sin_port = htons(beacon_port);
	const std::string address(target);
	if (inet_pton(AF_INET, address.c_str(), &impl->target.sin_addr) != 1) {
		return NetError::InvalidArgument;
	}
	impl->udp.socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (impl->udp.socket == no_socket) {
		return NetError::InitializationFailed;
	}
	if (!set_flag(impl->udp.socket, SOL_SOCKET, SO_BROADCAST) || !set_nonblocking(impl->udp.socket)) {
		return NetError::InitializationFailed;
	}
	// sendto() on an unbound socket binds it to every interface; a loopback target never needs that.
	if ((ntohl(impl->target.sin_addr.s_addr) >> 24) == 127) {
		sockaddr_in local{};
		local.sin_family = AF_INET;
		local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (::bind(impl->udp.socket, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
			return NetError::InitializationFailed;
		}
	}
	return std::unique_ptr<BeaconSender>(new BeaconSender(std::move(impl)));
}

NetError BeaconSender::send(const BeaconInfo& info)
{
	const auto bytes = encode_beacon(info);
	const auto sent = ::sendto(impl_->udp.socket, reinterpret_cast<const char*>(bytes.data()), static_cast<Length>(bytes.size()), 0,
		reinterpret_cast<const sockaddr*>(&impl_->target), sizeof(impl_->target));
	return sent == static_cast<std::remove_cv_t<decltype(sent)>>(bytes.size()) ? NetError::None : NetError::SendFailed;
}

// ---- Listener ------------------------------------------------------------------------------------------------------

struct BeaconListener::Impl {
	UdpSocket udp;
	// By address, with the order each was last heard in: datagrams read in one poll share its `now`, so the order is what
	// tells the one heard longest ago when beacon_max_games is passed.
	struct Heard {
		FoundGame game;
		std::uint64_t order = 0;
	};
	std::map<std::string, Heard> found;
	std::uint64_t next_order = 0;
};

BeaconListener::BeaconListener(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
BeaconListener::~BeaconListener() = default;

NetResult<std::unique_ptr<BeaconListener>> BeaconListener::create(std::uint16_t beacon_port, std::string_view bind_address)
{
	auto impl = std::make_unique<Impl>();
	if (!impl->udp.winsock.ok) {
		return NetError::InitializationFailed;
	}
	sockaddr_in local{};
	local.sin_family = AF_INET;
	local.sin_port = htons(beacon_port);
	local.sin_addr.s_addr = htonl(INADDR_ANY);
	if (!bind_address.empty()) {
		const std::string address(bind_address);
		if (inet_pton(AF_INET, address.c_str(), &local.sin_addr) != 1) {
			return NetError::InvalidArgument;
		}
	}
	impl->udp.socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (impl->udp.socket == no_socket) {
		return NetError::InitializationFailed;
	}
	// Several listeners on one machine (two players on one PC, tests) share the port; broadcasts reach them all.
	(void)set_flag(impl->udp.socket, SOL_SOCKET, SO_REUSEADDR);
#ifdef SO_REUSEPORT
	(void)set_flag(impl->udp.socket, SOL_SOCKET, SO_REUSEPORT);
#endif
	(void)set_flag(impl->udp.socket, SOL_SOCKET, SO_BROADCAST);
	if (::bind(impl->udp.socket, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
		return NetError::AddressInUse;
	}
	if (!set_nonblocking(impl->udp.socket)) {
		return NetError::InitializationFailed;
	}
	return std::unique_ptr<BeaconListener>(new BeaconListener(std::move(impl)));
}

void BeaconListener::poll(std::chrono::nanoseconds now)
{
	std::array<std::byte, max_beacon + 1> buffer{};
	for (int i = 0; i < 64; ++i) {
		sockaddr_in from{};
#ifdef _WIN32
		int from_size = sizeof(from);
#else
		socklen_t from_size = sizeof(from);
#endif
		const auto got = ::recvfrom(impl_->udp.socket, reinterpret_cast<char*>(buffer.data()), static_cast<Length>(buffer.size()), 0,
			reinterpret_cast<sockaddr*>(&from), &from_size);
		if (got <= 0) {
			break; // Nothing more waiting (or an error, which a later poll retries).
		}
		const auto info = decode_beacon(std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(got)));
		if (!info) {
			continue;
		}
		char ip[INET_ADDRSTRLEN] = {};
		if (!inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip))) {
			continue;
		}
		const std::string address = std::string(ip) + ":" + std::to_string(info->port);
		impl_->found[address] = Impl::Heard{FoundGame{*info, address, now}, impl_->next_order++};
		if (impl_->found.size() > beacon_max_games) {
			// A flood of beacons from ever new addresses: the one heard longest ago goes. This bounds memory only; a flood
			// of more than beacon_max_games addresses within a few seconds pushes real games out until they are heard again.
			impl_->found.erase(std::min_element(impl_->found.begin(), impl_->found.end(),
				[](const auto& a, const auto& b) { return a.second.order < b.second.order; }));
		}
	}
	// Games not heard for a while are forgotten (Milestone 12, fix F5): a listener left on a busy network, or one sent
	// beacons from ever new ports, would otherwise keep every game it ever heard.
	std::erase_if(impl_->found, [&](const auto& entry) { return now - entry.second.game.last_heard > beacon_forget_after; });
}

std::vector<FoundGame> BeaconListener::games(std::chrono::nanoseconds now, std::chrono::nanoseconds max_age, std::string_view game) const
{
	std::vector<FoundGame> out;
	for (const auto& [address, heard] : impl_->found) {
		const FoundGame& found = heard.game;
		if (now - found.last_heard <= max_age && (game.empty() || found.info.game == game)) {
			out.push_back(found);
		}
	}
	std::sort(out.begin(), out.end(), [](const FoundGame& a, const FoundGame& b) { return a.last_heard > b.last_heard; });
	return out;
}

std::string local_ipv4_address()
{
	UdpSocket udp;
	if (!udp.winsock.ok) {
		return {};
	}
	udp.socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (udp.socket == no_socket) {
		return {};
	}
	// Connecting a UDP socket only picks a route; no packet leaves.
	sockaddr_in to{};
	to.sin_family = AF_INET;
	to.sin_port = htons(53);
	inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
	if (::connect(udp.socket, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0) {
		return {};
	}
	sockaddr_in local{};
#ifdef _WIN32
	int size = sizeof(local);
#else
	socklen_t size = sizeof(local);
#endif
	if (::getsockname(udp.socket, reinterpret_cast<sockaddr*>(&local), &size) != 0) {
		return {};
	}
	char ip[INET_ADDRSTRLEN] = {};
	if (!inet_ntop(AF_INET, &local.sin_addr, ip, sizeof(ip)) || std::string(ip) == "0.0.0.0") {
		return {};
	}
	return ip;
}

} // namespace engine::net
