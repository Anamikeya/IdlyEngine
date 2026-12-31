// Object files (.object): the text reader, writer and checks (Milestone 14, plan 2.1).

#include "engine/assets/object_file.h"

#include "engine/assets/importers.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <span>
#include <utility>

namespace engine::assets {
namespace {

constexpr std::string_view object_magic = "ENGINE_OBJECT";
constexpr std::size_t max_text = 256;       // Bytes of a name on the screen, a child's, joint's or clip's name.
constexpr std::size_t max_page_text = 8192;
constexpr double max_metres = 1000.0;
constexpr double max_degrees = 360.0;
constexpr double max_pose_seconds = 60.0;
constexpr double max_action_seconds = 600.0;
constexpr double max_reach_metres = 10.0;

std::string prefixed(const std::string& why)
{
	return "Invalid object: " + why;
}

std::string quoted(std::string_view text)
{
	return '\'' + std::string(text) + '\'';
}

std::string number_text(double value)
{
	char buffer[64];
	const auto result = std::to_chars(buffer, buffer + sizeof buffer, value);
	return std::string(buffer, result.ptr);
}

bool read_number(std::string_view text, double& value) noexcept
{
	const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
	return result.ec == std::errc{} && result.ptr == text.data() + text.size() && std::isfinite(value);
}

// Text for a person or another program's name: `line_breaks` for pages.
bool valid_text(std::string_view text, std::size_t most, bool line_breaks = false) noexcept
{
	return !text.empty() && text.size() <= most && std::none_of(text.begin(), text.end(), [&](char c) {
		return (static_cast<unsigned char>(c) < 32 && !(line_breaks && c == '\n')) || c == 127;
	});
}

template <class T, class Name>
const T* find_in(const std::vector<T>& items, std::string_view name, Name T::*member) noexcept
{
	for (const T& item : items) {
		if (item.*member == name) {
			return &item;
		}
	}
	return nullptr;
}

// "a, b and c", or "none".
std::string listed(const std::vector<std::string>& names)
{
	if (names.empty()) {
		return "none";
	}
	std::string out;
	for (std::size_t i = 0; i < names.size(); ++i) {
		out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
	}
	return out;
}

template <class T>
std::string listed(const std::vector<T>& items, std::string T::*member)
{
	std::vector<std::string> names;
	for (const T& item : items) {
		names.push_back(item.*member);
	}
	return listed(names);
}

const char* token(ObjectCollide collide) noexcept
{
	return collide == ObjectCollide::Box ? "box" : collide == ObjectCollide::Hull ? "hull" : "none";
}
const char* token(ObjectCarry::Where where) noexcept
{
	return where == ObjectCarry::Where::Hand ? "hand" : where == ObjectCarry::Where::Chest ? "chest" : "view";
}
const char* token(ObjectHand hand) noexcept
{
	return hand == ObjectHand::Left ? "left" : hand == ObjectHand::Right ? "right" : "any";
}
const char* token(ObjectAction::Kind kind) noexcept
{
	switch (kind) {
	case ObjectAction::Kind::Stay:
		return "stay";
	case ObjectAction::Kind::Take:
		return "take";
	case ObjectAction::Kind::Put:
		return "put";
	case ObjectAction::Kind::Once:
		break;
	}
	return "once";
}

// The lines of an action that it has at most once.
enum ActLine : std::size_t {
	KindLine, WhenLine, FromLine, UsesLine, FirstLine, StandLine, ExitLine, HoldLine, PostureLine, ReachLine, EnterLine,
	LoopLine, LeaveLine, TakeLine, PutLine, HoldAtLine, ReadLine, SayLine, act_line_count
};
constexpr std::array<std::string_view, act_line_count> act_line_words{"kind", "when", "from", "uses", "first", "stand", "exit",
	"hold", "posture", "reach", "enter", "loop", "leave", "take", "put", "hold_at", "read", "say"};

// Where something was read. Line 0: nowhere, it was built in code.
struct Where {
	std::size_t line = 0;
	bool base = false; // The line is that of `based_on`: the base says it.
};

struct ActionLines {
	Where head;
	std::array<Where, act_line_count> at{};
	std::vector<Where> hands;
	std::vector<Where> sets;
	std::vector<Where> afters;

	[[nodiscard]] Where of(ActLine line) const { return at[line].line ? at[line] : head; }
};

struct Lines {
	Where name;
	Where size;
	std::vector<Where> states, parts, poses, shows, points, places, carries, tags, pages;
	std::vector<ActionLines> actions;
	Where upper_body, arm, leg, mirror;
	std::vector<Where> reaches, postures;
	Where last{1, false};
	std::string base; // The path `based_on` names.

	// Everything `object` has comes from the line of `based_on`.
	void inherit(const ObjectData& object, std::size_t line)
	{
		const Where from{line, true};
		name = from;
		if (object.size) {
			size = from;
		}
		states.assign(object.states.size(), from);
		parts.assign(object.parts.size(), from);
		poses.assign(object.poses.size(), from);
		shows.assign(object.shows.size(), from);
		points.assign(object.points.size(), from);
		places.assign(object.places.size(), from);
		carries.assign(object.carries.size(), from);
		tags.assign(object.tags.size(), from);
		pages.assign(object.pages.size(), from);
		for (const ObjectAction& action : object.actions) {
			ActionLines lines;
			lines.head = from;
			lines.hands.assign(action.hands.size(), from);
			lines.sets.assign(action.sets.size(), from);
			lines.afters.assign(action.after.size(), from);
			actions.push_back(std::move(lines));
		}
		if (object.character) {
			upper_body = arm = leg = mirror = from;
			reaches.assign(object.character->reaches.size(), from);
			postures.assign(object.character->postures.size(), from);
		}
	}
};

// ---- Checks ----------------------------------------------------------------------------------------

class Checker {
public:
	Checker(const ObjectData& object, const Lines* lines, ErrorCode code) : d_(object), lines_(lines), code_(code) {}

	Result<void> run()
	{
		const bool good = head() && states() && (d_.character ? character() : thing());
		return good ? Result<void>{} : Result<void>{*error_};
	}

private:
	const ObjectData& d_;
	const Lines* lines_;
	ErrorCode code_;
	std::optional<Error> error_;

	// `what` and `name` say of which item, as in: point 'grip'.
	bool bad(Where where, std::string_view what, std::string_view name, const std::string& why)
	{
		std::string text;
		if (where.line) {
			text = "line " + std::to_string(where.line) + ": ";
			if (where.base) {
				text += "with what \"" + lines_->base + "\" says, ";
			}
		}
		text += what;
		if (!name.empty()) {
			text += ' ' + quoted(name);
		}
		error_ = fail(code_, prefixed(text + (text.empty() ? "" : ": ") + why));
		return false;
	}

	Where at(std::vector<Where> Lines::*list, std::size_t i) const { return lines_ ? (lines_->*list)[i] : Where{}; }
	Where at(Where Lines::*one) const
	{
		if (!lines_) {
			return {};
		}
		return (lines_->*one).line ? lines_->*one : lines_->last;
	}

	bool good_name(Where where, std::string_view what, const std::string& name)
	{
		return valid_object_name(name) ||
			bad(where, what, name,
				"this cannot be a name: use letters, digits and _, not a digit first, at most 64 bytes, and none of the words self, held, "
				"actor, holding, clear, var, and, or, from, when");
	}
	bool good_text(Where where, std::string_view what, std::string_view name, std::string_view text, std::string_view of)
	{
		return valid_text(text, max_text) || bad(where, what, name, std::string(of) + " needs 1 to 256 bytes without control characters");
	}
	bool within(Where where, std::string_view what, std::string_view name, std::string_view of, double value, double low, double high)
	{
		return (std::isfinite(value) && value >= low && value <= high) ||
			bad(where, what, name, std::string(of) + " is " + number_text(value) + "; it must be from " + number_text(low) + " to " + number_text(high));
	}
	bool good_vector(Where where, std::string_view what, std::string_view name, std::string_view of, const ObjectVector& v, double most)
	{
		return std::all_of(v.begin(), v.end(), [&](double x) { return within(where, what, name, of, x, -most, most); });
	}
	bool good_size(Where where, std::string_view what, std::string_view name, const ObjectVector& v)
	{
		return std::all_of(v.begin(), v.end(), [&](double x) {
			return (std::isfinite(x) && x > 0.0 && x <= max_metres) ||
				bad(where, what, name, "a size is three numbers above 0, at most 1000 (metres); found " + number_text(x));
		});
	}
	// Caps and names said twice, for the lists whose items have one.
	template <class T>
	bool names(std::vector<Where> Lines::*lines, std::string_view what, std::string_view plural, const std::vector<T>& items,
		std::string T::*member, std::size_t most)
	{
		if (items.size() > most) {
			return bad(at(lines, most), "", "", "too many " + std::string(plural) + ": at most " + std::to_string(most));
		}
		for (std::size_t i = 0; i < items.size(); ++i) {
			if (!good_name(at(lines, i), what, items[i].*member)) {
				return false;
			}
			for (std::size_t j = 0; j < i; ++j) {
				if (items[j].*member == items[i].*member) {
					return bad(at(lines, i), what, items[i].*member, "this name is there twice");
				}
			}
		}
		return true;
	}

	bool known_part(Where where, std::string_view what, std::string_view name, const std::string& part)
	{
		return part == object_self || d_.part(part) ||
			bad(where, what, name, "unknown part " + quoted(part) + "; the parts are self" +
				(d_.parts.empty() ? std::string() : ", " + listed(d_.parts, &ObjectPart::name)));
	}
	bool known_value(Where where, std::string_view what, std::string_view name, const ObjectValue& v)
	{
		const ObjectState* state = d_.state(v.state);
		if (!state) {
			return bad(where, what, name, "unknown state " + quoted(v.state) + "; the states are " + listed(d_.states, &ObjectState::name));
		}
		return state->has(v.value) ||
			bad(where, what, name, "state " + quoted(v.state) + " has no value " + quoted(v.value) + "; its values are " + listed(state->values));
	}
	bool known_points(Where where, std::string_view name, const std::vector<std::string>& points)
	{
		for (std::size_t i = 0; i < points.size(); ++i) {
			if (!d_.point(points[i])) {
				return bad(where, "action", name, "unknown point " + quoted(points[i]) + "; the points are " + listed(d_.points, &ObjectPoint::name));
			}
		}
		return true;
	}
	// A state of something else: only its form can be checked here.
	bool foreign_value(Where where, std::string_view what, std::string_view name, const ObjectValue& v)
	{
		return (valid_object_name(v.state) && valid_object_name(v.value)) ||
			bad(where, what, name, quoted(v.state) + ' ' + quoted(v.value) + " is not a state and a value");
	}

	bool head()
	{
		const Where where = at(&Lines::name);
		if (d_.name.empty()) {
			return bad(where, "", "", "the file has no name; add a line: name \"Chair\" (or character \"...\" for a character's file)");
		}
		return good_text(where, "", "", d_.name, d_.character ? "character" : "name");
	}

	bool states()
	{
		if (!names(&Lines::states, "state", "states", d_.states, &ObjectState::name, max_object_states)) {
			return false;
		}
		for (std::size_t i = 0; i < d_.states.size(); ++i) {
			const ObjectState& state = d_.states[i];
			const Where where = at(&Lines::states, i);
			if (state.name == "at") {
				return bad(where, "state", state.name, "a state cannot be called at: where a thing is, is remembered by that word");
			}
			if (state.values.size() < 2 || state.values.size() > max_object_state_values) {
				return bad(where, "state", state.name, "a state has 2 to 8 values; found " + std::to_string(state.values.size()));
			}
			for (std::size_t v = 0; v < state.values.size(); ++v) {
				if (!good_name(where, "value", state.values[v])) {
					return false;
				}
				if (std::find(state.values.begin(), state.values.begin() + std::ptrdiff_t(v), state.values[v]) != state.values.begin() + std::ptrdiff_t(v)) {
					return bad(where, "state", state.name, "the value " + quoted(state.values[v]) + " is there twice");
				}
			}
		}
		return true;
	}

	bool thing() { return parts() && poses() && points() && places() && carried() && actions(); }

	bool parts()
	{
		if (!names(&Lines::parts, "part", "parts", d_.parts, &ObjectPart::name, max_object_parts)) {
			return false;
		}
		for (std::size_t i = 0; i < d_.parts.size(); ++i) {
			const ObjectPart& part = d_.parts[i];
			const Where where = at(&Lines::parts, i);
			if (!good_text(where, "part", part.name, part.child, "the child's name")) {
				return false;
			}
			for (std::size_t j = 0; j < i; ++j) {
				if (d_.parts[j].child == part.child) {
					return bad(where, "part", part.name, "part " + quoted(d_.parts[j].name) + " already is the child \"" + part.child + '"');
				}
			}
			if (!part.model.empty() && !good_path(where, "part", part.name, part.model, AssetType::Mesh, "a model (.glb or .obj)")) {
				return false;
			}
		}
		return true;
	}
	bool good_path(Where where, std::string_view what, std::string_view name, const std::string& path, AssetType type, const std::string& expected)
	{
		const auto normal = normalize_asset_path(path);
		if (!normal) {
			return bad(where, what, name, normal.error().message);
		}
		return asset_type_for(path) == type || bad(where, what, name, '"' + path + "\" is not " + expected);
	}

	bool poses()
	{
		for (std::size_t i = 0; i < d_.poses.size(); ++i) {
			const ObjectPose& pose = d_.poses[i];
			const Where where = at(&Lines::poses, i);
			if (!known_part(where, "pose", "", pose.part) || !known_value(where, "pose", pose.part, pose.when) ||
				!good_vector(where, "pose", pose.part, "at", pose.at, max_metres) ||
				!good_vector(where, "pose", pose.part, "rot", pose.rotation, max_degrees) ||
				!within(where, "pose", pose.part, "time", pose.time, 0, max_pose_seconds)) {
				return false;
			}
			for (std::size_t j = 0; j < i; ++j) {
				if (d_.poses[j].part != pose.part) {
					continue;
				}
				if (d_.poses[j].when.state != pose.when.state) {
					return bad(where, "pose", pose.part, "state " + quoted(d_.poses[j].when.state) + " already moves this part, and only one state can");
				}
				if (d_.poses[j].when == pose.when) {
					return bad(where, "pose", pose.part, "its place for " + quoted(pose.when.value) + " is there twice");
				}
			}
		}
		for (std::size_t i = 0; i < d_.shows.size(); ++i) {
			const ObjectShow& show = d_.shows[i];
			const Where where = at(&Lines::shows, i);
			if (!known_part(where, "show", "", show.part) || !known_value(where, "show", show.part, show.when)) {
				return false;
			}
			for (std::size_t j = 0; j < i; ++j) {
				if (d_.shows[j].part == show.part && d_.shows[j].when.state != show.when.state) {
					return bad(where, "show", show.part, "state " + quoted(d_.shows[j].when.state) + " already shows this part, and only one state can");
				}
				if (d_.shows[j] == show) {
					return bad(where, "show", show.part, "this is there twice");
				}
			}
		}
		return true;
	}

	bool points()
	{
		if (!names(&Lines::points, "point", "points", d_.points, &ObjectPoint::name, max_object_points)) {
			return false;
		}
		for (std::size_t i = 0; i < d_.points.size(); ++i) {
			const ObjectPoint& point = d_.points[i];
			const Where where = at(&Lines::points, i);
			if (!known_part(where, "point", point.name, point.part) || !good_vector(where, "point", point.name, "at", point.at, max_metres) ||
				(point.rotation && !good_vector(where, "point", point.name, "the angle", *point.rotation, max_degrees))) {
				return false;
			}
		}
		return true;
	}

	bool places()
	{
		if (!names(&Lines::places, "place", "places", d_.places, &ObjectPlace::name, max_object_places)) {
			return false;
		}
		for (std::size_t i = 0; i < d_.places.size(); ++i) {
			const ObjectPlace& place = d_.places[i];
			const Where where = at(&Lines::places, i);
			if (!known_part(where, "place", place.name, place.part) || !good_vector(where, "place", place.name, "at", place.at, max_metres) ||
				(place.rotation && !good_vector(where, "place", place.name, "the angle", *place.rotation, max_degrees)) ||
				!good_size(where, "place", place.name, place.size)) {
				return false;
			}
			for (const ObjectCondition& c : place.when) {
				if (c.kind != ObjectCondition::Kind::State) {
					return bad(where, "place", place.name, "the when of a place asks only for the object's own states");
				}
			}
			if (!conditions(where, "place", place.name, place.when)) {
				return false;
			}
		}
		return true;
	}

	bool carried()
	{
		for (std::size_t i = 0; i < d_.carries.size(); ++i) {
			const ObjectCarry& carry = d_.carries[i];
			const Where where = at(&Lines::carries, i);
			if (!good_vector(where, "carry", token(carry.where), "at", carry.at, max_metres) ||
				!good_vector(where, "carry", token(carry.where), "rot", carry.rotation, max_degrees)) {
				return false;
			}
			for (std::size_t j = 0; j < i; ++j) {
				if (d_.carries[j].where == carry.where) {
					return bad(where, "carry", token(carry.where), "this is there twice");
				}
			}
		}
		if (d_.size && !good_size(at(&Lines::size), "size", "", *d_.size)) {
			return false;
		}
		if (d_.tags.size() > max_object_tags) {
			return bad(at(&Lines::tags, max_object_tags), "", "", "too many tags: at most 16");
		}
		for (std::size_t i = 0; i < d_.tags.size(); ++i) {
			if (!good_name(at(&Lines::tags, i), "tag", d_.tags[i])) {
				return false;
			}
			if (std::find(d_.tags.begin(), d_.tags.begin() + std::ptrdiff_t(i), d_.tags[i]) != d_.tags.begin() + std::ptrdiff_t(i)) {
				return bad(at(&Lines::tags, i), "tag", d_.tags[i], "this is there twice");
			}
		}
		if (d_.pages.size() > max_object_pages) {
			return bad(at(&Lines::pages, max_object_pages), "", "", "too many pages: at most 32");
		}
		for (std::size_t i = 0; i < d_.pages.size(); ++i) {
			const ObjectPage& page = d_.pages[i];
			const Where where = at(&Lines::pages, i);
			if (!page.image.empty()) {
				if (!page.text.empty()) {
					return bad(where, "page", "", "a page is a text or a picture, not both");
				}
				if (!good_path(where, "page", "", page.image, AssetType::Texture, "a picture (.png, .jpg, .tga or .ppm)")) {
					return false;
				}
			} else if (!valid_text(page.text, max_page_text, true)) {
				return bad(where, "page", "", "a page needs 1 to 8192 bytes of text without control characters (\\n is a new line)");
			}
		}
		return true;
	}

	// Whether every condition can be read, and all of them can be true at once.
	bool conditions(Where where, std::string_view what, std::string_view name, const std::vector<ObjectCondition>& when)
	{
		using Kind = ObjectCondition::Kind;
		if (when.size() > max_object_conditions) {
			return bad(where, what, name, "a when has at most 8 conditions");
		}
		for (std::size_t i = 0; i < when.size(); ++i) {
			const ObjectCondition& c = when[i];
			switch (c.kind) {
			case Kind::State:
				if (!known_value(where, what, name, c.when)) {
					return false;
				}
				break;
			case Kind::Holding:
				if (!good_name(where, "tag", c.tag) || ((!c.when.state.empty() || !c.when.value.empty()) && !foreign_value(where, what, name, c.when))) {
					return false;
				}
				break;
			case Kind::Actor:
				if (!foreign_value(where, what, name, c.when)) {
					return false;
				}
				break;
			case Kind::Clear:
				if (!good_vector(where, what, name, "clear", c.at, max_metres) || !good_size(where, what, name, c.size)) {
					return false;
				}
				break;
			case Kind::SelfFree:
			case Kind::SelfHeld:
				break;
			}
			for (std::size_t j = 0; j < i; ++j) {
				const ObjectCondition& e = when[j];
				if (e == c) {
					return bad(where, what, name, "a condition is there twice");
				}
				if (e.kind == c.kind && (c.kind == Kind::State || c.kind == Kind::Actor) && e.when.state == c.when.state) {
					return bad(where, what, name, "this can never be: " + quoted(c.when.state) + " cannot be " + quoted(e.when.value) + " and " +
						quoted(c.when.value) + " at once");
				}
				if ((e.kind == Kind::SelfFree && c.kind == Kind::SelfHeld) || (e.kind == Kind::SelfHeld && c.kind == Kind::SelfFree)) {
					return bad(where, what, name, "this can never be: self cannot be free and held at once");
				}
			}
		}
		return true;
	}

	bool actions()
	{
		if (d_.actions.size() > max_object_actions) {
			return bad(lines_ ? lines_->actions[max_object_actions].head : Where{}, "", "", "too many actions: at most 32");
		}
		for (std::size_t i = 0; i < d_.actions.size(); ++i) {
			const ObjectAction& a = d_.actions[i];
			ActionLines none;
			none.hands.resize(a.hands.size());
			none.sets.resize(a.sets.size());
			none.afters.resize(a.after.size());
			if (!action(a, i, lines_ ? lines_->actions[i] : none)) {
				return false;
			}
		}
		return true;
	}

	bool action(const ObjectAction& a, std::size_t index, const ActionLines& lines)
	{
		using Kind = ObjectAction::Kind;
		using When = ObjectCondition::Kind;
		const auto wrong = [&](Where where, const std::string& why) { return bad(where, "action", a.id, why); };
		const auto asks = [&](When kind) { return std::any_of(a.when.begin(), a.when.end(), [&](const ObjectCondition& c) { return c.kind == kind; }); };
		if (!good_name(lines.head, "action", a.id)) {
			return false;
		}
		for (std::size_t j = 0; j < index; ++j) {
			if (d_.actions[j].id == a.id) {
				return wrong(lines.head, "this name is there twice");
			}
		}
		if (!good_text(lines.head, "action", a.id, a.text, "its text") || !conditions(lines.of(WhenLine), "action", a.id, a.when)) {
			return false;
		}

		// What it needs to be offered at all.
		if ((a.kind == Kind::Take && asks(When::SelfHeld)) || (a.kind == Kind::Put && asks(When::SelfFree))) {
			return wrong(lines.of(WhenLine), a.kind == Kind::Take ? "this can never be: what is taken is not held yet" : "this can never be: what is put down is held");
		}
		if (a.kind == Kind::Take && !d_.size) {
			return wrong(lines.of(KindLine), "a thing that is taken needs a size line: the room it needs on a place");
		}
		if ((a.kind == Kind::Take || a.kind == Kind::Put || asks(When::SelfHeld)) && !d_.carry(ObjectCarry::Where::Hand)) {
			return wrong(lines.of(asks(When::SelfHeld) ? WhenLine : KindLine), "a thing that is held needs a line: carry hand at <x y z> [rot <x y z>]");
		}
		if ((a.kind == Kind::Take) != a.take.has_value()) {
			return a.take ? wrong(lines.of(TakeLine), "take is for an action of kind take")
						  : wrong(lines.of(KindLine), "an action of kind take needs a line: take <left, right or any> at <seconds or touch>");
		}
		if ((a.kind == Kind::Put) != a.put.has_value()) {
			return a.put ? wrong(lines.of(PutLine), "put is for an action of kind put")
						 : wrong(lines.of(KindLine), "an action of kind put needs a line: put at <seconds or touch>");
		}
		if (a.kind == Kind::Put && !asks(When::SelfHeld)) {
			return wrong(lines.of(KindLine), "only what is in the hand can be put down; ask for it: when self held");
		}

		// Postures and the body.
		if (a.from.empty() || a.from.size() > max_object_reaches) {
			return wrong(lines.of(FromLine), "from names 1 to 16 postures");
		}
		for (std::size_t p = 0; p < a.from.size(); ++p) {
			if (!good_name(lines.of(FromLine), "posture", a.from[p])) {
				return false;
			}
			if (std::find(a.from.begin(), a.from.begin() + std::ptrdiff_t(p), a.from[p]) != a.from.begin() + std::ptrdiff_t(p)) {
				return wrong(lines.of(FromLine), "the posture " + quoted(a.from[p]) + " is there twice");
			}
		}
		if (!known_points(lines.of(StandLine), a.id, a.stand) || !known_points(lines.of(ExitLine), a.id, a.exit) ||
			(!a.hold.empty() && !known_points(lines.of(HoldLine), a.id, {a.hold})) ||
			(!a.posture.empty() && !good_name(lines.of(PostureLine), "posture", a.posture))) {
			return false;
		}
		if (a.stand.size() > max_object_points || a.exit.size() > max_object_points) {
			return wrong(lines.of(StandLine), "too many points: at most 64");
		}
		if (a.hands_only) {
			for (const auto& [line, there] : {std::pair{StandLine, !a.stand.empty()}, std::pair{ExitLine, !a.exit.empty()},
					 std::pair{HoldLine, !a.hold.empty()}, std::pair{PostureLine, !a.posture.empty()}}) {
				if (there) {
					return wrong(lines.of(line), std::string(act_line_words[line]) + " moves the body, and this action uses hands only");
				}
			}
			if (a.reach && !(std::isfinite(*a.reach) && *a.reach > 0.0 && *a.reach <= max_reach_metres)) {
				return wrong(lines.of(ReachLine), "reach is " + number_text(*a.reach) + "; it must be above 0 and at most 10 (metres)");
			}
		} else {
			if (a.reach) {
				return wrong(lines.of(ReachLine), "reach <metres> is for an action that uses hands; the body walks to a stand point");
			}
			if (a.stand.empty() && std::find(a.from.begin(), a.from.end(), "standing") != a.from.end()) {
				return wrong(lines.head, "it uses the body and says no point to stand on; add a line: stand <point>... (or uses hands)");
			}
		}
		if (a.kind != Kind::Stay) {
			for (const auto& [line, there] : {std::pair{ExitLine, !a.exit.empty()}, std::pair{PostureLine, !a.posture.empty()},
					 std::pair{LoopLine, !a.loop.empty()}, std::pair{LeaveLine, !a.leave.empty()}, std::pair{ReadLine, a.read}}) {
				if (there) {
					return wrong(lines.of(line), std::string(act_line_words[line]) + " is for an action of kind stay");
				}
			}
			if (!a.after.empty()) {
				return wrong(lines.afters[0], "after is for an action of kind stay");
			}
		} else if (!a.hands_only && a.exit.empty()) {
			return wrong(lines.of(KindLine), "a stay that uses the body needs a way out; add a line: exit <point>...");
		}
		if (!a.first.empty()) {
			const Where where = lines.of(FirstLine);
			const ObjectAction* first = d_.action(a.first);
			if (!first) {
				return wrong(where, "first names the unknown action " + quoted(a.first) + "; the actions are " + listed(d_.actions, &ObjectAction::id));
			}
			if (first == &a) {
				return wrong(where, "an action cannot be done before itself");
			}
			if (!first->first.empty()) {
				return wrong(where, quoted(a.first) + " has a first itself, and only one can come before");
			}
			if (first->kind != Kind::Once) {
				return wrong(where, quoted(a.first) + " is of kind " + token(first->kind) + "; only one of kind once can come before");
			}
		}

		// Clips and the hands.
		for (const auto& [line, clip] : {std::pair{EnterLine, &a.enter}, std::pair{LoopLine, &a.loop}, std::pair{LeaveLine, &a.leave}}) {
			if (!clip->empty() && !good_text(lines.of(line), "action", a.id, *clip, "a clip's name")) {
				return false;
			}
		}
		if (a.enter_reach && !a.enter.empty()) {
			return wrong(lines.of(EnterLine), "enter is a clip or reach, not both");
		}
		if (a.enter_reach && a.hands.empty() && !a.take && !a.put) {
			return wrong(lines.of(EnterLine), "enter reach needs to know for what; add a line: hand any <point>");
		}
		if (a.hands.size() > 2) {
			return wrong(lines.hands[2], "at most two hand lines");
		}
		for (std::size_t h = 0; h < a.hands.size(); ++h) {
			const ObjectReachFor& hand = a.hands[h];
			const Where where = lines.hands[h];
			if (h == 1 && (hand.hand == ObjectHand::Any || a.hands[0].hand == ObjectHand::Any || hand.hand == a.hands[0].hand)) {
				return wrong(where, "two hand lines are one for left and one for right");
			}
			if (hand.points.empty()) {
				return wrong(where, "hand needs a point");
			}
			if (!known_points(where, a.id, hand.points) || !known_points(where, a.id, hand.other)) {
				return false;
			}
			if (!hand.other.empty() && (hand.hand == ObjectHand::Any || a.hands.size() != 1)) {
				return wrong(where, "or is for one hand line of left or right, whose place the other hand can take");
			}
			if (!hand.other.empty() && hand.other.size() != hand.points.size()) {
				return wrong(where, "the other hand needs as many points as the first");
			}
			if (hand.points.size() != 1 && hand.points.size() != a.stand.size()) {
				return wrong(where, "hand names " + std::to_string(hand.points.size()) + " points and stand " + std::to_string(a.stand.size()) +
					"; give one, or one for each point to stand on");
			}
			if (hand.times && (!within(where, "action", a.id, "from", (*hand.times)[0], 0, max_action_seconds) ||
								  !within(where, "action", a.id, "to", (*hand.times)[1], 0, max_action_seconds))) {
				return false;
			}
			if (hand.times && !((*hand.times)[0] < (*hand.times)[1])) {
				return wrong(where, "from " + number_text((*hand.times)[0]) + " to " + number_text((*hand.times)[1]) + " is no span of time");
			}
		}

		// What it changes, and when.
		const auto moment = [&](Where where, const ObjectMoment& at) {
			if (at.touch) {
				return a.enter_reach || wrong(where, "at touch needs the line: enter reach (else say the seconds)");
			}
			return within(where, "action", a.id, "the time", at.seconds, 0, max_action_seconds);
		};
		if (a.sets.size() > max_object_sets) {
			return wrong(lines.sets[max_object_sets], "at most 16 set lines");
		}
		for (std::size_t s = 0; s < a.sets.size(); ++s) {
			const ObjectSet& set = a.sets[s];
			const Where where = lines.sets[s];
			if (set.of == ObjectSet::Of::Self ? !known_value(where, "action", a.id, set.to) : !foreign_value(where, "action", a.id, set.to)) {
				return false;
			}
			if (set.of == ObjectSet::Of::Held && !asks(When::Holding) && !asks(When::SelfHeld)) {
				return wrong(where, "set held changes the thing in the hand; ask for it: when holding <tag>");
			}
			if (!moment(where, set.at)) {
				return false;
			}
			for (std::size_t j = 0; j < s; ++j) {
				if (a.sets[j].of == set.of && a.sets[j].to.state == set.to.state && a.sets[j].at == set.at) {
					return wrong(where, quoted(set.to.state) + " is set twice at one time");
				}
			}
		}
		for (std::size_t s = 0; s < a.after.size(); ++s) {
			if (!known_value(lines.afters[s], "action", a.id, a.after[s])) {
				return false;
			}
			for (std::size_t j = 0; j < s; ++j) {
				if (a.after[j].state == a.after[s].state) {
					return wrong(lines.afters[s], quoted(a.after[s].state) + " has two after lines");
				}
			}
		}
		if ((a.take && !moment(lines.of(TakeLine), a.take->at)) || (a.put && !moment(lines.of(PutLine), *a.put))) {
			return false;
		}
		if (a.hold_at_chest) {
			if (!d_.carry(ObjectCarry::Where::Chest)) {
				return wrong(lines.of(HoldAtLine), "hold_at chest needs a line: carry chest at <x y z> [rot <x y z>]");
			}
			if (!asks(When::SelfHeld)) {
				return wrong(lines.of(HoldAtLine), "hold_at is for a thing in the hand; ask for it: when self held");
			}
		}
		if (a.read && d_.pages.empty()) {
			return wrong(lines.of(ReadLine), "read has nothing to show; add a line: page \"...\"");
		}
		return a.say.empty() || good_text(lines.of(SayLine), "action", a.id, a.say, "say");
	}

	bool character()
	{
		const ObjectCharacter& c = *d_.character;
		if (!d_.parts.empty() || !d_.poses.empty() || !d_.shows.empty() || !d_.points.empty() || !d_.places.empty() || !d_.carries.empty() || d_.size ||
			!d_.tags.empty() || !d_.pages.empty() || !d_.actions.empty()) {
			return bad(at(&Lines::name), "", "", "a character has only a name, states, joints, reaches and postures");
		}
		if (!c.upper_body.empty() && !good_text(at(&Lines::upper_body), "upper_body", "", c.upper_body, "a joint's name")) {
			return false;
		}
		if (c.left_mark.empty() != c.right_mark.empty() || (!c.left_mark.empty() && c.left_mark == c.right_mark)) {
			return bad(at(&Lines::mirror), "mirror", "", "it needs two different texts, as in: mirror \".L\" \".R\"");
		}
		if (!c.left_mark.empty() && (!good_text(at(&Lines::mirror), "mirror", "", c.left_mark, "a mark") ||
										!good_text(at(&Lines::mirror), "mirror", "", c.right_mark, "a mark"))) {
			return false;
		}
		if (c.left_arm) {
			const Where where = at(&Lines::arm);
			const ObjectCharacter::Arm& arm = *c.left_arm;
			if (c.upper_body.empty()) {
				return bad(where, "arm", "left", "an arm needs a line: upper_body \"<joint>\"");
			}
			if (c.left_mark.empty()) {
				return bad(where, "arm", "left", "the right arm is made by mirroring; add a line: mirror \".L\" \".R\"");
			}
			for (const std::string* joint : {&arm.upper, &arm.fore, &arm.hand}) {
				if (!good_text(where, "arm", "left", *joint, "a joint's name")) {
					return false;
				}
				if (joint->find(c.left_mark) == std::string::npos) {
					return bad(where, "arm", "left", "the joint \"" + *joint + "\" has no \"" + c.left_mark + "\" in its name to make the right one's of");
				}
			}
			if (arm.upper == arm.fore || arm.fore == arm.hand || arm.upper == arm.hand) {
				return bad(where, "arm", "left", "its three joints are the upper arm, the forearm and the hand");
			}
			if (!good_vector(where, "arm", "left", "palm", arm.palm, max_metres)) {
				return false;
			}
			for (const auto& [word, v] : {std::pair{"bend", &arm.bend}, std::pair{"fingers", &arm.fingers}, std::pair{"faces", &arm.faces}}) {
				if (!good_vector(where, "arm", "left", word, *v, max_metres)) {
					return false;
				}
				if ((*v)[0] == 0.0 && (*v)[1] == 0.0 && (*v)[2] == 0.0) {
					return bad(where, "arm", "left", std::string(word) + " is a direction and cannot be 0 0 0");
				}
			}
		}
		if (c.left_leg) {
			const Where where = at(&Lines::leg);
			const ObjectCharacter::Leg& leg = *c.left_leg;
			if (c.left_mark.empty()) {
				return bad(where, "leg", "left", "the right leg is made by mirroring; add a line: mirror \".L\" \".R\"");
			}
			const std::array joints{&leg.thigh, &leg.shin, &leg.foot, &leg.toe};
			for (std::size_t i = 0; i < joints.size(); ++i) {
				if (!good_text(where, "leg", "left", *joints[i], "a joint's name")) {
					return false;
				}
				if (joints[i]->find(c.left_mark) == std::string::npos) {
					return bad(where, "leg", "left", "the joint \"" + *joints[i] + "\" has no \"" + c.left_mark + "\" in its name to make the right one's of");
				}
				if (std::any_of(joints.begin(), joints.begin() + std::ptrdiff_t(i), [&](const std::string* other) { return *other == *joints[i]; })) {
					return bad(where, "leg", "left", "its four joints are the thigh, the shin, the foot and the toes");
				}
			}
			if (!good_vector(where, "leg", "left", "bend", leg.bend, max_metres)) {
				return false;
			}
			if (leg.bend == ObjectVector{}) {
				return bad(where, "leg", "left", "bend is a direction and cannot be 0 0 0");
			}
			if (!good_text(where, "leg", "left", leg.stand, "a clip's name")) {
				return false;
			}
		}
		if (!names(&Lines::reaches, "reach", "reaches", c.reaches, &ObjectCharacter::Reach::name, max_object_reaches) ||
			!names(&Lines::postures, "posture", "postures", c.postures, &ObjectCharacter::Posture::name, max_object_reaches)) {
			return false;
		}
		for (std::size_t i = 0; i < c.reaches.size(); ++i) {
			const ObjectCharacter::Reach& reach = c.reaches[i];
			const Where where = at(&Lines::reaches, i);
			if (!c.left_arm) {
				return bad(where, "reach", reach.name, "reaching needs an arm; add a line: arm left \"<upper arm>\" \"<forearm>\" \"<hand>\" ...");
			}
			if (!within(where, "reach", reach.name, "the low end", reach.low, 0, max_reach_metres) ||
				!within(where, "reach", reach.name, "the high end", reach.high, 0, max_reach_metres) ||
				!within(where, "reach", reach.name, "touch", reach.touch, 0, max_action_seconds) ||
				!good_text(where, "reach", reach.name, reach.clip, "a clip's name")) {
				return false;
			}
			if (!(reach.low < reach.high)) {
				return bad(where, "reach", reach.name, number_text(reach.low) + " to " + number_text(reach.high) + " is no range of heights");
			}
			if (reach.hand == ObjectHand::Any) {
				return bad(where, "reach", reach.name, "say which hand the clip reaches with: left or right");
			}
			for (std::size_t j = 0; j < i; ++j) {
				if (reach.low < c.reaches[j].high && c.reaches[j].low < reach.high) {
					return bad(where, "reach", reach.name, "its heights overlap those of " + quoted(c.reaches[j].name));
				}
			}
		}
		for (std::size_t i = 0; i < c.postures.size(); ++i) {
			const ObjectCharacter::Posture& p = c.postures[i];
			const Where where = at(&Lines::postures, i);
			if (!within(where, "posture", p.name, "camera", p.camera, 0, max_reach_metres) || !within(where, "posture", p.name, "cone", p.cone, 0, 360) ||
				!within(where, "posture", p.name, "pitch", p.pitch, 0, 90)) {
				return false;
			}
		}
		return true;
	}
};

// ---- Reading ---------------------------------------------------------------------------------------

struct Token {
	std::string text;
	bool quoted = false;
	std::size_t begin = 0; // In the line, quotes included.
	std::size_t end = 0;
};

// Whitespace-separated tokens and "quoted" strings (\" \\ and \n escaped); '#' outside quotes ends the line. The answer is
// what is wrong, or null.
const char* split(std::string_view line, std::vector<Token>& tokens)
{
	tokens.clear();
	std::size_t i = 0;
	while (i < line.size()) {
		const char c = line[i];
		if (c == ' ' || c == '\t' || c == '\r') {
			++i;
		} else if (c == '#') {
			break;
		} else if (c == '"') {
			Token token{{}, true, i, i};
			++i;
			for (;; ++i) {
				if (i >= line.size()) {
					return "a \" is not closed";
				}
				if (line[i] == '"') {
					break;
				}
				if (line[i] != '\\') {
					token.text += line[i];
					continue;
				}
				++i;
				if (i < line.size() && (line[i] == '"' || line[i] == '\\')) {
					token.text += line[i];
				} else if (i < line.size() && line[i] == 'n') {
					token.text += '\n';
				} else {
					return "in quotes, \\ goes before \", \\ or n only (paths use /)";
				}
			}
			token.end = ++i;
			tokens.push_back(std::move(token));
		} else {
			const std::size_t start = i;
			while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '#' && line[i] != '"') {
				++i;
			}
			tokens.push_back({std::string(line.substr(start, i - start)), false, start, i});
		}
	}
	return nullptr;
}

void write_quoted(std::string& out, std::string_view text)
{
	out += '"';
	for (const char c : text) {
		if (c == '\n') {
			out += "\\n";
			continue;
		}
		if (c == '"' || c == '\\') {
			out += '\\';
		}
		out += c;
	}
	out += '"';
}

struct Form {
	std::string_view word;
	std::string_view text;
};

constexpr std::array object_forms{
	Form{"based_on", "based_on \"<file.object>\""},
	Form{"name", "name \"<text>\""},
	Form{"character", "character \"<text>\""},
	Form{"state", "state <name> <value> <value>..."},
	Form{"part", "part <name> \"<child>\" [model \"<path>\"] [collide <box, hull or none>]"},
	Form{"pose", "pose <part> <state> <value> at <x y z> [rot <x y z>] [time <seconds>]"},
	Form{"show", "show <part> <state> <value>"},
	Form{"point", "point <name> [on <part>] at <x y z> [yaw <degrees> or rot <x y z>]"},
	Form{"place", "place <name> [on <part>] at <x y z> [yaw <degrees> or rot <x y z>] size <x y z> [when <state> <value> [and ...]]"},
	Form{"carry", "carry <hand, chest or view> at <x y z> [rot <x y z>]"},
	Form{"size", "size <x y z>"},
	Form{"tag", "tag <word>"},
	Form{"page", "page \"<text>\" or page image \"<path>\""},
	Form{"action", "action <name> \"<text>\""},
	Form{"upper_body", "upper_body \"<joint>\""},
	Form{"arm", "arm left \"<upper arm>\" \"<forearm>\" \"<hand>\" bend <x y z> palm <x y z> fingers <x y z> faces <x y z>"},
	Form{"leg", "leg left \"<thigh>\" \"<shin>\" \"<foot>\" \"<toes>\" bend <x y z> stand \"<clip>\""},
	Form{"mirror", "mirror \"<left mark>\" \"<right mark>\""},
	Form{"reach", "reach <name> <low> to <high> \"<clip>\" <left or right> touch <seconds>"},
	Form{"posture", "posture <name> camera <height> cone <degrees> pitch <degrees>"},
};

constexpr std::array action_forms{
	Form{"kind", "kind <once, stay, take or put>"},
	Form{"when", "when <condition> [and <condition>]..., each <state> <value>, self free, self held, holding <tag> [<state> <value>], "
				 "actor <state> <value> or clear <x y z> size <x y z>"},
	Form{"from", "from <posture>..."},
	Form{"uses", "uses <body or hands>"},
	Form{"first", "first <action>"},
	Form{"stand", "stand <point>..."},
	Form{"exit", "exit <point>..."},
	Form{"hold", "hold <point>"},
	Form{"posture", "posture <name>"},
	Form{"reach", "reach <metres>"},
	Form{"enter", "enter \"<clip>\" or enter reach"},
	Form{"loop", "loop \"<clip>\""},
	Form{"leave", "leave \"<clip>\""},
	Form{"hand", "hand <left, right or any> <point>... [or <the other hand> <point>...] [from <seconds> to <seconds>]"},
	Form{"set", "set [held or actor] <state> <value> at <seconds or touch>"},
	Form{"after", "after <state> <value>"},
	Form{"take", "take <left, right or any> at <seconds or touch>"},
	Form{"put", "put at <seconds or touch>"},
	Form{"hold_at", "hold_at chest"},
	Form{"read", "read"},
	Form{"say", "say \"<text>\""},
};

const Form* form_of(std::span<const Form> forms, std::string_view word) noexcept
{
	const auto it = std::find_if(forms.begin(), forms.end(), [&](const Form& form) { return form.word == word; });
	return it == forms.end() ? nullptr : &*it;
}

std::string words_of(std::span<const Form> forms)
{
	std::vector<std::string> words;
	for (const Form& form : forms) {
		words.emplace_back(form.word);
	}
	return listed(words);
}

class Reader {
public:
	Result<ObjectData> run(std::string_view text, const ObjectLoader& loader)
	{
		loader_ = &loader;
		std::size_t start = 0;
		while (start < text.size()) {
			std::size_t end = text.find('\n', start);
			if (end == std::string_view::npos) {
				end = text.size();
			}
			++line_;
			const char* wrong = split(text.substr(start, end - start), tokens_);
			start = end + 1;
			next_ = 1;
			form_ = {};
			if (wrong) {
				bad(wrong);
				return *error_;
			}
			if (tokens_.empty()) {
				continue;
			}
			if (!line()) {
				return *error_;
			}
			lines_.last = {line_, false};
			++read_;
		}
		if (read_ == 0) {
			return fail(ErrorCode::ParseError, prefixed("line 1: the first line must be ENGINE_OBJECT 1; the file is empty"));
		}
		if (auto good = Checker(d_, &lines_, ErrorCode::ParseError).run(); !good) {
			return good.error();
		}
		return std::move(d_);
	}

private:
	const ObjectLoader* loader_ = nullptr;
	ObjectData d_;
	Lines lines_;
	std::vector<Token> tokens_;
	std::size_t next_ = 1; // The token to read.
	std::size_t line_ = 0;
	std::size_t read_ = 0; // Lines with something on them.
	std::string_view form_;
	bool in_action_ = false;
	std::optional<Error> error_;

	bool bad(const std::string& why)
	{
		error_ = fail(ErrorCode::ParseError, prefixed("line " + std::to_string(line_) + ": " + why));
		return false;
	}
	// A mistake in how the line is written: also says how it goes.
	bool malformed(const std::string& why) { return bad(why + (form_.empty() ? std::string() : "; the line goes: " + std::string(form_))); }

	[[nodiscard]] bool more() const { return next_ < tokens_.size(); }
	[[nodiscard]] bool next_is(std::string_view word) const { return more() && !tokens_[next_].quoted && tokens_[next_].text == word; }
	[[nodiscard]] std::string found() const
	{
		return !more() ? std::string("found the end of the line") : "found " + (tokens_[next_].quoted ? '"' + tokens_[next_].text + '"' : quoted(tokens_[next_].text));
	}
	bool name(std::string& out, std::string_view what)
	{
		if (!more() || tokens_[next_].quoted) {
			return malformed("expected " + std::string(what) + ", " + found());
		}
		out = tokens_[next_++].text;
		return true;
	}
	bool text(std::string& out, std::string_view what)
	{
		if (!more() || !tokens_[next_].quoted) {
			return malformed("expected " + std::string(what) + " in quotes, " + found());
		}
		if (tokens_[next_].text.empty()) {
			return malformed("expected " + std::string(what) + ", found empty quotes");
		}
		out = tokens_[next_++].text;
		return true;
	}
	bool path(std::string& out, std::string_view what)
	{
		if (!text(out, what)) {
			return false;
		}
		auto normal = normalize_asset_path(out);
		if (!normal) {
			return bad(normal.error().message);
		}
		out = std::move(normal.value());
		return true;
	}
	bool word(std::string_view expected)
	{
		if (!next_is(expected)) {
			return malformed("expected " + quoted(expected) + ", " + found());
		}
		++next_;
		return true;
	}
	bool number(double& out, std::string_view what)
	{
		if (!more() || tokens_[next_].quoted || !read_number(tokens_[next_].text, out)) {
			return malformed("expected a number for " + std::string(what) + ", " + found());
		}
		++next_;
		return true;
	}
	bool vector(ObjectVector& out, std::string_view what)
	{
		return std::all_of(out.begin(), out.end(), [&](double& v) { return number(v, what); });
	}
	bool value(ObjectValue& out) { return name(out.state, "a state") && name(out.value, "a value of the state " + quoted(out.state)); }
	bool names(std::vector<std::string>& out, std::string_view what, std::string_view until = {}, std::string_view or_until = {})
	{
		out.clear();
		do {
			if (!name(out.emplace_back(), what)) {
				return false;
			}
		} while (more() && (until.empty() || !next_is(until)) && (or_until.empty() || !next_is(or_until)));
		return true;
	}
	template <class T>
	bool one_of(T& out, std::initializer_list<T> choices, std::string_view what)
	{
		for (const T choice : choices) {
			if (next_is(token(choice))) {
				out = choice;
				++next_;
				return true;
			}
		}
		return malformed("expected " + std::string(what) + ", " + found());
	}
	bool hand(ObjectHand& out) { return one_of(out, {ObjectHand::Left, ObjectHand::Right, ObjectHand::Any}, "left, right or any"); }
	bool moment(ObjectMoment& out)
	{
		if (!word("at")) {
			return false;
		}
		if (next_is("touch")) {
			out.touch = true;
			++next_;
			return true;
		}
		return number(out.seconds, "the seconds (or touch)");
	}
	// The rest of a line as words with what follows them, in any order and each once.
	template <class Read>
	bool options(std::initializer_list<std::string_view> known, std::initializer_list<std::string_view> needed, Read&& read)
	{
		std::vector<std::string_view> seen;
		while (more()) {
			const auto it = std::find_if(known.begin(), known.end(), [&](std::string_view word) { return next_is(word); });
			if (it == known.end()) {
				return malformed("expected " + listed(std::vector<std::string>(known.begin(), known.end())) + ", " + found());
			}
			if (std::find(seen.begin(), seen.end(), *it) != seen.end()) {
				return malformed(quoted(*it) + " is there twice");
			}
			seen.push_back(*it);
			++next_;
			if (!read(*it)) {
				return false;
			}
		}
		for (const std::string_view word : needed) {
			if (std::find(seen.begin(), seen.end(), word) == seen.end()) {
				return malformed(quoted(word) + " is missing");
			}
		}
		return true;
	}
	bool angle(std::string_view word, std::optional<ObjectVector>& out)
	{
		if (out) {
			return malformed("yaw d is rot 0 d 0: give one of the two");
		}
		out.emplace();
		return word == "yaw" ? number((*out)[1], "yaw") : vector(*out, "rot");
	}

	bool conditions(std::vector<ObjectCondition>& out)
	{
		using Kind = ObjectCondition::Kind;
		for (;;) {
			ObjectCondition c;
			if (next_is("self")) {
				++next_;
				if (!next_is("free") && !next_is("held")) {
					return malformed("expected self free or self held, " + found());
				}
				c.kind = next_is("free") ? Kind::SelfFree : Kind::SelfHeld;
				++next_;
			} else if (next_is("holding")) {
				++next_;
				c.kind = Kind::Holding;
				if (!name(c.tag, "a tag") || (more() && !next_is("and") && !value(c.when))) {
					return false;
				}
			} else if (next_is("actor")) {
				++next_;
				c.kind = Kind::Actor;
				if (!value(c.when)) {
					return false;
				}
			} else if (next_is("clear")) {
				++next_;
				c.kind = Kind::Clear;
				if (!vector(c.at, "clear") || !word("size") || !vector(c.size, "size")) {
					return false;
				}
			} else if (next_is("var")) {
				return bad("a condition on var needs Milestone 15");
			} else if (!value(c.when)) {
				return false;
			}
			out.push_back(std::move(c));
			if (!more()) {
				return true;
			}
			if (!word("and")) {
				return false;
			}
		}
	}

	bool line()
	{
		const std::string head = tokens_[0].quoted ? '"' + tokens_[0].text + '"' : tokens_[0].text;
		if (read_ == 0) {
			if (head != object_magic || tokens_.size() != 2) {
				return bad("the first line must be ENGINE_OBJECT 1, found " + quoted(head));
			}
			return tokens_[1].text == "1" || bad("this reads version 1 of the format, found version " + quoted(tokens_[1].text));
		}
		if (in_action_ && head != "action") {
			return action_line(head) && all_read();
		}
		const Form* form = form_of(object_forms, head);
		if (!form) {
			return bad("unknown line " + quoted(head) + (form_of(action_forms, head) ? ": it belongs after an action line" : "; the lines are " + words_of(object_forms)));
		}
		form_ = form->text;
		return object_line(head) && all_read();
	}
	bool all_read() { return !more() || malformed("expected the end of the line, " + found()); }

	// The new item replaces the base's of the same key in its place; the file's own of that key is a mistake.
	template <class T, class Same>
	bool add(std::vector<T>& items, std::vector<Where>& lines, T item, std::string_view what, Same&& same)
	{
		for (std::size_t i = 0; i < items.size(); ++i) {
			if (!same(items[i])) {
				continue;
			}
			if (!lines[i].base) {
				return bad(std::string(what) + " is already on line " + std::to_string(lines[i].line));
			}
			items[i] = std::move(item);
			lines[i] = {line_, false};
			return true;
		}
		items.push_back(std::move(item));
		lines.push_back({line_, false});
		return true;
	}
	bool once(Where& where, std::string_view what)
	{
		if (where.line && !where.base) {
			return bad(std::string(what) + " is already on line " + std::to_string(where.line));
		}
		where = {line_, false};
		return true;
	}
	bool only_character(std::string_view head)
	{
		return d_.character || bad(quoted(head) + " is for a character's file: one that begins with character \"...\", not with name");
	}
	template <class T>
	auto same_name(const std::string& name)
	{
		return [name](const T& item) { return item.name == name; };
	}

	bool based_on()
	{
		if (read_ != 1) {
			return bad("based_on must be the first line after ENGINE_OBJECT 1");
		}
		std::string base;
		if (!path(base, "a file")) {
			return false;
		}
		if (asset_type_for(base) != AssetType::Object) {
			return bad("based_on names an .object file, not \"" + base + '"');
		}
		if (!*loader_) {
			return bad("based_on \"" + base + "\" cannot be followed here");
		}
		auto loaded = (*loader_)(base);
		if (!loaded) {
			return bad("based_on: " + loaded.error().message);
		}
		d_ = *loaded.value();
		lines_.base = base;
		lines_.inherit(d_, line_);
		return true;
	}

	bool object_line(std::string_view head)
	{
		if (head == "based_on") {
			return based_on();
		}
		if (head == "name" || head == "character") {
			const bool character = head == "character";
			if (lines_.name.base && character != d_.character.has_value()) {
				return bad("\"" + lines_.base + "\" is a file of the other kind: " + (character ? "it has a name, not a character" : "it is a character's"));
			}
			if (!lines_.name.line && character && read_ != 1) {
				return bad("character must be the first line after ENGINE_OBJECT 1");
			}
			if (!once(lines_.name, "the name")) {
				return false;
			}
			if (character && !d_.character) {
				d_.character.emplace();
			}
			return text(d_.name, "a name");
		}
		if (head == "state") {
			ObjectState state;
			if (!name(state.name, "a name") || !names(state.values, "a value")) {
				return false;
			}
			const auto same = same_name<ObjectState>(state.name);
			return add(d_.states, lines_.states, std::move(state), "this state", same);
		}
		if (head == "upper_body" || head == "arm" || head == "leg" || head == "mirror" || head == "reach" || head == "posture") {
			return only_character(head) && character_line(head);
		}
		if (d_.character) {
			return bad(quoted(head) + " is not for a character's file: that has states, upper_body, arm, leg, mirror, reach and posture");
		}
		if (head == "part") {
			ObjectPart part;
			if (!name(part.name, "a name") || !text(part.child, "the child's name") || !options({"model", "collide"}, {}, [&](std::string_view word) {
					return word == "model" ? path(part.model, "a model's path")
										   : one_of(part.collide, {ObjectCollide::Box, ObjectCollide::Hull, ObjectCollide::None}, "box, hull or none");
				})) {
				return false;
			}
			const auto same = same_name<ObjectPart>(part.name);
			return add(d_.parts, lines_.parts, std::move(part), "this part", same);
		}
		if (head == "pose") {
			ObjectPose pose;
			if (!name(pose.part, "a part") || !value(pose.when) || !options({"at", "rot", "time"}, {"at"}, [&](std::string_view word) {
					return word == "at" ? vector(pose.at, "at") : word == "rot" ? vector(pose.rotation, "rot") : number(pose.time, "time");
				})) {
				return false;
			}
			return add(d_.poses, lines_.poses, pose, "this pose", [&](const ObjectPose& p) { return p.part == pose.part && p.when == pose.when; });
		}
		if (head == "show") {
			ObjectShow show;
			if (!name(show.part, "a part") || !value(show.when)) {
				return false;
			}
			return add_show(std::move(show));
		}
		if (head == "point") {
			ObjectPoint point;
			if (!name(point.name, "a name") || !options({"on", "at", "yaw", "rot"}, {"at"}, [&](std::string_view word) {
					return word == "on" ? name(point.part, "a part") : word == "at" ? vector(point.at, "at") : angle(word, point.rotation);
				})) {
				return false;
			}
			const auto same = same_name<ObjectPoint>(point.name);
			return add(d_.points, lines_.points, std::move(point), "this point", same);
		}
		if (head == "place") {
			ObjectPlace place;
			if (!name(place.name, "a name") || !options({"on", "at", "yaw", "rot", "size", "when"}, {"at", "size"}, [&](std::string_view word) {
					return word == "on"   ? name(place.part, "a part")
						: word == "at"    ? vector(place.at, "at")
						: word == "size"  ? vector(place.size, "size")
						: word == "when"  ? conditions(place.when)
										  : angle(word, place.rotation);
				})) {
				return false;
			}
			const auto same = same_name<ObjectPlace>(place.name);
			return add(d_.places, lines_.places, std::move(place), "this place", same);
		}
		if (head == "carry") {
			using CarryWhere = ObjectCarry::Where;
			ObjectCarry carry;
			if (!one_of(carry.where, {CarryWhere::Hand, CarryWhere::Chest, CarryWhere::View}, "hand, chest or view") ||
				!options({"at", "rot"}, {"at"}, [&](std::string_view word) { return word == "at" ? vector(carry.at, "at") : vector(carry.rotation, "rot"); })) {
				return false;
			}
			return add(d_.carries, lines_.carries, carry, "this carry", [&](const ObjectCarry& c) { return c.where == carry.where; });
		}
		if (head == "size") {
			return once(lines_.size, "the size") && vector(d_.size.emplace(), "the size");
		}
		if (head == "tag") {
			std::string tag;
			return name(tag, "a word") && add(d_.tags, lines_.tags, tag, "this tag", [&](const std::string& t) { return t == tag; });
		}
		if (head == "page") {
			ObjectPage page;
			if (next_is("image")) {
				++next_;
				if (!path(page.image, "a picture's path")) {
					return false;
				}
			} else if (!text(page.text, "the page's text")) {
				return false;
			}
			if (!lines_.pages.empty() && lines_.pages.front().base) { // Pages of its own: none of the base's.
				d_.pages.clear();
				lines_.pages.clear();
			}
			d_.pages.push_back(std::move(page));
			lines_.pages.push_back({line_, false});
			return true;
		}
		return action_head();
	}

	// A part's values are one thing: the first line for a part and state here takes the place of all the base's.
	bool add_show(ObjectShow show)
	{
		for (std::size_t i = d_.shows.size(); i-- > 0;) {
			if (lines_.shows[i].base && d_.shows[i].part == show.part && d_.shows[i].when.state == show.when.state) {
				d_.shows.erase(d_.shows.begin() + std::ptrdiff_t(i));
				lines_.shows.erase(lines_.shows.begin() + std::ptrdiff_t(i));
			}
		}
		return add(d_.shows, lines_.shows, show, "this show", [&](const ObjectShow& s) { return s == show; });
	}

	bool character_line(std::string_view head)
	{
		ObjectCharacter& c = *d_.character;
		if (head == "upper_body") {
			return once(lines_.upper_body, "upper_body") && text(c.upper_body, "a joint's name");
		}
		if (head == "mirror") {
			return once(lines_.mirror, "mirror") && text(c.left_mark, "the left mark") && text(c.right_mark, "the right mark");
		}
		if (head == "arm") {
			if (next_is("right")) {
				return bad("only the left arm is written; the right one is made by mirroring it");
			}
			ObjectCharacter::Arm arm;
			if (!word("left") || !once(lines_.arm, "the arm") || !text(arm.upper, "the upper arm's joint") || !text(arm.fore, "the forearm's joint") ||
				!text(arm.hand, "the hand's joint") ||
				!options({"bend", "palm", "fingers", "faces"}, {"bend", "palm", "fingers", "faces"}, [&](std::string_view word) {
					return vector(word == "bend" ? arm.bend : word == "palm" ? arm.palm : word == "fingers" ? arm.fingers : arm.faces, word);
				})) {
				return false;
			}
			c.left_arm = std::move(arm);
			return true;
		}
		if (head == "leg") {
			if (next_is("right")) {
				return bad("only the left leg is written; the right one is made by mirroring it");
			}
			ObjectCharacter::Leg leg;
			if (!word("left") || !once(lines_.leg, "the leg") || !text(leg.thigh, "the thigh's joint") || !text(leg.shin, "the shin's joint") ||
				!text(leg.foot, "the foot's joint") || !text(leg.toe, "the toes' joint") ||
				!options({"bend", "stand"}, {"bend", "stand"}, [&](std::string_view word) {
					return word == "bend" ? vector(leg.bend, "bend") : text(leg.stand, "a clip's name");
				})) {
				return false;
			}
			c.left_leg = std::move(leg);
			return true;
		}
		if (head == "reach") {
			ObjectCharacter::Reach reach;
			if (!name(reach.name, "a name") || !number(reach.low, "the lowest height") || !word("to") || !number(reach.high, "the highest height") ||
				!text(reach.clip, "a clip's name") || !one_of(reach.hand, {ObjectHand::Left, ObjectHand::Right}, "left or right") || !word("touch") ||
				!number(reach.touch, "touch")) {
				return false;
			}
			const auto same = same_name<ObjectCharacter::Reach>(reach.name);
			return add(c.reaches, lines_.reaches, std::move(reach), "this reach", same);
		}
		ObjectCharacter::Posture posture;
		if (!name(posture.name, "a name") || !options({"camera", "cone", "pitch"}, {"camera", "cone", "pitch"}, [&](std::string_view word) {
				return number(word == "camera" ? posture.camera : word == "cone" ? posture.cone : posture.pitch, word);
			})) {
			return false;
		}
		const auto same = same_name<ObjectCharacter::Posture>(posture.name);
		return add(c.postures, lines_.postures, std::move(posture), "this posture", same);
	}

	std::size_t action_ = 0; // The one the lines now belong to.

	bool action_head()
	{
		ObjectAction action;
		if (!name(action.id, "a name") || !text(action.text, "its text")) {
			return false;
		}
		ActionLines lines;
		lines.head = {line_, false};
		in_action_ = true;
		for (action_ = 0; action_ < d_.actions.size(); ++action_) {
			if (d_.actions[action_].id != action.id) {
				continue;
			}
			if (!lines_.actions[action_].head.base) {
				return bad("the action " + quoted(action.id) + " is already on line " + std::to_string(lines_.actions[action_].head.line));
			}
			d_.actions[action_] = std::move(action); // As a whole: none of the base's lines for it stay.
			lines_.actions[action_] = std::move(lines);
			return true;
		}
		d_.actions.push_back(std::move(action));
		lines_.actions.push_back(std::move(lines));
		return true;
	}

	bool action_line(std::string_view head)
	{
		const Form* form = form_of(action_forms, head);
		if (!form) {
			return bad(form_of(object_forms, head)
					? quoted(head) + " is not a line of an action; the object's own lines come before its first action"
					: "unknown line " + quoted(head) + "; the lines of an action are " + words_of(action_forms));
		}
		form_ = form->text;
		ObjectAction& a = d_.actions[action_];
		ActionLines& lines = lines_.actions[action_];
		const Where here{line_, false};
		const auto word_at = std::find(act_line_words.begin(), act_line_words.end(), head);
		if (word_at != act_line_words.end() && !once(lines.at[std::size_t(word_at - act_line_words.begin())], quoted(head) + " of this action")) {
			return false;
		}
		if (head == "kind") {
			using Kind = ObjectAction::Kind;
			return one_of(a.kind, {Kind::Once, Kind::Stay, Kind::Take, Kind::Put}, "once, stay, take or put");
		}
		if (head == "when") {
			return conditions(a.when);
		}
		if (head == "from") {
			return names(a.from, "a posture");
		}
		if (head == "uses") {
			if (!next_is("body") && !next_is("hands")) {
				return malformed("expected body or hands, " + found());
			}
			a.hands_only = next_is("hands");
			++next_;
			return true;
		}
		if (head == "first") {
			return name(a.first, "an action");
		}
		if (head == "stand" || head == "exit") {
			return names(head == "stand" ? a.stand : a.exit, "a point");
		}
		if (head == "hold") {
			return name(a.hold, "a point");
		}
		if (head == "posture") {
			return name(a.posture, "a posture");
		}
		if (head == "reach") {
			return number(a.reach.emplace(), "the metres");
		}
		if (head == "enter") {
			if (next_is("reach")) {
				a.enter_reach = true;
				++next_;
				return true;
			}
			return text(a.enter, "a clip's name");
		}
		if (head == "loop" || head == "leave") {
			return text(head == "loop" ? a.loop : a.leave, "a clip's name");
		}
		if (head == "hand") {
			ObjectReachFor reach;
			if (!hand(reach.hand) || !names(reach.points, "a point", "from", "or")) {
				return false;
			}
			if (next_is("or")) {
				++next_;
				ObjectHand other{};
				if (!hand(other)) {
					return false;
				}
				if (other == ObjectHand::Any || other == reach.hand) {
					return malformed("after or comes the other hand");
				}
				if (!names(reach.other, "a point", "from")) {
					return false;
				}
			}
			if (next_is("from")) {
				++next_;
				auto& times = reach.times.emplace();
				if (!number(times[0], "from") || !word("to") || !number(times[1], "to")) {
					return false;
				}
			}
			a.hands.push_back(std::move(reach));
			lines.hands.push_back(here);
			return true;
		}
		if (head == "set") {
			ObjectSet set;
			if (next_is("held") || next_is("actor")) {
				set.of = next_is("held") ? ObjectSet::Of::Held : ObjectSet::Of::Actor;
				++next_;
			}
			if (!value(set.to) || !moment(set.at)) {
				return false;
			}
			a.sets.push_back(std::move(set));
			lines.sets.push_back(here);
			return true;
		}
		if (head == "after") {
			lines.afters.push_back(here);
			return value(a.after.emplace_back());
		}
		if (head == "take") {
			auto& take = a.take.emplace();
			return hand(take.hand) && moment(take.at);
		}
		if (head == "put") {
			return moment(a.put.emplace());
		}
		if (head == "hold_at") {
			a.hold_at_chest = true;
			return word("chest");
		}
		if (head == "read") {
			a.read = true;
			return true;
		}
		return text(a.say, "a text");
	}
};

// ---- Writing ---------------------------------------------------------------------------------------

struct Writer {
	std::string out;

	Writer& word(std::string_view text)
	{
		if (!out.empty() && out.back() != '\n' && out.back() != ' ') {
			out += ' ';
		}
		out += text;
		return *this;
	}
	Writer& text(std::string_view text)
	{
		word("");
		out += ' ';
		write_quoted(out, text);
		return *this;
	}
	Writer& number(double value) { return word(number_text(value)); }
	Writer& vector(std::string_view name, const ObjectVector& v)
	{
		word(name);
		return number(v[0]).number(v[1]).number(v[2]);
	}
	Writer& value(const ObjectValue& v) { return word(v.state).word(v.value); }
	Writer& words(const std::vector<std::string>& list)
	{
		for (const std::string& name : list) {
			word(name);
		}
		return *this;
	}
	Writer& moment(const ObjectMoment& at)
	{
		word("at");
		return at.touch ? word("touch") : number(at.seconds);
	}
	Writer& on(const std::string& part) { return part == object_self ? *this : word("on").word(part); }
	Writer& angle(const std::optional<ObjectVector>& r)
	{
		if (!r) {
			return *this;
		}
		return (*r)[0] == 0.0 && (*r)[2] == 0.0 ? word("yaw").number((*r)[1]) : vector("rot", *r);
	}
	Writer& when(const std::vector<ObjectCondition>& conditions)
	{
		using Kind = ObjectCondition::Kind;
		for (std::size_t i = 0; i < conditions.size(); ++i) {
			const ObjectCondition& c = conditions[i];
			word(i == 0 ? "when" : "and");
			switch (c.kind) {
			case Kind::State:
				value(c.when);
				break;
			case Kind::SelfFree:
				word("self free");
				break;
			case Kind::SelfHeld:
				word("self held");
				break;
			case Kind::Holding:
				word("holding").word(c.tag);
				if (!c.when.state.empty()) {
					value(c.when);
				}
				break;
			case Kind::Actor:
				word("actor").value(c.when);
				break;
			case Kind::Clear:
				vector("clear", c.at).vector("size", c.size);
				break;
			}
		}
		return *this;
	}
	void end() { out += '\n'; }

	void action(const ObjectAction& a)
	{
		word("action").word(a.id).text(a.text).end();
		const auto line = [&](std::string_view head) -> Writer& {
			out += "  ";
			out += head;
			return *this;
		};
		if (a.kind != ObjectAction::Kind::Once) {
			line("kind").word(token(a.kind)).end();
		}
		if (!a.when.empty()) {
			line("").when(a.when).end();
		}
		if (a.from != std::vector<std::string>{"standing"}) {
			line("from").words(a.from).end();
		}
		if (a.hands_only) {
			line("uses hands").end();
		}
		if (!a.first.empty()) {
			line("first").word(a.first).end();
		}
		if (!a.stand.empty()) {
			line("stand").words(a.stand).end();
		}
		if (!a.hold.empty()) {
			line("hold").word(a.hold).end();
		}
		if (!a.posture.empty()) {
			line("posture").word(a.posture).end();
		}
		if (a.reach) {
			line("reach").number(*a.reach).end();
		}
		if (a.enter_reach) {
			line("enter reach").end();
		} else if (!a.enter.empty()) {
			line("enter").text(a.enter).end();
		}
		if (a.hold_at_chest) {
			line("hold_at chest").end();
		}
		for (const ObjectReachFor& hand : a.hands) {
			line("hand").word(token(hand.hand)).words(hand.points);
			if (!hand.other.empty()) {
				word("or").word(token(hand.hand == ObjectHand::Left ? ObjectHand::Right : ObjectHand::Left)).words(hand.other);
			}
			if (hand.times) {
				word("from").number((*hand.times)[0]).word("to").number((*hand.times)[1]);
			}
			end();
		}
		for (const ObjectSet& set : a.sets) {
			line("set");
			if (set.of != ObjectSet::Of::Self) {
				word(set.of == ObjectSet::Of::Held ? "held" : "actor");
			}
			value(set.to).moment(set.at).end();
		}
		if (a.take) {
			line("take").word(token(a.take->hand)).moment(a.take->at).end();
		}
		if (a.put) {
			line("put").moment(*a.put).end();
		}
		if (a.read) {
			line("read").end();
		}
		if (!a.say.empty()) {
			line("say").text(a.say).end();
		}
		if (!a.loop.empty()) {
			line("loop").text(a.loop).end();
		}
		for (const ObjectValue& after : a.after) {
			line("after").value(after).end();
		}
		if (!a.leave.empty()) {
			line("leave").text(a.leave).end();
		}
		if (!a.exit.empty()) {
			line("exit").words(a.exit).end();
		}
	}
};

} // namespace

bool valid_object_name(std::string_view name) noexcept
{
	if (name.empty() || name.size() > max_object_name) {
		return false;
	}
	for (const std::string_view word : {"self", "held", "actor", "holding", "clear", "var", "and", "or", "from", "when"}) {
		if (name == word) {
			return false;
		}
	}
	const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
	return letter(name.front()) && std::all_of(name.begin(), name.end(), [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

bool ObjectState::has(std::string_view value) const noexcept
{
	return std::find(values.begin(), values.end(), value) != values.end();
}
const ObjectState* ObjectData::state(std::string_view wanted) const noexcept { return find_in(states, wanted, &ObjectState::name); }
const ObjectPart* ObjectData::part(std::string_view wanted) const noexcept { return find_in(parts, wanted, &ObjectPart::name); }
const ObjectPoint* ObjectData::point(std::string_view wanted) const noexcept { return find_in(points, wanted, &ObjectPoint::name); }
const ObjectPlace* ObjectData::place(std::string_view wanted) const noexcept { return find_in(places, wanted, &ObjectPlace::name); }
const ObjectAction* ObjectData::action(std::string_view id) const noexcept { return find_in(actions, id, &ObjectAction::id); }
const ObjectCarry* ObjectData::carry(ObjectCarry::Where where) const noexcept
{
	const auto it = std::find_if(carries.begin(), carries.end(), [&](const ObjectCarry& c) { return c.where == where; });
	return it == carries.end() ? nullptr : &*it;
}

Result<ObjectData> parse_object(std::string_view text, const ObjectLoader& base)
{
	if (text.size() > max_object_bytes) {
		const std::string_view head = text.substr(0, max_object_bytes);
		return fail(ErrorCode::ParseError,
			prefixed("line " + std::to_string(1 + std::count(head.begin(), head.end(), '\n')) + ": the file is larger than 64 KiB"));
	}
	return Reader().run(text, base);
}

Result<void> validate_object(const ObjectData& object)
{
	return Checker(object, nullptr, ErrorCode::InvalidArgument).run();
}

std::string write_object(const ObjectData& d)
{
	Writer w;
	w.word(object_magic).word("1").end();
	w.word(d.character ? "character" : "name").text(d.name).end();
	for (const ObjectState& state : d.states) {
		w.word("state").word(state.name).words(state.values).end();
	}
	for (const ObjectPart& part : d.parts) {
		w.word("part").word(part.name).text(part.child);
		if (!part.model.empty()) {
			w.word("model").text(part.model);
		}
		if (part.collide != ObjectCollide::None) {
			w.word("collide").word(token(part.collide));
		}
		w.end();
	}
	for (const ObjectPose& pose : d.poses) {
		w.word("pose").word(pose.part).value(pose.when).vector("at", pose.at);
		if (pose.rotation != ObjectVector{}) {
			w.vector("rot", pose.rotation);
		}
		if (pose.time != 0.0) {
			w.word("time").number(pose.time);
		}
		w.end();
	}
	for (const ObjectShow& show : d.shows) {
		w.word("show").word(show.part).value(show.when).end();
	}
	for (const ObjectPoint& point : d.points) {
		w.word("point").word(point.name).on(point.part).vector("at", point.at).angle(point.rotation).end();
	}
	for (const ObjectPlace& place : d.places) {
		w.word("place").word(place.name).on(place.part).vector("at", place.at).angle(place.rotation).vector("size", place.size).when(place.when).end();
	}
	for (const ObjectCarry& carry : d.carries) {
		w.word("carry").word(token(carry.where)).vector("at", carry.at);
		if (carry.rotation != ObjectVector{}) {
			w.vector("rot", carry.rotation);
		}
		w.end();
	}
	if (d.size) {
		w.vector("size", *d.size).end();
	}
	for (const std::string& tag : d.tags) {
		w.word("tag").word(tag).end();
	}
	for (const ObjectPage& page : d.pages) {
		w.word("page");
		if (!page.image.empty()) {
			w.word("image");
		}
		w.text(page.image.empty() ? page.text : page.image).end();
	}
	if (d.character) {
		const ObjectCharacter& c = *d.character;
		if (!c.upper_body.empty()) {
			w.word("upper_body").text(c.upper_body).end();
		}
		if (!c.left_mark.empty()) {
			w.word("mirror").text(c.left_mark).text(c.right_mark).end();
		}
		if (const auto& arm = c.left_arm) {
			w.word("arm left").text(arm->upper).text(arm->fore).text(arm->hand);
			w.vector("bend", arm->bend).vector("palm", arm->palm).vector("fingers", arm->fingers).vector("faces", arm->faces).end();
		}
		if (const auto& leg = c.left_leg) {
			w.word("leg left").text(leg->thigh).text(leg->shin).text(leg->foot).text(leg->toe).vector("bend", leg->bend).word("stand").text(leg->stand).end();
		}
		for (const ObjectCharacter::Reach& reach : c.reaches) {
			w.word("reach").word(reach.name).number(reach.low).word("to").number(reach.high).text(reach.clip);
			w.word(token(reach.hand)).word("touch").number(reach.touch).end();
		}
		for (const ObjectCharacter::Posture& p : c.postures) {
			w.word("posture").word(p.name).word("camera").number(p.camera).word("cone").number(p.cone).word("pitch").number(p.pitch).end();
		}
	}
	for (const ObjectAction& action : d.actions) {
		w.end();
		w.action(action);
	}
	return std::move(w.out);
}

std::string rewrite_object_paths(std::string_view text, const std::function<std::string(ObjectPathUse use, const std::string& path)>& path)
{
	std::string out;
	std::vector<Token> tokens;
	for (std::size_t start = 0; start < text.size();) {
		const std::size_t end = std::min(text.find('\n', start), text.size());
		const std::string_view line = text.substr(start, end - start);
		const Token* found = nullptr;
		ObjectPathUse use = ObjectPathUse::BasedOn;
		if (!split(line, tokens) && tokens.size() >= 2 && !tokens[0].quoted) {
			if (tokens[0].text == "based_on") {
				found = &tokens[1];
			} else if (tokens[0].text == "page" && tokens.size() >= 3 && !tokens[1].quoted && tokens[1].text == "image") {
				found = &tokens[2];
				use = ObjectPathUse::PageImage;
			} else if (tokens[0].text == "part") {
				for (std::size_t i = 3; i + 1 < tokens.size() && !found; ++i) {
					if (!tokens[i].quoted && tokens[i].text == "model") {
						found = &tokens[i + 1];
						use = ObjectPathUse::PartModel;
					}
				}
			}
		}
		if (found && found->quoted) {
			const auto normal = normalize_asset_path(found->text);
			const std::string old = normal ? normal.value() : found->text;
			const std::string now = path(use, old);
			if (now != old) {
				out += line.substr(0, found->begin);
				write_quoted(out, now);
				out += line.substr(found->end);
			} else {
				out += line;
			}
		} else {
			out += line;
		}
		if (end < text.size()) {
			out += '\n';
		}
		start = end + 1;
	}
	return out;
}

ObjectSpot rounded(const ObjectSpot& spot) noexcept
{
	const auto to = [](ObjectVector v, double steps) {
		for (double& x : v) {
			x = std::round(x * steps) / steps + 0.0; // No -0.
		}
		return v;
	};
	return {to(spot.at, 1000), spot.rotation ? std::optional(to(*spot.rotation, 10)) : std::nullopt};
}

Result<std::string> set_object_spot(std::string_view text, const ObjectData& object, std::string_view name, const ObjectSpot& to, bool place)
{
	const ObjectSpot spot = rounded(to);
	const std::string_view word = place ? "place" : "point";
	const ObjectPoint* point = place ? nullptr : object.point(name);
	const ObjectPlace* its = place ? object.place(name) : nullptr;
	if (!point && !its) {
		return fail(ErrorCode::NotFound, "there is no " + std::string(word) + ' ' + quoted(name));
	}
	const auto turn_text = [](const ObjectVector& r) {
		return r[0] == 0 && r[2] == 0 ? "yaw " + number_text(r[1]) : "rot " + number_text(r[0]) + ' ' + number_text(r[1]) + ' ' + number_text(r[2]);
	};
	std::vector<Token> tokens;
	std::size_t insert = text.size(); // Where a line of its own would go: before the first action, whose lines go on to the end.
	for (std::size_t start = 0; start < text.size();) {
		const std::size_t end = std::min(text.find('\n', start), text.size());
		const std::string_view line = text.substr(start, end - start);
		const bool read = !split(line, tokens) && !tokens.empty() && !tokens[0].quoted;
		if (read && tokens[0].text == "action") {
			insert = start;
			// The empty lines and comments before it are the action's.
			while (insert > 0) {
				const std::size_t before = insert > 1 ? text.rfind('\n', insert - 2) : std::string_view::npos;
				const std::size_t from = before == std::string_view::npos ? 0 : before + 1;
				if (split(text.substr(from, insert - 1 - from), tokens) || !tokens.empty()) {
					break;
				}
				insert = from;
			}
			break;
		}
		if (!read || tokens.size() < 2 || tokens[0].text != word || tokens[1].quoted || tokens[1].text != name) {
			start = end + 1;
			continue;
		}
		struct Change {
			std::size_t begin, end;
			std::string text;
		};
		std::vector<Change> changes;
		const auto number = [&](std::size_t i, double value, double steps) {
			double was = 0;
			// A number that is the same but for the rounding stays as the person wrote it.
			if (i < tokens.size() && !(read_number(tokens[i].text, was) && std::abs(std::round(was * steps) / steps - value) < 1e-9)) {
				changes.push_back({tokens[i].begin, tokens[i].end, number_text(value)});
			}
		};
		std::size_t after_at = 0;
		bool turned = false;
		for (std::size_t i = 2; i < tokens.size() && !(tokens[i].text == "when" && !tokens[i].quoted); ++i) {
			if (tokens[i].text == "at" && i + 3 < tokens.size() && !after_at) {
				for (std::size_t k = 0; k < 3; ++k) {
					number(i + 1 + k, spot.at[k], 1000);
				}
				after_at = tokens[i + 3].end;
				i += 3;
			} else if (tokens[i].text == "on") {
				++i;
			} else if (tokens[i].text == "yaw" && i + 1 < tokens.size()) {
				turned = true;
				if (spot.rotation && (*spot.rotation)[0] == 0 && (*spot.rotation)[2] == 0) {
					number(i + 1, (*spot.rotation)[1], 10);
				} else if (spot.rotation) {
					changes.push_back({tokens[i].begin, tokens[i + 1].end, turn_text(*spot.rotation)});
				}
				++i;
			} else if (tokens[i].text == "rot" && i + 3 < tokens.size()) {
				turned = true;
				for (std::size_t k = 0; spot.rotation && k < 3; ++k) {
					number(i + 1 + k, (*spot.rotation)[k], 10);
				}
				i += 3;
			}
		}
		if (!after_at) {
			return fail(ErrorCode::ParseError, "the line of the " + std::string(word) + ' ' + quoted(name) + " cannot be read");
		}
		if (!turned && spot.rotation) {
			changes.push_back({after_at, after_at, ' ' + turn_text(*spot.rotation)});
		}
		std::ranges::sort(changes, {}, &Change::begin);
		std::string now;
		std::size_t at = 0;
		for (const Change& change : changes) {
			now += line.substr(at, change.begin - at);
			now += change.text;
			at = change.end;
		}
		// The comment behind it keeps its column.
		const std::size_t last = tokens.back().end;
		const std::size_t comment = line.find('#', last);
		if (comment != std::string_view::npos && line.substr(last, comment - last).find('\t') == std::string_view::npos && !changes.empty()) {
			now += line.substr(at, last - at);
			now.append(now.size() < comment ? comment - now.size() : 1, ' ');
			at = comment;
		}
		now += line.substr(at);
		return std::string(text.substr(0, start)) + now + std::string(text.substr(end));
	}
	// From the file it is based on: said here again, with the rest of what that says.
	ObjectData only;
	if (point) {
		only.points.push_back(*point);
		only.points[0].at = spot.at;
		if (spot.rotation) {
			only.points[0].rotation = spot.rotation;
		}
	} else {
		only.places.push_back(*its);
		only.places[0].at = spot.at;
		if (spot.rotation) {
			only.places[0].rotation = spot.rotation;
		}
	}
	const std::string all = write_object(only);
	const std::size_t from = all.find('\n' + std::string(word) + ' ');
	const std::size_t to_end = from == std::string::npos ? from : all.find('\n', from + 1);
	if (from == std::string::npos) {
		return fail(ErrorCode::Internal, "the " + std::string(word) + ' ' + quoted(name) + " cannot be written");
	}
	const bool crlf = text.find("\r\n") != std::string_view::npos;
	const std::string ending = crlf ? "\r\n" : "\n";
	std::string line = all.substr(from + 1, to_end == std::string::npos ? to_end : to_end - from - 1) + ending;
	if (insert > 0 && text[insert - 1] != '\n') {
		line = ending + line;
	}
	return std::string(text.substr(0, insert)) + line + std::string(text.substr(insert));
}

} // namespace engine::assets
