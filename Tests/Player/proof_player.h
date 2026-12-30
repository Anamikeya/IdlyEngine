#pragma once
// Plays the interaction proof as a person would, for its tests and pictures (Milestone 14, slices 1c and 2c): a few words say where to
// walk and what to press, and every tick becomes the same keys, stick or screen that a person's hands would give.
//   go <x> <z>      walks there with the camera wherever it is; gives up after 5 seconds
//   look <x> <z>    turns the camera that way with the mouse; gives up after 5 seconds
//   press <action>  for one tick; `hold <action>` and `release <action>` for longer
//   push <right> <forward>   the stick, until the next push
//   done            until the action is over; gives up after 20 seconds
//   wait <ticks>
#include <engine/player/headless.h>
#include <engine/player/interaction_proof.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace engine::test {

// What the engine says of the person who is played, in the words the proof's tests go by.
struct ProofReport {
	std::string action;  // What the action is called, in small letters, or "get up"; empty while they walk about or sit.
	std::string step;    // walk, step up, take, pull (while the thing moves), let go; step in, sit, rise, step out.
	std::string posture; // "standing", "chair" or "table".
	struct {
		double x = 0, y = 0, z = 0, facing = 0;
	} body;
	double chair = 0, drawer = 0, door = 0; // Metres pulled out, and degrees opened.
	bool chair_out = false, drawer_open = false, door_open = false, light = false; // The states, which change in one tick.
	std::string object;              // What the hand goes to.
	std::array<bool, 2> touching{};  // Left, right: the palm is on its grip.
	bool folder_held = false;
	std::array<bool, 2> planted{};   // Left, right: the foot stands on the floor.
};

class ProofPlayer {
public:
	enum class Device { Keys, Pad, Touch };

	ProofPlayer(std::unique_ptr<player::PlayerGame> game, const std::string& plan, Device device = Device::Keys)
		: game_(std::move(game)), map_(*game_->input_bindings()), device_(device)
	{
		std::istringstream lines(plan);
		for (std::string line; std::getline(lines, line);) {
			std::istringstream words(line.substr(0, line.find('#')));
			Order order;
			if (words >> order.word) {
				if (order.word == "press" || order.word == "hold" || order.word == "release") {
					words >> order.action;
				} else {
					words >> order.a >> order.b;
				}
				orders_.push_back(order);
			}
		}
		(void)game_->choose(player::Choice::Play);
	}

	static std::unique_ptr<player::PlayerGame> open(const std::filesystem::path& project)
	{
		auto files = player::open_game_folder(project);
		if (!files) {
			return nullptr;
		}
		auto game = player::PlayerGame::open(std::move(files.value()), false, std::make_shared<player::ProofKeys>());
		return game ? std::move(game.value()) : nullptr;
	}

	[[nodiscard]] player::PlayerGame& game() { return *game_; }
	[[nodiscard]] std::size_t order_number() const { return next_; }
	[[nodiscard]] std::size_t orders() const { return orders_.size(); }
	[[nodiscard]] bool finished() const { return next_ >= orders_.size(); }
	[[nodiscard]] bool gave_up() const { return gave_up_; }
	// Where in the plan it gave up.
	[[nodiscard]] std::string order() const { return given_up_; }
	[[nodiscard]] ProofReport report() const
	{
		using gameplay::InteractionStep;
		ProofReport r;
		auto& run = game_->run();
		const auto& things = *run.interactions();
		const EntityId hero = run.game()->controlled();
		const auto status = run.game()->character_status(hero);
		if (status) r.body = {double(status->place.feet.x), double(status->place.feet.y), double(status->place.feet.z), status->place.facing};
		const auto state = [&](const char* key, const char* name) { return things.state(things.find(key), name).value_or(""); };
		r.chair_out = state("chair", "spot") != "tucked";
		r.drawer_open = state("drawer", "drawer") == "open";
		r.door_open = state("door", "door") == "open";
		r.light = state("switch", "light") == "on";
		const auto local = [&](const char* name) { return run.scene().local_transform(named(name)).value_or(Transform{}); };
		r.chair = local("Chair").position.z;
		r.drawer = local("Drawer").position.z;
		const auto turn = local("Leaf").rotation;
		r.door = 2 * std::asin(std::clamp(-turn.y, -1.0, 1.0)) * 180 / 3.14159265358979323846;
		const auto actor = things.actor(hero);
		r.folder_held = things.held(things.find("folder")).has_value();
		const auto& body = actor.body;
		r.posture = actor.posture == "standing" ? "standing" : body.key == "chair" ? "chair" : "table";
		r.planted = run.feet_down(hero);
		if (!body.object || body.step == InteractionStep::Loop) return r;
		const auto data = things.data(body.object);
		const auto* action = data->action(body.action);
		const bool stay = action->kind == assets::ObjectAction::Kind::Stay;
		const auto picture = things.picture(hero);
		const std::string text = body.then.empty() ? action->text : data->action(body.then)->text;
		for (const char c : text) r.action += c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
		int touch = 0;
		for (const auto& reach : things.data(hero)->character->reaches) {
			if (action->enter_reach && reach.clip == picture.body.name) touch = int(reach.touch * 60 + 0.5);
		}
		const bool put = action->kind == assets::ObjectAction::Kind::Put;
		if (put) touch = 48; // The way over an edge first.
		switch (body.step) {
		case InteractionStep::Approach: r.step = "walk"; break;
		case InteractionStep::Align: r.step = stay ? "step in" : "step up"; break;
		case InteractionStep::Enter: r.step = stay ? "sit" : int(body.ticks) <= touch ? "take" : "pull"; break;
		default:
			r.step = !stay ? "let go" : picture.body.name == action->leave ? "rise" : "step out";
			if (stay) r.action = "get up";
		}
		if (body.step == InteractionStep::Enter && !stay) {
			for (std::size_t i = 0; i < 2; ++i) r.touching[i] = picture.hands[i].contact && int(body.ticks) > touch - (action->take || put ? 1 : 0);
			r.object = body.key;
		}
		return r;
	}

	// What is on the screen to read: the action whose key does it, or nothing where it is only said, and the words.
	[[nodiscard]] std::vector<std::pair<std::string, std::string>> prompts() const
	{
		std::vector<std::pair<std::string, std::string>> all;
		const auto hud = game_->game()->hud();
		if (!hud.last_event.empty() && hud.last_event_age < 1.6) all.emplace_back("", hud.last_event);
		const auto& offer = game_->run().chooser()->offer();
		for (const auto& line : offer.lines) all.emplace_back(line.marked && line.why.empty() ? "Interact" : "", line.why.empty() ? line.text : line.text + ": " + line.why);
		if (!offer.way_out.empty()) all.emplace_back(offer.way_out_marked ? "Interact" : "", offer.way_out);
		if (!offer.doing.empty()) all.emplace_back("", offer.doing);
		return all;
	}

	[[nodiscard]] EntityId named(const std::string& name) const
	{
		const auto& scene = game_->run().scene();
		for (const EntityId id : scene.ids()) {
			if (const auto record = scene.inspect(id); record && record->name == name) {
				return id;
			}
		}
		return 0;
	}

	// The input of the next frame, after `ticks` more ticks have gone by.
	gameplay::InputFrame input(int ticks = 1)
	{
		std::string tapped;
		while (!finished()) {
			auto& order = orders_[next_];
			const bool fresh = order.waited == 0;
			order.waited += ticks;
			bool over = true;
			if (order.word == "go") {
				over = !walk(order.a, order.b) || order.waited > 300;
				gave_up_ = gave_up_ || order.waited > 300;
				if (over) {
					push(0, 0);
				}
			} else if (order.word == "look") {
				over = !turn(order.a, order.b) || order.waited > 300;
				gave_up_ = gave_up_ || order.waited > 300;
			} else if (order.word == "press") {
				if (fresh) {
					tapped = order.action;
					break; // Held in this frame, let go in the next.
				}
			} else if (order.word == "hold") {
				held_.push_back(order.action);
			} else if (order.word == "release") {
				std::erase(held_, order.action);
			} else if (order.word == "push") {
				push(order.a, order.b);
			} else if (order.word == "done") {
				over = !fresh && report().action.empty();
				if (order.waited > 1200) {
					over = gave_up_ = true;
				}
			} else if (order.word == "wait") {
				over = order.waited > int(order.a);
			}
			if (gave_up_ && given_up_.empty()) {
				given_up_ = "order " + std::to_string(next_) + ", " + order.word + " " + std::to_string(order.a) + " " + std::to_string(order.b) + ", at " + std::to_string(report().body.x) + " " + std::to_string(report().body.z);
			}
			if (!over) {
				break;
			}
			++next_;
		}
		give(tapped);
		return map_.take(ticks / 60.0);
	}
	// One frame of the player's own loop.
	void frame(const gameplay::InputFrame& input, int ticks = 1, bool draw = true)
	{
		if (auto* g = game_->game(); g && (input.look_x != 0 || input.look_y != 0)) {
			g->look(input.look_x, input.look_y);
		}
		game_->set_input(input);
		game_->update(runtime::PlaySession::fixed_step * ticks);
		if (auto* g = game_->game()) {
			g->update_view();
		}
		if (draw) {
			(void)game_->frame(16.0 / 9);
		}
	}

private:
	struct Order {
		std::string word, action;
		double a = 0, b = 0;
		int waited = 0;
	};

	bool walk(double x, double z)
	{
		const auto body = game_->run().scene().world_transform(named("Player")), eye = game_->run().scene().world_transform(named("Eye"));
		if (!body || !eye) {
			return false;
		}
		const double dx = x - body->matrix[12], dz = z - body->matrix[14], away = std::hypot(dx, dz);
		if (away < 0.05) {
			return false;
		}
		const double yaw = std::atan2(eye->matrix[8], eye->matrix[10]); // It looks along -Z.
		push((dx * std::cos(yaw) - dz * std::sin(yaw)) / away * std::min(1.0, away * 4 + 0.3), (-dx * std::sin(yaw) - dz * std::cos(yaw)) / away * std::min(1.0, away * 4 + 0.3));
		return true;
	}
	bool turn(double x, double z)
	{
		const auto body = game_->run().scene().world_transform(named("Player")), eye = game_->run().scene().world_transform(named("Eye"));
		if (!body || !eye) {
			return false;
		}
		const double yaw = std::atan2(eye->matrix[8], eye->matrix[10]), wanted = std::atan2(body->matrix[12] - x, body->matrix[14] - z);
		const double left = std::remainder(wanted - yaw, 6.283185307179586);
		if (std::abs(left) < 0.03) {
			return false;
		}
		map_.move_mouse(-std::clamp(left * 0.2, -0.06, 0.06) / 0.0022, 0);
		return true;
	}
	void push(double right, double forward)
	{
		right_ = right;
		forward_ = forward;
	}
	void give(const std::string& tapped)
	{
		std::vector<std::string> down = held_;
		if (!tapped.empty()) {
			down.push_back(tapped);
		}
		if (device_ == Device::Touch) {
			map_.set_screen_touch({down, tapped.empty() ? std::vector<std::string>{} : std::vector{tapped}, {{"move_x", float(right_)}, {"move_y", float(forward_)}}, {}});
			return;
		}
		gameplay::PadState pad;
		pad.connected = true;
		pad.axes[0] = float(right_);
		pad.axes[1] = float(-forward_);
		std::map<int, bool> keys{{'W', device_ == Device::Keys && forward_ > 0.38}, {'S', device_ == Device::Keys && forward_ < -0.38}, {'D', device_ == Device::Keys && right_ > 0.38},
			{'A', device_ == Device::Keys && right_ < -0.38}, {'E', false}, {258, false}, {'V', false}, {'G', false}};
		for (const auto& action : down) {
			const int key = action == "Interact" ? 'E' : action == "InteractNext" ? 258 : action == "PutDown" ? 'G' : 'V'; // On a pad Y, the left bumper, X and Back.
			const int button = action == "Interact" ? 3 : action == "InteractNext" ? 4 : action == "PutDown" ? 2 : 6;
			keys[key] = device_ == Device::Keys;
			pad.buttons[std::size_t(button)] = true;
		}
		if (device_ == Device::Pad) {
			map_.set_gamepad(pad);
			return;
		}
		for (const auto& [key, is_down] : keys) {
			map_.set(key, is_down);
		}
	}

	std::unique_ptr<player::PlayerGame> game_;
	gameplay::InputMap map_;
	Device device_;
	std::vector<Order> orders_;
	std::size_t next_ = 0;
	std::vector<std::string> held_;
	double right_ = 0, forward_ = 0;
	bool gave_up_ = false;
	std::string given_up_;
};

} // namespace engine::test
