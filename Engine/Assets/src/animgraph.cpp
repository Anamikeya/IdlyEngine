// Animation graph assets (.animgraph): the text reader, writer and checks (Milestone 11, plan 2.1).

#include "engine/assets/importers.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::assets {
namespace {

constexpr std::string_view animgraph_magic = "ENGINE_ANIMGRAPH";
constexpr std::size_t max_animgraph_bytes = 64 * 1024;
constexpr double max_blend_seconds = 10.0;
constexpr double max_exit_seconds = 3600.0;
constexpr double max_playback_speed = 100.0;

std::string prefixed(const std::string& why)
{
	return "Invalid animation graph: " + why;
}

Error at_line(std::size_t line, const std::string& why)
{
	return fail(ErrorCode::ParseError, prefixed("line " + std::to_string(line) + ": " + why));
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

bool valid_name(std::string_view name) noexcept
{
	if (name.empty() || name.size() > max_animgraph_name || name == "any" || name == "and" || name == "when") {
		return false;
	}
	const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
	const auto digit = [](char c) { return c >= '0' && c <= '9'; };
	return letter(name.front()) && std::all_of(name.begin(), name.end(), [&](char c) { return letter(c) || digit(c); });
}

bool valid_clip(std::string_view clip) noexcept
{
	return !clip.empty() && clip.size() <= 256 &&
		std::none_of(clip.begin(), clip.end(), [](char c) { return static_cast<unsigned char>(c) < 32 || c == 127; });
}

bool valid_speed(double speed) noexcept
{
	return std::isfinite(speed) && speed > 0.0 && speed <= max_playback_speed;
}

bool valid_blend(double blend) noexcept
{
	return std::isfinite(blend) && blend >= 0.0 && blend <= max_blend_seconds;
}

const char* source_token(AnimParamSource source) noexcept
{
	switch (source) {
	case AnimParamSource::CharacterSpeed:
		return "character.speed";
	case AnimParamSource::CharacterVerticalSpeed:
		return "character.vertical_speed";
	case AnimParamSource::CharacterGrounded:
		return "character.grounded";
	case AnimParamSource::CharacterAirTime:
		return "character.air_time";
	case AnimParamSource::None:
		break;
	}
	return "";
}

std::optional<AnimParamSource> source_from(std::string_view token) noexcept
{
	for (const AnimParamSource source : {AnimParamSource::CharacterSpeed, AnimParamSource::CharacterVerticalSpeed,
			 AnimParamSource::CharacterGrounded, AnimParamSource::CharacterAirTime}) {
		if (token == source_token(source)) {
			return source;
		}
	}
	return std::nullopt;
}

const char* type_token(AnimParamType type) noexcept
{
	return type == AnimParamType::Bool ? "bool" : type == AnimParamType::Trigger ? "trigger" : "float";
}

const char* compare_token(AnimCompare compare) noexcept
{
	switch (compare) {
	case AnimCompare::Less:
		return "<";
	case AnimCompare::LessEqual:
		return "<=";
	case AnimCompare::Greater:
		return ">";
	case AnimCompare::GreaterEqual:
		return ">=";
	case AnimCompare::Equal:
		return "==";
	case AnimCompare::NotEqual:
		return "!=";
	case AnimCompare::Set:
		break;
	}
	return "";
}

std::optional<AnimCompare> compare_from(std::string_view token) noexcept
{
	for (const AnimCompare compare : {AnimCompare::Less, AnimCompare::LessEqual, AnimCompare::Greater, AnimCompare::GreaterEqual,
			 AnimCompare::Equal, AnimCompare::NotEqual}) {
		if (token == compare_token(compare)) {
			return compare;
		}
	}
	return std::nullopt;
}

// Where each item of a parsed graph was read, so the checks can name lines. Absent for a graph built in code.
struct Lines {
	std::size_t blend = 0;
	std::size_t start = 0;
	std::vector<std::size_t> params;
	std::vector<std::size_t> states;
	std::vector<std::vector<std::size_t>> points; // Per state.
	std::vector<std::size_t> transitions;
	std::size_t last = 1; // The last line read, for errors about the whole file.
};

const AnimGraphParam* find_param(const AnimGraphData& g, std::string_view name)
{
	const auto it = std::find_if(g.params.begin(), g.params.end(), [&](const AnimGraphParam& p) { return p.name == name; });
	return it == g.params.end() ? nullptr : &*it;
}

const AnimGraphState* find_state(const AnimGraphData& g, std::string_view name)
{
	const auto it = std::find_if(g.states.begin(), g.states.end(), [&](const AnimGraphState& s) { return s.name == name; });
	return it == g.states.end() ? nullptr : &*it;
}

std::string transition_label(const AnimGraphTransition& t)
{
	return (t.from_any() ? std::string("any") : t.from) + " -> " + t.to;
}

Result<void> check(const AnimGraphData& g, const Lines* lines, ErrorCode code)
{
	const auto failed = [&](const std::string& where, const std::string& why) { return fail(code, prefixed(where + why)); };
	const auto line_of = [](std::size_t line) { return "line " + std::to_string(line) + ": "; };
	// Every parameter and state message names its item, so a graph built in code needs no prefix for them.
	const auto at_param = [&](std::size_t i) { return lines ? line_of(lines->params[i]) : std::string(); };
	const auto at_state = [&](std::size_t i) { return lines ? line_of(lines->states[i]) : std::string(); };
	const auto at_point = [&](std::size_t s, std::size_t p) {
		return lines ? line_of(lines->points[s][p]) : "state '" + g.states[s].name + "' point " + std::to_string(p + 1) + ": ";
	};
	const auto at_transition = [&](std::size_t i) {
		return lines ? line_of(lines->transitions[i])
					 : "transition " + std::to_string(i + 1) + " (" + transition_label(g.transitions[i]) + "): ";
	};

	// Parameters.
	if (g.params.size() > max_animgraph_params) {
		return failed(lines ? at_param(max_animgraph_params) : "", "at most " + std::to_string(max_animgraph_params) + " parameters");
	}
	for (std::size_t i = 0; i < g.params.size(); ++i) {
		const AnimGraphParam& p = g.params[i];
		if (!valid_name(p.name)) {
			return failed(at_param(i), "'" + p.name + "' is not a parameter name (letters, digits and _, not starting with a digit, at most 64; not any, and, when)");
		}
		for (std::size_t j = 0; j < i; ++j) {
			if (g.params[j].name == p.name) {
				return failed(at_param(i), "parameter '" + p.name + "' is declared twice");
			}
		}
		if (p.source != AnimParamSource::None && !*source_token(p.source)) {
			return failed(at_param(i), "parameter '" + p.name + "' has an unknown source");
		}
		switch (p.type) {
		case AnimParamType::Float:
			if (!std::isfinite(p.initial)) {
				return failed(at_param(i), "parameter '" + p.name + "' needs a finite initial value");
			}
			if (p.source == AnimParamSource::CharacterGrounded) {
				return failed(at_param(i), "character.grounded feeds a bool parameter, not the float '" + p.name + "'");
			}
			break;
		case AnimParamType::Bool:
			if (p.initial != 0.0 && p.initial != 1.0) {
				return failed(at_param(i), "bool parameter '" + p.name + "' starts at 0 or 1");
			}
			if (p.source != AnimParamSource::None && p.source != AnimParamSource::CharacterGrounded) {
				return failed(at_param(i), std::string(source_token(p.source)) + " feeds a float parameter, not the bool '" + p.name + "'");
			}
			break;
		case AnimParamType::Trigger:
			if (p.initial != 0.0 || p.source != AnimParamSource::None) {
				return failed(at_param(i), "trigger '" + p.name + "' has no initial value and no source");
			}
			break;
		default:
			return failed(at_param(i), "parameter '" + p.name + "' has an unknown type");
		}
	}
	if (!valid_blend(g.blend)) {
		return failed(lines && lines->blend ? line_of(lines->blend) : "", "the default blend must be within [0, 10] seconds");
	}

	// States and their blend points.
	if (g.states.empty()) {
		return failed(lines ? line_of(lines->last) : "", "the graph has no state");
	}
	if (g.states.size() > max_animgraph_states) {
		return failed(lines ? at_state(max_animgraph_states) : "", "at most " + std::to_string(max_animgraph_states) + " states");
	}
	for (std::size_t i = 0; i < g.states.size(); ++i) {
		const AnimGraphState& s = g.states[i];
		if (!valid_name(s.name)) {
			return failed(at_state(i), "'" + s.name + "' is not a state name (letters, digits and _, not starting with a digit, at most 64; not any, and, when)");
		}
		for (std::size_t j = 0; j < i; ++j) {
			if (g.states[j].name == s.name) {
				return failed(at_state(i), "state '" + s.name + "' is declared twice");
			}
		}
		if (s.kind == AnimStateKind::Clip) {
			if (!valid_clip(s.clip)) {
				return failed(at_state(i), "state '" + s.name + "' needs a clip name of 1 to 256 bytes without control characters");
			}
			if (!valid_speed(s.speed)) {
				return failed(at_state(i), "state '" + s.name + "' needs a speed within (0, 100]");
			}
			if (!s.param.empty() || s.sync || !s.points.empty()) {
				return failed(at_state(i), "clip state '" + s.name + "' has no parameter, sync or points");
			}
			continue;
		}
		if (s.kind != AnimStateKind::Blend1D) {
			return failed(at_state(i), "state '" + s.name + "' has an unknown kind");
		}
		if (!s.clip.empty() || s.speed != 1.0) {
			return failed(at_state(i), "blend space '" + s.name + "' takes its clips and speeds from its points");
		}
		const AnimGraphParam* param = find_param(g, s.param);
		if (!param) {
			return failed(at_state(i), "blend space '" + s.name + "' names the unknown parameter '" + s.param + "'");
		}
		if (param->type != AnimParamType::Float) {
			return failed(at_state(i), "blend space '" + s.name + "' needs a float parameter; '" + s.param + "' is a " + type_token(param->type));
		}
		if (s.points.empty()) {
			return failed(at_state(i), "blend space '" + s.name + "' has no points");
		}
		if (s.points.size() > max_animgraph_points) {
			return failed(lines ? at_point(i, max_animgraph_points) : at_state(i),
				"blend space '" + s.name + "' has more than " + std::to_string(max_animgraph_points) + " points");
		}
		for (std::size_t p = 0; p < s.points.size(); ++p) {
			const AnimBlendPoint& point = s.points[p];
			if (!std::isfinite(point.value)) {
				return failed(at_point(i, p), "a point needs a finite value");
			}
			if (p > 0 && !(point.value > s.points[p - 1].value)) {
				return failed(at_point(i, p), "the points of '" + s.name + "' must be in ascending order of value");
			}
			if (!valid_clip(point.clip)) {
				return failed(at_point(i, p), "a point needs a clip name of 1 to 256 bytes without control characters");
			}
			if (!valid_speed(point.speed)) {
				return failed(at_point(i, p), "a point's speed must be within (0, 100]");
			}
		}
	}
	if (!find_state(g, g.start)) {
		return failed(lines && lines->start ? line_of(lines->start) : "", "the start state '" + g.start + "' is not a state");
	}

	// Transitions.
	if (g.transitions.size() > max_animgraph_transitions) {
		return failed(lines ? at_transition(max_animgraph_transitions) : "",
			"at most " + std::to_string(max_animgraph_transitions) + " transitions");
	}
	for (std::size_t i = 0; i < g.transitions.size(); ++i) {
		const AnimGraphTransition& t = g.transitions[i];
		const AnimGraphState* from = nullptr;
		if (!t.from_any()) {
			from = find_state(g, t.from);
			if (!from) {
				return failed(at_transition(i), "unknown state '" + t.from + "'");
			}
		}
		if (!find_state(g, t.to)) {
			return failed(at_transition(i), "unknown state '" + t.to + "'");
		}
		if (t.from == t.to) {
			return failed(at_transition(i), "a transition from '" + t.to + "' to itself (a state is never restarted)");
		}
		if (t.blend && !valid_blend(*t.blend)) {
			return failed(at_transition(i), "blend must be within [0, 10] seconds");
		}
		switch (t.exit) {
		case AnimExit::None:
			if (t.exit_value != 0.0) {
				return failed(at_transition(i), "an exit value with no exit");
			}
			if (t.conditions.empty()) {
				return failed(at_transition(i), "a transition needs a when, an exit or an exit_ratio (it would fire at once)");
			}
			break;
		case AnimExit::Seconds:
			if (!std::isfinite(t.exit_value) || t.exit_value <= 0.0 || t.exit_value > max_exit_seconds) {
				return failed(at_transition(i), "exit must be within (0, 3600] seconds");
			}
			break;
		case AnimExit::Ratio:
			if (!std::isfinite(t.exit_value) || t.exit_value <= 0.0 || t.exit_value > 1.0) {
				return failed(at_transition(i), "exit_ratio must be within (0, 1]");
			}
			if (!from) {
				return failed(at_transition(i), "exit_ratio needs one state to leave, not any (use exit)");
			}
			if (from->kind != AnimStateKind::Clip || from->loop) {
				return failed(at_transition(i), "exit_ratio is for a single-clip state with loop 0; '" + from->name + "' " +
					(from->kind == AnimStateKind::Clip ? "loops" : "is a blend space") + " (use exit)");
			}
			break;
		default:
			return failed(at_transition(i), "unknown exit");
		}
		if (t.conditions.size() > max_animgraph_conditions) {
			return failed(at_transition(i), "at most " + std::to_string(max_animgraph_conditions) + " conditions");
		}
		for (const AnimCondition& c : t.conditions) {
			const AnimGraphParam* param = find_param(g, c.param);
			if (!param) {
				return failed(at_transition(i), "unknown parameter '" + c.param + "'");
			}
			if (!std::isfinite(c.value)) {
				return failed(at_transition(i), "'" + c.param + "' is compared with a number that is not finite");
			}
			switch (param->type) {
			case AnimParamType::Float:
				if (c.compare == AnimCompare::Set) {
					return failed(at_transition(i), "float '" + c.param + "' needs a comparison (<, <=, >, >=, ==, !=)");
				}
				break;
			case AnimParamType::Bool:
				if (c.compare == AnimCompare::Set) {
					if (c.value != 0.0) {
						return failed(at_transition(i), "a bare name has no value");
					}
				} else if (c.compare != AnimCompare::Equal && c.compare != AnimCompare::NotEqual) {
					return failed(at_transition(i), "bool '" + c.param + "' is used bare or with == or != 0 or 1");
				} else if (c.value != 0.0 && c.value != 1.0) {
					return failed(at_transition(i), "bool '" + c.param + "' is compared with 0 or 1");
				}
				break;
			case AnimParamType::Trigger:
				if (c.compare != AnimCompare::Set || c.value != 0.0) {
					return failed(at_transition(i), "trigger '" + c.param + "' is used bare, with no comparison");
				}
				break;
			}
			if (c.compare != AnimCompare::Set && !*compare_token(c.compare)) {
				return failed(at_transition(i), "unknown comparison");
			}
		}
	}

	// Every state reachable from the start: `any` transitions lead from every reachable state.
	std::vector<bool> reached(g.states.size(), false);
	const auto index_of = [&](std::string_view name) {
		return static_cast<std::size_t>(find_state(g, name) - g.states.data());
	};
	reached[index_of(g.start)] = true;
	for (bool grew = true; grew;) {
		grew = false;
		for (const AnimGraphTransition& t : g.transitions) {
			const std::size_t to = index_of(t.to);
			if (!reached[to] && (t.from_any() || reached[index_of(t.from)])) {
				reached[to] = true;
				grew = true;
			}
		}
	}
	for (std::size_t i = 0; i < g.states.size(); ++i) {
		if (!reached[i]) {
			return failed(at_state(i), "state '" + g.states[i].name + "' cannot be reached from the start state '" + g.start + "'");
		}
	}
	return {};
}

struct Token {
	std::string text;
	bool quoted = false;
};

// Whitespace-separated tokens and "quoted" strings (\" and \\ escaped); '#' outside quotes ends the line.
bool split(std::string_view line, std::vector<Token>& tokens)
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
			Token token{{}, true};
			++i;
			bool closed = false;
			while (i < line.size()) {
				if (line[i] == '"') {
					closed = true;
					++i;
					break;
				}
				if (line[i] == '\\' && i + 1 < line.size()) {
					++i;
				}
				token.text += line[i++];
			}
			if (!closed) {
				return false;
			}
			tokens.push_back(std::move(token));
		} else {
			const std::size_t start = i;
			while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '#' && line[i] != '"') {
				++i;
			}
			tokens.push_back({std::string(line.substr(start, i - start)), false});
		}
	}
	return true;
}

void write_quoted(std::string& out, std::string_view text)
{
	out += '"';
	for (const char c : text) {
		if (c == '"' || c == '\\') {
			out += '\\';
		}
		out += c;
	}
	out += '"';
}

} // namespace

Result<void> validate_animgraph(const AnimGraphData& graph)
{
	return check(graph, nullptr, ErrorCode::InvalidArgument);
}

std::string write_animgraph(const AnimGraphData& g)
{
	std::string out(animgraph_magic);
	out += " 1\n";
	for (const AnimGraphParam& p : g.params) {
		out += "param " + p.name + ' ' + type_token(p.type);
		if (p.type != AnimParamType::Trigger) {
			out += ' ' + number_text(p.initial);
		}
		if (p.source != AnimParamSource::None) {
			out += std::string(" from ") + source_token(p.source);
		}
		out += '\n';
	}
	out += "blend " + number_text(g.blend) + '\n';
	out += "start " + g.start + '\n';
	out += '\n';
	for (const AnimGraphState& s : g.states) {
		out += "state " + s.name;
		if (s.kind == AnimStateKind::Clip) {
			out += " clip ";
			write_quoted(out, s.clip);
			if (s.speed != 1.0) {
				out += " speed " + number_text(s.speed);
			}
		} else {
			out += " blend1d " + s.param + " sync " + (s.sync ? "1" : "0");
		}
		out += std::string(" loop ") + (s.loop ? "1" : "0") + '\n';
		for (const AnimBlendPoint& point : s.points) {
			out += "point " + s.name + ' ' + number_text(point.value) + ' ';
			write_quoted(out, point.clip);
			if (point.speed != 1.0) {
				out += ' ' + number_text(point.speed);
			}
			out += '\n';
		}
	}
	if (!g.transitions.empty()) {
		out += '\n';
	}
	for (const AnimGraphTransition& t : g.transitions) {
		out += write_animgraph_transition(t) + '\n';
	}
	return out;
}

std::string write_animgraph_transition(const AnimGraphTransition& t)
{
	std::string out = "transition " + (t.from_any() ? std::string("any") : t.from) + ' ' + t.to;
	if (t.blend) {
		out += " blend " + number_text(*t.blend);
	}
	if (t.exit == AnimExit::Seconds) {
		out += " exit " + number_text(t.exit_value);
	} else if (t.exit == AnimExit::Ratio) {
		out += " exit_ratio " + number_text(t.exit_value);
	}
	for (std::size_t i = 0; i < t.conditions.size(); ++i) {
		const AnimCondition& c = t.conditions[i];
		out += i == 0 ? " when " : " and ";
		out += c.param;
		if (c.compare != AnimCompare::Set) {
			out += std::string(" ") + compare_token(c.compare) + ' ' + number_text(c.value);
		}
	}
	return out;
}

const char* to_string(AnimParamType type) noexcept
{
	return type_token(type);
}

const char* to_string(AnimParamSource source) noexcept
{
	return source_token(source);
}

Result<AnimGraphData> parse_animgraph(std::string_view text)
{
	if (text.size() > max_animgraph_bytes) {
		// Name the line on which the file passes the cap, as the other caps do.
		const std::string_view head = text.substr(0, max_animgraph_bytes);
		const auto line = 1 + static_cast<std::size_t>(std::count(head.begin(), head.end(), '\n'));
		return fail(ErrorCode::InvalidArgument, prefixed("line " + std::to_string(line) + ": the file is larger than 64 KiB"));
	}
	AnimGraphData g;
	Lines lines;
	struct PendingPoint {
		std::string state;
		AnimBlendPoint point;
		std::size_t line = 0;
	};
	std::vector<PendingPoint> pending;
	bool header = false;
	bool has_start = false;
	std::vector<Token> tokens;
	std::size_t line_number = 0;
	std::size_t start = 0;
	while (start < text.size()) {
		++line_number;
		const std::size_t end = std::min(text.find('\n', start), text.size());
		const std::string_view line = text.substr(start, end - start);
		start = end + 1;
		if (!split(line, tokens)) {
			return at_line(line_number, "unterminated string");
		}
		if (tokens.empty()) {
			continue;
		}
		const auto bad = [&](const std::string& why) { return at_line(line_number, why); };
		// An unquoted word at i, or empty when there is none.
		const auto word = [&](std::size_t i) -> std::string_view {
			return i < tokens.size() && !tokens[i].quoted ? std::string_view(tokens[i].text) : std::string_view{};
		};
		const auto flag = [&](std::size_t i, bool& out) {
			if (word(i) != "0" && word(i) != "1") {
				return false;
			}
			out = word(i) == "1";
			return true;
		};
		const std::string_view key = word(0);
		if (!header) {
			if (tokens.size() != 2 || key != animgraph_magic || word(1) != "1") {
				return bad("expected the header 'ENGINE_ANIMGRAPH 1'");
			}
			header = true;
			continue;
		}
		if (key == "param") {
			// param <name> float|bool|trigger [<initial>] [from <source>]
			if (g.params.size() >= max_animgraph_params) {
				return bad("at most " + std::to_string(max_animgraph_params) + " parameters");
			}
			AnimGraphParam p;
			p.name = std::string(word(1));
			const std::string_view type = word(2);
			std::size_t next = 3;
			if (type == "float" || type == "bool") {
				p.type = type == "bool" ? AnimParamType::Bool : AnimParamType::Float;
				if (!read_number(word(3), p.initial)) {
					return bad(std::string("expected 'param <name> ") + std::string(type) + " <initial> [from <source>]'");
				}
				next = 4;
			} else if (type == "trigger") {
				p.type = AnimParamType::Trigger;
			} else {
				return bad("expected 'param <name> float|bool|trigger ...'");
			}
			if (next < tokens.size()) {
				if (word(next) != "from" || next + 2 != tokens.size()) {
					return bad("expected 'from <source>' after the parameter, or nothing");
				}
				const auto source = source_from(word(next + 1));
				if (!source) {
					return bad("unknown source '" + tokens[next + 1].text +
						"' (character.speed, character.vertical_speed, character.grounded, character.air_time)");
				}
				p.source = *source;
			}
			g.params.push_back(std::move(p));
			lines.params.push_back(line_number);
		} else if (key == "blend") {
			if (lines.blend) {
				return bad("blend is given twice");
			}
			if (tokens.size() != 2 || !read_number(word(1), g.blend)) {
				return bad("expected 'blend <seconds>'");
			}
			lines.blend = line_number;
		} else if (key == "start") {
			if (has_start) {
				return bad("start is given twice");
			}
			if (tokens.size() != 2 || word(1).empty()) {
				return bad("expected 'start <state>'");
			}
			g.start = std::string(word(1));
			has_start = true;
			lines.start = line_number;
		} else if (key == "state") {
			if (g.states.size() >= max_animgraph_states) {
				return bad("at most " + std::to_string(max_animgraph_states) + " states");
			}
			AnimGraphState s;
			s.name = std::string(word(1));
			std::size_t next = 0;
			if (word(2) == "clip") {
				if (tokens.size() < 4 || !tokens[3].quoted) {
					return bad("expected 'state <name> clip \"<clip>\" [speed <s>] [loop 0|1]'");
				}
				s.kind = AnimStateKind::Clip;
				s.clip = tokens[3].text;
				next = 4;
			} else if (word(2) == "blend1d") {
				if (word(3).empty()) {
					return bad("expected 'state <name> blend1d <float parameter> [sync 0|1] [loop 0|1]'");
				}
				s.kind = AnimStateKind::Blend1D;
				s.param = std::string(word(3));
				next = 4;
			} else {
				return bad("expected 'state <name> clip ...' or 'state <name> blend1d ...'");
			}
			bool has_speed = false, has_loop = false, has_sync = false;
			while (next < tokens.size()) {
				const std::string_view option = word(next);
				const auto once = [&](bool& seen) {
					const bool first = !seen;
					seen = true;
					return first;
				};
				bool ok = false;
				if (option == "loop") {
					ok = once(has_loop) && flag(next + 1, s.loop);
				} else if (option == "sync" && s.kind == AnimStateKind::Blend1D) {
					ok = once(has_sync) && flag(next + 1, s.sync);
				} else if (option == "speed" && s.kind == AnimStateKind::Clip) {
					ok = once(has_speed) && read_number(word(next + 1), s.speed);
				} else {
					return bad("unknown or misplaced option '" + tokens[next].text + "' of state '" + s.name + "'");
				}
				if (!ok) {
					return bad("bad or repeated value for " + std::string(option) + " of state '" + s.name + "'");
				}
				next += 2;
			}
			g.states.push_back(std::move(s));
			lines.states.push_back(line_number);
		} else if (key == "point") {
			// point <state> <value> "<clip>" [speed]
			PendingPoint p;
			p.state = std::string(word(1));
			p.line = line_number;
			if (p.state.empty() || !read_number(word(2), p.point.value) || tokens.size() < 4 || !tokens[3].quoted || tokens.size() > 5 ||
				(tokens.size() == 5 && !read_number(word(4), p.point.speed))) {
				return bad("expected 'point <state> <value> \"<clip>\" [speed]'");
			}
			p.point.clip = tokens[3].text;
			pending.push_back(std::move(p));
		} else if (key == "transition") {
			// transition <from|any> <to> [blend <s>] [exit <s>|exit_ratio <0..1>] [when <cond> [and <cond>]...]
			if (g.transitions.size() >= max_animgraph_transitions) {
				return bad("at most " + std::to_string(max_animgraph_transitions) + " transitions");
			}
			AnimGraphTransition t;
			if (word(1).empty() || word(2).empty()) {
				return bad("expected 'transition <from|any> <to> ...'");
			}
			t.from = word(1) == "any" ? std::string() : std::string(word(1));
			t.to = std::string(word(2));
			std::size_t next = 3;
			while (next < tokens.size()) {
				const std::string_view option = word(next);
				if (option == "blend") {
					double blend = 0.0;
					if (t.blend || !read_number(word(next + 1), blend)) {
						return bad("expected one 'blend <seconds>'");
					}
					t.blend = blend;
					next += 2;
				} else if (option == "exit" || option == "exit_ratio") {
					if (t.exit != AnimExit::None) {
						return bad("a transition has one exit or exit_ratio");
					}
					t.exit = option == "exit" ? AnimExit::Seconds : AnimExit::Ratio;
					if (!read_number(word(next + 1), t.exit_value)) {
						return bad("expected '" + std::string(option) + " <number>'");
					}
					next += 2;
				} else if (option == "when") {
					++next;
					while (true) {
						if (word(next).empty()) {
							return bad("expected a condition after '" + tokens[next - 1].text + "'");
						}
						if (t.conditions.size() >= max_animgraph_conditions) {
							return bad("at most " + std::to_string(max_animgraph_conditions) + " conditions");
						}
						AnimCondition c;
						c.param = std::string(word(next));
						++next;
						if (const auto compare = compare_from(word(next))) {
							c.compare = *compare;
							if (!read_number(word(next + 1), c.value)) {
								return bad("expected a number after '" + c.param + " " + compare_token(c.compare) + "'");
							}
							next += 2;
						}
						t.conditions.push_back(std::move(c));
						if (next >= tokens.size()) {
							break;
						}
						if (word(next) != "and") {
							return bad("expected 'and' or the end of the line, not '" + tokens[next].text +
								"' (operators are < <= > >= == !=, with spaces around them)");
						}
						++next;
					}
				} else {
					return bad("unknown option '" + tokens[next].text + "' of the transition");
				}
			}
			g.transitions.push_back(std::move(t));
			lines.transitions.push_back(line_number);
		} else {
			return bad("unknown statement '" + tokens[0].text + "'");
		}
	}
	lines.last = std::max<std::size_t>(line_number, 1);
	if (!header) {
		return at_line(lines.last, "missing the header 'ENGINE_ANIMGRAPH 1' (the file ends here)");
	}
	lines.points.resize(g.states.size());
	for (PendingPoint& p : pending) {
		const auto it = std::find_if(g.states.begin(), g.states.end(), [&](const AnimGraphState& s) { return s.name == p.state; });
		if (it == g.states.end()) {
			return at_line(p.line, "a point of the unknown state '" + p.state + "'");
		}
		if (it->kind != AnimStateKind::Blend1D) {
			return at_line(p.line, "state '" + p.state + "' is not a blend1d state, so it has no points");
		}
		it->points.push_back(std::move(p.point));
		lines.points[static_cast<std::size_t>(it - g.states.begin())].push_back(p.line);
	}
	if (!has_start && !g.states.empty()) {
		g.start = g.states.front().name;
	}
	if (auto valid = check(g, &lines, ErrorCode::ParseError); !valid) {
		return valid.error();
	}
	return g;
}

} // namespace engine::assets
