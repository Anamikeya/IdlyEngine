// The guide over MCP (Milestone 14, slice T3): reading its texts, and choosing what to answer.
#include <engine/remote/guide.h>

#include <engine/core/PowerShell.hpp>
#include <engine/remote/json.h>
#include <engine/remote/tools.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>

namespace engine::remote::guide {

// Made by cmake/scripts/embed_text.cmake.
extern const std::string_view topics_text, functions_text, calls_text, stub_text;

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

std::string lowered(std::string_view text)
{
	std::string out(text);
	std::ranges::transform(out, out.begin(), lower);
	return out;
}

std::string_view trimmed(std::string_view text, std::string_view what = " \t\r\n")
{
	const auto first = text.find_first_not_of(what);
	return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(what) - first + 1);
}

bool word_character(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

// The next line of a text, without its end; the text moves past it.
std::string_view take_line(std::string_view& text)
{
	const auto end = text.find('\n');
	auto line = text.substr(0, end);
	text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
	if (line.ends_with('\r')) line.remove_suffix(1);
	return line;
}

std::string_view take_word(std::string_view& text)
{
	text = trimmed(text);
	const auto word = text.substr(0, text.find(' '));
	text = trimmed(text.substr(word.size()));
	return word;
}

// ---- What is built in ----

struct Texts {
	std::vector<Topic> topics;
	std::vector<LuaName> names;
	std::map<std::string, std::vector<std::string>, std::less<>> calls; // By tool.
	std::vector<std::string> problems;

	Texts()
	{
		read_topics();
		StubReader{*this}.run();
		read_examples();
		each_entry(calls_text, [this](std::string_view tool, std::string_view arguments) {
			auto& of = calls.try_emplace(std::string(tool)).first->second;
			if (std::ranges::find(of, arguments) != of.end()) problems.push_back("the same call of " + std::string(tool) + " twice");
			of.emplace_back(arguments);
		});
	}

private:
	void read_topics()
	{
		std::string_view rest = topics_text;
		rest.remove_prefix(std::min(rest.size(), rest.find("\n## ") + 4));
		while (!rest.empty()) {
			const auto end = rest.find("\n## ");
			std::string_view section = rest.substr(0, end);
			rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 4);
			Topic topic;
			topic.name = take_line(section);
			topic.about = take_line(section);
			std::string_view words = take_line(section);
			if (!words.starts_with("words: ")) problems.push_back("the topic " + topic.name + " has no line `words:`");
			else words.remove_prefix(7);
			while (!words.empty()) {
				const auto comma = words.find(',');
				topic.words.push_back(lowered(trimmed(words.substr(0, comma))));
				words.remove_prefix(comma == std::string_view::npos ? words.size() : comma + 1);
			}
			topic.text = trimmed(section);
			topics.push_back(std::move(topic));
		}
	}

	// `name  what stands there`, a line each; `#` begins a comment.
	template <typename Use>
	static void each_entry(std::string_view text, Use use)
	{
		while (!text.empty()) {
			std::string_view line = take_line(text);
			if (line.empty() || line.front() == '#') continue;
			const auto name = take_word(line);
			use(name, line);
		}
	}

	void read_examples()
	{
		each_entry(functions_text, [this](std::string_view name, std::string_view lua) {
			const auto found = std::ranges::find(names, name, &LuaName::name);
			if (found == names.end()) problems.push_back("an example of " + std::string(name) + ", which engine.lua does not have");
			else if (!found->example.empty()) problems.push_back("two examples of " + std::string(name));
			else found->example = lua;
		});
	}

	// docs/lua/engine.lua: runs of comment lines and what stands under each. The file's top says how it is written; script_stub_tests
	// compares what is read here with what the script checker reads.
	struct StubReader {
		Texts& out;
		std::map<std::string, std::string, std::less<>> aliases{};

		// The engine's own names for texts (engine.Action, engine.SceneName) are no Lua names: `string` is said instead.
		std::string type(std::string_view written) const
		{
			const std::string_view plain = written.ends_with('?') ? written.substr(0, written.size() - 1) : written;
			const auto alias = aliases.find(plain);
			if (alias == aliases.end()) return std::string(written);
			const std::string_view meant = alias->second;
			return std::string(meant.ends_with("|string") ? "string" : meant) + std::string(written.substr(plain.size()));
		}

		// `name? type The rest`, as after ---@param and ---@field; the text is added to `about` where it says something.
		struct Described {
			std::string written, note;
		};
		Described described(std::string_view text) const
		{
			const auto name = take_word(text);
			const auto kind = take_type(text);
			return {std::string(name) + ": " + type(kind), std::string(text)};
		}
		static std::string_view take_type(std::string_view& text)
		{
			text = trimmed(text);
			int depth = 0;
			bool quoted = false;
			std::size_t end = 0;
			for (; end < text.size(); ++end) {
				const char c = text[end];
				if (c == '"') quoted = !quoted;
				if (quoted) continue;
				if (c == '<' || c == '(') ++depth;
				if (c == '>' || c == ')') --depth;
				if (c == ' ' && depth == 0) break;
			}
			const auto kind = text.substr(0, end);
			text = trimmed(text.substr(end));
			return kind;
		}

		static void add_text(std::string& to, std::string_view more)
		{
			if (more.empty()) return;
			if (!to.empty()) to += ' ';
			to += more;
		}

		void run()
		{
			std::vector<std::string_view> block;
			// An alias may be used above the line that makes it.
			for (std::string_view rest = stub_text; !rest.empty();) {
				std::string_view line = take_line(rest);
				if (!line.starts_with("---@alias ")) continue;
				line.remove_prefix(10);
				const auto name = take_word(line);
				aliases.emplace(name, line);
			}
			for (std::string_view rest = stub_text; !rest.empty();) {
				const std::string_view line = take_line(rest);
				if (line.starts_with("---")) {
					block.push_back(line.substr(3));
					continue;
				}
				read(block, line);
				block.clear();
			}
			read(block, {});
		}

		void read(const std::vector<std::string_view>& block, std::string_view statement)
		{
			std::string about, parameters, results, class_name, constructors, operators;
			std::vector<LuaName> fields;
			for (std::string_view line : block) {
				if (!line.starts_with('@')) {
					add_text(about, trimmed(line));
					continue;
				}
				line.remove_prefix(1);
				const auto tag = take_word(line);
				if (tag == "param") {
					const bool rest_of_them = line.starts_with("...");
					const auto one = described(line);
					parameters += (parameters.empty() ? "" : ", ") + (rest_of_them ? std::string("...") : one.written);
					if (!one.note.empty()) add_text(about, "`" + one.written.substr(0, one.written.find(':')) + "`: " + one.note);
				} else if (tag == "return") {
					results += (results.empty() ? "" : ", ") + type(take_type(line));
					add_text(about, line);
				} else if (tag == "class") {
					class_name = take_word(line);
				} else if (tag == "overload") {
					// fun(x: number): Vec3
					const auto open = line.find('('), close = line.find(')');
					if (open != 3 || close == std::string_view::npos) {
						out.problems.push_back("an overload of " + class_name + " that cannot be read");
						continue;
					}
					std::string inside(line.substr(open, close - open + 1));
					for (const auto& [alias, meant] : aliases)
						if (const auto at = inside.find(alias); at != std::string::npos) inside.replace(at, alias.size(), type(alias));
					constructors += (constructors.empty() ? "" : ", ") + class_name + inside;
				} else if (tag == "field") {
					const auto one = described(line);
					fields.push_back({class_name + "." + one.written, one.written, one.note, {}, false});
				}
			}
			if (!class_name.empty()) {
				out.names.push_back({class_name, constructors.empty() ? class_name : constructors, about, {}, true});
				for (auto& field : fields) {
					field.signature = field.name;
					field.name = field.name.substr(0, field.name.find_first_of(":?"));
					out.names.push_back(std::move(field));
				}
			}
			if (statement.starts_with("function ")) {
				std::string_view name = statement.substr(9);
				name = name.substr(0, name.find('('));
				out.names.push_back({std::string(name), std::string(name) + "(" + parameters + ")" + (results.empty() ? "" : ": " + results), about, {}, false});
			}
		}
	};
};

const Texts& texts()
{
	static const Texts made;
	return made;
}

// ---- Which of them is meant ----

// How many letters are to be put in, left out, exchanged or swapped to make one of the other.
int letters_apart(std::string_view a, std::string_view b)
{
	std::vector<int> before(b.size() + 1), last(b.size() + 1), now(b.size() + 1);
	for (std::size_t j = 0; j <= b.size(); ++j) last[j] = int(j);
	for (std::size_t i = 1; i <= a.size(); ++i) {
		now[0] = int(i);
		for (std::size_t j = 1; j <= b.size(); ++j) {
			now[j] = std::min({last[j] + 1, now[j - 1] + 1, last[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
			if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) now[j] = std::min(now[j], before[j - 2] + 1);
		}
		std::swap(before, last);
		std::swap(last, now);
	}
	return last[b.size()];
}

// One word or a form of the other: "door" and "doors", "animate" and "animated".
bool same_word(std::string_view a, std::string_view b)
{
	if (a == b) return true;
	if (a.size() > b.size()) std::swap(a, b);
	if (a.size() < 4 || b.size() - a.size() > 3) return false;
	if (b.starts_with(a)) return true;
	return a.back() == 'e' && b.starts_with(a.substr(0, a.size() - 1)); // "move" and "moving".
}

std::vector<std::string> words_of(std::string_view text)
{
	std::vector<std::string> words;
	for (std::size_t at = 0; at < text.size();) {
		std::size_t end = at;
		while (end < text.size() && word_character(text[end])) ++end;
		if (end > at) words.push_back(lowered(text.substr(at, end - at)));
		at = end + 1;
	}
	return words;
}

bool says_nothing(std::string_view word)
{
	static constexpr std::array words{"a", "an", "and", "are", "at", "be", "can", "do", "does", "for", "from", "get", "give", "have", "how", "i", "if", "in", "into", "is",
		"it", "its", "make", "me", "my", "not", "of", "on", "one", "or", "out", "should", "so", "that", "the", "there", "they", "this", "to", "up", "use", "using", "want", "what", "when", "where",
		"which", "who", "why", "will", "with", "you", "your", "engine", "entity", "game", "add", "create", "new", "need", "work", "works"};
	return word.size() < 2 || std::ranges::find(words, word) != words.end();
}

// `raycast`, `input.held` and `Vec3.length` are engine.raycast, engine.input.held and Vec3:length.
bool names(const LuaName& known, std::string_view asked)
{
	if (asked.size() > known.name.size()) return false;
	const auto from = known.name.size() - asked.size();
	if (from > 0 && known.name[from - 1] != '.' && known.name[from - 1] != ':') return false;
	return std::ranges::equal(asked, std::string_view(known.name).substr(from), [](char a, char b) { return lower(a) == lower(b) || (a == '.' && b == ':') || (a == ':' && b == '.'); });
}

using LuaNames = std::vector<const LuaName*>;

LuaNames lua_named(std::string_view asked)
{
	LuaNames found;
	if (asked.empty()) return found;
	for (const auto& name : texts().names)
		if (names(name, asked)) found.push_back(&name);
	// The whole name wins over the end of others: `Entity` is not RaycastHit.entity, nor `engine.find` anything else.
	for (const auto* name : found)
		if (name->name.size() == asked.size()) return {name};
	return found;
}

// The names nearest to one that is not there.
LuaNames lua_near(std::string_view asked)
{
	const std::string whole = lowered(asked), end = whole.substr(whole.find_last_of(".:") + 1);
	std::vector<std::pair<int, const LuaName*>> near_ones;
	for (const auto& name : texts().names) {
		const std::string known = lowered(name.name), last = known.substr(known.find_last_of(".:") + 1);
		const int apart = std::min(letters_apart(whole, known), letters_apart(end, last));
		if (apart * 3 <= int(std::max(end.size(), last.size()))) near_ones.emplace_back(apart, &name);
	}
	std::ranges::stable_sort(near_ones, {}, &std::pair<int, const LuaName*>::first);
	LuaNames found;
	for (const auto& [apart, name] : near_ones)
		if (found.size() < 4) found.push_back(name);
	return found;
}

struct Scored {
	const Topic* topic;
	double score;
};

// How much each topic has to do with the words asked for: its name, what else it is called, its text, the best first.
std::vector<Scored> scored(const std::vector<std::string>& asked, const std::string& whole)
{
	static const std::vector<std::vector<std::string>> bodies = [] {
		std::vector<std::vector<std::string>> made;
		for (const auto& topic : texts().topics) made.push_back(words_of(topic.about + " " + topic.text));
		return made;
	}();
	const auto& topics = texts().topics;
	std::vector<Scored> list;
	for (const auto& topic : topics) {
		list.push_back({&topic, 0});
		for (const auto& word : topic.words)
			if (word.find(' ') != std::string::npos && (" " + whole + " ").find(" " + word + " ") != std::string::npos) list.back().score += 9;
	}
	for (const auto& word : asked) {
		if (says_nothing(word)) continue;
		std::vector<std::size_t> holds;
		// Nearly everything here is about scripts and the player: the other words say more.
		const double weight = same_word(word, "script") || same_word(word, "player") ? 0.5 : 1;
		for (std::size_t i = 0; i < topics.size(); ++i) {
			double best = same_word(word, topics[i].name) ? 10 : 0;
			for (const auto& other : topics[i].words) best = std::max(best, other == word ? 8.0 : same_word(word, other) ? 5.0 : 0.0);
			list[i].score += weight * best;
			if (std::ranges::any_of(bodies[i], [&](const auto& w) { return same_word(word, w); })) holds.push_back(i);
		}
		for (const auto i : holds) list[i].score += 3.0 / double(holds.size());
	}
	std::ranges::stable_sort(list, std::greater{}, &Scored::score);
	return list;
}

// ---- What is said ----

std::string topic_lines(std::span<const Scored> list)
{
	std::string out;
	for (const auto& one : list) out += "- `" + one.topic->name + "`: " + one.topic->about + "\n";
	return out;
}

std::string every_topic()
{
	std::string out;
	for (const auto& topic : texts().topics) out += "- `" + topic.name + "`: " + topic.about + "\n";
	return out;
}

// The topics at the top of the list that have to do with what was asked at all, three at most; with none of them, every topic: three taken
// at random would send the reader the wrong way.
std::string nearest_topics(std::string_view heading, std::span<const Scored> list)
{
	std::size_t count = 0;
	while (count < 3 && list[count].score > 0) ++count;
	return count ? std::string(heading) + topic_lines(list.first(count)) : "No topic is near it. All of them:\n" + every_topic();
}

std::string filled_in(std::string text, const std::filesystem::path& programs)
{
	for (const auto& [word, program] : {std::pair{"@PLAYER@", "engine_player.exe"}, std::pair{"@EDITOR@", "engine_editor.exe"}}) {
		const auto path = (programs / program).generic_u8string();
		const std::string command = powershell_command({reinterpret_cast<const char*>(path.data()), path.size()});
		for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + command.size())) text.replace(at, 8, command);
	}
	return text;
}

// An example that names entities by number, or a place in a script, fits one project only: copied into another it would change something else.
std::string whose_ids(std::string_view example)
{
	bool numbered = example.find("Scripts/Goal.lua") != std::string_view::npos;
	for (const std::string_view key : {"\"id\": ", "\"ids\": [", "\"entity\": ", "\"parent\": "})
		for (auto at = example.find(key); at != std::string_view::npos; at = example.find(key, at + 1)) {
			const auto value = at + key.size();
			numbered = numbered || (value < example.size() && example[value] >= '0' && example[value] <= '9');
		}
	return numbered ? "\nThe numbers and files in the example are those of a new Third Person project: take yours from `scene_entities` and `assets_list`.\n" : "";
}

std::string topic_answer(const Topic& topic, const std::filesystem::path& programs)
{
	return "# " + topic.name + ": " + topic.about + "\n\n" + filled_in(topic.text, programs) + "\n" + whose_ids(topic.text);
}

std::string lua_answer(const LuaName& name)
{
	std::string out = "`" + name.signature + "`\n";
	if (!name.about.empty()) out += name.about + "\n";
	std::string example = name.example;
	if (name.group) {
		out += "\n";
		for (const auto& one : texts().names) {
			if (one.name.size() <= name.name.size() + 1 || !one.name.starts_with(name.name) || one.name.find_first_of(".:", name.name.size() + 1) != std::string::npos ||
				(one.name[name.name.size()] != '.' && one.name[name.name.size()] != ':'))
				continue;
			// What a table inside it holds has an answer of its own.
			out += "- `" + one.signature + "`" + (one.group ? ", a table: ask for it" : one.name[name.name.size()] == '.' && one.signature.find('(') == std::string::npos && !one.about.empty() ? ": " + one.about : "") + "\n";
			if (example.empty()) example = one.example;
		}
	}
	return out + "\n```lua\n" + example + "\n```\n";
}

std::string tool_answer(const ToolSpec& tool)
{
	std::string out = "`" + std::string(tool.name) + "`, an MCP tool (" + std::string(tool.group) + "). " + std::string(tool.description) + "\n";
	if (const auto schema = parse_json(tool.input_schema)) {
		const Json* properties = schema.value().find("properties");
		const Json* required = schema.value().find("required");
		for (std::size_t i = 0; properties && i < properties->size(); ++i) {
			const auto& name = properties->key(i);
			const bool needed = required && std::ranges::any_of(required->items(), [&](const Json& one) { return one.as_string() == name; });
			const Json* about = (*properties)[i].find("description");
			out += "- `" + name + "`" + (needed ? " (needed)" : "") + (about ? ": " + about->as_string() : "") + "\n";
		}
	}
	std::string examples;
	for (const auto& example : example_calls(tool.name)) examples += std::string(tool.name) + " " + example + "\n";
	return out + "\n```mcp\n" + examples + "```\n" + whose_ids(examples);
}

std::string signatures(const LuaNames& list)
{
	std::string out;
	for (std::size_t i = 0; i < list.size() && i < 6; ++i) out += "- `" + list[i]->signature + "`\n";
	return out;
}

std::string overview()
{
	std::string out = "Ask `guide` about a topic, a word, a Lua function (`engine.raycast`) or a tool (`entity_set`). The topics:\n\n";
	out += every_topic() + "\nLua's tables and types, each with what is in it:";
	for (const auto& name : texts().names)
		if (name.group) out += " `" + name.name + "`";
	return out + "\n\n```mcp\nguide " + example_calls("guide").front() + "\n```\n";
}

} // namespace

std::span<const Topic> topics() { return texts().topics; }
std::span<const LuaName> lua_names() { return texts().names; }
std::span<const std::string> problems() { return texts().problems; }

std::span<const std::string> example_calls(std::string_view tool)
{
	const auto found = texts().calls.find(tool);
	return found == texts().calls.end() ? std::span<const std::string>{} : found->second;
}

std::string answer(std::string_view about, const std::filesystem::path& programs)
{
	// As it may be written in a text or a script: `engine.find("Door")`, self.entity:play(...).
	std::string_view asked = trimmed(cut_text(about, 400), " \t\r\n`'\"?!");
	const bool one_word = asked.substr(0, asked.find('(')).find_first_of(" \t\r\n") == std::string_view::npos;
	if (one_word) asked = asked.substr(0, asked.find('('));
	if (asked.empty()) return overview();
	const std::string whole = lowered(asked);
	const auto& all = texts().topics;

	LuaNames lua;
	bool invented = false; // Begins as one of the engine's names does, and is none.
	if (one_word) {
		std::string_view name = asked;
		if (name.starts_with("self.") && name.size() > 5) name.remove_prefix(5);
		lua = lua_named(name);
		if (const auto dot = name.find_last_of(".:"); lua.empty() && dot != std::string_view::npos) {
			const auto first = name.substr(0, name.find_first_of(".:"));
			invented = std::ranges::any_of(texts().names, [&](const auto& known) { return known.group && known.name == first; });
			if (!invented) { // `door.position`: of whatever the script calls so, which is no table of the engine's.
				lua = lua_named(name.substr(dot + 1));
				if (const auto values = std::ranges::stable_partition(lua, [](const auto* one) { return !one->name.starts_with("engine."); }); values.size() < lua.size()) lua.erase(values.begin(), values.end());
			}
		}
	}
	const ToolSpec* tool = find_tool(whole);

	const auto topic = std::ranges::find_if(all, [&](const auto& t) { return t.name == whole; });
	const bool exact = lua.size() == 1 && lua[0]->name == asked;
	if (topic == all.end()) {
		if (exact) return lua_answer(*lua[0]) + (tool ? "\nThe MCP tool `" + whole + "` is something else.\n" : "");
		if (tool) return tool_answer(*tool) + (lua.empty() ? "" : "\nIn Lua:\n" + signatures(lua));
	}
	const auto besides = [&] {
		std::string out;
		if (!lua.empty()) out += "\nIn Lua (ask for one by its name):\n" + signatures(lua);
		if (tool) out += "\nAlso an MCP tool: `" + whole + "`\n";
		return out;
	};
	if (topic != all.end()) return topic_answer(*topic, programs) + besides();
	const auto called = std::ranges::find_if(all, [&](const auto& t) { return std::ranges::find(t.words, whole) != t.words.end(); });
	if (called != all.end()) return topic_answer(*called, programs) + besides();
	if (lua.size() == 1) return lua_answer(*lua[0]);
	if (!lua.empty()) return "`" + std::string(asked) + "` in Lua is one of these; ask for one by its whole name:\n" + signatures(lua) + "\n```lua\n" + lua[0]->example + "\n```\n";

	const std::string shown = "\"" + std::string(cut_text(asked, 80)) + "\"";
	const auto near_names = one_word ? lua_near(asked) : LuaNames{};
	const auto list = scored(words_of(asked), whole);
	if (invented) return "The engine has no " + shown + " in Lua. " + (near_names.empty() ? "Nothing there is called nearly so.\n" : "Nearest:\n" + signatures(near_names)) + "\n" + nearest_topics("The topics nearest to it:\n", list);

	if (list[0].score >= 1.5) {
		std::string out = "Nearest to " + shown + ": the topic `" + list[0].topic->name + "`.";
		std::string others;
		for (std::size_t i = 1; i < 4; ++i)
			if (list[i].score >= 1.5) others += (others.empty() ? "" : ", ") + ("`" + list[i].topic->name + "`");
		return out + (others.empty() ? "" : " Also: " + others + ".") + "\n\n" + topic_answer(*list[0].topic, programs);
	}
	std::string out = "The guide has nothing under " + shown + ".\n";
	if (!near_names.empty()) out += "Names in Lua that are nearly so:\n" + signatures(near_names);
	if (list[0].score > 0) return out + nearest_topics("Topics that have the word:\n", list);
	// By spelling, then: how far the nearest of its names is, as a share of the longer one.
	std::vector<Scored> by_spelling;
	for (const auto& t : all) {
		const auto apart = [&](const std::string& name) { return double(letters_apart(std::string(cut_text(whole, 80)), name)) / double(std::max(std::min<std::size_t>(whole.size(), 80), name.size())); };
		double least = apart(t.name);
		for (const auto& word : t.words) least = std::min(least, apart(word));
		by_spelling.push_back({&t, least});
	}
	std::ranges::stable_sort(by_spelling, {}, &Scored::score);
	constexpr double misspelled = 1.0 / 3; // Further off it is another word, not this one written wrong.
	if (by_spelling[0].score > misspelled) return out + "No topic is near it. All of them:\n" + every_topic();
	return out + "The nearest topics:\n" + topic_lines(std::span(by_spelling).first(3)) + "Ask `guide` with nothing for all of them.\n";
}

} // namespace engine::remote::guide
