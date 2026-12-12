// Dead Signal sessions (Milestone 8, slice 4) over the in-process loopback on a stepped clock: solo, a host with three
// bot players through whole waves, prediction against the host, leaving and joining mid-run, a full game, the host
// leaving.

#include "bot.h"
#include "session.h"

#include "engine/net/loopback_transport.h"
#include "engine/test/test.h"

#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

using namespace dead_signal;
using namespace std::chrono_literals;
using engine::net::InputCommand;
using engine::net::LoopbackNetwork;
using engine::net::LoopbackTransport;

namespace {

Arena test_arena()
{
	Arena a;
	a.half_extent = 20;
	a.walls = {{{-9, 4}, {-7, 8}}, {{7, -8}, {9, -4}}};
	a.survivor_starts = {{-1.5f, 1.5f}, {1.5f, 1.5f}, {-1.5f, -1.5f}, {1.5f, -1.5f}};
	a.zombie_spawns = {{0, -18}, {0, 18}, {-18, 0}, {18, 0}};
	return a;
}

std::string address()
{
	return "loopback:" + std::to_string(default_port);
}

struct Game {
	LoopbackNetwork net;
	std::unique_ptr<Session> host;
	Bot host_bot{7};
	struct Player {
		std::unique_ptr<Session> session;
		Bot bot;
	};
	std::vector<Player> players;
	std::chrono::nanoseconds now{1s};

	Game()
	{
		auto h = Session::host(test_arena(), "Host", std::make_unique<LoopbackTransport>(net), default_port, false);
		ENGINE_REQUIRE(h.ok());
		host = std::move(h).value();
	}

	Session &join(std::string name)
	{
		auto s = Session::join(test_arena(), std::move(name), std::make_unique<LoopbackTransport>(net), address());
		ENGINE_REQUIRE(s.ok());
		players.push_back({std::move(s).value(), Bot(static_cast<std::uint32_t>(players.size() + 1))});
		return *players.back().session;
	}

	// Everyone plays as a bot (the host too) for this long, 100 updates a second.
	void play(std::chrono::nanoseconds length, bool host_plays = true)
	{
		for (auto t = 0ns; t < length; t += 10ms) {
			now += 10ms;
			const InputCommand host_input = host_plays ? host_bot.think(host->view(now), test_arena()) : InputCommand{};
			host->update(now, host_input);
			for (auto &p : players) {
				p.session->update(now, p.bot.think(p.session->view(now), test_arena()));
			}
		}
	}
};

} // namespace

ENGINE_TEST(dead_signal_solo_plays_and_pauses)
{
	auto solo = Session::solo(test_arena(), "Me");
	std::chrono::nanoseconds now = 1s;
	InputCommand east;
	east.move_x = 1;
	for (int i = 0; i < 100; ++i) {
		now += 10ms;
		solo->update(now, east);
	}
	const auto view = solo->view(now);
	ENGINE_REQUIRE(view.me_at.has_value());
	// About a second at 4.5 m/s, drawn a tick behind.
	ENGINE_CHECK(view.me_at->x > -1.5f + 3.5f);
	ENGINE_CHECK_EQ(view.roster.size(), std::size_t{1});
	solo->start();
	ENGINE_CHECK(solo->phase() == Phase::Intermission);
	solo->set_paused(true);
	const auto ticks = solo->simulation()->state().tick;
	for (int i = 0; i < 100; ++i) {
		now += 10ms;
		solo->update(now, east);
	}
	ENGINE_CHECK_EQ(solo->simulation()->state().tick, ticks);
	solo->set_paused(false);
	for (int i = 0; i < 400; ++i) {
		now += 10ms;
		solo->update(now, {});
	}
	ENGINE_CHECK(solo->phase() == Phase::Wave);
}

ENGINE_TEST(dead_signal_four_players_play_waves_together)
{
	Game game;
	for (const char *name : {"Ana", "Ben", "Cat"}) {
		game.join(name);
	}
	game.play(500ms);
	ENGINE_CHECK_EQ(game.host->server()->player_count(), std::size_t{4});
	for (auto &p : game.players) {
		ENGINE_CHECK(p.session->status() == Session::Status::Playing);
		ENGINE_CHECK_EQ(p.session->view(game.now).roster.size(), std::size_t{4});
	}
	game.host->start();
	// Three minutes of play.
	std::size_t prediction_checks = 0;
	float worst_prediction = 0;
	for (int second = 0; second < 180; ++second) {
		game.play(1s);
		// Each client's own survivor, predicted, against where the host has it now.
		for (auto &p : game.players) {
			const auto v = p.session->view(game.now);
			const Survivor *s = game.host->simulation()->survivor(v.me);
			if (v.me_at && s && !s->down && game.host->phase() == Phase::Wave) {
				worst_prediction = std::max(worst_prediction, distance(*v.me_at, s->position));
				++prediction_checks;
			}
		}
		if (game.host->phase() == Phase::Over) {
			break;
		}
	}
	const auto &state = game.host->simulation()->state();
	std::printf("[info] after the run: phase %s, wave %u, %u kills, worst prediction %.3f m over %zu checks\n",
		to_string(state.phase), static_cast<unsigned>(state.wave), state.kills, static_cast<double>(worst_prediction), prediction_checks);
	ENGINE_CHECK(state.wave >= 2);
	ENGINE_CHECK(state.kills >= 10);
	// Every client sees the host's world: four survivors and the same wave.
	for (auto &p : game.players) {
		const auto v = p.session->view(game.now);
		std::size_t survivors = 0;
		for (const auto &e : v.world.entities) {
			survivors += e.kind == static_cast<std::uint8_t>(Kind::Survivor) ? 1 : 0;
		}
		ENGINE_CHECK_EQ(survivors, std::size_t{4});
		ENGINE_CHECK_EQ(v.state.wave, state.wave);
	}
	// The host is a tick ahead of what the client last heard; a zombie can also push a little. Within half a metre.
	ENGINE_CHECK(prediction_checks >= 20);
	ENGINE_CHECK(worst_prediction < 0.5f);
	// Each client's score lines agree with the host.
	ENGINE_CHECK(game.players[0].session->view(game.now).state.players == state.players);
}

ENGINE_TEST(dead_signal_players_leave_and_join_mid_run)
{
	Game game;
	auto &ana = game.join("Ana");
	game.join("Ben");
	game.play(300ms);
	game.host->start();
	game.play(10s);
	ana.leave();
	game.play(1s);
	ENGINE_CHECK_EQ(game.host->server()->player_count(), std::size_t{2});
	ENGINE_CHECK_EQ(game.host->simulation()->survivors().size(), std::size_t{2});
	auto &dan = game.join("Dan");
	game.play(1s);
	ENGINE_CHECK(dan.status() == Session::Status::Playing);
	ENGINE_CHECK_EQ(game.host->simulation()->survivors().size(), std::size_t{3});
	ENGINE_CHECK(dan.view(game.now).me_at.has_value());
	ENGINE_CHECK(dan.phase() == game.host->phase());
}

ENGINE_TEST(dead_signal_a_fifth_player_is_told_the_game_is_full)
{
	Game game;
	for (const char *name : {"Ana", "Ben", "Cat"}) {
		game.join(name);
	}
	game.play(300ms);
	auto &eve = game.join("Eve");
	game.play(300ms);
	ENGINE_CHECK(eve.status() == Session::Status::Ended);
	ENGINE_CHECK_EQ(eve.ended_because(), std::string("That game already has four players."));
}

ENGINE_TEST(dead_signal_clients_hear_when_the_host_leaves)
{
	Game game;
	auto &ana = game.join("Ana");
	game.play(300ms);
	game.host->leave();
	game.play(300ms);
	ENGINE_CHECK(ana.status() == Session::Status::Ended);
	ENGINE_CHECK_EQ(ana.ended_because(), std::string("The host ended the game."));
}
