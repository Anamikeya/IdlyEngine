#include "session.h"

#include <algorithm>

namespace dead_signal {

using namespace std::chrono_literals;
using engine::net::InputCommand;
using engine::net::NetError;
using engine::net::ReplicationConfig;

namespace {

constexpr std::chrono::nanoseconds tick_length{1'000'000'000 / tick_rate};
constexpr std::chrono::nanoseconds client_delay = 100ms;
constexpr std::chrono::nanoseconds host_delay = tick_length;

ReplicationConfig config()
{
	ReplicationConfig c;
	c.game = game_name;
	c.game_version = game_version;
	c.max_players = max_players;
	c.tick_rate = tick_rate;
	c.snapshot_rate = 20;
	return c;
}

std::string reason_text(const engine::net::DisconnectInfo &info)
{
	using engine::net::CloseReason;
	switch (info.reason) {
	case CloseReason::ServerFull: return "That game already has four players.";
	case CloseReason::ProtocolMismatch: return "That game is a different version of Dead Signal.";
	case CloseReason::Kicked: return "The host removed you from the game.";
	case CloseReason::Shutdown: return "The host ended the game.";
	case CloseReason::Normal: return info.local ? "You left the game." : "The host ended the game.";
	case CloseReason::HandshakeTimeout: return "The host did not answer.";
	case CloseReason::ProtocolViolation: return "The connection broke: " + info.debug;
	case CloseReason::Transport: break;
	}
	return info.debug.empty() ? "The connection to the host was lost." : "The connection to the host was lost (" + info.debug + ").";
}

} // namespace

Session::Session(Mode mode, Arena arena, std::string name)
	: mode_(mode), arena_(std::move(arena)), name_(std::move(name)), local_(tick_rate)
{
}

Session::~Session()
{
	leave();
}

std::unique_ptr<Session> Session::solo(Arena arena, std::string name)
{
	std::unique_ptr<Session> s(new Session(Mode::Solo, std::move(arena), std::move(name)));
	s->sim_ = std::make_unique<Simulation>(s->arena_, s->tuning_, 1);
	s->local_slot_ = 0;
	s->sim_->add_player(0);
	return s;
}

engine::net::NetResult<std::unique_ptr<Session>> Session::host(Arena arena, std::string name,
	std::unique_ptr<engine::net::ITransport> transport, std::uint16_t port, bool announce)
{
	std::unique_ptr<Session> s(new Session(Mode::Host, std::move(arena), std::move(name)));
	s->transport_ = std::move(transport);
	// Seeded from the clock: each run differs, and the host is the only one that rolls.
	const auto seed = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
	s->sim_ = std::make_unique<Simulation>(s->arena_, s->tuning_, seed);
	s->server_ = std::make_unique<engine::net::ReplicationServer>(*s->transport_, config());
	Session *self = s.get();
	s->server_->on_join([self](const engine::net::PlayerInfo &p) { self->sim_->add_player(p.slot); });
	s->server_->on_leave([self](const engine::net::PlayerInfo &p) { self->sim_->remove_player(p.slot); });
	if (const NetError e = s->server_->listen(port); e != NetError::None) {
		return e;
	}
	const auto slot = s->server_->add_local_player(s->name_);
	if (!slot) {
		return NetError::LimitReached;
	}
	s->local_slot_ = *slot;
	s->address_ = engine::net::local_ipv4_address();
	if (announce) {
		// Without a beacon the game can still be joined by its address, so a failure here is not the host's.
		if (auto beacon = engine::net::BeaconSender::create(); beacon) {
			s->beacon_ = std::move(beacon).value();
		}
	}
	return s;
}

engine::net::NetResult<std::unique_ptr<Session>> Session::join(Arena arena, std::string name,
	std::unique_ptr<engine::net::ITransport> transport, std::string address)
{
	std::unique_ptr<Session> s(new Session(Mode::Client, std::move(arena), std::move(name)));
	s->transport_ = std::move(transport);
	s->client_ = std::make_unique<engine::net::ReplicationClient>(*s->transport_, config(), s->name_);
	if (const NetError e = s->client_->connect(address); e != NetError::None) {
		return e;
	}
	s->status_ = Status::Connecting;
	s->address_ = std::move(address);
	return s;
}

Phase Session::phase() const
{
	if (sim_) {
		return sim_->phase();
	}
	if (const auto *latest = client_ ? client_->snapshots().latest() : nullptr) {
		if (const auto state = read_game_state(latest->game)) {
			return state->phase;
		}
	}
	return Phase::Lobby;
}

int Session::ping_ms() const
{
	return client_ ? client_->ping_ms() : 0;
}

void Session::start()
{
	if (sim_) {
		sim_->start();
	}
}

void Session::restart()
{
	if (sim_) {
		sim_->restart();
	}
}

void Session::set_paused(bool paused)
{
	if (mode_ == Mode::Solo) {
		paused_ = paused;
	}
}

void Session::leave()
{
	if (status_ == Status::Ended) {
		return;
	}
	status_ = Status::Ended;
	if (ended_.empty()) {
		ended_ = "You left the game.";
	}
	if (client_) {
		client_->disconnect();
	}
	if (server_) {
		server_->shutdown();
	}
}

void Session::host_tick(const InputCommand &input)
{
	if (server_) {
		server_->push_local_input(local_slot_, input);
	}
	std::vector<std::pair<std::uint8_t, InputCommand>> inputs;
	if (server_) {
		for (const auto &p : server_->players()) {
			inputs.emplace_back(p.slot, server_->next_input(p.slot));
		}
	} else {
		inputs.emplace_back(local_slot_, input);
	}
	sim_->tick(inputs);
	const engine::net::Snapshot snap = sim_->snapshot();
	local_.add(snap, now_);
	// 20 snapshots a second out of 30 ticks: two ticks in every three.
	if (server_ && ticks_ % 3 != 2) {
		server_->send_snapshot(snap);
		sim_->forget_shots();
	} else if (!server_) {
		sim_->forget_shots();
	}
	++ticks_;
}

void Session::update(std::chrono::nanoseconds now, const InputCommand &input)
{
	now_ = now;
	if (status_ == Status::Ended) {
		return;
	}
	if (server_) {
		server_->poll(now);
	}
	if (client_) {
		client_->poll(now);
		using State = engine::net::ReplicationClient::State;
		if (client_->state() == State::Joined) {
			status_ = Status::Playing;
		} else if (client_->state() == State::Disconnected) {
			status_ = Status::Ended;
			ended_ = reason_text(client_->disconnect_info());
			return;
		}
	}
	if (beacon_ && now >= next_beacon_) {
		next_beacon_ = now + 1s;
		const auto players = server_ ? server_->player_count() : 1;
		beacon_->send({game_name, game_version, name_, static_cast<std::uint8_t>(players), max_players, default_port, players < max_players});
	}

	if (!last_) {
		last_ = now;
	}
	accumulated_ += now - *last_;
	last_ = now;
	accumulated_ = std::min(accumulated_, tick_length * 5); // A long stall drops the backlog.
	while (accumulated_ >= tick_length) {
		accumulated_ -= tick_length;
		if (sim_ && !paused_) {
			host_tick(input);
		} else if (client_ && status_ == Status::Playing) {
			client_->send_input(input);
		}
	}
}

WorldView Session::view(std::chrono::nanoseconds now)
{
	WorldView v;
	v.me = sim_ ? local_slot_ : (client_ ? client_->slot() : engine::net::no_player);
	const engine::net::SnapshotBuffer &buffer = client_ ? client_->snapshots() : local_;
	if (const auto sampled = buffer.sample(now, client_ ? client_delay : host_delay)) {
		v.world = *sampled;
	}
	const engine::net::Snapshot *latest = buffer.latest();
	if (latest) {
		if (auto state = read_game_state(latest->game)) {
			v.state = std::move(*state);
		}
	}
	if (server_) {
		v.roster = server_->players();
	} else if (client_) {
		v.roster = client_->roster();
	} else {
		v.roster = {{local_slot_, name_, true}};
	}
	// Tracers: each shot once, from the newest snapshot, which carries every shot since the one before.
	for (const auto &shot : v.state.shots) {
		if (shot.tick > last_shot_tick_) {
			v.new_shots.push_back(shot);
		}
	}
	for (const auto &shot : v.new_shots) {
		last_shot_tick_ = std::max(last_shot_tick_, shot.tick);
	}

	const std::uint32_t my_id = 1u + v.me;
	auto mine = std::find_if(v.world.entities.begin(), v.world.entities.end(), [&](const auto &e) { return e.id == my_id; });
	if (client_ && latest) {
		// Prediction: the host's newest word on this survivor, moved on by the inputs it has not applied yet.
		const auto own = std::find_if(latest->entities.begin(), latest->entities.end(), [&](const auto &e) { return e.id == my_id; });
		if (own != latest->entities.end() && !(own->flags & flag_down) && v.state.phase != Phase::Over) {
			Vec2 at{own->x, own->z};
			for (const auto &in : client_->unacknowledged_inputs()) {
				if (in.sequence > latest->input_ack) {
					at = predict_step(arena_, tuning_, at, in);
				}
			}
			if (mine != v.world.entities.end()) {
				mine->x = at.x;
				mine->z = at.z;
				mine->yaw = own->yaw;
			}
			v.me_at = at;
		}
	}
	if (!v.me_at && mine != v.world.entities.end()) {
		v.me_at = Vec2{mine->x, mine->z};
	}
	return v;
}

} // namespace dead_signal
