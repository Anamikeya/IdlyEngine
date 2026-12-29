// Game-defined input (Milestone 10, slice 6): bindings, their text in Game.project, and the map from devices to a frame.
#include <engine/gameplay/input.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>
#include <utility>

namespace engine::gameplay {

namespace {

struct Named {
	std::string_view name;
	int code;
};

// GLFW's key codes (GLFW/glfw3.h); gameplay does not include GLFW. Escape is left out: it pauses the game.
constexpr Named key_table[] = {
	{"Space", 32}, {"Apostrophe", 39}, {"Comma", 44}, {"Minus", 45}, {"Period", 46}, {"Slash", 47},
	{"0", 48}, {"1", 49}, {"2", 50}, {"3", 51}, {"4", 52}, {"5", 53}, {"6", 54}, {"7", 55}, {"8", 56}, {"9", 57},
	{"Semicolon", 59}, {"Equal", 61},
	{"A", 65}, {"B", 66}, {"C", 67}, {"D", 68}, {"E", 69}, {"F", 70}, {"G", 71}, {"H", 72}, {"I", 73}, {"J", 74},
	{"K", 75}, {"L", 76}, {"M", 77}, {"N", 78}, {"O", 79}, {"P", 80}, {"Q", 81}, {"R", 82}, {"S", 83}, {"T", 84},
	{"U", 85}, {"V", 86}, {"W", 87}, {"X", 88}, {"Y", 89}, {"Z", 90},
	{"LeftBracket", 91}, {"Backslash", 92}, {"RightBracket", 93}, {"Grave", 96},
	{"Enter", 257}, {"Tab", 258}, {"Backspace", 259}, {"Insert", 260}, {"Delete", 261},
	{"Right", 262}, {"Left", 263}, {"Down", 264}, {"Up", 265}, {"PageUp", 266}, {"PageDown", 267}, {"Home", 268}, {"End", 269},
	{"CapsLock", 280},
	{"F1", 290}, {"F2", 291}, {"F3", 292}, {"F4", 293}, {"F5", 294}, {"F6", 295}, {"F7", 296}, {"F9", 298}, {"F10", 299},
	{"F11", 300}, {"F12", 301},
	{"Keypad0", 320}, {"Keypad1", 321}, {"Keypad2", 322}, {"Keypad3", 323}, {"Keypad4", 324}, {"Keypad5", 325},
	{"Keypad6", 326}, {"Keypad7", 327}, {"Keypad8", 328}, {"Keypad9", 329},
	{"LeftShift", 340}, {"LeftControl", 341}, {"LeftAlt", 342}, {"RightShift", 344}, {"RightControl", 345}, {"RightAlt", 346},
};
constexpr Named mouse_button_table[] = {
	{"Left", 0}, {"Right", 1}, {"Middle", 2}, {"Button4", 3}, {"Button5", 4}, {"Button6", 5}, {"Button7", 6}, {"Button8", 7},
};
constexpr Named mouse_axis_table[] = {{"X", 0}, {"Y", 1}};
constexpr Named pad_button_table[] = {
	{"A", 0}, {"B", 1}, {"X", 2}, {"Y", 3}, {"LeftBumper", 4}, {"RightBumper", 5}, {"Back", 6}, {"Start", 7}, {"Guide", 8},
	{"LeftThumb", 9}, {"RightThumb", 10}, {"DpadUp", 11}, {"DpadRight", 12}, {"DpadDown", 13}, {"DpadLeft", 14},
};
constexpr Named pad_axis_table[] = {
	{"LeftX", 0}, {"LeftY", 1}, {"RightX", 2}, {"RightY", 3}, {"LeftTrigger", 4}, {"RightTrigger", 5},
};

bool same_letters(std::string_view a, std::string_view b) noexcept
{
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
		const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
		return lower(x) == lower(y);
	});
}
template <std::size_t N>
std::optional<int> find_code(const Named (&table)[N], std::string_view name) noexcept
{
	for (const auto& entry : table)
		if (same_letters(entry.name, name)) return entry.code;
	return std::nullopt;
}
template <std::size_t N>
std::string_view find_name(const Named (&table)[N], int code) noexcept
{
	for (const auto& entry : table)
		if (entry.code == code) return entry.name;
	return {};
}

std::vector<std::string_view> words(std::string_view s)
{
	std::vector<std::string_view> out;
	while (true) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
		if (s.empty()) return out;
		const auto end = std::min(s.find_first_of(" \t"), s.size());
		out.push_back(s.substr(0, end));
		s.remove_prefix(end);
	}
}

bool valid_name(std::string_view name) noexcept
{
	if (name.empty() || name.size() > max_input_name) return false;
	if (!((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= 'a' && name[0] <= 'z'))) return false;
	return std::all_of(name.begin(), name.end(), [](char c) {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
	});
}

Error bad(const std::string& message) { return fail(ErrorCode::ParseError, message); }

// The quoted name at the start of a line's value; `rest` is what follows it.
Result<std::string> quoted_name(std::string_view value, std::string_view& rest, std::string_view what)
{
	while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
	if (value.size() < 2 || value.front() != '"')
		return bad(std::string(what) + " starts with its name in quotes, such as \"Jump\"");
	const auto close = value.find('"', 1);
	if (close == std::string_view::npos) return bad(std::string(what) + "'s name has no closing quote");
	std::string name(value.substr(1, close - 1));
	if (!valid_name(name))
		return bad("'" + name + "' is not a name for " + std::string(what) + ": 1 to " + std::to_string(max_input_name) +
			" letters, digits or '_', starting with a letter");
	rest = value.substr(close + 1);
	return name;
}

std::optional<float> number(std::string_view s)
{
	float value = 0;
	const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
	if (error != std::errc{} || end != s.data() + s.size() || !std::isfinite(value)) return std::nullopt;
	return value;
}

// One binding word; `axis` allows the forms only an axis takes (keys:, mouse:X and Y). Appends one or two bindings.
Result<void> parse_binding(std::string_view word, bool axis, std::vector<InputBinding>& out)
{
	const auto colon = word.find(':');
	if (colon == std::string_view::npos) return bad("'" + std::string(word) + "' is not a binding such as key:Space, mouse:Left or pad:A");
	const std::string_view kind = word.substr(0, colon);
	std::string_view what = word.substr(colon + 1);
	float sign = 1;
	if (kind != "keys" && what.size() > 1 && (what.back() == '-' || what.back() == '+')) {
		sign = what.back() == '-' ? -1.0f : 1.0f;
		what.remove_suffix(1);
	}
	const auto unknown = [&](std::string_view of) {
		return bad("'" + std::string(what) + "' is not a " + std::string(of) + " (in '" + std::string(word) + "'; docs/PLAYER.md lists them)");
	};
	if (kind == "key") {
		const auto key = find_code(key_table, what);
		if (!key) return unknown("key name");
		out.push_back({InputSource::Key, *key, sign});
	} else if (kind == "keys") {
		if (!axis) return bad("keys: is for an axis, one key against another; an action takes key: for each key");
		const auto comma = what.find(',');
		const auto negative = comma == std::string_view::npos ? std::nullopt : find_code(key_table, what.substr(0, comma));
		const auto positive = comma == std::string_view::npos ? std::nullopt : find_code(key_table, what.substr(comma + 1));
		if (!negative || !positive) return bad("'" + std::string(word) + "' is not two key names, the negative then the positive, such as keys:S,W");
		out.push_back({InputSource::Key, *negative, -1});
		out.push_back({InputSource::Key, *positive, 1});
	} else if (kind == "mouse") {
		if (const auto button = find_code(mouse_button_table, what)) {
			out.push_back({InputSource::MouseButton, *button, sign});
		} else if (const auto movement = find_code(mouse_axis_table, what)) {
			if (!axis) return bad("mouse:" + std::string(what) + " is the mouse's movement: it drives an axis, not an action");
			out.push_back({InputSource::MouseAxis, *movement, sign});
		} else {
			return unknown("mouse button or axis");
		}
	} else if (kind == "pad") {
		if (const auto button = find_code(pad_button_table, what)) out.push_back({InputSource::PadButton, *button, sign});
		else if (const auto stick = find_code(pad_axis_table, what)) out.push_back({InputSource::PadAxis, *stick, sign});
		else return unknown("gamepad button or axis");
	} else {
		return bad("'" + std::string(kind) + ":' is not key:, keys:, mouse: or pad:");
	}
	return {};
}

std::string quote(const std::string& name) { return "\"" + name + "\""; }

std::string number_text(float value)
{
	char buffer[32];
	const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value);
	return error == std::errc{} ? std::string(buffer, end) : std::string("0");
}

std::string bindings_text(const std::vector<InputBinding>& bindings, bool axis)
{
	std::string out;
	for (std::size_t i = 0; i < bindings.size(); ++i) {
		const auto& b = bindings[i];
		// A key against the key after it: keys:<negative>,<positive>.
		if (axis && i + 1 < bindings.size() && b.source == InputSource::Key && b.sign < 0 && bindings[i + 1].source == InputSource::Key &&
			bindings[i + 1].sign > 0) {
			out += " keys:" + std::string(find_name(key_table, b.code)) + "," + std::string(find_name(key_table, bindings[i + 1].code));
			++i;
			continue;
		}
		out += " " + write_input_binding(b);
	}
	return out;
}

} // namespace

std::optional<std::size_t> InputBindings::action_index(std::string_view name) const noexcept
{
	for (std::size_t i = 0; i < actions.size(); ++i)
		if (actions[i].name == name) return i;
	return std::nullopt;
}

std::optional<std::size_t> InputBindings::axis_index(std::string_view name) const noexcept
{
	for (std::size_t i = 0; i < axes.size(); ++i)
		if (axes[i].name == name) return i;
	return std::nullopt;
}

InputBindings InputBindings::shooter_defaults()
{
	using S = InputSource;
	const auto key = [](int k, float sign = 1) { return InputBinding{S::Key, k, sign}; };
	const auto pad = [](int button) { return InputBinding{S::PadButton, button, 1}; };
	const auto stick = [](int axis, float sign = 1) { return InputBinding{S::PadAxis, axis, sign}; };
	InputBindings b;
	b.actions = {
		{"MoveForward", {key(code::w), pad(11)}},
		{"MoveBack", {key(code::s), pad(13)}},
		{"MoveLeft", {key(code::a), pad(14)}},
		{"MoveRight", {key(code::d), pad(12)}},
		{"Jump", {key(code::space), pad(0)}},
		{"Sprint", {key(code::left_shift), pad(9)}},
		{"Fire", {InputBinding{S::MouseButton, 0, 1}, stick(5)}},
		{"Reload", {key(code::r), pad(2)}},
		{"Interact", {key(code::e), pad(3)}},
		{"Shoulder", {key(code::q), pad(5)}},
		{"InteractNext", {key(258), pad(4)}}, // Tab, left bumper: another line of what can be done (Milestone 14).
		{"PutDown", {key(71)}},          // What the hand holds; the pad's X is Reload here.
	};
	b.axes = {
		{"move_x", {key(code::a, -1), key(code::d), stick(0)}},
		{"move_y", {key(code::s, -1), key(code::w), stick(1, -1)}},
		{"look_x", {InputBinding{S::MouseAxis, 0, 1}, stick(2)}},
		{"look_y", {InputBinding{S::MouseAxis, 1, 1}, stick(3)}},
	};
	return b;
}

std::shared_ptr<const InputBindings> effective_bindings(const InputBindings& bindings)
{
	return std::make_shared<const InputBindings>(bindings.empty() ? InputBindings::shooter_defaults() : bindings);
}

Result<void> validate_input_bindings(const InputBindings& b)
{
	if (b.actions.size() > max_input_actions) return fail(ErrorCode::InvalidArgument, "A game has at most " + std::to_string(max_input_actions) + " input actions");
	if (b.axes.size() > max_input_axes) return fail(ErrorCode::InvalidArgument, "A game has at most " + std::to_string(max_input_axes) + " input axes");
	std::set<std::string> names;
	const auto check = [&](const std::string& name, const std::vector<InputBinding>& bindings, bool axis) -> Result<void> {
		if (!valid_name(name))
			return fail(ErrorCode::InvalidArgument, "'" + name + "' is not an input name: 1 to " + std::to_string(max_input_name) +
				" letters, digits or '_', starting with a letter");
		if (!names.insert(name).second) return fail(ErrorCode::InvalidArgument, "The input '" + name + "' is named twice (actions and axes share names)");
		if (bindings.size() > max_bindings_per_input)
			return fail(ErrorCode::InvalidArgument, "'" + name + "' has more than " + std::to_string(max_bindings_per_input) + " bindings");
		for (const auto& binding : bindings) {
			if (write_input_binding(binding).empty() || (binding.sign != 1 && binding.sign != -1))
				return fail(ErrorCode::InvalidArgument, "'" + name + "' has a binding no device has");
			if (!axis && binding.source == InputSource::MouseAxis)
				return fail(ErrorCode::InvalidArgument, "'" + name + "' is an action: the mouse's movement drives an axis");
		}
		return {};
	};
	for (const auto& action : b.actions)
		if (auto ok = check(action.name, action.bindings, false); !ok) return ok;
	for (const auto& axis : b.axes) {
		if (auto ok = check(axis.name, axis.bindings, true); !ok) return ok;
		if (!(axis.dead_zone >= 0 && axis.dead_zone <= 0.95f)) return fail(ErrorCode::InvalidArgument, "The axis '" + axis.name + "' has a dead zone outside 0 to 0.95");
		if (!std::isfinite(axis.scale) || axis.scale == 0 || std::abs(axis.scale) > 1000)
			return fail(ErrorCode::InvalidArgument, "The axis '" + axis.name + "' has a scale that is 0 or past 1000");
	}
	return {};
}

Result<InputActionDef> parse_input_action(std::string_view value)
{
	std::string_view rest;
	auto name = quoted_name(value, rest, "input_action");
	if (!name) return name.error();
	InputActionDef def{std::move(name.value()), {}};
	for (const auto word : words(rest))
		if (auto ok = parse_binding(word, false, def.bindings); !ok) return ok.error();
	if (def.bindings.size() > max_bindings_per_input) return bad("'" + def.name + "' has more than " + std::to_string(max_bindings_per_input) + " bindings");
	return def;
}

Result<InputAxisDef> parse_input_axis(std::string_view value)
{
	std::string_view rest;
	auto name = quoted_name(value, rest, "input_axis");
	if (!name) return name.error();
	InputAxisDef def;
	def.name = std::move(name.value());
	const auto list = words(rest);
	std::set<std::string_view> settings;
	for (std::size_t i = 0; i < list.size(); ++i) {
		const auto word = list[i];
		if (word == "dead_zone" || word == "scale" || word == "invert") {
			if (!settings.insert(word).second) return bad("'" + std::string(word) + "' is given twice");
			const auto value_word = i + 1 < list.size() ? list[++i] : std::string_view{};
			const auto v = number(value_word);
			if (word == "invert") {
				if (value_word != "0" && value_word != "1") return bad("invert is 0 or 1");
				def.invert = value_word == "1";
			} else if (word == "dead_zone") {
				if (!v || *v < 0 || *v > 0.95f) return bad("dead_zone takes a number from 0 to 0.95");
				def.dead_zone = *v;
			} else {
				if (!v || *v == 0 || std::abs(*v) > 1000) return bad("scale takes a number that is not 0, at most 1000 either way");
				def.scale = *v;
			}
			continue;
		}
		if (auto ok = parse_binding(word, true, def.bindings); !ok) return ok.error();
	}
	if (def.bindings.size() > max_bindings_per_input) return bad("'" + def.name + "' has more than " + std::to_string(max_bindings_per_input) + " bindings");
	return def;
}

std::string write_input_binding(const InputBinding& b)
{
	std::string_view name;
	std::string_view kind;
	switch (b.source) {
	case InputSource::Key: kind = "key"; name = find_name(key_table, b.code); break;
	case InputSource::MouseButton: kind = "mouse"; name = find_name(mouse_button_table, b.code); break;
	case InputSource::MouseAxis: kind = "mouse"; name = find_name(mouse_axis_table, b.code); break;
	case InputSource::PadButton: kind = "pad"; name = find_name(pad_button_table, b.code); break;
	case InputSource::PadAxis: kind = "pad"; name = find_name(pad_axis_table, b.code); break;
	}
	if (name.empty()) return {};
	return std::string(kind) + ":" + std::string(name) + (b.sign < 0 ? "-" : "");
}

std::string write_input_action(const InputActionDef& def)
{
	return quote(def.name) + bindings_text(def.bindings, false);
}

std::string write_input_axis(const InputAxisDef& def)
{
	std::string out = quote(def.name) + bindings_text(def.bindings, true);
	const InputAxisDef plain;
	if (def.dead_zone != plain.dead_zone) out += " dead_zone " + number_text(def.dead_zone);
	if (def.scale != plain.scale) out += " scale " + number_text(def.scale);
	if (def.invert) out += " invert 1";
	return out;
}

// ---- InputFrame ----

double InputFrame::forward() const noexcept
{
	if (move_y != 0) return std::clamp(double(move_y), -1.0, 1.0);
	return (is_held(Action::MoveForward) ? 1.0 : 0.0) - (is_held(Action::MoveBack) ? 1.0 : 0.0);
}

double InputFrame::right() const noexcept
{
	if (move_x != 0) return std::clamp(double(move_x), -1.0, 1.0);
	return (is_held(Action::MoveRight) ? 1.0 : 0.0) - (is_held(Action::MoveLeft) ? 1.0 : 0.0);
}

std::optional<bool> InputFrame::down(std::string_view name) const noexcept
{
	const auto fixed = action_named(name);
	if (names)
		if (const auto i = names->action_index(name)) {
			const bool own = *i < named_held.size() && named_held[*i] != 0;
			return own || (fixed && is_held(*fixed));
		}
	if (fixed) return is_held(*fixed);
	return std::nullopt;
}

std::optional<bool> InputFrame::went_down(std::string_view name) const noexcept
{
	const auto fixed = action_named(name);
	if (names)
		if (const auto i = names->action_index(name)) {
			const bool own = *i < named_pressed.size() && named_pressed[*i] != 0;
			return own || (fixed && was_pressed(*fixed));
		}
	if (fixed) return was_pressed(*fixed);
	return std::nullopt;
}

std::optional<float> InputFrame::axis(std::string_view name) const noexcept
{
	if (name == "move_x") return float(right());
	if (name == "move_y") return float(forward());
	if (names)
		if (const auto i = names->axis_index(name)) return *i < axes.size() ? axes[*i] : 0.0f;
	return std::nullopt;
}

void InputFrame::merge_later(const InputFrame& later)
{
	for (std::size_t i = 0; i < action_count; ++i) pressed[i] = pressed[i] || later.pressed[i];
	held = later.held;
	// Movement from both frames, while the axes are the same ones; positions are `later`'s.
	const bool same_names = names == later.names;
	std::vector<float> motion(later.axes.size(), 0.0f);
	for (std::size_t i = 0; i < motion.size(); ++i) {
		const float newer = i < later.axis_motion.size() ? later.axis_motion[i] : 0.0f;
		const float older = same_names && i < axis_motion.size() && i < axes.size() ? axis_motion[i] : 0.0f;
		motion[i] = older + newer;
	}
	if (same_names && named_pressed.size() == later.named_pressed.size()) {
		for (std::size_t i = 0; i < named_pressed.size(); ++i) named_pressed[i] = std::uint8_t(named_pressed[i] | later.named_pressed[i]);
	} else {
		named_pressed = later.named_pressed;
	}
	names = later.names;
	named_held = later.named_held;
	axes = later.axes;
	for (std::size_t i = 0; i < axes.size(); ++i) axes[i] += motion[i] - (i < later.axis_motion.size() ? later.axis_motion[i] : 0.0f);
	axis_motion = std::move(motion);
	move_x = later.move_x;
	move_y = later.move_y;
	look_x = later.look_x;
	look_y = later.look_y;
	gamepad = later.gamepad;
	if (later.line) line = later.line;
	if (later.tap) tap = later.tap;
}

void InputFrame::take_out(std::string_view name) noexcept
{
	if (const auto fixed = action_named(name)) held[static_cast<std::size_t>(*fixed)] = pressed[static_cast<std::size_t>(*fixed)] = false;
	const auto index = names ? names->action_index(name) : std::nullopt;
	if (index && *index < named_held.size()) named_held[*index] = 0;
	if (index && *index < named_pressed.size()) named_pressed[*index] = 0;
}

void InputFrame::use_motion()
{
	for (std::size_t i = 0; i < axis_motion.size() && i < axes.size(); ++i) axes[i] -= axis_motion[i];
	axis_motion.clear();
}

void InputFrame::use_once()
{
	pressed = {};
	std::fill(named_pressed.begin(), named_pressed.end(), std::uint8_t{0});
	line.reset();
	tap.reset();
	use_motion();
}

void InputFrame::fill_fixed()
{
	if (!names) return;
	for (std::size_t i = 0; i < names->actions.size(); ++i)
		if (const auto fixed = action_named(names->actions[i].name)) {
			const auto k = static_cast<std::size_t>(*fixed);
			held[k] = held[k] || (i < named_held.size() && named_held[i]);
			pressed[k] = pressed[k] || (i < named_pressed.size() && named_pressed[i]);
		}
	if (const auto i = names->axis_index("move_x"); i && *i < axes.size()) move_x = std::clamp(axes[*i], -1.0f, 1.0f);
	if (const auto i = names->axis_index("move_y"); i && *i < axes.size()) move_y = std::clamp(axes[*i], -1.0f, 1.0f);
}

// ---- InputMap ----

InputMap::InputMap() : bindings_(std::make_shared<const InputBindings>()) {}

InputMap::InputMap(InputBindings bindings) : bindings_(std::make_shared<const InputBindings>(std::move(bindings)))
{
	rebuild();
}

std::vector<std::string> interaction_input_problems(const InputBindings& b)
{
	std::vector<std::string> out;
	const auto share = [](const InputBinding& a, const InputBinding& c) { return a.source == c.source && a.code == c.code && (a.source != InputSource::PadAxis || a.sign == c.sign); };
	const auto told = [&](const std::string& one, const std::string& other, const std::vector<InputBinding>& of_one, const std::vector<InputBinding>& of_other) {
		for (const auto& binding : of_one) {
			if (std::ranges::any_of(of_other, [&](const InputBinding& c) { return share(binding, c); }))
				out.push_back("Input: \"" + one + "\" and \"" + other + "\" are both on " + write_input_binding(binding) + ", so one press does both");
		}
	};
	const auto of_the_list = [](const std::string& name) { return name == "Interact" || name == "InteractNext" || name == "PutDown"; };
	for (std::size_t i = 0; i < b.actions.size(); ++i) {
		for (std::size_t j = i + 1; j < b.actions.size(); ++j) told(b.actions[i].name, b.actions[j].name, b.actions[i].bindings, b.actions[j].bindings);
		if (of_the_list(b.actions[i].name))
			for (const auto& axis : b.axes) told(b.actions[i].name, axis.name, b.actions[i].bindings, axis.bindings);
	}
	if (!b.action_index("Interact")) out.push_back("Input: the game has things to use and no action for it: add input_action \"Interact\" key:E pad:Y to Game.project");
	if (!b.action_index("InteractNext")) out.push_back("Input: where a thing has several uses only the first can be chosen: add input_action \"InteractNext\" key:Tab pad:LeftBumper to Game.project");
	return out;
}

InputMap InputMap::shooter_defaults()
{
	return InputMap(InputBindings::shooter_defaults());
}

void InputMap::rebuild()
{
	std::set<int> codes;
	reads_pad_ = false;
	const auto note = [&](const InputBinding& b) {
		if (b.source == InputSource::Key) codes.insert(b.code);
		if (b.source == InputSource::MouseButton) codes.insert(code::mouse_button + b.code);
		if (b.source == InputSource::PadButton || b.source == InputSource::PadAxis) reads_pad_ = true;
	};
	for (const auto& action : bindings_->actions)
		for (const auto& b : action.bindings) note(b);
	for (const auto& axis : bindings_->axes)
		for (const auto& b : axis.bindings) note(b);
	codes_.assign(codes.begin(), codes.end());
	pressed_.assign(bindings_->actions.size(), 0);
	screen_held_.assign(bindings_->actions.size(), 0);
	screen_axes_.assign(bindings_->axes.size(), 0.0f);
	screen_anchor_.assign(bindings_->axes.size(), 0.0f);
	screen_motion_.assign(bindings_->axes.size(), 0.0);
	std::erase_if(down_, [&](const auto& entry) { return !codes.contains(entry.first); });
}

void InputMap::bind(int device_code, Action action)
{
	auto bindings = *bindings_;
	const auto name = std::string(to_string(action));
	auto index = bindings.action_index(name);
	if (!index) {
		bindings.actions.push_back({name, {}});
		index = bindings.actions.size() - 1;
	}
	const InputBinding binding = device_code >= code::mouse_button ? InputBinding{InputSource::MouseButton, device_code - code::mouse_button, 1}
																	: InputBinding{InputSource::Key, device_code, 1};
	auto& list = bindings.actions[*index].bindings;
	if (std::find(list.begin(), list.end(), binding) == list.end()) list.push_back(binding);
	auto pressed = pressed_;
	bindings_ = std::make_shared<const InputBindings>(std::move(bindings));
	rebuild();
	std::copy(pressed.begin(), pressed.end(), pressed_.begin());
}

bool InputMap::kind_of(const InputBinding& b, Device device) noexcept
{
	if (device == Device::Screen) return false; // No binding reads the screen: its touch controls name what they drive.
	const bool pad = b.source == InputSource::PadButton || b.source == InputSource::PadAxis;
	return pad == (device == Device::Gamepad);
}

bool InputMap::binding_down(const InputBinding& b) const
{
	switch (b.source) {
	case InputSource::Key: {
		const auto it = down_.find(b.code);
		return it != down_.end() && it->second;
	}
	case InputSource::MouseButton: {
		const auto it = down_.find(code::mouse_button + b.code);
		return it != down_.end() && it->second;
	}
	case InputSource::PadButton:
		return b.code >= 0 && std::size_t(b.code) < PadState::button_count && pad_.buttons[std::size_t(b.code)];
	case InputSource::PadAxis:
		return b.code >= 0 && std::size_t(b.code) < PadState::axis_count && pad_.axes[std::size_t(b.code)] * b.sign > 0.5f;
	case InputSource::MouseAxis:
		return false;
	}
	return false;
}

void InputMap::set(int device_code, bool down)
{
	if (!std::binary_search(codes_.begin(), codes_.end(), device_code)) return;
	bool& state = down_[device_code];
	if (down && !state) {
		touch(Device::KeyboardMouse);
		const bool mouse = device_code >= code::mouse_button;
		const InputBinding pressed_binding = mouse ? InputBinding{InputSource::MouseButton, device_code - code::mouse_button, 1}
												   : InputBinding{InputSource::Key, device_code, 1};
		for (std::size_t i = 0; i < bindings_->actions.size(); ++i)
			for (const auto& b : bindings_->actions[i].bindings)
				if (b.source == pressed_binding.source && b.code == pressed_binding.code) pressed_[i] = 1;
	}
	state = down;
}

void InputMap::move_mouse(double dx, double dy)
{
	if (!std::isfinite(dx) || !std::isfinite(dy)) return;
	mouse_dx_ += dx;
	mouse_dy_ += dy;
	// Slow movement comes as small steps: it adds up until it is enough to say the mouse is in use.
	if (device_ != Device::KeyboardMouse) {
		mouse_travel_ += std::abs(dx) + std::abs(dy);
		if (mouse_travel_ >= mouse_touch) touch(Device::KeyboardMouse);
	}
}

void InputMap::touch(Device device)
{
	if (device != Device::KeyboardMouse && device_ == Device::KeyboardMouse) {
		// The mouse's movement so far belonged to the keyboard and mouse; from here on it is counted afresh.
		mouse_dx_ = mouse_dy_ = 0;
		mouse_travel_ = 0;
	}
	device_ = device;
}

void InputMap::set_gamepad(const PadState& pad)
{
	PadState now = pad;
	if (!now.connected) now = PadState{};
	for (auto& v : now.axes)
		if (!std::isfinite(v)) v = 0;
	// What went down: buttons, and sticks and triggers past half way, either way.
	bool touched = false;
	for (std::size_t b = 0; b < PadState::button_count; ++b) touched = touched || (now.buttons[b] && !pad_.buttons[b]);
	for (std::size_t a = 0; a < PadState::axis_count; ++a) touched = touched || (std::abs(now.axes[a]) > 0.5f && std::abs(pad_.axes[a]) <= 0.5f);
	for (std::size_t i = 0; i < bindings_->actions.size(); ++i)
		for (const auto& b : bindings_->actions[i].bindings) {
			if (b.source != InputSource::PadButton && b.source != InputSource::PadAxis) continue;
			const bool was = binding_down(b);
			const auto saved = pad_;
			pad_ = now;
			const bool is = binding_down(b);
			pad_ = saved;
			if (is && !was) pressed_[i] = 1;
		}
	pad_ = now;
	if (touched) touch(Device::Gamepad);
}

void InputMap::set_screen_touch(const ScreenTouch& screen)
{
	const auto& b = *bindings_;
	bool touched = false;
	std::vector<std::uint8_t> held(b.actions.size(), 0);
	for (const auto& name : screen.held)
		if (const auto i = b.action_index(name)) held[*i] = 1;
	for (std::size_t i = 0; i < held.size(); ++i)
		if (held[i] && !screen_held_[i]) {
			pressed_[i] = 1;
			touched = true;
		}
	for (const auto& name : screen.tapped)
		if (const auto i = b.action_index(name)) {
			pressed_[*i] = 1;
			touched = true;
		}
	screen_held_ = std::move(held);
	std::vector<float> axes(b.axes.size(), 0.0f);
	for (const auto& [name, value] : screen.axes)
		if (const auto i = b.axis_index(name); i && std::isfinite(value)) axes[*i] = std::clamp(value, -1.0f, 1.0f);
	for (std::size_t i = 0; i < axes.size(); ++i) {
		const float now = axes[i], was = screen_axes_[i], dz = b.axes[i].dead_zone;
		// Leaving the centre; or, while a key or the pad drives, crossing the dead zone outward or moving well away from
		// where the stick was when the screen last drove (a thumb that stayed on it).
		if (now != 0 && was == 0) touched = true;
		else if (device_ != Device::Screen &&
				 ((std::abs(now) > dz && std::abs(was) <= dz) || std::abs(now - screen_anchor_[i]) > screen_retake))
			touched = true;
	}
	screen_axes_ = std::move(axes);
	for (const auto& [name, value] : screen.motion)
		if (const auto i = b.axis_index(name); i && std::isfinite(value) && value != 0) {
			screen_motion_[*i] += value;
			touched = true;
		}
	if (screen.line) screen_line_ = screen.line;
	if (screen.tap) screen_tap_ = screen.tap;
	if (touched || screen.line || screen.tap) touch(Device::Screen);
	for (std::size_t i = 0; i < screen_axes_.size(); ++i)
		if (device_ == Device::Screen || screen_axes_[i] == 0) screen_anchor_[i] = screen_axes_[i];
}

void InputMap::release_all()
{
	down_.clear();
	pad_ = PadState{};
	std::fill(screen_held_.begin(), screen_held_.end(), std::uint8_t{0});
	std::fill(screen_axes_.begin(), screen_axes_.end(), 0.0f);
	std::fill(screen_anchor_.begin(), screen_anchor_.end(), 0.0f);
	std::fill(screen_motion_.begin(), screen_motion_.end(), 0.0);
	screen_line_.reset();
	screen_tap_.reset();
	mouse_dx_ = mouse_dy_ = 0;
	mouse_travel_ = 0;
	std::fill(pressed_.begin(), pressed_.end(), std::uint8_t{0});
}

InputFrame InputMap::take(double seconds)
{
	InputFrame frame;
	frame.names = bindings_;
	frame.gamepad = device_ == Device::Gamepad;
	frame.line = std::exchange(screen_line_, std::nullopt);
	frame.tap = std::exchange(screen_tap_, std::nullopt);
	const auto& actions = bindings_->actions;
	frame.named_held.assign(actions.size(), 0);
	frame.named_pressed = pressed_;
	std::fill(pressed_.begin(), pressed_.end(), std::uint8_t{0});
	for (std::size_t i = 0; i < actions.size(); ++i) {
		for (const auto& b : actions[i].bindings)
			if (kind_of(b, device_) && binding_down(b)) frame.named_held[i] = 1;
		if (device_ == Device::Screen && i < screen_held_.size() && screen_held_[i]) frame.named_held[i] = 1;
	}

	if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
	const auto& axes = bindings_->axes;
	frame.axes.assign(axes.size(), 0.0f);
	frame.axis_motion.assign(axes.size(), 0.0f);
	for (std::size_t i = 0; i < axes.size(); ++i) {
		const auto& def = axes[i];
		double position = 0, motion = 0;
		for (const auto& b : def.bindings) {
			if (!kind_of(b, device_)) continue;
			switch (b.source) {
			case InputSource::MouseAxis: motion += (b.code == 0 ? mouse_dx_ : b.code == 1 ? mouse_dy_ : 0.0) * double(b.sign); break;
			case InputSource::PadAxis: {
				const double v = b.code >= 0 && std::size_t(b.code) < PadState::axis_count ? double(pad_.axes[std::size_t(b.code)]) : 0.0;
				const double dz = double(def.dead_zone), past = std::abs(v) - dz;
				if (past > 0) position += (v < 0 ? -1.0 : 1.0) * std::min(past / (1.0 - dz), 1.0) * double(b.sign);
				break;
			}
			default:
				if (binding_down(b)) position += double(b.sign);
				break;
			}
		}
		if (device_ == Device::Screen && i < screen_axes_.size()) {
			// A touch stick has no drift to hide: inside the dead zone it reads 0, outside it reads as pushed.
			const double v = double(screen_axes_[i]);
			if (std::abs(v) > double(def.dead_zone)) position += v;
			motion += screen_motion_[i];
		}
		position = std::clamp(position, -1.0, 1.0);
		const double factor = double(def.scale) * (def.invert ? -1.0 : 1.0);
		frame.axes[i] = float((position + motion) * factor);
		frame.axis_motion[i] = float(motion * factor);
		const double look = (motion + position * stick_look_speed * seconds) * factor;
		if (def.name == "look_x") frame.look_x = look;
		if (def.name == "look_y") frame.look_y = look;
	}
	// While the gamepad drives, mouse movement waits: once it adds up to mouse_touch the mouse takes over, with all of it.
	if (device_ == Device::KeyboardMouse) mouse_dx_ = mouse_dy_ = 0;
	// A drag is used once, whoever drives: a later one counts afresh.
	std::fill(screen_motion_.begin(), screen_motion_.end(), 0.0);
	frame.fill_fixed();
	return frame;
}

} // namespace engine::gameplay
