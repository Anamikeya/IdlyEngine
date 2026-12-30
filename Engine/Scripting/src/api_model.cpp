// Reads docs/lua/engine.lua with the checker's own parser: its functions and assignments from the tree, its types from
// the `---@` comments above them. The file's top says how it is written.

#include <engine/scripting/api_model.h>
#include <engine/scripting/lua_syntax.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace engine::scripting::check {

extern const std::string_view embedded_stub; // Made by cmake/scripts/embed_text.cmake.

namespace {

// Lua's libraries as the sandbox leaves them, `name=what a call gives`: b i f n s t f as in kinds_of() below, `-` nothing,
// `?` not told apart. In capitals it is a constant. `*` in front: how many values it gives varies.
constexpr std::string_view lua_names[][2] = {
	{"", "assert=*? collectgarbage=*? error=- getmetatable=? ipairs=? load=*? next=*? pairs=? pcall=*? rawequal=b rawget=? "
		 "rawlen=i rawset=? select=*? setmetatable=? tonumber=? tostring=s type=s xpcall=*? _VERSION=S _G=X base=X"},
	{"math", "abs=n acos=f asin=f atan=f ceil=i cos=f deg=f exp=f floor=i fmod=n huge=F log=f max=n maxinteger=I min=n "
			 "mininteger=I modf=*n pi=F rad=f random=n randomseed=*? sin=f sqrt=f tan=f tointeger=? type=? ult=b"},
	{"string", "byte=*? char=s find=*? format=s gmatch=*? gsub=*s len=i lower=s match=*? pack=s packsize=i rep=s reverse=s "
			   "sub=s unpack=*? upper=s"},
	{"table", "concat=s insert=- move=? pack=t remove=? sort=- unpack=*?"},
	{"utf8", "char=s charpattern=S codepoint=*? codes=*? len=*? offset=?"},
	{"coroutine", "close=*? create=? isyieldable=b resume=*? running=*? status=s wrap=? yield=*?"},
};

StubType kinds_of(char code)
{
	StubType type;
	switch (code) {
	case 'b': type.basic = Boolean; break;
	case 'i': case 'I': type.basic = Integer; break;
	case 'f': case 'F': type.basic = Float; break;
	case 'n': type.basic = Number; break;
	case 's': case 'S': type.basic = Text; break;
	case 't': type.basic = Table; break;
	default: type.any = true; break;
	}
	return type;
}

std::string_view trimmed(std::string_view text)
{
	while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
	while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
	return text;
}

bool name_character(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
}

std::string_view take_name(std::string_view& text)
{
	text = trimmed(text);
	std::size_t end = 0;
	while (end < text.size() && name_character(text[end])) ++end;
	const std::string_view name = text.substr(0, end);
	text.remove_prefix(end);
	return name;
}

bool take(std::string_view& text, char c)
{
	if (text.empty() || text.front() != c) return false;
	text.remove_prefix(1);
	return true;
}

// The type at the front of a text, up to the first space outside brackets and quotes.
std::string_view take_type(std::string_view& text)
{
	text = trimmed(text);
	int depth = 0;
	bool quoted = false;
	std::size_t end = 0;
	for (; end < text.size(); ++end) {
		const char c = text[end];
		if (c == '"') quoted = !quoted;
		if (quoted) continue;
		if (c == '(' || c == '<') ++depth;
		if (c == ')' || c == '>') --depth;
		if (depth == 0 && (c == ' ' || c == ',')) break;
	}
	const std::string_view type = text.substr(0, end);
	text.remove_prefix(end);
	return type;
}

class Reader {
public:
	Reader(ApiModel& model, const syntax::SyntaxTree& tree) : model_(model), tree_(tree) {}

	void run()
	{
		// Two passes: a type may be named above where it is described.
		each_block([this](const Block& block) { declare(block); });
		each_block([this](const Block& block) { describe(block); });
	}

private:
	struct Note {
		std::string_view tag, text;
		int line = 0;
	};
	struct Block {
		std::vector<Note> notes; // Its `---@tag text` lines.
		const syntax::Stmt* statement = nullptr;
	};

	// Each run of comment lines, with the statement right under it, and each statement that has none.
	template <typename Use>
	void each_block(Use use)
	{
		const auto statements = tree_.all(tree_[tree_.main()].statements);
		const auto comments = tree_.comments();
		std::size_t next = 0;
		const auto line_of = [this](syntax::Span span) { return tree_.place(span.begin).line; };
		const auto statement_at = [&](int line) -> const syntax::Stmt* {
			while (next < statements.size() && line_of(tree_[statements[next]].span) < line) {
				Block bare;
				bare.statement = &tree_[statements[next++]];
				use(bare);
			}
			if (next < statements.size() && line_of(tree_[statements[next]].span) == line) return &tree_[statements[next++]];
			return nullptr;
		};
		for (std::size_t i = 0; i < comments.size();) {
			Block block;
			int line = line_of(comments[i].span);
			for (;; ++line) {
				const std::string_view text = tree_.source(comments[i].text);
				if (text.starts_with("-@")) {
					std::string_view rest = text.substr(2);
					const std::string_view tag = take_name(rest);
					block.notes.push_back({tag, trimmed(rest), line});
				}
				++i;
				if (i == comments.size() || line_of(comments[i].span) != line + 1) break;
			}
			block.statement = statement_at(line + 1);
			use(block);
		}
		statement_at(static_cast<int>(tree_.line_count()) + 1);
	}

	void problem(int line, std::string text)
	{
		model_.problems.push_back("line " + std::to_string(line) + ": " + std::move(text));
	}
	int line_of(const Block& block) const { return tree_.place(block.statement->span.begin).line; }

	// "engine.game" of `engine.game = {}`; empty for anything else.
	std::string_view assigned(const Block& block) const
	{
		if (!block.statement || block.statement->kind != syntax::StmtKind::Assign) return {};
		return tree_.source(tree_[tree_.all(block.statement->targets)[0]].span);
	}

	void declare(const Block& block)
	{
		for (const Note& note : block.notes) {
			std::string_view rest = note.text;
			const std::string_view name = take_name(rest);
			if (note.tag == "alias") {
				aliases_.emplace(name, rest);
			} else if (note.tag == "class") {
				Owner owner;
				owner.name = name;
				const std::string_view target = assigned(block);
				if (target.empty()) owner.kind = Owner::Kind::Shape;
				else if (target != name) problem(note.line, "the class " + owner.name + " stands above " + std::string(target));
				else if (std::ranges::any_of(block.notes, [](const Note& n) { return n.tag == "overload"; })) owner.kind = Owner::Kind::Type;
				else if (name == "EngineScript") owner.kind = Owner::Kind::Script;
				if (owner.kind == Owner::Kind::Script) model_.script = static_cast<int>(model_.owners.size());
				model_.owners.push_back(std::move(owner));
			}
		}
	}

	void describe(const Block& block)
	{
		const std::string_view target = assigned(block);
		if (!target.empty()) {
			const int owner = model_.find_owner(target);
			if (owner < 0) return problem(line_of(block), std::string(target) + " has no ---@class");
			if (model_.owners[static_cast<std::size_t>(owner)].kind != Owner::Kind::Script) {
				Member member;
				member.kind = Member::Kind::Table;
				member.index = owner;
				put(target, std::move(member), line_of(block));
			}
		}
		int owner = -1;
		for (const Note& note : block.notes) {
			std::string_view rest = note.text;
			if (note.tag == "class") {
				owner = model_.find_owner(take_name(rest));
			} else if (note.tag == "field" && owner >= 0) {
				Member member;
				const std::string name(take_name(rest));
				const bool optional = take(rest, '?');
				member.type = type(take_type(rest), note.line);
				member.type.nil |= optional;
				member.read_only = trimmed(rest).starts_with("Read only");
				at(owner).members.emplace(name, std::move(member));
			} else if (note.tag == "overload" && owner >= 0) {
				at(owner).constructors.push_back(constructor(note));
			} else if (note.tag == "operator" && owner >= 0) {
				at(owner).operators.push_back(read_operator(note));
			}
		}
		if (block.statement && block.statement->kind == syntax::StmtKind::Function) function(block);
	}

	Owner& at(int owner) { return model_.owners[static_cast<std::size_t>(owner)]; }

	// Puts `a.b.c` into the table `a.b`, or a plain name among the globals.
	void put(std::string_view path, Member member, int line)
	{
		const std::size_t dot = path.find_last_of(".:");
		if (dot == std::string_view::npos) {
			model_.globals.emplace(path, std::move(member));
			return;
		}
		const int owner = model_.find_owner(path.substr(0, dot));
		if (owner < 0) return problem(line, std::string(path) + " is in no class");
		at(owner).members.emplace(path.substr(dot + 1), std::move(member));
	}

	void function(const Block& block)
	{
		const syntax::Stmt& statement = *block.statement;
		const syntax::Function& written = tree_[statement.function];
		ApiFunction made;
		made.name = tree_.source(tree_[tree_.all(statement.targets)[0]].span);
		made.line = line_of(block);
		made.method = written.method;
		if (made.method) made.owner = model_.find_owner(std::string_view(made.name).substr(0, made.name.find(':')));
		made.signature.vararg = written.vararg;
		std::vector<Param> described;
		for (const Note& note : block.notes) {
			std::string_view rest = note.text;
			if (note.tag == "param") {
				if (rest.starts_with("...")) continue;
				Param param;
				param.name = take_name(rest);
				param.optional = take(rest, '?');
				param.type = type(take_type(rest), note.line);
				described.push_back(std::move(param));
			} else if (note.tag == "return") {
				made.returns.push_back(type(take_type(rest), note.line));
			}
		}
		made.result_count = static_cast<int>(made.returns.size());
		const auto parameters = tree_.all(written.parameters);
		for (std::size_t i = 0; i < parameters.size(); ++i) {
			const std::string_view name = tree_.source(parameters[i].name);
			if (i >= described.size() || described[i].name != name) {
				problem(made.line, made.name + ": its parameter " + std::string(name) + " has no ---@param in its place");
				return;
			}
		}
		if (described.size() != parameters.size()) problem(made.line, made.name + " has a ---@param too many");
		made.signature.params = std::move(described);
		Member member;
		member.kind = Member::Kind::Function;
		member.index = static_cast<int>(model_.functions.size());
		if (model_.script >= 0 && made.owner == model_.script) model_.callbacks.push_back(made.name.substr(made.name.find(':') + 1));
		const std::string path = made.name;
		const int line = made.line;
		model_.functions.push_back(std::move(made));
		put(path, std::move(member), line);
	}

	// `fun(x: number, a?: number): Vec3`
	Signature constructor(const Note& note)
	{
		Signature made;
		std::string_view rest = note.text;
		if (!rest.starts_with("fun(")) {
			problem(note.line, "an overload that is no fun(...)");
			return made;
		}
		rest.remove_prefix(4);
		while (!trimmed(rest).starts_with(")")) {
			Param param;
			param.name = take_name(rest);
			param.optional = take(rest, '?');
			if (param.name.empty() || !take(rest, ':')) {
				problem(note.line, "an overload that cannot be read");
				return made;
			}
			// The last one ends at the bracket.
			rest = trimmed(rest);
			const std::string_view written = rest.substr(0, rest.find_first_of(",)"));
			param.type = type(trimmed(written), note.line);
			rest.remove_prefix(written.size());
			made.params.push_back(std::move(param));
			take(rest, ',');
		}
		return made;
	}

	// `mul(number): Vec3`, `unm: Vec3`
	TypeOperator read_operator(const Note& note)
	{
		TypeOperator made;
		std::string_view rest = note.text;
		made.name = take_name(rest);
		if (take(rest, '(')) {
			const std::string_view operand = rest.substr(0, rest.find(')'));
			made.operand = type(operand, note.line);
			rest.remove_prefix(std::min(rest.size(), operand.size() + 1));
		}
		if (!take(rest, ':')) problem(note.line, "an operator that cannot be read");
		else made.result = type(take_type(rest), note.line);
		return made;
	}

	StubType type(std::string_view written, int line, int depth = 0)
	{
		StubType made;
		if (written.empty() || depth > 8) {
			problem(line, "a type that cannot be read");
			made.any = true;
			return made;
		}
		while (!written.empty()) {
			const bool quoted = written.front() == '"';
			const std::size_t quote = quoted ? written.find('"', 1) : 0;
			std::size_t end = written.find_first_of('|', quote == std::string_view::npos ? 0 : quote);
			if (written.starts_with("table<") || written.starts_with("fun(")) end = std::string_view::npos;
			std::string_view one = written.substr(0, end);
			written.remove_prefix(end == std::string_view::npos ? written.size() : end + 1);
			if (!quoted && one.ends_with("?")) {
				made.nil = true;
				one.remove_suffix(1);
			}
			if (quoted) made.basic |= Text;
			else if (one == "any") made.any = true;
			else if (one == "nil") made.nil = true;
			else if (one == "boolean") made.basic |= Boolean;
			else if (one == "integer") made.basic |= Integer;
			else if (one == "number") made.basic |= Number;
			else if (one == "string") made.basic |= Text;
			else if (one.starts_with("table")) made.basic |= Table;
			else if (one.starts_with("fun(") || one == "function") made.basic |= Callable;
			else if (one.ends_with("[]")) made.element = owner_named(one.substr(0, one.size() - 2), line);
			else if (const auto alias = aliases_.find(one); alias != aliases_.end()) {
				const StubType meant = type(trimmed(alias->second), line, depth + 1);
				made.any |= meant.any;
				made.nil |= meant.nil;
				made.basic |= meant.basic;
				made.owners.insert(made.owners.end(), meant.owners.begin(), meant.owners.end());
				made.names = one == "engine.Action" ? NameKind::Action
					: one == "engine.Axis"          ? NameKind::Axis
					: one == "engine.ScriptName"    ? NameKind::Script
					: one == "engine.AssetName"     ? NameKind::Asset
					: one == "engine.SceneName"     ? NameKind::Scene
					: one == "engine.ObjectKey"     ? NameKind::ObjectKey
					: one == "engine.ObjectAction"  ? NameKind::ObjectAction
					: one == "engine.ObjectState"   ? NameKind::ObjectState
					: one == "engine.ObjectValue"   ? NameKind::ObjectValue
													: meant.names;
			} else {
				made.owners.push_back(owner_named(one, line));
			}
		}
		return made;
	}

	int owner_named(std::string_view name, int line)
	{
		const int owner = model_.find_owner(name);
		if (owner < 0) problem(line, "no class is named '" + std::string(name) + "'");
		return owner;
	}

	ApiModel& model_;
	const syntax::SyntaxTree& tree_;
	std::map<std::string, std::string, std::less<>> aliases_;
};

void add_lua_names(ApiModel& model)
{
	for (const auto& [library, names] : lua_names) {
		int owner = -1;
		if (!library.empty()) {
			owner = static_cast<int>(model.owners.size());
			if (library == "string") model.text = owner;
			Owner made;
			made.kind = Owner::Kind::Library;
			made.name = library;
			model.owners.push_back(std::move(made));
			Member member;
			member.kind = Member::Kind::Table;
			member.index = owner;
			model.globals.emplace(library, std::move(member));
		}
		std::string_view rest = names;
		while (!(rest = trimmed(rest)).empty()) {
			const std::string_view name = rest.substr(0, rest.find('='));
			std::string_view code = rest.substr(name.size() + 1);
			code = code.substr(0, code.find(' '));
			rest.remove_prefix(name.size() + 1 + code.size());
			const bool varies = take(code, '*');
			Member member;
			if (code.front() >= 'A' && code.front() <= 'Z') {
				member.type = kinds_of(code.front());
			} else {
				ApiFunction made;
				made.name = library.empty() ? std::string(name) : std::string(library) + "." + std::string(name);
				made.checked = false;
				made.signature.vararg = true;
				if (code.front() != '-') made.returns.push_back(kinds_of(code.front()));
				made.result_count = varies ? -1 : static_cast<int>(made.returns.size());
				member.kind = Member::Kind::Function;
				member.index = static_cast<int>(model.functions.size());
				model.functions.push_back(std::move(made));
			}
			(owner < 0 ? model.globals : model.owners[static_cast<std::size_t>(owner)].members).emplace(name, std::move(member));
		}
	}
}

} // namespace

ApiModel::ApiModel(std::string_view stub)
{
	const syntax::Parsed parsed = syntax::parse(stub);
	if (parsed) Reader(*this, *parsed.tree).run();
	else problems.push_back(parsed.problem.message());
	add_lua_names(*this);
}

int ApiModel::find_owner(std::string_view name) const
{
	const auto found = std::ranges::find(owners, name, &Owner::name);
	return found == owners.end() ? -1 : static_cast<int>(found - owners.begin());
}

const Member* ApiModel::member(int owner, std::string_view name) const
{
	if (owner < 0) return nullptr;
	const auto& members = owners[static_cast<std::size_t>(owner)].members;
	const auto found = members.find(name);
	return found == members.end() ? nullptr : &found->second;
}

const Member* ApiModel::global(std::string_view name) const
{
	const auto found = globals.find(name);
	return found == globals.end() ? nullptr : &found->second;
}

std::string_view engine_stub() { return embedded_stub; }

const ApiModel& engine_api()
{
	static const ApiModel model(embedded_stub);
	return model;
}

} // namespace engine::scripting::check
