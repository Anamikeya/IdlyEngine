#include "engine/scripting/debug_values.h"

#include <engine_lua_budget.h>
#include <lauxlib.h>
#include <lua.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>

namespace engine::scripting {

namespace {

using Step = DebugPath::Step;

constexpr std::size_t longest_text = 4096; // Of a path or a condition.

bool digit(char c) { return c >= '0' && c <= '9'; }
// What Lua reads as a word of its own: never a variable's name, though a field's after a dot is let through here.
bool is_keyword(std::string_view word)
{
	static constexpr std::array<std::string_view, 22> words{"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in", "local", "nil", "not", "or",
		"repeat", "return", "then", "true", "until", "while"};
	return std::find(words.begin(), words.end(), word) != words.end();
}
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

struct Parser {
	std::string_view text;
	std::size_t at = 0;
	std::string error;

	bool failed(std::string why)
	{
		error = std::move(why) + " at character " + std::to_string(at + 1) + " of '" + std::string(text) + "'";
		return false;
	}
	void spaces()
	{
		while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) ++at;
	}
	[[nodiscard]] char next() const { return at < text.size() ? text[at] : '\0'; }
	bool take(char c)
	{
		if (next() != c || at >= text.size()) return false;
		++at;
		return true;
	}
	bool take(std::string_view word)
	{
		if (!text.substr(at).starts_with(word)) return false;
		at += word.size();
		return true;
	}
	bool name(std::string& out)
	{
		spaces();
		if (!letter(next())) return failed("a name is missing");
		const std::size_t start = at;
		while (letter(next()) || digit(next())) ++at;
		out = text.substr(start, at - start);
		return true;
	}
	bool whole(std::int64_t& out)
	{
		spaces();
		const auto [end, wrong] = std::from_chars(text.data() + at, text.data() + text.size(), out);
		if (wrong != std::errc()) return failed("a whole number is missing");
		at = static_cast<std::size_t>(end - text.data());
		return true;
	}
	// A text in quotes, with the escapes Lua has for one character.
	bool quoted(std::string& out)
	{
		const char quote = next();
		for (++at; at < text.size(); ++at) {
			char c = text[at];
			if (c == quote) {
				++at;
				return true;
			}
			if (c == '\\') {
				if (++at >= text.size()) break;
				c = text[at];
				if (digit(c)) {
					int code = 0;
					std::size_t end = at;
					while (end < text.size() && end - at < 3 && digit(text[end])) code = code * 10 + (text[end++] - '0');
					if (code > 255) return failed("a character's number is over 255");
					c = static_cast<char>(code);
					at = end - 1;
				} else if (c == 'n') c = '\n';
				else if (c == 't') c = '\t';
				else if (c == 'r') c = '\r';
				else if (c != '\\' && c != '"' && c != '\'') return failed("this escape is not known here");
			}
			out += c;
		}
		return failed("the text does not end");
	}
	// A number, a text, true or false; `nil` when it is that.
	enum class Constant { Nil, Boolean, Integer, Number, Text, None };
	Constant constant(std::int64_t& integer, double& number, std::string& string)
	{
		spaces();
		if (next() == '"' || next() == '\'') return quoted(string) ? Constant::Text : Constant::None;
		if (letter(next())) {
			std::string word;
			name(word);
			integer = word == "true";
			if (word == "true" || word == "false") return Constant::Boolean;
			if (word == "nil") return Constant::Nil;
			at -= word.size();
			failed("a number, a \"text\", true, false or nil is needed, and not a name,");
			return Constant::None;
		}
		const std::size_t sign = next() == '-';
		const char first = at + sign < text.size() ? text[at + sign] : '\0';
		if (!digit(first) && first != '.') {
			failed("a number, a \"text\", true, false or nil is missing");
			return Constant::None;
		}
		const char* const start = text.data() + at;
		const auto [end, wrong] = std::from_chars(start, text.data() + text.size(), integer);
		const auto whole_end = static_cast<std::size_t>(end - text.data());
		if (wrong == std::errc() && (whole_end == text.size() || std::string_view(".eExX").find(text[whole_end]) == std::string_view::npos)) {
			at = whole_end;
			return Constant::Integer;
		}
		const std::string rest(text.substr(at)); // strtod wants an end, and from_chars for these is not everywhere yet.
		char* real_end = nullptr;
		number = std::strtod(rest.c_str(), &real_end);
		if (real_end == rest.c_str()) {
			failed("this is no number");
			return Constant::None;
		}
		at += static_cast<std::size_t>(real_end - rest.c_str());
		return Constant::Number;
	}
	bool root(Step& out)
	{
		spaces();
		if (!take('(')) {
			out.kind = Step::Kind::Name;
			if (!name(out.text)) return false;
			if (!is_keyword(out.text)) return true;
			at -= out.text.size();
			return failed("a variable's name is needed, and '" + out.text + "' is a word of Lua's,");
		}
		std::string word;
		if (!name(word)) return false;
		if (word == "globals") out.kind = Step::Kind::Globals;
		else {
			if (word == "local") out.kind = Step::Kind::Local;
			else if (word == "upvalue") out.kind = Step::Kind::Upvalue;
			else if (word == "vararg") out.kind = Step::Kind::Vararg;
			else if (word == "entity") out.kind = Step::Kind::Entity;
			else return failed("(local n), (upvalue n), (vararg n), (globals) or (entity id) is needed");
			if (!whole(out.integer)) return false;
		}
		spaces();
		return take(')') || failed("a ) is missing");
	}
	// "." and "[" and what follows; false without an error at the path's end.
	bool step(Step& out)
	{
		spaces();
		if (take('.')) return name(out.text);
		if (!take('[')) return false;
		spaces();
		if (take('#')) {
			out.kind = Step::Kind::Position;
			if (!whole(out.integer)) return false;
		} else {
			switch (constant(out.integer, out.number, out.text)) {
			case Constant::None: return false;
			case Constant::Nil: return failed("nil is never a key");
			case Constant::Boolean: out.kind = Step::Kind::Boolean; break;
			case Constant::Integer: out.kind = Step::Kind::Integer; break;
			case Constant::Number: out.kind = Step::Kind::Number; break;
			case Constant::Text: out.kind = Step::Kind::Text; break;
			}
		}
		spaces();
		return take(']') || failed("a ] is missing");
	}
	bool path(DebugPath& out)
	{
		if (text.size() > longest_text) {
			error = "a path or condition may have at most " + std::to_string(longest_text) + " characters";
			return false;
		}
		Step first;
		if (!root(first)) return false;
		out.steps.push_back(std::move(first));
		for (Step more; step(more); more = {}) out.steps.push_back(more);
		return error.empty();
	}
	bool end()
	{
		spaces();
		return at == text.size() || failed("nothing more is expected");
	}
};

} // namespace

Result<DebugPath> DebugPath::parse(std::string_view text)
{
	Parser parser{text, 0, {}};
	DebugPath out;
	if (!parser.path(out) || !parser.end()) return fail(ErrorCode::ParseError, parser.error);
	return out;
}

Result<DebugCondition> DebugCondition::parse(std::string_view text)
{
	Parser parser{text, 0, {}};
	DebugCondition out;
	const auto failed = [&](const char* why = nullptr) {
		if (why) parser.failed(why);
		return fail(ErrorCode::ParseError, parser.error);
	};
	if (!parser.path(out.path)) return failed();
	const auto as_a_script = [](const Step& step) { return step.kind == Step::Kind::Name || step.kind >= Step::Kind::Text; };
	if (!as_a_script(out.path.steps.front()) || std::any_of(out.path.steps.begin(), out.path.steps.end(), [](const Step& step) { return step.kind == Step::Kind::Position; }))
		return fail(ErrorCode::ParseError, "a condition names a value as a script does, such as self.target.x, not '" + std::string(text) + "'");
	parser.spaces();
	if (parser.take("==")) out.compare = Compare::Equal;
	else if (parser.take("~=")) out.compare = Compare::NotEqual;
	else if (parser.take("<=")) out.compare = Compare::LessEqual;
	else if (parser.take(">=")) out.compare = Compare::GreaterEqual;
	else if (parser.take('<')) out.compare = Compare::Less;
	else if (parser.take('>')) out.compare = Compare::Greater;
	else return failed("a condition is a path compared with a constant, as in self.hp < 10: one of == ~= < <= > >= is needed");
	switch (parser.constant(out.integer, out.number, out.text)) {
	case Parser::Constant::None: return failed();
	case Parser::Constant::Nil: out.type = Type::Nil; break;
	case Parser::Constant::Boolean: out.type = Type::Boolean; break;
	case Parser::Constant::Integer: out.type = Type::Integer; break;
	case Parser::Constant::Number: out.type = Type::Number; break;
	case Parser::Constant::Text: out.type = Type::Text; break;
	}
	if (!parser.end()) return failed();
	if (out.compare != Compare::Equal && out.compare != Compare::NotEqual && (out.type == Type::Nil || out.type == Type::Boolean))
		return failed("only == and ~= compare with true, false and nil: nothing is less or greater than those");
	return out;
}

Result<ScriptLines> ScriptLines::of(const ScriptSource& source)
{
	if (source.text.size() > max_script_bytes)
		return fail(ErrorCode::InvalidArgument, source.name + " is larger than " + std::to_string(max_script_bytes >> 20) + " MB");
	const std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
	if (!state) return fail(ErrorCode::Internal, "there is no memory to compile " + source.name);
	lua_State* L = state.get();
	if (luaL_loadbufferx(L, source.text.data(), source.text.size(), ("@" + source.name).c_str(), "t") != LUA_OK) {
		const char* message = lua_tostring(L, -1);
		return fail(ErrorCode::ParseError, message ? message : source.name + " does not compile");
	}
	ScriptLines out;
	struct Found {
		std::vector<int> functions, top_level, on_stop;
	} found;
	engine_lua_lines(L, -1, "on_stop", [](void* data, int line, int depth, int in_on_stop) {
		auto& lines = *static_cast<Found*>(data);
		(in_on_stop ? lines.on_stop : depth ? lines.functions : lines.top_level).push_back(line);
	}, &found);
	for (auto* lines : {&found.functions, &found.top_level, &found.on_stop}) {
		std::sort(lines->begin(), lines->end());
		lines->erase(std::unique(lines->begin(), lines->end()), lines->end());
	}
	std::set_difference(found.on_stop.begin(), found.on_stop.end(), found.functions.begin(), found.functions.end(), std::back_inserter(out.in_on_stop_));
	std::merge(found.functions.begin(), found.functions.end(), out.in_on_stop_.begin(), out.in_on_stop_.end(), std::back_inserter(out.in_functions_));
	out.in_top_level_ = std::move(found.top_level);
	return out;
}

ScriptLines::Place ScriptLines::place(int line, bool module) const
{
	const auto from = [line](const std::vector<int>& lines) {
		const auto found = std::lower_bound(lines.begin(), lines.end(), line);
		return found == lines.end() ? std::numeric_limits<int>::max() : *found;
	};
	const int top_level = from(in_top_level_);
	const int possible = module ? std::min(from(in_functions_), top_level) : from(in_functions_);
	const bool on_stop = std::binary_search(in_on_stop_.begin(), in_on_stop_.end(), possible) && !(module && possible == top_level);
	if (possible == line) return {line, Spot::Here, on_stop};
	if (top_level == line) return {0, Spot::TopLevel, false};
	if (possible == std::numeric_limits<int>::max()) return {0, Spot::Nowhere, false};
	return {possible, Spot::Moved, on_stop};
}

} // namespace engine::scripting
