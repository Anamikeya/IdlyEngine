#include "app.h"

#include <engine/player/game_hud.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dead_signal {

using namespace engine;
using engine::player::hud_centered;
using engine::player::hud_text;

namespace {

constexpr ImU32 white = IM_COL32(238, 242, 248, 255), dim = IM_COL32(170, 180, 195, 255), red = IM_COL32(235, 70, 60, 255),
				amber = IM_COL32(245, 190, 70, 255), shade = IM_COL32(6, 8, 12, 170);

ImU32 color_of(std::uint8_t slot, int alpha = 255)
{
	const auto c = ArenaView::player_color(slot);
	return IM_COL32(static_cast<int>(c[0] * 255), static_cast<int>(c[1] * 255), static_cast<int>(c[2] * 255), alpha);
}

std::string player_name(const WorldView &v, std::uint8_t slot)
{
	for (const auto &p : v.roster) {
		if (p.slot == slot) {
			return p.name;
		}
	}
	return "Player " + std::to_string(slot + 1);
}

const engine::net::EntityState *survivor_of(const WorldView &v, std::uint8_t slot)
{
	for (const auto &e : v.world.entities) {
		if (e.kind == static_cast<std::uint8_t>(Kind::Survivor) && e.owner == slot) {
			return &e;
		}
	}
	return nullptr;
}

void bar(ImDrawList *draw, ImVec2 at, ImVec2 size, float fraction, ImU32 fill)
{
	draw->AddRectFilled(at, {at.x + size.x, at.y + size.y}, IM_COL32(0, 0, 0, 150), size.y * 0.3f);
	draw->AddRectFilled(at, {at.x + size.x * std::clamp(fraction, 0.0f, 1.0f), at.y + size.y}, fill, size.y * 0.3f);
}

} // namespace

App::~App() = default;

Result<std::unique_ptr<App>> App::open(player::GameFiles files, Platform platform)
{
	std::unique_ptr<App> app(new App());
	app->platform_ = std::move(platform);
	auto view = ArenaView::open(std::move(files), app->platform_.mobile);
	if (!view) {
		return view.error();
	}
	app->view_ = std::move(view.value());
	for (const auto &p : app->view_->take_problems()) {
		app->log("Arena: " + p);
	}
	return app;
}

void App::log(const std::string &text) const
{
	if (platform_.log) {
		platform_.log(text);
	}
}

void App::play_solo()
{
	session_ = Session::solo(view_->arena(), platform_.player_name);
	screen_ = Screen::Game;
	log("Solo game started");
}

void App::host_game()
{
	if (!platform_.make_transport) {
		return;
	}
	auto transport = platform_.make_transport();
	if (!transport) {
		leave(std::string("The network could not start: ") + engine::net::to_string(transport.error()));
		return;
	}
	auto hosted = Session::host(view_->arena(), platform_.player_name, std::move(transport).value());
	if (!hosted) {
		leave(hosted.error() == engine::net::NetError::AddressInUse || hosted.error() == engine::net::NetError::ListenFailed
				  ? std::string("Another game is already hosted on this device.")
				  : std::string("The game could not be hosted: ") + engine::net::to_string(hosted.error()));
		return;
	}
	session_ = std::move(hosted).value();
	screen_ = Screen::Game;
	log("Hosting at " + (session_->address().empty() ? std::string("an unknown address") : session_->address()));
}

void App::join_game(const std::string &address)
{
	if (!platform_.make_transport) {
		return;
	}
	auto transport = platform_.make_transport();
	if (!transport) {
		leave(std::string("The network could not start: ") + engine::net::to_string(transport.error()));
		return;
	}
	std::string full = address;
	if (full.find(':') == std::string::npos) {
		full += ":" + std::to_string(default_port);
	}
	auto joined = Session::join(view_->arena(), platform_.player_name, std::move(transport).value(), full);
	if (!joined) {
		leave("\"" + address + "\" is not an address a game can be at.");
		return;
	}
	session_ = std::move(joined).value();
	listener_.reset();
	screen_ = Screen::Connecting;
	log("Joining " + full);
}

void App::leave(std::string why)
{
	if (session_) {
		session_->leave();
		session_.reset();
	}
	world_ = {};
	listener_.reset();
	if (why.empty()) {
		screen_ = Screen::Title;
	} else {
		message_ = std::move(why);
		screen_ = Screen::Ended;
		log(message_);
	}
}

bool App::controls_live() const
{
	return screen_ == Screen::Game && session_ && session_->status() == Session::Status::Playing &&
		   world_.state.phase != Phase::Over;
}

void App::back()
{
	switch (screen_) {
	case Screen::Game:
		screen_ = Screen::Paused;
		if (session_) {
			session_->set_paused(true);
		}
		break;
	case Screen::Paused:
		screen_ = Screen::Game;
		if (session_) {
			session_->set_paused(false);
		}
		break;
	case Screen::Join:
		listener_.reset();
		screen_ = Screen::Title;
		break;
	case Screen::Address:
		screen_ = Screen::Join;
		break;
	case Screen::Connecting:
	case Screen::Ended:
		leave();
		break;
	case Screen::Title:
		break;
	}
}

void App::focus_lost()
{
	if (screen_ == Screen::Game) {
		back();
	}
}

void App::update(std::chrono::nanoseconds now, double seconds, const Controls &controls, float width, float height)
{
	now_ = now;
	seconds_ = seconds;
	width_ = width;
	height_ = height;
	if (listener_) {
		listener_->poll(now);
	}
	input_ = {};
	if (controls_live()) {
		input_.move_x = std::clamp(controls.move_x, -1.0f, 1.0f);
		input_.move_y = std::clamp(controls.move_y, -1.0f, 1.0f);
		input_.aim_x = controls.aim_x;
		input_.aim_y = controls.aim_y;
		if (controls.aim_screen && world_.me_at) {
			// The mouse: face the point on the ground under it; the button fires.
			if (const auto ground = view_->to_ground((*controls.aim_screen)[0], (*controls.aim_screen)[1], width, height)) {
				const Vec2 to = *ground - *world_.me_at;
				const float l = length(to);
				if (l > 0.2f) {
					input_.aim_x = to.x / l * 0.5f; // Turns, does not fire by itself.
					input_.aim_y = to.z / l * 0.5f;
				}
			}
		}
		input_.buttons = controls.fire ? button_fire : 0;
		if (controls.fire && controls.aim_assist && world_.me_at && std::hypot(input_.aim_x, input_.aim_y) < 0.25f) {
			// The fire button held without aiming: face the nearest zombie in the open, if one is in range.
			const Vec2 me = *world_.me_at;
			float best = 16;
			std::optional<Vec2> target;
			for (const auto &e : world_.world.entities) {
				if (e.kind != static_cast<std::uint8_t>(Kind::Zombie) || (e.flags & flag_dying)) {
					continue;
				}
				const Vec2 to = Vec2{e.x, e.z} - me;
				const float l = length(to);
				if (l < 0.1f || l >= best || ray_to_wall(view_->arena(), me, to * (1 / l), l) < l - 0.3f) {
					continue;
				}
				best = l;
				target = to * (0.5f / l); // Turns, does not fire by itself: the button does.
			}
			if (target) {
				input_.aim_x = target->x;
				input_.aim_y = target->z;
			}
		}
		if (autopilot_) {
			input_ = bot_.think(world_, view_->arena());
		}
	}
	if (!session_) {
		return;
	}
	session_->update(now, input_);
	if (session_->status() == Session::Status::Ended) {
		leave(session_->ended_because());
		return;
	}
	if (screen_ == Screen::Connecting && session_->status() == Session::Status::Playing) {
		screen_ = Screen::Game;
		log("Joined");
	}
	world_ = session_->view(now);
	if (autopilot_ && session_->mode() == Mode::Solo) {
		if (world_.state.phase == Phase::Lobby) {
			session_->start();
		} else if (world_.state.phase == Phase::Over) {
			session_->restart();
		}
	}
}

Result<renderer::Frame> App::frame(double aspect)
{
	for (const auto &p : view_->take_problems()) {
		log("Drawing: " + p);
	}
	if (!session_) {
		// Behind the menus: the empty arena.
		WorldView empty;
		empty.me_at = Vec2{0, 0};
		return view_->frame(empty, aspect, seconds_);
	}
	return view_->frame(world_, aspect, seconds_);
}

bool App::ui_at(float x, float y) const
{
	return std::any_of(ui_rects_.begin(), ui_rects_.end(), [&](const auto &r) { return x >= r[0] && y >= r[1] && x <= r[2] && y <= r[3]; });
}

bool App::button(const char *label, ImVec2 at, ImVec2 size, bool enabled)
{
	ui_rects_.push_back({at.x - 6, at.y - 6, at.x + size.x + 6, at.y + size.y + 6});
	ImGui::SetCursorScreenPos(at);
	if (!enabled) {
		ImGui::BeginDisabled();
	}
	const bool pressed = ImGui::Button(label, size);
	if (!enabled) {
		ImGui::EndDisabled();
	}
	return pressed && enabled;
}

void App::ui(float width, float height, std::uint64_t scene_texture)
{
	const ImVec2 size{width, height};
	ui_rects_.clear();
	ImGui::SetNextWindowPos({0, 0});
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
	ImGui::Begin("##dead_signal", nullptr,
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
			ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleVar(2);
	if (scene_texture) {
		ImGui::SetCursorScreenPos({0, 0});
		ImGui::Image(ImTextureRef(static_cast<ImTextureID>(scene_texture)), size, {0, 1}, {1, 0});
	}
	ImDrawList *draw = ImGui::GetWindowDrawList();
	switch (screen_) {
	case Screen::Title: title_ui(draw, size); break;
	case Screen::Join: join_ui(draw, size); break;
	case Screen::Address: address_ui(draw, size); break;
	case Screen::Connecting: {
		const float u = platform_.ui_scale;
		draw->AddRectFilled({0, 0}, size, shade);
		hud_centered(draw, {size.x / 2, size.y / 2 - 40 * u}, 22 * u, white, ("Joining " + address_ + "...").c_str(), size.x * 0.9f);
		if (button("Cancel", {size.x / 2 - 90 * u, size.y / 2 + 10 * u}, {180 * u, 44 * u})) {
			leave();
		}
		break;
	}
	case Screen::Game:
	case Screen::Paused: game_ui(draw, size); break;
	case Screen::Ended: {
		const float u = platform_.ui_scale;
		draw->AddRectFilled({0, 0}, size, shade);
		hud_centered(draw, {size.x / 2, size.y / 2 - 50 * u}, 20 * u, white, message_.c_str(), size.x * 0.9f);
		if (button("OK", {size.x / 2 - 90 * u, size.y / 2 + 10 * u}, {180 * u, 44 * u})) {
			screen_ = Screen::Title;
		}
		break;
	}
	}
	ImGui::End();
}

void App::title_ui(ImDrawList *draw, ImVec2 size)
{
	const float u = platform_.ui_scale;
	draw->AddRectFilled({0, 0}, size, IM_COL32(6, 8, 12, 120));
	hud_centered(draw, {size.x / 2, size.y * 0.2f}, 46 * u, red, "DEAD SIGNAL");
	hud_centered(draw, {size.x / 2, size.y * 0.2f + 40 * u}, 13 * u, dim, "Hold out together. Get each other up.");
	const ImVec2 b{220 * u, 42 * u};
	float y = size.y * 0.2f + 75 * u;
	const float x = size.x / 2 - b.x / 2;
	const bool network = static_cast<bool>(platform_.make_transport);
	if (button("Play alone", {x, y}, b)) {
		play_solo();
	}
	y += b.y + 10 * u;
	if (button("Host a game", {x, y}, b, network)) {
		host_game();
	}
	y += b.y + 10 * u;
	if (button("Join a game", {x, y}, b, network)) {
		auto created = engine::net::BeaconListener::create();
		listener_ = created ? std::move(created).value() : nullptr;
		screen_ = Screen::Join;
	}
	y += b.y + 10 * u;
	if (platform_.quit && button("Quit", {x, y}, b)) {
		platform_.quit();
	}
}

void App::join_ui(ImDrawList *draw, ImVec2 size)
{
	const float u = platform_.ui_scale;
	draw->AddRectFilled({0, 0}, size, shade);
	hud_centered(draw, {size.x / 2, 40 * u}, 26 * u, white, "Join a game");
	const auto games = listener_ ? listener_->games(now_, std::chrono::seconds(3), game_name) : std::vector<engine::net::FoundGame>{};
	float y = 80 * u;
	const ImVec2 row{std::min(size.x * 0.8f, 480 * u), 46 * u};
	const float x = size.x / 2 - row.x / 2;
	if (!listener_) {
		hud_centered(draw, {size.x / 2, y + 20 * u}, 14 * u, dim, "This device cannot listen for games; type the host's address.", size.x * 0.9f);
	} else if (games.empty()) {
		hud_centered(draw, {size.x / 2, y + 20 * u}, 14 * u, dim, "Looking for games on this Wi-Fi...", size.x * 0.9f);
	}
	int index = 0;
	for (const auto &g : games) {
		if (y > size.y - 120 * u) {
			break;
		}
		char label[160];
		std::snprintf(label, sizeof label, "%s's game   %u/%u%s##g%d", g.info.session.c_str(), static_cast<unsigned>(g.info.players),
			static_cast<unsigned>(g.info.max_players), g.info.game_version != game_version ? "   (another version)" : "", index++);
		const bool can = g.info.open && g.info.game_version == game_version;
		if (button(label, {x, y}, row, can)) {
			address_ = g.address;
			join_game(g.address);
			return;
		}
		y += row.y + 8 * u;
	}
	const ImVec2 b{200 * u, 42 * u};
	if (button("Type an address", {size.x / 2 - b.x - 6 * u, size.y - 60 * u}, b)) {
		if (address_.empty()) {
			// The same network as this device, most likely: its first three numbers.
			const std::string mine = engine::net::local_ipv4_address();
			const auto dot = mine.rfind('.');
			address_ = dot == std::string::npos ? std::string() : mine.substr(0, dot + 1);
		}
		screen_ = Screen::Address;
	}
	if (button("Back", {size.x / 2 + 6 * u, size.y - 60 * u}, b)) {
		back();
	}
}

void App::address_ui(ImDrawList *draw, ImVec2 size)
{
	const float u = platform_.ui_scale;
	draw->AddRectFilled({0, 0}, size, shade);
	hud_centered(draw, {size.x / 2, 30 * u}, 18 * u, dim, "The host's address (shown in its lobby)");
	hud_centered(draw, {size.x / 2, 62 * u}, 28 * u, white, (address_.empty() ? std::string("_") : address_ + "_").c_str());
	// A keypad: no keyboard needed on a phone.
	static constexpr const char *keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "<"};
	const ImVec2 key{std::min(72 * u, (size.y - 150 * u) / 4.6f * 1.6f), std::min(42 * u, (size.y - 150 * u) / 4.6f)};
	const float left = size.x / 2 - (key.x * 3 + 16 * u) / 2;
	float top = 90 * u;
	for (int i = 0; i < 12; ++i) {
		const ImVec2 at{left + static_cast<float>(i % 3) * (key.x + 8 * u), top + static_cast<float>(i / 3) * (key.y + 8 * u)};
		if (button(keys[i], at, key)) {
			if (keys[i][0] == '<') {
				if (!address_.empty()) {
					address_.pop_back();
				}
			} else if (address_.size() < 21) {
				address_ += keys[i];
			}
		}
	}
	const ImVec2 b{150 * u, 42 * u};
	const float y = top + 4 * (key.y + 8 * u) + 6 * u;
	if (button("Join", {size.x / 2 - b.x - 6 * u, y}, b, address_.size() >= 7)) {
		join_game(address_);
	}
	if (button("Back", {size.x / 2 + 6 * u, y}, b)) {
		back();
	}
}

void App::game_ui(ImDrawList *draw, ImVec2 size)
{
	const float u = platform_.ui_scale;
	const auto &st = world_.state;
	// Over every other survivor: a health bar, and when down how far a revive has come.
	for (const auto &e : world_.world.entities) {
		if (e.kind != static_cast<std::uint8_t>(Kind::Survivor)) {
			continue;
		}
		const auto at = view_->to_screen(e.x, 2.15f, e.z, size.x, size.y);
		if (!at) {
			continue;
		}
		const ImVec2 p{(*at)[0], (*at)[1]};
		if (e.owner != world_.me) {
			hud_centered(draw, {p.x, p.y - 12 * u}, 11 * u, color_of(e.owner), player_name(world_, e.owner).c_str());
		}
		bar(draw, {p.x - 22 * u, p.y - 2 * u}, {44 * u, 5 * u}, static_cast<float>(e.health) / 100.0f, color_of(e.owner));
		if (e.flags & flag_down) {
			hud_centered(draw, {p.x, p.y + 14 * u}, 12 * u, red, "DOWN");
			for (const auto &score : st.players) {
				if (score.slot == e.owner && score.revive_percent > 0) {
					bar(draw, {p.x - 22 * u, p.y + 24 * u}, {44 * u, 5 * u}, static_cast<float>(score.revive_percent) / 100.0f, white);
				}
			}
		}
	}

	// Top: the wave.
	char line[128] = "";
	switch (st.phase) {
	case Phase::Lobby: std::snprintf(line, sizeof line, "LOBBY"); break;
	case Phase::Intermission:
		std::snprintf(line, sizeof line, "WAVE %u IN %d", static_cast<unsigned>(st.wave + 1), static_cast<int>(std::ceil(st.timer)));
		break;
	case Phase::Wave:
		std::snprintf(line, sizeof line, "WAVE %u   %u LEFT", static_cast<unsigned>(st.wave), static_cast<unsigned>(st.zombies_left));
		break;
	case Phase::Over: break;
	}
	if (line[0]) {
		hud_centered(draw, {size.x / 2, 22 * u}, 20 * u, st.phase == Phase::Intermission ? amber : white, line);
	}
	// Top left: everyone, with their health.
	float y = 12 * u;
	for (const auto &p : world_.roster) {
		const auto *s = survivor_of(world_, p.slot);
		draw->AddCircleFilled({16 * u, y + 7 * u}, 5 * u, color_of(p.slot));
		std::string text = p.name + (p.slot == world_.me ? " (you)" : "");
		hud_text(draw, {26 * u, y}, 12 * u, white, text.c_str());
		if (s) {
			bar(draw, {26 * u, y + 15 * u}, {80 * u, 4 * u}, static_cast<float>(s->health) / 100.0f, (s->flags & flag_down) ? red : color_of(p.slot));
		}
		y += 26 * u;
	}
	// Top right: kills, then the pause button.
	char kills[48];
	std::snprintf(kills, sizeof kills, "%u KILLS", st.kills);
	hud_centered(draw, {size.x - 110 * u, 22 * u}, 14 * u, dim, kills);
	const float s = 40 * u;
	if (screen_ == Screen::Game && button("II", {size.x - s - 12 * u, 12 * u}, {s, s})) {
		back();
	}
	// Bottom: this player's health, or that it is down.
	if (const auto *me = survivor_of(world_, world_.me)) {
		if (me->flags & flag_down) {
			const bool alone = world_.roster.size() <= 1;
			hud_centered(draw, {size.x / 2, size.y - 60 * u}, 20 * u, red, "YOU'RE DOWN");
			hud_centered(draw, {size.x / 2, size.y - 36 * u}, 12 * u, white, alone ? "" : "Stay put: a teammate standing by you gets you up.");
		} else if (st.phase != Phase::Over) {
			bar(draw, {size.x / 2 - 90 * u, size.y - 24 * u}, {180 * u, 9 * u}, static_cast<float>(me->health) / 100.0f,
				me->health > 30 ? IM_COL32(90, 210, 120, 230) : red);
		}
	}
	if (session_ && session_->mode() == Mode::Client && session_->ping_ms() > 0) {
		char ping[32];
		std::snprintf(ping, sizeof ping, "%d ms", session_->ping_ms());
		hud_text(draw, {size.x - 60 * u, 50 * u}, 10 * u, dim, ping);
	}
	if (platform_.touch && controls_live() && st.phase != Phase::Lobby) {
		hud_centered(draw, {size.x * 0.2f, size.y - 14 * u}, 10 * u, IM_COL32(230, 236, 245, 90), "MOVE");
		hud_centered(draw, {size.x * 0.6f, size.y - 14 * u}, 10 * u, IM_COL32(230, 236, 245, 90), "AIM");
	}

	if (st.phase == Phase::Lobby) {
		lobby_panel(draw, size);
	} else if (st.phase == Phase::Over) {
		results_panel(draw, size);
	}
	if (screen_ == Screen::Paused) {
		draw->AddRectFilled({0, 0}, size, shade);
		const bool solo = session_ && session_->mode() == Mode::Solo;
		hud_centered(draw, {size.x / 2, size.y / 2 - 80 * u}, 30 * u, white, solo ? "PAUSED" : "MENU");
		if (!solo) {
			hud_centered(draw, {size.x / 2, size.y / 2 - 50 * u}, 12 * u, dim, "The game goes on for everyone else.");
		}
		const ImVec2 b{200 * u, 42 * u};
		if (button("Resume", {size.x / 2 - b.x / 2, size.y / 2 - 20 * u}, b)) {
			back();
		}
		const char *leave_label = session_ && session_->mode() == Mode::Host ? "End the game" : "Leave";
		if (button(leave_label, {size.x / 2 - b.x / 2, size.y / 2 + 32 * u}, b)) {
			leave();
		}
	}
}

void App::lobby_panel(ImDrawList *draw, ImVec2 size)
{
	if (screen_ != Screen::Game || !session_) {
		return;
	}
	const float u = platform_.ui_scale;
	const ImVec2 at{size.x / 2 - 170 * u, 46 * u}, end{size.x / 2 + 170 * u, 46 * u + 92 * u};
	draw->AddRectFilled(at, end, IM_COL32(8, 10, 16, 190), 8 * u);
	ui_rects_.push_back({at.x, at.y, end.x, end.y});
	std::string first;
	switch (session_->mode()) {
	case Mode::Solo: first = "Walk about, then start when you are ready."; break;
	case Mode::Host:
		first = session_->address().empty() ? std::string("Others join from Join a game on the same Wi-Fi.")
											: "Others join from Join a game, or at " + session_->address();
		break;
	case Mode::Client: first = "Waiting for the host to start."; break;
	}
	hud_centered(draw, {size.x / 2, at.y + 16 * u}, 12 * u, white, first.c_str(), 330 * u);
	char players[64];
	std::snprintf(players, sizeof players, "%zu of 4 players", world_.roster.size());
	hud_centered(draw, {size.x / 2, at.y + 36 * u}, 12 * u, dim, players);
	if (session_->is_host() && button("Start", {size.x / 2 - 80 * u, at.y + 50 * u}, {160 * u, 34 * u})) {
		session_->start();
		log("Run started with " + std::to_string(world_.roster.size()) + " players");
	}
}

void App::results_panel(ImDrawList *draw, ImVec2 size)
{
	if (screen_ != Screen::Game || !session_) {
		return;
	}
	const float u = platform_.ui_scale;
	const auto &st = world_.state;
	draw->AddRectFilled({0, 0}, size, IM_COL32(20, 4, 4, 150));
	hud_centered(draw, {size.x / 2, 50 * u}, 34 * u, red, "THE SIGNAL IS LOST");
	char line[96];
	std::snprintf(line, sizeof line, "Reached wave %u   %u zombies down", static_cast<unsigned>(st.best_wave), st.kills);
	hud_centered(draw, {size.x / 2, 84 * u}, 15 * u, white, line);
	float y = 112 * u;
	hud_text(draw, {size.x / 2 - 150 * u, y}, 11 * u, dim, "PLAYER");
	hud_text(draw, {size.x / 2 + 20 * u, y}, 11 * u, dim, "KILLS");
	hud_text(draw, {size.x / 2 + 75 * u, y}, 11 * u, dim, "REVIVES");
	hud_text(draw, {size.x / 2 + 135 * u, y}, 11 * u, dim, "DOWNS");
	y += 18 * u;
	for (const auto &p : st.players) {
		hud_text(draw, {size.x / 2 - 150 * u, y}, 13 * u, color_of(p.slot), player_name(world_, p.slot).c_str());
		const std::string k = std::to_string(p.kills), r = std::to_string(p.revives), d = std::to_string(p.downs);
		hud_text(draw, {size.x / 2 + 20 * u, y}, 13 * u, white, k.c_str());
		hud_text(draw, {size.x / 2 + 75 * u, y}, 13 * u, white, r.c_str());
		hud_text(draw, {size.x / 2 + 135 * u, y}, 13 * u, white, d.c_str());
		y += 20 * u;
	}
	const ImVec2 b{180 * u, 40 * u};
	const float by = std::max(y + 14 * u, size.y - 60 * u);
	if (session_->is_host()) {
		if (button("Play again", {size.x / 2 - b.x - 6 * u, by}, b)) {
			session_->restart();
		}
	} else {
		hud_centered(draw, {size.x / 2 - b.x / 2 - 6 * u, by + b.y / 2}, 12 * u, dim, "The host can play again");
	}
	if (button(session_->mode() == Mode::Host ? "End the game" : "Leave", {size.x / 2 + 6 * u, by}, b)) {
		leave();
	}
}

} // namespace dead_signal
