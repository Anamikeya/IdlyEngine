// The script checker's parser (Milestone 13, slice 2a) against Lua's own compiler, which is the judge: what Lua accepts
// has a tree, and the tree, written out as Lua again, compiles to the same code. No rules yet, so no findings.
#include "engine/test/test.h"

#include <engine/scripting/lua_syntax.h>

#include <lua.h>
#include <lauxlib.h>
#include <lobject.h>
#include <lstate.h>
#include <lvm.h>

#include <algorithm>
#include <array>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#endif

using namespace engine::scripting::syntax;

namespace {

namespace fs = std::filesystem;

const fs::path source_dir = GAMEENGINE_TEST_SOURCE_DIR;
const fs::path lua_suite = fs::path(GAMEENGINE_TEST_RESOURCES_DIR) / "lua" / "testes";

std::string read_file(const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

std::vector<fs::path> lua_files(const fs::path& folder)
{
	std::vector<fs::path> files;
	for (const auto& entry : fs::recursive_directory_iterator(folder))
		if (entry.is_regular_file() && entry.path().extension() == ".lua") files.push_back(entry.path());
	std::sort(files.begin(), files.end());
	return files;
}

// The scripts the repository ships, and the stub file the checker will read.
std::vector<fs::path> shipped_scripts()
{
	std::vector<fs::path> files;
	for (const char* folder : {"Samples", "Games", "Templates", "docs/lua"}) {
		const auto found = lua_files(source_dir / folder);
		files.insert(files.end(), found.begin(), found.end());
	}
	return files;
}

// Lua's compiler. Each compile() leaves nothing behind but the function it gives, which lives until the next one.
class Lua {
public:
	Lua() : state_(luaL_newstate()) {}
	~Lua() { lua_close(state_); }
	Lua(const Lua&) = delete;
	Lua& operator=(const Lua&) = delete;

	// Null when Lua refuses the text: error() says why.
	const Proto* compile(std::string_view text, int slot = 1)
	{
		lua_settop(state_, 2);
		const int status = luaL_loadbufferx(state_, text.data(), text.size(), "=t", "t");
		if (status != LUA_OK) {
			const char* message = lua_tostring(state_, -1);
			error_ = message ? message : "?";
			lua_settop(state_, 2);
			return nullptr;
		}
		const Proto* made = clLvalue(s2v(state_->top.p - 1))->p;
		lua_replace(state_, slot);
		return made;
	}
	[[nodiscard]] const std::string& error() const { return error_; }

private:
	lua_State* state_;
	std::string error_;
};

// Everything that makes a function do what it does. Lines are left out: the text written from a tree has its own.
bool same_code(const Proto* a, const Proto* b)
{
	if (a->numparams != b->numparams || a->is_vararg != b->is_vararg || a->maxstacksize != b->maxstacksize ||
		a->sizecode != b->sizecode || a->sizek != b->sizek || a->sizep != b->sizep || a->sizeupvalues != b->sizeupvalues)
		return false;
	if (!std::equal(a->code, a->code + a->sizecode, b->code)) return false;
	for (int i = 0; i < a->sizek; ++i)
		if (ttypetag(&a->k[i]) != ttypetag(&b->k[i]) || !luaV_rawequalobj(&a->k[i], &b->k[i])) return false;
	for (int i = 0; i < a->sizeupvalues; ++i)
		if (a->upvalues[i].instack != b->upvalues[i].instack || a->upvalues[i].idx != b->upvalues[i].idx ||
			a->upvalues[i].kind != b->upvalues[i].kind)
			return false;
	for (int i = 0; i < a->sizep; ++i)
		if (!same_code(a->p[i], b->p[i])) return false;
	return true;
}

struct Lines {
	int first = 0, last = 0;
	friend bool operator==(const Lines&, const Lines&) = default;
};

void function_lines(const Proto* proto, std::vector<Lines>& out)
{
	for (int i = 0; i < proto->sizep; ++i) {
		out.push_back({proto->p[i]->linedefined, proto->p[i]->lastlinedefined});
		function_lines(proto->p[i], out);
	}
}

// Writes a tree out as Lua, with a parenthesis wherever the tree's shape needs one that the script did not write: a wrong
// shape gives other code. Names come from the text through their spans, so these are tested too. On the way it checks that
// every part lies inside what holds it, and that heights are right.
class Writer {
public:
	explicit Writer(const SyntaxTree& tree) : tree_(tree)
	{
		block(tree.main(), {0, static_cast<std::uint32_t>(tree.source().size())});
	}
	std::string text;
	std::vector<Lines> functions; // In the order they are written in, as Lua numbers them.
	int deepest = 0;
	std::string problem;

private:
	void put(std::string_view token)
	{
		text += token;
		text += ' ';
	}
	void need(bool good, const char* what, Span span)
	{
		if (!good && problem.empty())
			problem = std::string(what) + " at line " + std::to_string(tree_.place(span.begin).line) + ": " +
				std::string(tree_.source(span).substr(0, 60));
	}
	void inside(Span part, Span whole) { need(part.begin >= whole.begin && part.end <= whole.end && part.begin <= part.end, "outside", part); }
	std::string_view name(Span span, Span whole)
	{
		inside(span, whole);
		const auto found = tree_.source(span);
		need(!found.empty() && found.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") ==
				std::string_view::npos, "not a name", span);
		return found;
	}
	struct Deeper {
		explicit Deeper(Writer& writer) : writer_(writer) { writer.deepest = std::max(writer.deepest, ++writer.depth_); }
		~Deeper() { --writer_.depth_; }
		Writer& writer_;
	};

	void block(Id<Block> id, Span whole)
	{
		const Deeper deeper(*this);
		const Block& block = tree_[id];
		inside(block.span, whole);
		std::uint32_t after = block.span.begin;
		int height = 0;
		for (const Id<Stmt> child : tree_.all(block.statements)) {
			const Stmt& stmt = tree_[child];
			need(stmt.span.begin >= after, "statements overlap", stmt.span);
			after = stmt.span.end;
			height = std::max<int>(height, stmt.height);
			statement(stmt, block.span);
		}
		need(block.height == height + 1, "height", block.span);
	}

	void statement(const Stmt& stmt, Span whole)
	{
		const Deeper deeper(*this);
		inside(stmt.span, whole);
		const auto names = tree_.all(stmt.names);
		const auto values = tree_.all(stmt.values);
		switch (stmt.kind) {
		case StmtKind::Local:
			put("local");
			for (std::size_t i = 0; i < names.size(); ++i) {
				if (i) put(",");
				put(name(names[i].name, stmt.span));
				if (names[i].attribute == Attribute::Const) put("<const>");
				if (names[i].attribute == Attribute::Close) put("<close>");
			}
			if (!values.empty()) put("=");
			expressions(values, stmt.span);
			break;
		case StmtKind::LocalFunction:
			put("local function");
			put(name(names[0].name, stmt.span));
			function(stmt.function, stmt.span);
			break;
		case StmtKind::Function: {
			put("function");
			const Id<Expr> target = tree_.all(stmt.targets)[0];
			if (tree_[stmt.function].method) {
				const Deeper field(*this); // The Field that stands for `:name`.
				expression(tree_[target].left, tree_[target].span);
				put(":");
				put(name(tree_[target].token, tree_[target].span));
			} else {
				expression(target, stmt.span);
			}
			function(stmt.function, stmt.span);
			break;
		}
		case StmtKind::Assign:
			expressions(tree_.all(stmt.targets), stmt.span);
			put("=");
			expressions(values, stmt.span);
			break;
		case StmtKind::Call: expressions(values, stmt.span); break;
		case StmtKind::Do:
			put("do");
			block(stmt.block, stmt.span);
			put("end");
			break;
		case StmtKind::While:
			put("while");
			expression(stmt.condition, stmt.span);
			put("do");
			block(stmt.block, stmt.span);
			put("end");
			break;
		case StmtKind::Repeat:
			put("repeat");
			block(stmt.block, stmt.span);
			put("until");
			expression(stmt.condition, stmt.span);
			break;
		case StmtKind::If: {
			bool first = true;
			for (const Clause& clause : tree_.all(stmt.clauses)) {
				if (clause.condition) {
					put(first ? "if" : "elseif");
					expression(clause.condition, stmt.span);
					put("then");
				} else {
					put("else");
				}
				first = false;
				block(clause.block, stmt.span);
			}
			put("end");
			break;
		}
		case StmtKind::NumericFor:
		case StmtKind::GenericFor:
			put("for");
			for (std::size_t i = 0; i < names.size(); ++i) {
				if (i) put(",");
				put(name(names[i].name, stmt.span));
			}
			put(stmt.kind == StmtKind::NumericFor ? "=" : "in");
			expressions(values, stmt.span);
			put("do");
			block(stmt.block, stmt.span);
			put("end");
			break;
		case StmtKind::Return:
			put("return");
			expressions(values, stmt.span);
			break;
		case StmtKind::Break: put("break"); break;
		case StmtKind::Goto:
			put("goto");
			put(name(stmt.name, stmt.span));
			break;
		case StmtKind::Label:
			put("::");
			put(name(stmt.name, stmt.span));
			put("::");
			break;
		}
		text += ";\n";
	}

	void function(Id<Function> id, Span whole)
	{
		const Function& made = tree_[id];
		inside(made.span, whole);
		need(tree_.source(made.span).starts_with("function") && tree_.source(made.span).ends_with("end"), "function", made.span);
		functions.push_back({tree_.place(made.span.begin).line, tree_.place(made.span.end - 1).line});
		put("(");
		bool first = true;
		for (const LocalName& parameter : tree_.all(made.parameters)) {
			if (!first) put(",");
			first = false;
			put(name(parameter.name, made.span));
		}
		if (made.vararg) put(first ? "..." : ", ...");
		put(")");
		block(made.body, made.span);
		put("end");
	}

	void expressions(std::span<const Id<Expr>> list, Span whole)
	{
		for (std::size_t i = 0; i < list.size(); ++i) {
			if (i) put(",");
			expression(list[i], whole);
		}
	}

	// Lua's table of priorities, written down a second time: left, right.
	static std::pair<int, int> priority(Operator op)
	{
		switch (op) {
		case Operator::Or: return {1, 1};
		case Operator::And: return {2, 2};
		case Operator::Equal: case Operator::NotEqual: case Operator::Less: case Operator::LessEqual: case Operator::Greater:
		case Operator::GreaterEqual: return {3, 3};
		case Operator::BitOr: return {4, 4};
		case Operator::BitXor: return {5, 5};
		case Operator::BitAnd: return {6, 6};
		case Operator::ShiftLeft: case Operator::ShiftRight: return {7, 7};
		case Operator::Concat: return {9, 8};
		case Operator::Add: case Operator::Sub: return {10, 10};
		case Operator::Pow: return {14, 13};
		default: return {11, 11};
		}
	}
	static std::string_view sign(Operator op)
	{
		switch (op) {
		case Operator::Add: return "+";
		case Operator::Sub: case Operator::Negate: return "-";
		case Operator::Mul: return "*";
		case Operator::Mod: return "%";
		case Operator::Pow: return "^";
		case Operator::Div: return "/";
		case Operator::FloorDiv: return "//";
		case Operator::BitAnd: return "&";
		case Operator::BitOr: return "|";
		case Operator::BitXor: case Operator::BitNot: return "~";
		case Operator::ShiftLeft: return "<<";
		case Operator::ShiftRight: return ">>";
		case Operator::Concat: return "..";
		case Operator::Equal: return "==";
		case Operator::NotEqual: return "~=";
		case Operator::Less: return "<";
		case Operator::LessEqual: return "<=";
		case Operator::Greater: return ">";
		case Operator::GreaterEqual: return ">=";
		case Operator::And: return "and";
		case Operator::Or: return "or";
		case Operator::Not: return "not";
		case Operator::Length: return "#";
		case Operator::None: break;
		}
		return "?";
	}
	void operand(Id<Expr> id, Span whole, bool bare)
	{
		if (!bare) put("(");
		expression(id, whole);
		if (!bare) put(")");
	}

	void expression(Id<Expr> id, Span whole)
	{
		const Deeper deeper(*this);
		const Expr& expr = tree_[id];
		inside(expr.span, whole);
		char number[64];
		switch (expr.kind) {
		case ExprKind::Nil: put("nil"); break;
		case ExprKind::True: put("true"); break;
		case ExprKind::False: put("false"); break;
		case ExprKind::Vararg: put("..."); break;
		case ExprKind::Integer:
			std::snprintf(number, sizeof number, "0x%llx", static_cast<unsigned long long>(expr.integer));
			put(number);
			break;
		case ExprKind::Number:
			std::snprintf(number, sizeof number, "%a", expr.number);
			put(std::isinf(expr.number) ? "1e999" : number);
			break;
		case ExprKind::String:
			text += '"';
			for (const char c : tree_.string(expr)) {
				std::snprintf(number, sizeof number, "\\%03d", static_cast<int>(static_cast<unsigned char>(c)));
				text += number;
			}
			put("\"");
			break;
		case ExprKind::Function:
			put("function");
			function(expr.function, expr.span);
			break;
		case ExprKind::Name: put(name(expr.token, expr.span)); break;
		case ExprKind::Field:
			expression(expr.left, expr.span);
			put(".");
			put(name(expr.token, expr.span));
			break;
		case ExprKind::Index:
			expression(expr.left, expr.span);
			put("[");
			expression(expr.right, expr.span);
			put("]");
			break;
		case ExprKind::Call:
		case ExprKind::MethodCall:
			expression(expr.left, expr.span);
			if (expr.kind == ExprKind::MethodCall) {
				put(":");
				put(name(expr.token, expr.span));
			}
			// f{...} and f"..." stay as they are: Lua nests them less deep than f({...}).
			if (tree_.source(expr.span).ends_with(")")) {
				put("(");
				expressions(tree_.all(expr.arguments), expr.span);
				put(")");
			} else {
				expressions(tree_.all(expr.arguments), expr.span);
			}
			break;
		case ExprKind::Paren:
			put("(");
			expression(expr.left, expr.span);
			put(")");
			break;
		case ExprKind::Table:
			put("{");
			for (const TableField& field : tree_.all(expr.fields)) {
				if (field.kind == TableField::Kind::Named) put(name(field.name, expr.span));
				if (field.kind == TableField::Kind::Keyed) {
					put("[");
					expression(field.key, expr.span);
					put("]");
				}
				if (field.kind != TableField::Kind::Item) put("=");
				expression(field.value, expr.span);
				put(",");
			}
			put("}");
			break;
		case ExprKind::Unary: {
			const Expr& of = tree_[expr.left];
			need(tree_.source(expr.token) == sign(expr.op), "operator", expr.token);
			put(sign(expr.op));
			operand(expr.left, expr.span, of.kind != ExprKind::Binary || priority(of.op).first > 12);
			break;
		}
		case ExprKind::Binary: {
			const Expr& left = tree_[expr.left];
			const Expr& right = tree_[expr.right];
			const auto [before, after] = priority(expr.op);
			need(tree_.source(expr.token) == sign(expr.op), "operator", expr.token);
			operand(expr.left, expr.span, left.kind == ExprKind::Binary ? priority(left.op).second >= before
				: left.kind != ExprKind::Unary || before <= 12);
			put(sign(expr.op));
			operand(expr.right, expr.span, right.kind != ExprKind::Binary || priority(right.op).first > after);
			break;
		}
		}
	}

	const SyntaxTree& tree_;
	int depth_ = 0;
};

const ParseLimits any_size{std::size_t{64} << 20};

// What is wrong with our reading of `text`, which Lua accepts; empty when nothing is.
std::string disagreement(Lua& lua, std::string_view text)
{
	const Proto* theirs = lua.compile(text, 1);
	if (!theirs) return "Lua refuses it: " + lua.error();
	const Parsed parsed = parse(text, any_size);
	if (!parsed) return parsed.problem.message();
	Writer written(*parsed.tree);
	if (!written.problem.empty()) return written.problem;
	if (written.deepest != (*parsed.tree)[parsed.tree->main()].height) return "the height does not match";
	std::vector<Lines> lines;
	function_lines(theirs, lines);
	if (lines.size() != written.functions.size()) return "another number of functions";
	for (std::size_t i = 0; i < lines.size(); ++i) {
		// Lua says a function starts where its name ends.
		if (lines[i].last != written.functions[i].last || lines[i].first < written.functions[i].first ||
			lines[i].first > lines[i].last)
			return "function " + std::to_string(i) + " is on other lines";
	}
	const Proto* ours = lua.compile(written.text, 2);
	if (!ours) return "the text written from the tree is refused: " + lua.error();
	return same_code(theirs, ours) ? std::string() : std::string("the text written from the tree compiles to other code");
}

// What Lua refuses for its meaning or for a limit of its compiler, and our parser reads on purpose.
bool about_meaning(const std::string& error)
{
	for (const char* part : {"no visible label", "already defined", "break outside loop", "jumps into the scope", "outside a vararg",
			 "attempt to assign to const", "multiple to-be-closed", "too many", "function or expression needs", "C stack overflow",
			 "control structure too long"})
		if (error.find(part) != std::string::npos) return true;
	return false;
}

// A message goes into JSON and into a log of one line an entry.
bool printable(const std::string& message)
{
	return std::all_of(message.begin(), message.end(), [](char c) { return c >= ' ' && c <= '~'; });
}

// What is wrong with our reading of `text`, which Lua refuses for its form; empty when nothing is.
std::string wrongly_read(Lua& lua, std::string_view text)
{
	if (lua.compile(text)) return "Lua accepts it";
	return parse(text, any_size) ? "read although Lua says: " + lua.error() : std::string();
}

// Both readers on any text at all: they accept the same, but for about_meaning(). Gives what differs.
std::string compare(Lua& lua, std::string_view text)
{
	if (lua.compile(text)) return disagreement(lua, text);
	const std::string error = lua.error();
	const Parsed parsed = parse(text, any_size);
	if (!parsed) return printable(parsed.problem.message()) ? std::string() : "not printable: " + parsed.problem.message();
	return about_meaning(error) ? std::string() : "read although Lua says: " + error;
}

std::string repeat(std::string_view text, std::size_t times)
{
	std::string out;
	out.reserve(text.size() * times);
	for (std::size_t i = 0; i < times; ++i) out += text;
	return out;
}

// `times` of `open`, `middle`, then as many of `close`.
struct Nesting {
	const char* name;
	const char* before;
	const char* open;
	const char* middle;
	const char* close;
	const char* after;
	[[nodiscard]] std::string text(std::size_t times) const
	{
		return before + repeat(open, times) + middle + repeat(close, times) + after;
	}
};
constexpr Nesting nestings[] = {
	{"parentheses", "x=", "(", "1", ")", ""},
	{"tables", "x=", "{", "1", "}", ""},
	{"keys", "x=", "{[", "1", "]=2}", ""},
	{"index", "x=", "a[", "1", "]", ""},
	{"calls", "", "f(", "", ")", ""},
	{"calls of tables", "", "f{", "", "}", ""},
	{"calls with suffixes", "x=", "f(", "", ").a", ""},
	{"not", "x=", "not ", "1", "", ""},
	{"minus", "x=", "- ", "1", "", ""},
	{"concat", "x=", "1 ..", "1", "", ""},
	{"power", "x=", "1^", "1", "", ""},
	{"do", "", "do ", "", " end", ""},
	{"while", "", "while x do ", "", " end", ""},
	{"repeat", "", "repeat ", "", " until x", ""},
	{"for", "", "for i=1,2 do ", "", " end", ""},
	{"if", "", "if x then ", "", " end", ""},
	{"else", "", "if x then else ", "", " end", ""},
	{"functions", "", "function f() ", "", " end", ""},
	{"returned functions", "", "return function() ", "", " end", ""},
	{"function arguments", "", "f(function() ", "", " end)", ""},
	{"operands", "x=", "(1+", "1", ")", ""},
	{"method calls", "", "a:f(", "", ")", ""},
	{"for in", "", "for i in x do ", "", " end", ""},
	{"local functions", "", "local function f() ", "", " end", ""},
	{"functions in tables", "", "x={function() ", "", " end}", ""},
	// Different ones in turn.
	{"functions in tables in calls", "", "f{function() ", "", " end}", ""},
	{"local functions in those", "", "f{function() local function f() ", "", " end end}", ""},
	{"calls of tables in calls", "x=", "f{f(", "", ")}", ""},
};

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

Expr first_value(const SyntaxTree& tree)
{
	return tree[tree.all(tree[tree.all(tree[tree.main()].statements)[0]].values)[0]];
}

void report(const std::string& name, const std::string& problem)
{
	if (!problem.empty()) engine::test::report_failure(__FILE__, __LINE__, name + ": " + problem);
}

} // namespace

// ---- Files ----

ENGINE_TEST(every_shipped_script_is_read_as_lua_reads_it)
{
	Lua lua;
	const auto files = shipped_scripts();
	ENGINE_CHECK(files.size() >= 8);
	for (const fs::path& file : files) {
		const std::string text = read_file(file);
		report(file.string(), disagreement(lua, text));
		// As the editor will ask, with the limits it will have.
		ENGINE_CHECK(parse(text));
	}
}

// The Lua team's test suite (MIT licence, resources/lua/testes/all.lua), read where it is and never copied.
ENGINE_TEST(every_file_of_luas_own_tests_is_read_as_lua_reads_it)
{
	if (!fs::exists(lua_suite)) {
		std::printf("not run: %s is not there\n", lua_suite.string().c_str());
		return;
	}
	Lua lua;
	int read = 0, refused = 0;
	for (const fs::path& file : lua_files(lua_suite)) {
		std::string text = read_file(file);
		// luaL_loadfile passes over a first line starting with '#'; the engine loads scripts without that.
		if (text.starts_with("#")) text.erase(0, text.find('\n'));
		if (!lua.compile(text)) {
			std::printf("Lua refuses %s: %s\n", file.filename().string().c_str(), lua.error().c_str());
			++refused;
			continue;
		}
		report(file.filename().string(), disagreement(lua, text));
		ENGINE_CHECK(parse(text));
		++read;
	}
	std::printf("%d files read, %d refused by Lua\n", read, refused);
	ENGINE_CHECK(read >= 33);
}

// ---- The tree ----

ENGINE_TEST(every_form_of_the_language_gives_the_same_code)
{
	Lua lua;
	for (const char* text : {
			 "", ";;;", "return", "return;", "return 1, 2;", "-- only a comment", "--", "--[[]]", "--[==[ ]] ]=] ]==] x = 1",
			 "local a", "local a, b = 1", "local a <const>, b <close> = 1, nil", "local function f(...) return ... end",
			 "function a.b.c:d(x, y, ...) return self, x, y, ... end", "function f() end", "a, b.c, d[1], e().f = f()",
			 "a.b['c'].d = {1, 2; x = 3, [4] = 5, f(), ...}", "x = {f()}", "x = {(f())}", "x = {...,}", "x = {a = a, a}",
			 "f'text' f\"text\" f[[text]] f{1} f{} f()", "a:b'x' a:b{} a:b(1, 2):c()", "(f)() ; (f or g)(1)", "('x'):rep(3)",
			 "x = a or b and c < d | e ~ f & g << h .. i + j * -k ^ l", "x = a ^ b ^ c", "x = (a ^ b) ^ c", "x = a .. b .. c",
			 "x = (a .. b) .. c", "x = a - b - c", "x = a - (b - c)", "x = -a ^ -b ^ c", "x = (-a) ^ b", "x = not a == b",
			 "x = not (a == b)", "x = #a + ~b - -c", "x = a < b == (c >= d) ~= (e <= f) == g > h", "x = a // b / c % d >> e",
			 "x = 2 ^ - 3 * 4", "x = (...)", "x = a and b or c", "x = a and (b or c)", "x = - - a", "x = - -1", "x = ~~1",
			 "while a do if b then break end end", "repeat local x = f() until x", "for i = 1, 10 do end",
			 "for i = 1, 10, 2 do g(i) end", "for k, v, w in pairs(t) do g(k) end", "do local x end",
			 "if a then elseif b then f() elseif c then else g() end", "if a then else end", "if a then break_ = 1 end",
			 "goto done; do goto done end ::done::", "::a:: ::b:: ; goto a", "do ::x:: goto x end", "goto_ = 1",
			 "return function() return function() return x end end", "x = function(a) return a end", "x = a.b.c[d.e][1]",
			 "local s <close> = f(); return s", "x = 1 local y = 2 function z() end return x"})
		report(text, disagreement(lua, text));
}

ENGINE_TEST(numbers_are_worth_what_lua_says)
{
	Lua lua;
	for (const char* number : {"0", "3", "3.", ".5", "3.25", "3e2", "3E+2", "3e-2", "0xA", "0Xa.8p1", "0x.8P-3", "0xffffffffffffffff",
			 "0x1ffffffffffffffff", "9223372036854775807", "9223372036854775808", "123456789012345678901234567890", "1e999", "1e-999",
			 "4.9e-324", "0x1p-1074", "0.1", "08", "0xep1", "0xe+1", "3-2", "0x1.p1", "00000000000000000000000000000000009"})
		report(number, disagreement(lua, "x = " + std::string(number)));
	for (const char* number : {"0x", "1e", "1e+", "0xp1", "0x.", "3x", "3_", "1..2", "3..2", "0x1g", "1.2.3", "0b1", "1p4", "1ee2", "1f", "1n"})
		report(number, wrongly_read(lua, "x = " + std::string(number)));

	const Parsed whole = parse("return 0xffffffffffffffff");
	ENGINE_REQUIRE(whole);
	const Expr wrapped = first_value(*whole.tree);
	ENGINE_CHECK(wrapped.kind == ExprKind::Integer);
	ENGINE_CHECK_EQ(wrapped.integer, std::int64_t{-1});
	const Parsed large = parse("return 9223372036854775808");
	ENGINE_REQUIRE(large);
	const Expr rounded = first_value(*large.tree);
	ENGINE_CHECK(rounded.kind == ExprKind::Number);
	ENGINE_CHECK_EQ(rounded.number, 9223372036854775808.0);
}

// Lua allows for a program whose numbers are written 0,5. The locale is the process's: each case has a process of its own
// under CTest, and it is put back for a run of all of them.
ENGINE_TEST(numbers_do_not_depend_on_the_locale)
{
	const char* set = nullptr;
	for (const char* name : {"de-DE", "de_DE.UTF-8", "fr-FR", "fr_FR.UTF-8"})
		if (!set) set = std::setlocale(LC_NUMERIC, name);
	if (!set || std::string_view(std::localeconv()->decimal_point) != ",") {
		std::setlocale(LC_NUMERIC, "C");
		std::printf("not run: no locale with a decimal comma is installed\n");
		return;
	}
	Lua lua;
	struct Case {
		const char* text;
		double value;
	};
	for (const Case good : {Case{"return 0.5", 0.5}, Case{"return .25", 0.25}, Case{"return 3.", 3.0}, Case{"return 0x.8p1", 1.0}, Case{"return 1e2", 100.0}}) {
		ENGINE_CHECK(lua.compile(good.text));
		const Parsed parsed = parse(good.text);
		if (!parsed) report(good.text, parsed.problem.message());
		else ENGINE_CHECK_EQ(first_value(*parsed.tree).number, good.value);
	}
	report("two points", wrongly_read(lua, "return 1.2.3"));
	const Parsed two = parse("return 0,5"); // Still two values.
	const bool two_values = two && two.tree->all((*two.tree)[two.tree->all((*two.tree)[two.tree->main()].statements)[0]].values).size() == 2;
	ENGINE_CHECK(two_values);
	std::setlocale(LC_NUMERIC, "C");
}

ENGINE_TEST(strings_hold_the_bytes_lua_makes)
{
	Lua lua;
	for (const char* string : {R"('a\nb\t\\\'\"\a\b\f\r\v')", R"("\65\066\1a\255\0")", R"("\x41\xfF")", R"("\u{41}\u{7f}\u{80}\u{7ff}\u{800}")",
			 R"("\u{ffff}\u{10000}\u{1fffff}\u{200000}\u{3ffffff}\u{4000000}\u{7fffffff}\u{0000000041}")", "'a\\\nb'", "'a\\\r\nb'",
			 "'a\\z  \n\r\n  \t b'", "'a\\z'", "[[a]]", "[[\na]]", "[[\r\na\rb\n\rc\n\n]]", "[==[ ]] ]=] ]===] ]] ]==]", "[=[]]=]", "[==[]=]==]",
			 "[[\\n]]", "'\xff\x80'", "'\"'"})
		report(string, disagreement(lua, "x = " + std::string(string)));
	for (const char* string : {R"("\256")", R"("\x4")", R"("\xg1")", R"("\u{}")", R"("\u{80000000}")", R"("\u41")", R"("\u{41")",
			 R"("\q")", "'a\nb'", "'a", "'a\\", "'a\\z", "[[a", "[=[a]]", "[=a", "[==", "'\\u{", "'\\12"})
		report(string, wrongly_read(lua, "x = " + std::string(string)));
	// A zero byte is a byte like any other inside a string or a comment, and nothing Lua knows outside.
	using namespace std::string_view_literals;
	report("zero bytes", disagreement(lua, "x = 'a\0b' -- \0 c\ny = [[\0]] --[[ \0 ]] z = 1"sv));
	report("a zero byte at the end", wrongly_read(lua, "x = 1\0"sv));

	const std::string text = "return 'a\\0b\\u{20AC}'";
	const Parsed parsed = parse(text);
	ENGINE_REQUIRE(parsed);
	const std::string value(parsed.tree->string(first_value(*parsed.tree)));
	ENGINE_CHECK(value == std::string("a\0b\xe2\x82\xac", 6));
}

ENGINE_TEST(places_are_the_line_and_the_byte_of_the_line)
{
	// Lines end in \n, \r\n, \r and \n\r, and lines inside a long string count.
	const std::string text = "local a = 1\n\tlocal b = [[\r\nx\r]] .. a.field\n\rprint(a:m(b),\n  -c)";
	const Parsed parsed = parse(text);
	ENGINE_REQUIRE(parsed);
	const SyntaxTree& tree = *parsed.tree;
	const auto place = [&](Span span) { return tree.place(span.begin); };
	const auto statements = tree.all(tree[tree.main()].statements);
	ENGINE_REQUIRE(statements.size() == 3);
	ENGINE_CHECK_EQ(tree.line_count(), std::size_t{6});

	const Stmt& second = tree[statements[1]];
	ENGINE_CHECK((place(second.span) == Place{2, 2}));
	ENGINE_CHECK((place(tree.all(second.names)[0].name) == Place{2, 8}));
	const Expr& joined = tree[tree.all(second.values)[0]];
	ENGINE_CHECK((place(joined.span) == Place{2, 12}));
	ENGINE_CHECK((place(joined.token) == Place{4, 4}));
	ENGINE_CHECK((place(tree[joined.right].token) == Place{4, 9}));

	const Expr& call = tree[tree.all(tree[statements[2]].values)[0]];
	const auto arguments = tree.all(call.arguments);
	ENGINE_REQUIRE(arguments.size() == 2);
	ENGINE_CHECK((place(call.span) == Place{5, 1}));
	ENGINE_CHECK((place(tree[arguments[0]].token) == Place{5, 9}));
	ENGINE_CHECK(std::string(tree.source(tree[arguments[0]].span)) == "a:m(b)");
	ENGINE_CHECK((place(tree[arguments[1]].token) == Place{6, 3}));
	ENGINE_CHECK((tree.place(static_cast<std::uint32_t>(text.size())) == Place{6, 6}));
	ENGINE_CHECK((parse("").tree->place(0) == Place{1, 1}));
}

ENGINE_TEST(comments_are_kept_with_their_places)
{
	const Parsed parsed = parse("---@diagnostic disable-next-line: code\r\nlocal x --[==[ long\n]] ]==] = 1 --[ short\n--");
	ENGINE_REQUIRE(parsed);
	const SyntaxTree& tree = *parsed.tree;
	const auto comments = tree.comments();
	ENGINE_REQUIRE(comments.size() == 4);
	ENGINE_CHECK_EQ(std::string(tree.source(comments[0].text)), std::string("-@diagnostic disable-next-line: code"));
	ENGINE_CHECK((tree.place(comments[0].span.begin) == Place{1, 1}));
	ENGINE_CHECK(comments[1].long_form);
	ENGINE_CHECK_EQ(std::string(tree.source(comments[1].text)), std::string(" long\n]] "));
	ENGINE_CHECK_EQ(std::string(tree.source(comments[1].span)), std::string("--[==[ long\n]] ]==]"));
	ENGINE_CHECK((tree.place(comments[1].span.begin) == Place{2, 9}));
	ENGINE_CHECK(!comments[2].long_form);
	ENGINE_CHECK_EQ(std::string(tree.source(comments[2].text)), std::string("[ short"));
	ENGINE_CHECK_EQ(std::string(tree.source(comments[3].text)), std::string());
}

ENGINE_TEST(a_tree_does_not_need_the_text_it_was_made_from)
{
	SyntaxTree tree;
	{
		std::string text = "return s";
		Parsed parsed = parse(text);
		ENGINE_REQUIRE(parsed);
		text.assign(text.size(), '#');
		tree = std::move(*parsed.tree); // A text this short lies inside the std::string, which moves.
	}
	const SyntaxTree copy = tree;
	ENGINE_CHECK_EQ(std::string(copy.source(first_value(copy).token)), std::string("s"));
}

// ---- What cannot be read ----

ENGINE_TEST(what_is_not_lua_is_not_analysed_and_says_where)
{
	struct Case {
		const char* text;
		Place place;
		const char* part;
	};
	for (const Case& bad : {
			 Case{"local x = ", {1, 11}, "an expression expected, the text ends"},
			 Case{"x = 1\nif x then\n  y = 2\n", {4, 1}, "'end' for what line 2 opens"},
			 Case{"x = = 1", {1, 5}, "not '='"},
			 Case{"\n  f() = 1", {2, 3}, "cannot be assigned to"},
			 Case{"x = 'abc\n", {1, 5}, "unfinished string"},
			 Case{"x\ny", {2, 1}, "a statement expected"},
			 Case{"local x <weak> = 1", {1, 10}, "unknown attribute"},
			 Case{"return 1 x = 2", {1, 10}, "the end of the script"},
			 Case{"x = 3y", {1, 5}, "malformed number"},
			 Case{"x = [=a", {1, 5}, "opening bracket is not complete"},
			 Case{"#!/usr/bin/lua", {1, 1}, "an expression expected"},
			 Case{"\xEF\xBB\xBFx = 1", {1, 1}, "an expression expected, not '<\\239>'"},
			 Case{"x = 1 [[a\n\tb]]", {1, 7}, "not '[[a<\\10><\\9>b]]'"}}) {
		const Parsed parsed = parse(bad.text);
		ENGINE_CHECK(!parsed);
		ENGINE_CHECK(parsed.problem.reason == NotAnalysed::Reason::NotUnderstood);
		const std::string message = parsed.problem.message();
		if (!(parsed.problem.place == bad.place) || !contains(message, bad.part) || !message.starts_with("not analysed: ") || !printable(message))
			report(bad.text, message);
	}
	// However long a token is, a message is short.
	const Parsed long_name = parse("x = 1 1" + std::string(5000, '0'));
	ENGINE_CHECK(!long_name);
	ENGINE_CHECK(long_name.problem.message().size() < 200);
	const Parsed long_string = parse("x = 1 '" + repeat("\xE2\x82\xAC", 5000) + "'");
	ENGINE_CHECK(!long_string);
	ENGINE_CHECK(long_string.problem.message().size() < 200);
	ENGINE_CHECK(printable(long_string.problem.message()));
}

ENGINE_TEST(forms_lua_refuses_are_refused)
{
	Lua lua;
	for (const char* text : {"function f(..., a) end", "function f(..., ...) end", "function f(a,) end", "function f(1) end", "function a:b.c() end",
			 "function a[1]() end", "function (a) end", "local function a.b() end", "local a.b = 1", "local a <const = 1", "local 'a'", "x = function f() end",
			 "x = {a b}", "x = {,}", "x = {[1]}", "x = {[a = 1]}", "for 1 = 1, 2 do end", "for i = 1 do end", "for i = 1, 2, 3, 4 do end",
			 "for a.b in x do end", "for i, j = 1, 2 do end", "for i in x end", "goto 1", "goto", "::a:", "if x end", "if x then else else end",
			 "if x then else elseif y then end", "while x end", "repeat end", "do until x", "f() = 1", "(a) = 1", "a, f() = 1", "a = ", "a.1 = 2", "a + 1", "a:b", "x = a:b",
			 "x = a:b.c", "a.b:c.d()", "'x':rep(3)", "x = 'x'.y", "{}", "x = (a", "x = (a, b)", "x = ()", "f(a", "f(a,)", "x = a[1", "x = a[]", "x = not", "x = 1 +",
			 "x = + 1", "x = a b", "return return", "return 1; ;", "return 1,", "break 1", "end", "x = 1 = 2", "x = a.end", "and = 1", "x = !a", "x = a != b", "x += 1"}) {
		ENGINE_CHECK(!lua.compile(text));
		const Parsed parsed = parse(text);
		if (parsed) report(text, "read, though Lua refuses it");
	}
}

ENGINE_TEST(text_over_the_size_limit_is_not_analysed)
{
	const std::string at_limit(256 * 1024, ' ');
	ENGINE_CHECK(parse(at_limit));
	const Parsed over = parse(at_limit + " ");
	ENGINE_CHECK(!over);
	ENGINE_CHECK(over.problem.reason == NotAnalysed::Reason::TooLarge);
	const std::string message = over.problem.message();
	ENGINE_CHECK_EQ(message, std::string("not analysed: too large (262145 bytes, at most 262144)"));
}

// ---- Depth, size and cut-off text ----

ENGINE_TEST(what_lua_nests_is_read_and_deeper_is_not_analysed)
{
	Lua lua;
	for (const Nesting& nesting : nestings) {
		// The deepest Lua accepts.
		std::size_t good = 1, bad = 1000;
		while (bad - good > 1) {
			const std::size_t middle = (good + bad) / 2;
			(lua.compile(nesting.text(middle)) ? good : bad) = middle;
		}
		report(nesting.name, disagreement(lua, nesting.text(good)));
		if (good < 40 || good >= 200) report(nesting.name, "Lua reads " + std::to_string(good) + " levels");
		for (const std::size_t times : {std::size_t{1000}, std::size_t{100'000}}) {
			for (const std::string& text : {nesting.text(times), nesting.before + repeat(nesting.open, times)}) {
				const Parsed deep = parse(text, any_size);
				if (deep) report(nesting.name, "read at " + std::to_string(times));
				else if (deep.problem.reason != NotAnalysed::Reason::TooDeep) report(nesting.name, deep.problem.message());
			}
		}
	}
	ENGINE_CHECK_EQ(parse(repeat("do ", 300)).problem.message(),
		std::string("not analysed: nested too deeply at line 1, column 601"));
}

// Lua reads these in a loop, so it accepts any length; as a tree they are as high as they are long.
ENGINE_TEST(a_chain_too_long_to_walk_is_not_analysed)
{
	Lua lua;
	struct Chain {
		const char* before;
		const char* part;
	};
	for (const Chain chain : {Chain{"x=1", "+1"}, Chain{"x=a", ".b"}, Chain{"x=a", "[1]"}, Chain{"f", "()"}, Chain{"f", ":m()"}, Chain{"x=a", " and a"}}) {
		const std::string readable = chain.before + repeat(chain.part, 400);
		report(readable.substr(0, 20), disagreement(lua, readable));
		const std::string endless = chain.before + repeat(chain.part, 200'000);
		const Parsed parsed = parse(endless, any_size);
		ENGINE_CHECK(!parsed);
		ENGINE_CHECK(parsed.problem.reason == NotAnalysed::Reason::TooDeep);
	}
	// Nesting and what follows each level add up: three a level here, so a tree too high before Lua's own limit is reached.
	const Nesting suffixes{"", "x=", "f(", "", ").a.b", ""};
	report("160 levels", disagreement(lua, suffixes.text(160)));
	ENGINE_CHECK(lua.compile(suffixes.text(180)));
	const Parsed high = parse(suffixes.text(180));
	ENGINE_CHECK(!high);
	ENGINE_CHECK(high.problem.reason == NotAnalysed::Reason::TooDeep);
	// Long, but not high.
	for (const std::string& text : {repeat("f() ", 20'000), "x={" + repeat("1,", 20'000) + "}", "if x then " + repeat("elseif x then ", 5'000) + "end",
			 repeat("local function f() end ", 150)})
		report(text.substr(0, 20), disagreement(lua, text));
}

ENGINE_TEST(a_megabyte_of_anything_ends)
{
	constexpr std::size_t megabyte = 1 << 20;
	const ParseLimits limits{megabyte};
	int read = 0;
	for (const char* part : {" ", "\n", "\r", "a", "a ", "a=1\n", "a.", "a,", "a=", "f() ", "f(", "f{", "1", "1 ", "1.", "0x", "x=1e", "'", "\"", "'a' ", "\\", "'\\", "\\z",
			 "[", "[[", "[=", "[=[", "]", "]]", "]=", "--", "--[[", "--[=[", "--\n", "-", "- ", "(", ")", "{", "}", "{{},", "x={", ",", ";", "::", "::a::", "goto a ",
			 "do ", "end ", "do end ", "if a then ", "else ", "function ", "function f() ", "local a ", "return ", "return\n", "not ", "a or ", "..", "...", "\xff",
			 "\xef\xbb\xbf", "local function f() end ", "for i in x do end ", "x={a=1,[2]=3;4} "}) {
		const std::string text = repeat(part, megabyte / std::strlen(part));
		const Parsed parsed = parse(text, limits);
		if (parsed) ++read;
		else ENGINE_CHECK(!parsed.problem.message().empty());
	}
	ENGINE_CHECK(read >= 10);
	// The same inside one long token, closed and not.
	for (const char* part : {"]", "=", "]=", "]=]", "\n", "\r\n", "a"}) {
		const std::string body = repeat(part, (megabyte - 100) / std::strlen(part));
		ENGINE_CHECK(parse("x = [==[" + body + "]==]", limits));
		ENGINE_CHECK(parse("--[==[" + body + "]==]", limits));
		ENGINE_CHECK(!parse("x = [==[" + body, limits));
	}
	// One number and one string of a megabyte.
	ENGINE_CHECK(parse("x = " + std::string(megabyte - 10, '9'), limits));
	ENGINE_CHECK(parse("x = '" + std::string(megabyte - 10, 'b') + "'", limits));
	ENGINE_CHECK(parse("x = '" + repeat("\\z ", megabyte / 3 - 10) + "'", limits));
	// A script of ordinary code.
	std::string code;
	const std::string part = read_file(source_dir / "Samples/PhysicsShooter/Assets/Scripts/Gate.lua");
	const auto last = part.rfind("return");
	ENGINE_REQUIRE(last != std::string::npos);
	while (code.size() + part.size() + 8 < megabyte) code += "do " + part.substr(0, last) + " end ";
	ENGINE_CHECK(code.size() > megabyte - 4096);
	Lua lua;
	report("a megabyte of Gate.lua", disagreement(lua, code));
}

ENGINE_TEST(text_cut_off_anywhere_is_read_as_lua_reads_it)
{
	Lua lua;
	std::vector<std::string> texts{
		"local a <const> = 0x1.8p1 -- c\n--[=[ x ]=] ::l:: a.b, c[1] = 'q\\x41\\u{20ac}\\z  \n\\065', [==[\n]=]]==]\r\n"
		"repeat local f = function(x, ...) return ... end until not x:m{1; y = 2, [3] = 4} goto l"};
	for (const fs::path& file : shipped_scripts())
		if (file.filename() != "engine.lua") texts.push_back(read_file(file));
	for (const std::string& text : texts) {
		for (std::size_t size = 0; size <= text.size(); ++size) {
			const std::string problem = compare(lua, std::string_view(text).substr(0, size));
			if (problem.empty()) continue;
			report(text.substr(size < 40 ? 0 : size - 40, std::min<std::size_t>(size, 40)), problem);
			break;
		}
	}
}

// Scripts with words taken out, doubled, exchanged and replaced, always the same ones: most are not Lua any more, some are.
ENGINE_TEST(damaged_scripts_are_read_as_lua_reads_them)
{
	Lua lua;
	std::vector<std::string> texts;
	for (const fs::path& file : shipped_scripts())
		if (file.filename() != "engine.lua") texts.push_back(read_file(file));
	const std::vector<std::string> words{"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in", "local", "nil", "not",
		"or", "repeat", "return", "then", "true", "until", "while", "+", "-", "*", "/", "//", "%", "^", "#", "&", "~", "|", "<<", ">>", "==", "~=", "<=", ">=",
		"<", ">", "=", "(", ")", "{", "}", "[", "]", "::", ";", ":", ",", ".", "..", "...", "x", "1", "2.5", "'s'", "\"", "[[", "]]", "--", "\n", "\\", "\xc3"};
	std::mt19937 random(20260101); // std::mt19937 gives the same numbers everywhere; the distributions do not.
	const auto below = [&](std::size_t count) { return static_cast<std::size_t>(random()) % count; };
	int accepted = 0;
	for (int round = 0; round < 6000; ++round) {
		// Pieces: runs of letters and digits, or single characters.
		const std::string& text = texts[below(texts.size())];
		std::vector<std::string> pieces;
		for (const char c : text) {
			const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
			const char before = pieces.empty() ? ' ' : pieces.back().back();
			const bool after_word = (before >= 'a' && before <= 'z') || (before >= 'A' && before <= 'Z') || (before >= '0' && before <= '9') || before == '_';
			if (word && after_word) pieces.back() += c;
			else pieces.emplace_back(1, c);
		}
		for (std::size_t changes = 1 + below(3); changes > 0; --changes) {
			const std::size_t at = below(pieces.size());
			switch (below(4)) {
			case 0: pieces[at].clear(); break;
			case 1: pieces[at] += " " + pieces[at]; break;
			case 2: std::swap(pieces[at], pieces[below(pieces.size())]); break;
			default: pieces[at] = " " + words[below(words.size())] + " "; break;
			}
		}
		std::string damaged;
		for (const std::string& piece : pieces) damaged += piece;
		if (lua.compile(damaged)) ++accepted;
		if (const std::string problem = compare(lua, damaged); !problem.empty()) {
			report("round " + std::to_string(round), problem + "\n" + damaged);
			break;
		}
	}
	std::printf("%d of 6000 damaged scripts are still Lua\n", accepted);
	ENGINE_CHECK(accepted > 300 && accepted < 5700);
}

// Any words in any order, which reaches places no script does.
ENGINE_TEST(random_words_are_read_as_lua_reads_them)
{
	Lua lua;
	const std::vector<std::string> words{"a", "b", "1", "'s'", "nil", "...", "(", ")", "(", ")", "{", "}", "[", "]", "=", "=", ",", ".", ":", ";", "+", "-", "..", "^",
		"not", "and", "#", "==", "function", "end", "end", "do", "if", "then", "else", "local", "return", "f()", "f", "::l::", "goto l", "break", "for", "in",
		"while", "repeat", "until", "<const>", "[[x]]", "--[[y]]", "function f()"};
	std::mt19937 random(7);
	int accepted = 0;
	for (int round = 0; round < 200'000; ++round) {
		std::string text;
		for (std::size_t count = 1 + random() % 8; count > 0; --count) text += words[random() % words.size()] + " ";
		if (lua.compile(text)) ++accepted;
		if (const std::string problem = compare(lua, text); !problem.empty()) {
			report(text, problem);
			break;
		}
	}
	std::printf("%d of 200000 random texts are Lua\n", accepted);
	ENGINE_CHECK(accepted > 1000);
}

#ifdef _WIN32
// The editor will ask on its main thread, which has 1 MB: half of that is enough for the parser at the depth limit, for
// every shape here. (The worst of them, f{f{f{..., needs 320 KB: docs/evidence/m13-check.)
ENGINE_TEST(the_deepest_text_fits_half_the_editors_stack)
{
	const auto run = [](void* read) -> unsigned {
		for (const Nesting& nesting : nestings) {
			if (parse(nesting.text(60), any_size)) ++*static_cast<int*>(read);
			static_cast<void>(parse(nesting.text(100'000), any_size));
		}
		return 0;
	};
	int read = 0;
	const auto thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 512 * 1024, run, &read, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
	ENGINE_REQUIRE(thread != nullptr);
	WaitForSingleObject(thread, INFINITE);
	CloseHandle(thread);
	ENGINE_CHECK_EQ(read, static_cast<int>(std::size(nestings)));
}
#endif
