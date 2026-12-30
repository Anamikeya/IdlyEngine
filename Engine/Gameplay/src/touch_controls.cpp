// On-screen touch controls for a game's own actions and axes (Milestone 11, slice 10).
#include <engine/gameplay/touch_controls.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <iterator>
#include <set>

namespace engine::gameplay {

namespace {

Error bad(const std::string &message) { return fail(ErrorCode::ParseError, message); }
Error invalid(const std::string &message) { return fail(ErrorCode::InvalidArgument, message); }

bool control(char c) { return static_cast<unsigned char>(c) < 32 || c == 127; }

// The words of a line's value; a word in quotes keeps its quotes and may hold spaces. Empty optional: a quote that
// does not close.
std::optional<std::vector<std::string_view>> tokens(std::string_view s)
{
	std::vector<std::string_view> out;
	while (true) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
		if (s.empty()) return out;
		std::size_t end = 0;
		if (s.front() == '"') {
			const auto close = s.find('"', 1);
			if (close == std::string_view::npos) return std::nullopt;
			end = close + 1;
		} else {
			end = std::min(s.find_first_of(" \t"), s.size());
		}
		out.push_back(s.substr(0, end));
		s.remove_prefix(end);
	}
}

// The text inside a quoted word: no quotes, backslashes or control characters.
std::optional<std::string> unquote(std::string_view word)
{
	if (word.size() < 2 || word.front() != '"' || word.back() != '"') return std::nullopt;
	const auto inside = word.substr(1, word.size() - 2);
	if (std::any_of(inside.begin(), inside.end(), [](char c) { return c == '"' || c == '\\' || control(c); })) return std::nullopt;
	return std::string(inside);
}

bool name_like(std::string_view name) noexcept
{
	if (name.empty() || name.size() > max_input_name) return false;
	if (!std::isalpha(static_cast<unsigned char>(name[0]))) return false;
	return std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

std::optional<float> number(std::string_view s)
{
	float value = 0;
	const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
	if (error != std::errc{} || end != s.data() + s.size() || !std::isfinite(value)) return std::nullopt;
	return value;
}

std::string number_text(float value)
{
	char buffer[32];
	const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value);
	return error == std::errc{} ? std::string(buffer, end) : std::string("0");
}

std::string quote(const std::string &text) { return "\"" + text + "\""; }

std::string capitals(std::string_view name)
{
	std::string out(name);
	for (auto &c : out) c = char(std::toupper(static_cast<unsigned char>(c)));
	return out;
}

Result<std::string> axis_word(std::string_view word, const char *what)
{
	if (!name_like(word)) return bad(std::string(what) + " names two of the game's axes, such as move_x move_y; '" + std::string(word) + "' is not one");
	return std::string(word);
}

std::string axes_of(const InputBindings &b)
{
	std::string text;
	for (const auto &axis : b.axes) text += (text.empty() ? "" : ", ") + axis.name;
	return text.empty() ? std::string("none") : text;
}

std::string actions_of(const InputBindings &b)
{
	std::string text;
	for (const auto &action : b.actions) text += (text.empty() ? "" : ", ") + action.name;
	return text.empty() ? std::string("none") : text;
}

Result<void> is_axis(const std::string &name, const InputBindings &b, const char *what)
{
	if (b.axis_index(name)) return {};
	return invalid(std::string(what) + ": '" + name + "' is not one of the game's axes (" + axes_of(b) + ")");
}

Result<void> is_action(const std::string &name, const InputBindings &b, const char *what)
{
	if (b.action_index(name)) return {};
	return invalid(std::string(what) + ": '" + name + "' is not one of the game's actions (" + actions_of(b) + ")");
}

// The actions a stick drives when it drives actions rather than axes, as the phone's stick held W, S, A and D.
constexpr const char *move_actions[4] = {"MoveForward", "MoveBack", "MoveLeft", "MoveRight"};
// How far a stick on actions is pushed, across or forward, before it holds one (the phone's before Milestone 11).
constexpr float move_action_push = 0.35f;

bool has_move_actions(const InputBindings &b)
{
	return std::any_of(std::begin(move_actions), std::end(move_actions), [&](const char *name) { return b.action_index(name).has_value(); });
}

// Where the automatic layout puts its buttons, in order: the first and largest where the shooter's FIRE is, then an arc
// round it. In dp from the bottom-right corner.
struct Slot {
	float x, y, radius;
};
constexpr Slot auto_slots[max_auto_touch_buttons] = {
	{78, 92, 42}, {168, 52, 28}, {162, 138, 28}, {78, 182, 28}, {250, 48, 26}, {236, 132, 26},
};

bool inside(const TouchControls::ContextButton &b, Point p) { return std::abs(p.x - b.x) <= b.width / 2 && std::abs(p.y - b.y) <= b.height / 2; }

bool inside(const TouchControls::PlacedButton &b, Point p)
{
	const float dx = p.x - b.x, dy = p.y - b.y, reach = b.radius * 1.2f;
	return dx * dx + dy * dy <= reach * reach;
}

} // namespace

// ---- Game.project lines ----

Result<TouchStickDef> parse_touch_stick(std::string_view value)
{
	const auto list = tokens(value);
	if (!list) return bad("touch_stick has a quote that does not close");
	const auto &w = *list;
	const bool by_actions = w.size() >= 2 && w[1] == "actions";
	if (w.size() < (by_actions ? 2u : 3u) || (w[0] != "left" && w[0] != "right"))
		return bad("touch_stick takes its side and two axes (or the word actions), such as: touch_stick left move_x move_y sprint \"Sprint\"");
	TouchStickDef def;
	def.right = w[0] == "right";
	std::size_t i = 2;
	if (!by_actions) {
		auto x = axis_word(w[1], "touch_stick");
		if (!x) return x.error();
		auto y = axis_word(w[2], "touch_stick");
		if (!y) return y.error();
		def.x_axis = std::move(x.value());
		def.y_axis = std::move(y.value());
		i = 3;
	}
	for (; i < w.size(); ++i) {
		if (w[i] == "sprint" && def.sprint.empty() && i + 1 < w.size()) {
			const auto name = unquote(w[++i]);
			if (!name || !name_like(*name)) return bad("sprint takes an action's name in quotes, such as sprint \"Sprint\"");
			def.sprint = *name;
			continue;
		}
		return bad("'" + std::string(w[i]) + "' is not part of a touch_stick line (its side, two axes or actions, then sprint \"<action>\")");
	}
	return def;
}

Result<TouchLookDef> parse_touch_look(std::string_view value)
{
	const auto list = tokens(value);
	if (!list) return bad("touch_look has a quote that does not close");
	const auto &w = *list;
	if (w.size() < 2) return bad("touch_look takes two axes, such as: touch_look look_x look_y scale 1");
	TouchLookDef def;
	auto x = axis_word(w[0], "touch_look");
	if (!x) return x.error();
	auto y = axis_word(w[1], "touch_look");
	if (!y) return y.error();
	def.x_axis = std::move(x.value());
	def.y_axis = std::move(y.value());
	bool scaled = false;
	for (std::size_t i = 2; i < w.size(); ++i) {
		if (w[i] == "scale" && !scaled) {
			const auto v = i + 1 < w.size() ? number(w[++i]) : std::nullopt;
			if (!v || *v == 0 || std::abs(*v) > 100) return bad("scale takes a number that is not 0, at most 100 either way");
			def.scale = *v;
			scaled = true;
			continue;
		}
		return bad("'" + std::string(w[i]) + "' is not part of a touch_look line (two axes, then scale <number>)");
	}
	return def;
}

Result<TouchButtonDef> parse_touch_button(std::string_view value)
{
	const auto list = tokens(value);
	if (!list) return bad("touch_button has a quote that does not close");
	const auto &w = *list;
	const auto name = w.empty() ? std::nullopt : unquote(w[0]);
	if (!name || !name_like(*name))
		return bad("touch_button starts with an action's name in quotes, such as: touch_button \"Roll\" at 168 52 radius 28 label \"ROLL\"");
	TouchButtonDef def;
	def.action = *name;
	bool at = false, radius = false, label = false;
	for (std::size_t i = 1; i < w.size(); ++i) {
		const auto word = w[i];
		if (word == "at" && !at) {
			const auto x = i + 1 < w.size() ? number(w[i + 1]) : std::nullopt;
			const auto y = i + 2 < w.size() ? number(w[i + 2]) : std::nullopt;
			if (!x || !y || *x < 0 || *y < 0 || *x > 10000 || *y > 10000)
				return bad("at takes the button's centre in dp from the corner, two numbers from 0 to 10000: at 168 52");
			def.x = *x;
			def.y = *y;
			i += 2;
			at = true;
		} else if ((word == "left" && !def.left) || (word == "top" && !def.top)) {
			(word == "left" ? def.left : def.top) = true;
		} else if (word == "radius" && !radius) {
			const auto r = i + 1 < w.size() ? number(w[++i]) : std::nullopt;
			if (!r || *r < 8 || *r > 200) return bad("radius takes the button's size in dp, from 8 to 200");
			def.radius = *r;
			radius = true;
		} else if (word == "label" && !label) {
			const auto text = i + 1 < w.size() ? unquote(w[++i]) : std::nullopt;
			if (!text || text->empty() || text->size() > max_touch_label)
				return bad("label takes 1 to " + std::to_string(max_touch_label) + " bytes of text (UTF-8) in quotes, such as label \"ROLL\"");
			def.label = *text;
			label = true;
		} else {
			return bad("'" + std::string(word) + "' is not part of a touch_button line (at <x> <y> [left] [top], radius <dp>, label \"<text>\")");
		}
	}
	if (!at) return bad("touch_button '" + def.action + "' needs where it goes: at <x> <y>, in dp from the bottom-right corner");
	if (!label) def.label = capitals(def.action).substr(0, max_touch_label);
	return def;
}

std::string write_touch_stick(const TouchStickDef &d)
{
	std::string out = std::string(d.right ? "right " : "left ") + (d.by_actions() ? std::string("actions") : d.x_axis + " " + d.y_axis);
	if (!d.sprint.empty()) out += " sprint " + quote(d.sprint);
	return out;
}

std::string write_touch_look(const TouchLookDef &d) { return d.x_axis + " " + d.y_axis + " scale " + number_text(d.scale); }

std::string write_touch_button(const TouchButtonDef &d)
{
	std::string out = quote(d.action) + " at " + number_text(d.x) + " " + number_text(d.y);
	if (d.left) out += " left";
	if (d.top) out += " top";
	out += " radius " + number_text(d.radius) + " label " + quote(d.label);
	return out;
}

Result<void> check_touch_stick(const TouchStickDef &d, const InputBindings &b)
{
	if (d.by_actions() || d.x_axis.empty() || d.y_axis.empty()) {
		if (!d.by_actions()) return invalid("touch_stick: it names one axis; it takes two, or the word actions");
		if (!has_move_actions(b))
			return invalid("touch_stick actions: the game has none of the actions MoveForward, MoveBack, MoveLeft and MoveRight (" + actions_of(b) + ")");
	} else {
		if (auto ok = is_axis(d.x_axis, b, "touch_stick"); !ok) return ok;
		if (auto ok = is_axis(d.y_axis, b, "touch_stick"); !ok) return ok;
		if (d.x_axis == d.y_axis) return invalid("touch_stick: its two axes are one, '" + d.x_axis + "'");
	}
	if (!d.sprint.empty())
		if (auto ok = is_action(d.sprint, b, "touch_stick's sprint"); !ok) return ok;
	return {};
}

Result<void> check_touch_look(const TouchLookDef &d, const InputBindings &b)
{
	if (auto ok = is_axis(d.x_axis, b, "touch_look"); !ok) return ok;
	if (auto ok = is_axis(d.y_axis, b, "touch_look"); !ok) return ok;
	if (d.x_axis == d.y_axis) return invalid("touch_look: its two axes are one, '" + d.x_axis + "'");
	if (!std::isfinite(d.scale) || d.scale == 0 || std::abs(d.scale) > 100) return invalid("touch_look: the scale is 0 or past 100");
	return {};
}

Result<void> check_touch_button(const TouchButtonDef &d, const InputBindings &b)
{
	if (auto ok = is_action(d.action, b, "touch_button"); !ok) return ok;
	if (!(d.x >= 0 && d.y >= 0 && d.x <= 10000 && d.y <= 10000)) return invalid("touch_button '" + d.action + "': its centre is not 0 to 10000 dp from the corner");
	if (!(d.radius >= 8 && d.radius <= 200)) return invalid("touch_button '" + d.action + "': its radius is not 8 to 200 dp");
	if (d.label.empty() || d.label.size() > max_touch_label ||
		std::any_of(d.label.begin(), d.label.end(), [](char c) { return c == '"' || c == '\\' || control(c); }))
		return invalid("touch_button '" + d.action + "': its label is not 1 to " + std::to_string(max_touch_label) + " bytes of text (UTF-8) without quotes");
	return {};
}

Result<void> validate_touch_layout(const TouchLayout &layout, const InputBindings &b)
{
	if (layout.stick)
		if (auto ok = check_touch_stick(*layout.stick, b); !ok) return ok;
	if (layout.look)
		if (auto ok = check_touch_look(*layout.look, b); !ok) return ok;
	if (layout.buttons.size() > max_touch_buttons) return invalid("A game has at most " + std::to_string(max_touch_buttons) + " touch buttons");
	std::set<std::string> actions;
	for (const auto &button : layout.buttons) {
		if (auto ok = check_touch_button(button, b); !ok) return ok;
		if (!actions.insert(button.action).second) return invalid("touch_button: '" + button.action + "' has two buttons");
	}
	return {};
}

// ---- Layouts ----

TouchLayout shooter_touch_layout()
{
	// Recorded from the Android host as it was before Milestone 11 (android_main.cpp, layout_controls).
	TouchLayout l;
	l.stick = TouchStickDef{false, "move_x", "move_y", "Sprint"};
	l.look = TouchLookDef{"look_x", "look_y", 1};
	l.buttons = {
		{"Fire", 78, 92, false, false, 42, "FIRE"},
		{"Jump", 168, 52, false, false, 28, "JUMP"},
		{"Reload", 162, 138, false, false, 26, "RELOAD"},
		{"Interact", 78, 182, false, false, 24, "USE"},
	};
	return l;
}

TouchLayout effective_touch_layout(const TouchLayout &own, const InputBindings &project_input)
{
	if (!own.empty()) return own;
	if (project_input.empty()) return shooter_touch_layout();
	const auto &b = project_input;
	TouchLayout l;
	const std::string sprint = b.action_index("Sprint") ? std::string("Sprint") : std::string();
	if (b.axis_index("move_x") && b.axis_index("move_y"))
		l.stick = TouchStickDef{false, "move_x", "move_y", sprint};
	else if (has_move_actions(b))
		l.stick = TouchStickDef{false, "", "", sprint}; // No move axes: the stick holds the Move actions.
	if (b.axis_index("look_x") && b.axis_index("look_y")) l.look = TouchLookDef{"look_x", "look_y", 1};
	for (const auto &action : b.actions) {
		if (l.buttons.size() == max_auto_touch_buttons) break;
		if (action.name.starts_with("Move") || action.name == "Sprint") continue;
		// Of the list of what can be done (Milestone 14): on a screen each line is a button of its own.
		if (action.name == "InteractNext" || action.name == "PutDown") continue;
		const auto &slot = auto_slots[l.buttons.size()];
		l.buttons.push_back({action.name, slot.x, slot.y, false, false, slot.radius, capitals(action.name).substr(0, max_touch_label)});
	}
	return l;
}

ScreenTouch screen_touch_for(const TouchLayout &layout, std::optional<Point> stick, const std::vector<std::string> &held,
	const std::vector<std::string> &tapped)
{
	ScreenTouch touch;
	touch.held = held;
	touch.tapped = tapped;
	if (stick && layout.stick) {
		float x = stick->x, y = stick->y;
		const float length = std::sqrt(x * x + y * y);
		if (length > 1) {
			x /= length;
			y /= length;
		}
		if (layout.stick->by_actions()) {
			if (y > move_action_push) touch.held.emplace_back(move_actions[0]);
			if (y < -move_action_push) touch.held.emplace_back(move_actions[1]);
			if (x < -move_action_push) touch.held.emplace_back(move_actions[2]);
			if (x > move_action_push) touch.held.emplace_back(move_actions[3]);
		} else {
			touch.axes.push_back({layout.stick->x_axis, x});
			touch.axes.push_back({layout.stick->y_axis, y});
		}
		// Pushed to the rim, forward: sprinting, as the phone always did.
		if (!layout.stick->sprint.empty() && std::min(length, 1.0f) > 0.97f && y > 0.7f) touch.held.push_back(layout.stick->sprint);
	}
	return touch;
}

// ---- On a screen ----

void TouchControls::arrange(float width, float height, float pixels_per_dp)
{
	const bool same = width == width_ && height == height_ && (pixels_per_dp > 0 ? pixels_per_dp : 1) == density_;
	if (same && buttons_.size() == layout_.buttons.size() && context_.back().width > 0) return;
	width_ = width;
	height_ = height;
	density_ = pixels_per_dp > 0 ? pixels_per_dp : 1;
	const float u = density_;
	stick_radius_ = 55 * u;
	const bool right = layout_.stick && layout_.stick->right;
	stick_hint_ = {right ? width - 95 * u : 95 * u, height - 95 * u};
	buttons_.clear();
	for (const auto &b : layout_.buttons)
		buttons_.push_back({b.action, b.label, b.left ? b.x * u : width - b.x * u, b.top ? b.y * u : height - b.y * u, b.radius * u, false, true});
	place_context();
	show_buttons();
}

// Columns from the edge by the free thumb inward, each filled from below, wherever nothing else is. The first place, the lowest,
// is the way out's, as in the list on a PC; the lines go on from it.
void TouchControls::place_context()
{
	struct Box {
		float left, top, right, bottom;
	};
	const float u = density_, wide = width_ / u, high = height_ / u; // In dp from here on.
	const bool mirrored = layout_.stick && layout_.stick->right; // The stick is on the right, so this thumb is the left one.
	constexpr float edge = 10, gap = 6, clear = 2;
	const Box pause{wide - touch_pause_margin - touch_pause_size - gap, touch_pause_margin - gap, wide - touch_pause_margin + gap, touch_pause_margin + touch_pause_size + gap};
	const auto taken = [&](const Box &b) {
		if (b.left < pause.right && b.right > pause.left && b.top < pause.bottom && b.bottom > pause.top) return true;
		return std::any_of(buttons_.begin(), buttons_.end(), [&](const PlacedButton &round) {
			if (round.action == interact_action || round.action == interact_next_action) return false; // Never there together.
			const float x = round.x / u, y = round.y / u, reach = round.radius / u * 1.2f + clear;
			const float dx = x - std::clamp(x, b.left, b.right), dy = y - std::clamp(y, b.top, b.bottom);
			return dx * dx + dy * dy < reach * reach;
		});
	};
	std::vector<Box> places;
	// Smaller where they do not all fit; at last over a game's own buttons rather than not at all.
	for (const float size : {1.0f, 0.85f, 0.7f, 0.0f}) {
		const bool anywhere = size == 0;
		const float w = std::min(context_button_width * (anywhere ? 0.7f : size), std::max(wide - 2 * edge, 1.0f));
		const float h = std::min(context_button_height * (anywhere ? 0.7f : size), std::max((high - 2 * edge) / float(max_context_buttons) - gap, 1.0f));
		places.clear();
		const float room = layout_.stick ? wide * 0.58f : wide - edge;
		for (float x = edge; places.size() < max_context_buttons && (x + w <= room || x == edge); x += w + gap) {
			const float left = mirrored ? x : wide - x - w;
			for (float y = edge; places.size() < max_context_buttons && y + h <= high - edge + 0.01f;) {
				const Box b{left, high - y - h, left + w, high - y};
				if (!anywhere && taken(b)) {
					y += 2;
					continue;
				}
				places.push_back(b);
				y += h + gap;
			}
		}
		if (places.size() == max_context_buttons) break;
	}
	for (std::size_t i = 0; i < places.size(); ++i) {
		auto &to = context_[i == 0 ? max_context_buttons - 1 : i - 1];
		const Box &b = places[i];
		to.x = (b.left + b.right) / 2 * u;
		to.y = (b.top + b.bottom) / 2 * u;
		to.width = (b.right - b.left) * u;
		to.height = (b.bottom - b.top) * u;
		to.gone.reset(); // From another place.
	}
	context_.back().way_out = true;
}

void TouchControls::show_buttons()
{
	for (auto &b : buttons_) {
		const bool interact = b.action == interact_action, was = b.shown;
		b.shown = !things_ || (!interact && b.action != interact_next_action) || (interact && scripts_ && !offers_);
		if (was && !b.shown) b.gone = now_;
	}
}

void TouchControls::show_offer(const InteractionOffer *offer, bool scripts)
{
	things_ = offer != nullptr;
	offers_ = offer && !offer->empty();
	scripts_ = scripts;
	doing_ = offer && offer->way_out.empty() ? offer->doing : std::string();
	for (std::size_t i = 0; i < max_context_buttons; ++i) {
		auto &b = context_[i];
		const bool was = b.shown;
		b.shown = offer && (b.way_out ? !offer->way_out.empty() : i < offer->lines.size());
		if (!b.shown) {
			if (was) b.gone = now_;
			b.held = false;
			continue;
		}
		b.line = b.way_out ? TouchedLine{} : TouchedLine{offer->lines[i].object, offer->lines[i].action};
		b.text = b.way_out ? offer->way_out : offer->lines[i].text;
		b.why = b.way_out ? std::string() : offer->lines[i].why;
	}
	show_buttons();
}

std::optional<std::size_t> TouchControls::context_at(Point p) const
{
	for (std::size_t i = 0; i < context_.size(); ++i)
		if (context_[i].shown && inside(context_[i], p)) return i;
	return std::nullopt;
}

bool TouchControls::just_gone(Point p) const
{
	const auto here = [&](const auto &b) { return !b.shown && b.gone && now_ - *b.gone <= touch_gone_time && inside(b, p); };
	return std::any_of(context_.begin(), context_.end(), here) || std::any_of(buttons_.begin(), buttons_.end(), here);
}

std::optional<std::size_t> TouchControls::button_at(Point p) const
{
	for (std::size_t i = 0; i < buttons_.size(); ++i)
		if (buttons_[i].shown && inside(buttons_[i], p)) return i;
	return std::nullopt;
}

TouchRole TouchControls::classify(float x, float y) const
{
	if (context_at({x, y}) || button_at({x, y}) || just_gone({x, y})) return TouchRole::Button;
	if (layout_.stick) {
		const bool right = layout_.stick->right;
		if (right ? x > width_ * 0.58f : x < width_ * 0.42f) return TouchRole::MoveStick;
	}
	return layout_.look ? TouchRole::Look : TouchRole::Ignored;
}

ScreenTouch TouchControls::read(TouchFingers &fingers)
{
	// Where the stick is drawn a thumb takes hold of it: no tap, and it pushes at once.
	fingers.watch_taps(things_ ? touch_tap_reach * density_ : 0, stick_hint_, layout_.stick ? stick_radius_ : 0);
	const auto on = fingers.button_fingers();
	auto downs = fingers.take_button_downs();
	std::optional<TouchedLine> line;
	for (const auto &f : downs)
		if (const auto i = context_at(f.at)) {
			line = context_[*i].line;
			spent_.insert(f.touch);
		} else if (just_gone(f.at)) {
			spent_.insert(f.touch); // Not Interact either, which may have come there.
		}
	now_ = fingers.now(); // Only now: by the time these fingers were sorted with.
	std::erase_if(spent_, [&](std::uint64_t touch) {
		const auto is = [&](const TouchFingers::ButtonFinger &f) { return f.touch == touch; };
		return std::none_of(on.begin(), on.end(), is) && std::none_of(downs.begin(), downs.end(), is);
	});
	// A finger left on a place whose button has gone does not press the one that comes there later.
	for (const auto &b : buttons_)
		if (!b.shown)
			for (const auto &f : on)
				if (inside(b, f.at)) spent_.insert(f.touch);
	for (auto &b : context_)
		b.held = b.shown && std::any_of(on.begin(), on.end(), [&](const TouchFingers::ButtonFinger &f) { return inside(b, f.at); });
	std::vector<std::string> held, tapped;
	for (auto &b : buttons_) {
		const auto pressed = [&](const TouchFingers::ButtonFinger &f) { return b.shown && !spent_.contains(f.touch) && inside(b, f.at); };
		b.held = std::any_of(on.begin(), on.end(), pressed);
		if (b.held) held.push_back(b.action);
		if (std::any_of(downs.begin(), downs.end(), pressed)) tapped.push_back(b.action);
	}
	std::optional<Point> stick;
	if (const auto &s = fingers.move(); s.held) stick = Point{s.dx, -s.dy};
	auto touch = screen_touch_for(layout_, stick, held, tapped);
	touch.line = std::move(line);
	if (const auto taps = fingers.take_taps(); !taps.empty() && height_ > 0) {
		const auto &[at, down_at] = taps.back();
		touch.tap = ScreenPoint{(double(at.x) - double(width_) / 2) / (double(height_) / 2), (double(height_) / 2 - double(at.y)) / (double(height_) / 2),
			std::chrono::duration<double>(fingers.now() - down_at).count()};
	}
	// The drag (and a button finger sliding) to mouse units: a drag across a 160 dp hand-width turns about 50 degrees.
	const Point turn = fingers.take_look();
	if (layout_.look && (turn.x != 0 || turn.y != 0)) {
		const double k = 2.5 / double(density_) * double(layout_.look->scale);
		touch.motion.push_back({layout_.look->x_axis, double(turn.x) * k});
		touch.motion.push_back({layout_.look->y_axis, double(turn.y) * k});
	}
	return touch;
}

} // namespace engine::gameplay
