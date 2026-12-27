#pragma once
// Plays the interaction proof as a person would, for its tests and pictures (Milestone 14, slice 1c): a few words say where to
// walk and what to press, and every tick becomes the same keys, stick or screen that a person's hands would give.
//   go <x> <z>      walks there with the camera wherever it is; gives up after 5 seconds
//   look <x> <z>    turns the camera that way with the mouse; gives up after 5 seconds
//   press <action>  for one tick; `hold <action>` and `release <action>` for longer
//   push <right> <forward>   the stick, until the next push
//   done            until the driver's action is over; gives up after 20 seconds
//   wait <ticks>
#include <engine/player/headless.h>
#include <engine/player/interaction_proof.h>

#include <algorithm>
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
		auto game = player::PlayerGame::open(std::move(files.value()), false, player::interaction_proof());
		return game ? std::move(game.value()) : nullptr;
	}

	[[nodiscard]] player::PlayerGame& game() { return *game_; }
	[[nodiscard]] bool finished() const { return next_ >= orders_.size(); }
	[[nodiscard]] bool gave_up() const { return gave_up_; }
	[[nodiscard]] player::ProofReport report() const { return player::proof_report(game_->run()).value_or(player::ProofReport{}); }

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
			{'A', device_ == Device::Keys && right_ < -0.38}, {'E', false}, {'R', false}, {'V', false}};
		for (const auto& action : down) {
			const int key = action == "Interact" ? 'E' : action == "Other" ? 'R' : 'V', button = action == "Interact" ? 0 : action == "Other" ? 2 : 3;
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
};

} // namespace engine::test
