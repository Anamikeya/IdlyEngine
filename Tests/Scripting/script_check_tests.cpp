// The script checker's parser (Milestone 13, slice 2a) against Lua's own compiler, which is the judge: what Lua accepts
// has a tree, and the tree, written out as Lua again, compiles to the same code. Below that the rules (slice 2b): no
// finding on any correct script there is, and each mistake at its line and column.
#include "engine/test/test.h"

#include <engine/scripting/api_model.h>
#include <engine/scripting/lua_syntax.h>
#include <engine/scripting/script_check.h>

#include <lua.h>
#include <lauxlib.h>
#include <ldebug.h>
#include <lobject.h>
#include <lopcodes.h>
#include <lstate.h>
#include <lvm.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <set>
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

// ---- The rules (slice 2b) ----

namespace {

using engine::scripting::check::check_script;
using engine::scripting::check::Checked;
using engine::scripting::check::Finding;
using engine::scripting::check::NameList;
using engine::scripting::check::ProjectNames;
using engine::scripting::check::Severity;

std::string written(const Finding& finding)
{
	return std::to_string(finding.line) + ":" + std::to_string(finding.column) + " " + finding.code;
}
std::string written(const std::vector<Finding>& findings)
{
	std::string text;
	for (const Finding& finding : findings) text += (text.empty() ? "" : ", ") + written(finding);
	return text;
}
// Everything there is to say about a script that should give nothing.
void expect_nothing(const std::string& name, const std::string& text)
{
	const Checked checked = check_script(text);
	report(name, checked.not_analysed);
	for (const Finding& finding : checked.findings) report(name, written(finding) + ": " + finding.message);
}

std::string line_of(const std::string& text, int line)
{
	std::size_t from = 0;
	for (int i = 1; i < line; ++i) from = text.find('\n', from) + 1;
	std::string made = text.substr(from, text.find('\n', from) - from);
	made.erase(0, made.find_first_not_of(" \t"));
	return made;
}

// The texts in a C++ file, those written side by side as one: what a test gives a runtime as a script is one of them.
struct Literal {
	int line = 1;
	std::string text;
	bool piece = false; // Added to something else with +, so not all of it.
};
std::vector<Literal> literals_of(const std::string& code)
{
	std::vector<Literal> found;
	int line = 1;
	char before = 0; // The last character of the code that is no space.
	bool joined = false; // Nothing but space since the last literal.
	const auto put = [&](std::string text, int at) {
		if (joined) found.back().text += text;
		else found.push_back({at, std::move(text), before == '+'});
		joined = true;
		before = '"';
	};
	const auto escaped = [](char c) { return c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == '0' ? '\0' : c; };
	for (std::size_t i = 0; i < code.size(); ++i) {
		const char c = code[i];
		if (c == '\n') ++line;
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
		if (code.compare(i, 2, "//") == 0) {
			i = std::min(code.find('\n', i), code.size()) - 1;
			continue;
		}
		if (code.compare(i, 2, "/*") == 0) {
			const std::size_t end = std::min(code.find("*/", i), code.size() - 2);
			line += static_cast<int>(std::count(code.begin() + static_cast<std::ptrdiff_t>(i), code.begin() + static_cast<std::ptrdiff_t>(end), '\n'));
			i = end + 1;
			continue;
		}
		const int at = line;
		if (code.compare(i, 2, "R\"") == 0) {
			const std::size_t open = code.find('(', i);
			const std::string close = ")" + code.substr(i + 2, open - i - 2) + "\"";
			const std::size_t end = code.find(close, open);
			std::string text = code.substr(open + 1, end - open - 1);
			line += static_cast<int>(std::count(text.begin(), text.end(), '\n'));
			i = end + close.size() - 1;
			put(std::move(text), at);
			continue;
		}
		if (c == '"') {
			std::string text;
			for (++i; i < code.size() && code[i] != '"'; ++i) text += code[i] == '\\' ? escaped(code[++i]) : code[i];
			put(std::move(text), at);
			continue;
		}
		if (c == '+' && joined) found.back().piece = true;
		joined = false;
		// A character, not the ' of 1'000.
		if (c == '\'' && !(before >= '0' && before <= '9')) {
			for (++i; i < code.size() && code[i] != '\''; ++i)
				if (code[i] == '\\') ++i;
		}
		before = c;
	}
	return found;
}
bool like_a_script(const std::string& text)
{
	return contains(text, "return") && (contains(text, "function") || contains(text, "local ") || contains(text, "{"));
}

// A script of about so many bytes: the shipped ones after another, each in a function of its own.
std::string long_script(std::size_t size)
{
	std::string text;
	for (;;) {
		for (const fs::path& file : shipped_scripts()) {
			if (file.filename() == "engine.lua") continue;
			const std::string part = "do local function script()\n" + read_file(file) + "\nend end\n";
			if (text.size() + part.size() > size) return text;
			text += part;
		}
	}
}

} // namespace

// Set 1 of the plan: what the repository ships, and what the editor puts into a new script.
ENGINE_TEST(shipped_scripts_have_no_findings)
{
	const auto files = shipped_scripts();
	ENGINE_CHECK(files.size() >= 8);
	for (const fs::path& file : files) expect_nothing(file.string(), read_file(file));
	const std::string editor = read_file(source_dir / "Engine/Editor/src/EditorSession.cpp");
	int found = 0;
	for (const Literal& literal : literals_of(editor)) {
		if (!literal.text.starts_with("-- Runs on every entity whose Script component names this script")) continue;
		++found;
		expect_nothing("the new script", literal.text);
	}
	ENGINE_CHECK_EQ(found, 1);
}

// Set 2: the scripts agents wrote for the evidence of earlier milestones.
ENGINE_TEST(evidence_scripts_have_no_findings)
{
	const auto files = lua_files(source_dir / "docs/evidence");
	ENGINE_CHECK(files.size() >= 4);
	for (const fs::path& file : files) expect_nothing(file.string(), read_file(file));
}

// Set 2, the rest: every script inside a test, with the findings it should have. Each is a mistake its test makes on
// purpose, or a true one.
ENGINE_TEST(scripts_inside_tests_have_the_findings_written_here)
{
	struct Expected {
		const char* file;
		const char* line; // Of the script.
		const char* finding;
		const char* why;
	};
	constexpr Expected expected[] = {
		{"script_runtime_tests.cpp", "self.frozen = not pcall(function() self.offset.x = 5 end)", "read-only-field", "The test: a Vec3 cannot be changed."},
		{"script_runtime_tests.cpp", "function S:tick(dt, step) if step then self.step() end end", "unset-field",
			"True: nothing sets self.step. The test never gets there: the engine gives tick no second argument."},
		{"script_world_tests.cpp", "found[#found + 1] = try(function() e:set_param(\"speed\", \"fast\") end)", "param-type-mismatch",
			"The test: a parameter is a number or a boolean."},
		// Slice 2c's tests of who shows the findings plant the mistakes they look for.
		{"editor_script_tests.cpp", "engine.gmae.win()", "undefined-field", "The test: found as it is typed."},
		{"editor_script_tests.cpp", "print(coutn)", "undefined-global", "The test: a script that nothing runs."},
		{"editor_script_tests.cpp", "return { f = function() return coutn end }", "undefined-global", "The test: a module's mistake."},
		{"editor_script_tests.cpp", "print(self.nothing, m)", "unset-field", "The test: a hint alone."},
		{"editor_remote_tests.cpp", "engine.gmae.win()", "undefined-field", "The test: found over MCP."},
		{"editor_remote_tests.cpp", "print(self.nothing)", "unset-field", "The test: a hint over MCP."},
		{"package_tests.cpp", "engine.gmae.win()", "undefined-field", "The test: found in a package."},
		{"editor_limits_tests.cpp", "engine.gmae.win()", "undefined-field", "The test: shown by the hidden editor and by --package."},
	};
	// Plain Lua, without the engine's names: the parser's tests and this file's own mistakes, sol2's, the fibers'.
	const std::set<std::string> not_the_engines{"script_check_tests.cpp", "lua_smoke_tests.cpp", "fiber_trial_tests.cpp"};
	std::vector<int> seen(std::size(expected));
	int scripts = 0, pieces = 0, refused = 0;
	for (const auto& entry : fs::recursive_directory_iterator(source_dir / "Tests")) {
		const std::string file = entry.path().filename().string();
		if ((entry.path().extension() != ".cpp" && entry.path().extension() != ".h") || not_the_engines.contains(file)) continue;
		std::string header; // script_benchmark.cpp adds each script's functions to it.
		for (const Literal& literal : literals_of(read_file(entry.path()))) {
			if (literal.text.starts_with("local S = { properties = { a = Vec3(0, 0, 0)")) header = literal.text;
			if (!like_a_script(literal.text)) continue;
			std::string text = literal.text;
			if (literal.piece) {
				++pieces;
				if (header.empty() || !text.starts_with("function S:")) continue;
				text = header + text;
			}
			const std::string place = file + "(" + std::to_string(literal.line) + ")";
			const Checked checked = check_script(text);
			// Scripts that do not compile are what some tests are about; other texts only look like one.
			if (!checked.not_analysed.empty()) {
				++refused;
				continue;
			}
			++scripts;
			for (const Finding& finding : checked.findings) {
				const auto known = std::find_if(std::begin(expected), std::end(expected), [&](const Expected& e) {
					return file == e.file && finding.code == e.finding && contains(line_of(text, finding.line), e.line);
				});
				if (known == std::end(expected)) report(place, written(finding) + ": " + finding.message);
				else ++seen[static_cast<std::size_t>(known - std::begin(expected))];
			}
		}
	}
	for (std::size_t i = 0; i < seen.size(); ++i)
		if (seen[i] != 1) report(expected[i].line, "found " + std::to_string(seen[i]) + " times");
	std::printf("%d scripts checked, %d texts are no Lua, %d pieces of a longer text\n", scripts, refused, pieces);
	ENGINE_CHECK(scripts > 130);
}

// Set 3: correct code of the kinds that mislead a checker. script_stub_tests runs these scripts.
ENGINE_TEST(unusual_but_correct_scripts_have_no_findings)
{
	const auto files = lua_files(source_dir / "Tests/Scripting/unusual");
	ENGINE_CHECK(files.size() >= 17);
	for (const fs::path& file : files) expect_nothing(file.filename().string(), read_file(file));
}

// One mistake in each script, found where it is and nowhere else, with what to write instead.
ENGINE_TEST(each_mistake_is_found_at_its_line_and_column)
{
	struct Mistake {
		const char* body; // Of start(), from line 3 on; or, starting with "local", a whole script.
		const char* finding;
		const char* suggestion;
	};
	constexpr Mistake mistakes[] = {
		// A name that is not there.
		{"engine.gmae.win()", "3:8 undefined-field", "game"},
		{"  engine.game.wn()", "3:15 undefined-field", "win"},
		{"local g = engine.game\ng.anounce('hi')", "4:3 undefined-field", "announce"},
		{"local g <const>, h = engine.game, 1\ng.anounce('hi' .. h)", "4:3 undefined-field", "announce"},
		{"engine['gmae'].win()", "3:8 undefined-field", "game"},
		{"engine.load_scene('x')", "3:8 undefined-field", "engine.game.load_scene"},
		{"engine.sound.play('x')", "3:8 undefined-field", ""},
		{"log.wran('x')", "3:5 undefined-field", "warn"},
		{"self.entity.postion = Vec3()", "3:13 undefined-field", "position"},
		{"self.v = self.entity.worldPosition", "3:22 undefined-field", "world_position"},
		{"local e = self.entity\nlocal p = e.position\nself.v = p.lenght", "5:12 undefined-field", "length"},
		{"local e\ne = self.entity\nself.v = e.nmae", "5:12 undefined-field", "name"},
		{"local p = Vec3()\nself.v = (2 * p - p / 2):lenght()", "4:26 undefined-field", "length"},
		{"local p = -Vec3()\nself.v = p:lenght()", "4:12 undefined-field", "length"},
		{"self.friend = engine.find('A')\nself.friend:ragdol()", "4:13 undefined-field", "ragdoll"},
		{"local hit = engine.raycast(Vec3(), Vec3())\nif hit then self.v = hit.entity.nmae end", "4:33 undefined-field", "name"},
		{"local hit = engine.raycast(Vec3(), Vec3())\nif hit then self.v = hit.postion end", "4:26 undefined-field", ""},
		{"for _, c in ipairs(self.entity:children()) do c:destory() end", "3:49 undefined-field", "destroy"},
		{"self.entity:children()[1]:destory()", "3:27 undefined-field", "destroy"},
		{"for _, t in pairs(engine.game.targets()) do t.vaild = 1 end", "3:47 undefined-field", "valid"},
		{"if self.entity.dynamc then return end", "3:16 undefined-field", "dynamic"},
		{"Quat.from_eular(1, 2, 3)", "3:6 undefined-field", "from_euler"},
		{"self.v = math.flor(2.5)", "3:15 undefined-field", "floor"},
		{"self.v = math.pow(2, 3)", "3:15 undefined-field", "x ^ y"},
		{"self.v = ('x'):uper()", "3:16 undefined-field", "upper"},
		{"self.v = engine.ticks().x", "3:25 undefined-field", ""},
		{"self.v = self.target.nmae", "3:22 undefined-field", "name"},
		{"local S = {}\nfunction S:on_hit(other, speed)\n  self.v = other.nmae\nend\nreturn S", "3:18 undefined-field", "name"},
		{"local S = {}\nfunction S:tick(dt)\n  self.v = dt.x\nend\nreturn S", "3:15 undefined-field", ""},
		{"local S = {}\nS.tick = function(self, dt)\n  self.v = dt.x\nend\nreturn S", "3:15 undefined-field", ""},
		{"return { tick = function(self, dt) self.v = self.entity.nmae end }", "1:57 undefined-field", "name"},
		{"local S = {}\nS.properties = { target = Entity() }\nfunction S:start() self.v = self.target.nmae end\nreturn S", "3:41 undefined-field", "name"},
		{"local S = {}\nS.__index = S\nfunction S:start() self.v = self.entity.nmae end\nreturn S", "3:41 undefined-field", "name"},
		{"local S = {}\nS.properties = {}\nfunction S:go() self.v = self.entity.nmae end\nreturn S", "3:38 undefined-field", "name"},
		{"self.friend = nil\nself.friend = self.entity\nself.v = self.friend.nmae", "5:22 undefined-field", "name"},
		{"local d = self.entity.dynamc\nif d then return end", "3:23 undefined-field", "dynamic"},
		{"require('/Game/Scripts/more')\nself.v = Vec3():lenght()", "4:17 undefined-field", "length"},
		// A global that nothing sets.
		{"print(coutn)", "3:7 undefined-global", ""},
		{"local count = 1\nprint(coutn, count)", "4:7 undefined-global", "count"},
		{"print(points)", "3:7 undefined-global", "self.points"},
		{"io.write('x')", "3:1 undefined-global", ""},
		{"dofile('x')", "3:1 undefined-global", "require"},
		{"self.v = unpack({})", "3:10 undefined-global", "table.unpack"},
		{"do local a = 1 self.v = a end\nself.v = a", "4:10 undefined-global", ""},
		{"later()\nlocal function later() end\nlater()", "3:1 undefined-global", ""},
		{"local S = {}\nfunction S.start() self.v = 1 end\nreturn S", "2:20 undefined-global", ""},
		// Fields that cannot be set, or not to that.
		{"local p = Vec3()\np.x = 5", "4:3 read-only-field", ""},
		{"self.entity.name = 'x'", "3:13 read-only-field", ""},
		{"self.entity.position = 5", "3:24 assign-type-mismatch", ""},
		{"self.entity.position = nil", "3:24 assign-type-mismatch", ""},
		{"self.v, self.entity.rotation = 1, Vec3()", "3:35 assign-type-mismatch", ""},
		// Arguments.
		{"engine.game.announce()", "3:13 missing-parameter", ""},
		{"Vec3(1, 2)", "3:1 missing-parameter", ""},
		{"self.entity:apply_impulse()", "3:13 missing-parameter", ""},
		{"engine.horde.damage(Vec3(), 2)", "3:14 missing-parameter", ""},
		{"engine.game.add_score(1, 'a', 3)", "3:31 redundant-parameter", ""},
		{"Vec3(1, 2, 3, 4)", "3:15 redundant-parameter", ""},
		{"engine.game.win(5)", "3:17 redundant-parameter", ""},
		{"engine.game.announce(5)", "3:22 param-type-mismatch", ""},
		{"engine.game.announce(engine.game.score())", "3:22 param-type-mismatch", ""},
		{"engine.game.announce(nil)", "3:22 param-type-mismatch", ""},
		{"engine.game.add_score(1.5)", "3:23 param-type-mismatch", "math.floor(1.5)"},
		{"engine.game.add_score(10 / 2)", "3:23 param-type-mismatch", "math.floor(10 / 2)"},
		{"self.entity:play('Walk', 'fast')", "3:26 param-type-mismatch", ""},
		{"engine.spawn(self.entity, self.entity)", "3:27 param-type-mismatch", ""},
		{"Vec3('1', 2, 3)", "3:6 param-type-mismatch", ""},
		{"Color(1, 1, 1, 'x')", "3:16 param-type-mismatch", ""},
		{"Entity.damage(self.entity, 'x')", "3:28 param-type-mismatch", ""},
		// `.` for `:` and the reverse.
		{"self.entity.destroy()", "3:13 method-call", "self.entity:destroy"},
		{"self.entity.play('Walk')", "3:13 method-call", "self.entity:play"},
		{"engine.game:win()", "3:13 method-call", "engine.game.win"},
		{"log:info('x')", "3:5 method-call", "log.info"},
		{"self.v = math:floor(1)", "3:15 method-call", "math.floor"},
		{"print(self.entity:name())", "3:19 method-call", "name"},
		{"self.open()\nend\nfunction S:open() self.is_open = true", "3:6 method-call", "self:open"},
		// Callbacks.
		{"end\nfunction S:on_triger_enter(other)", "4:12 near-callback", "on_trigger_enter"},
		{"end\nfunction S:onTriggerEnter(other)", "4:12 near-callback", "on_trigger_enter"},
		{"end\nfunction S:Tick(dt)", "4:12 near-callback", "tick"},
		{"end\nfunction S:tcik(dt)", "4:12 near-callback", "tick"},
		{"end\nS.on_hti = function(self) end\nfunction S:x()", "4:3 near-callback", "on_hit"},
		// Hints.
		{"self.count = 1\nprint(self.cuont)", "4:12 unset-field", "count"},
		{"self:opne()\nend\nfunction S:open()", "3:6 unset-field", "open"},
	};
	for (const Mistake& mistake : mistakes) {
		std::string text = mistake.body;
		if (!text.starts_with("local S = {}") && !text.starts_with("return"))
			text = "local S = { properties = { points = 5, target = Entity() } }\nfunction S:start()\n" + text + "\nend\nreturn S\n";
		const Checked checked = check_script(text);
		report(mistake.body, checked.not_analysed);
		const std::string found = written(checked.findings);
		if (found != mistake.finding) report(mistake.body, "found '" + found + "', not '" + mistake.finding + "'");
		for (const Finding& finding : checked.findings) {
			if (finding.suggestion != mistake.suggestion)
				report(mistake.body, "suggests '" + finding.suggestion + "', not '" + mistake.suggestion + "'");
			if (!printable(finding.message) || finding.message.empty()) report(mistake.body, "its message: " + finding.message);
			ENGINE_CHECK_EQ(finding.severity == Severity::Hint, finding.code == "unset-field");
			const auto& codes = engine::scripting::check::finding_codes;
			ENGINE_CHECK(std::find(std::begin(codes), std::end(codes), finding.code) != std::end(codes));
		}
	}
}

ENGINE_TEST(findings_say_what_is_wrong)
{
	const auto message = [](const std::string& body) {
		const Checked checked = check_script("local S = {}\nfunction S:start()\n" + body + "\nend\nreturn S\n");
		return checked.findings.size() == 1 ? checked.findings[0].message : std::to_string(checked.findings.size()) + " findings";
	};
	ENGINE_CHECK_EQ(message("engine.gmae.win()"), std::string("engine has no 'gmae'; did you mean 'game'?"));
	ENGINE_CHECK_EQ(message("print(self.entity.postion)"), std::string("an Entity has no 'postion'; did you mean 'position'?"));
	ENGINE_CHECK_EQ(message("Vec3().x = 1"), std::string("'x' of a Vec3 cannot be set: make a new Vec3 instead"));
	ENGINE_CHECK_EQ(message("self.entity.position = 5"), std::string("'position' of an Entity takes a Vec3, not a number"));
	ENGINE_CHECK_EQ(message("engine.game.announce()"), std::string("engine.game.announce needs 1 argument: 'message', a text, is missing"));
	ENGINE_CHECK_EQ(message("Vec3(1, 2)"), std::string("Vec3 takes (x, y, z) or nothing: 2 arguments are given"));
	ENGINE_CHECK_EQ(message("engine.game.win(5)"), std::string("engine.game.win takes no arguments: this one is ignored"));
	ENGINE_CHECK_EQ(message("Vec3(1, 2, 3, 4)"), std::string("Vec3 takes at most 3 arguments: this one is an error"));
	ENGINE_CHECK_EQ(message("engine.game.give_ammo(2.5)"),
		std::string("'rounds' of engine.game.give_ammo is a whole number, and 2.5 is a fraction (to Lua, 5.0 and 10 / 2 are too)"));
	ENGINE_CHECK_EQ(message("self.entity:play('Walk', 'fast')"), std::string("'blend' of Entity:play is a number, not a text; it is ignored, as if it were not given"));
	ENGINE_CHECK_EQ(message("Color(1, 1, 1, 'x')"), std::string("'a' of Color is a number, not a text"));
	ENGINE_CHECK_EQ(message("self.entity.destroy()"), std::string("Entity:destroy is called with ':', not '.'"));
	ENGINE_CHECK_EQ(message("os.exit()"), std::string("scripts have no 'os' (the sandbox)"));
	ENGINE_CHECK_EQ(message("do local a end print(a)"), std::string("'a' is not set anywhere in this script, so it is nil here; the local 'a' of line 3 ends before it"));
	// In the order of the text, whatever finds them first.
	ENGINE_CHECK_EQ(written(check_script("local S = {}\nfunction S:tcik() end\nfunction S:start() print(engine.gmae, coutn) end\nreturn S").findings),
		std::string("2:12 near-callback, 3:33 undefined-field, 3:39 undefined-global"));
	ENGINE_CHECK_EQ(message("print(self.other)"), std::string("self.other is read but never set in this script"));
}

// Beside each rule, the closest thing that it must not touch, because it is right or because it may be.
ENGINE_TEST(what_is_not_certain_is_not_a_finding)
{
	constexpr const char* bodies[] = {
		// Another script's functions and fields.
		"local e = engine.find('Door') if e and e.script then e.script:open(1, 2, 3) print(e.script.is_open) end",
		// Read above where it is set.
		"print(self.count) self.count = 1",
		// One of two things, and numbers before vectors.
		"local e = self.points > 1 and self.entity or { nmae = 1 } print(e.nmae)",
		"local v = 2 * Vec3() + Vec3() * 2 print(v.x)",
		"local e = engine.find('A') or self.entity e:destroy()",
		// Compared with nil, asked for.
		"if weather ~= nil then weather.stop() end",
		"if weather then weather.stop() end",
		"local w = weather or {} print(w)",
		"if engine.sound then engine.sound.play('x') end",
		"if engine.game.pause ~= nil then engine.game.pause() end",
		"if not self.done then print(1) end print(self.done)",
		"assert(weather).stop()",
		"if type(weather) == 'table' then weather.stop() end",
		// Written in some other way.
		"_G.weather = 1 print(weather)",
		"_G['weather'] = 1 print(weather)",
		"load('weather = 1')() print(weather)",
		"local g = _G g.weather = 1 print(weather)",
		"for k, v in pairs({ a = 1 }) do _G[k] = v end print(a)",
		"rawset(_G, 'weather', 1) print(weather)",
		"rawset(engine, 'sound', {}) print(engine.sound)",
		"rawset(self, 'sound', {}) print(self.sound)",
		"for k, v in pairs({ a = 1 }) do self[k] = v end print(self.a)",
		"local function set(t, k, v) t[k] = v end set(self, 'a', 1) print(self.a)",
		"local function set(t) t.a = 1 end local hit = engine.raycast(Vec3(), Vec3()) if hit then set(hit) print(hit.a) end",
		"self.entity.play = function(a, b, c, d) end self.entity.play(1, 2, 3, 4)",
		"if type(self.points) == 'table' then print(self.points.x) end",
		"local n = 5 if math.type(n) == 'integer' then print(n) else print(n.x) end",
		"local t = {} t.e = engine t.e.sound = {} print(engine.sound)",
		"(function(e) e.sound = {} end)(engine) print(engine.sound)",
		"getmetatable(Vec3()).lerp = function() end print(Vec3().lerp)",
		"function Vec3:lerp() end print(Vec3().lerp())",
		"math.round = function(x) return x end print(math.round(1))",
		// What another script may have added to Lua's tables, however close to a name of theirs.
		"print(math.tau, math.mix(1, 2), math.asinh(1), math.acosh(1), math.atanh(1), math.tanh(1), math.sign(1), math.log2(1), math.lg(1), math.atn(1), math.fmin(1, 2))",
		"print(table.pick({}), table.inset({}), table.sorted({}), table.remove_if({}), string.chars('a'), string.chr(65), string.bytes('a'), coroutine.stats(), utf8.codepoints('a'))",
		// Asked for through another name, declared or assigned.
		"local m = engine.sound if m then engine.sound.play('x') end",
		"local m m = engine.sound if m then engine.sound.play('x') end",
		"self.m = engine.sound if self.m then engine.sound.play('x') end",
		"local a = weather local b = a local c = b if c then weather.stop() end",
		"local v = self.entity.velocty if v ~= nil then print(self.entity.velocty) end",
		// A field that is not set yet, or that another script sets.
		"local who = self.target or 'nobody' if who == 'nobody' then print(who:upper()) end self.target = self.entity",
		"local who = self.target and 'x' or self.entity print(who.name) self.target = self.entity",
		"self.target = false if self.target then print(self.target.position) end",
		"local t = self.target or 'x' print(t.position) self.target = nil",
		// self and the class's functions, given away.
		"local other = engine.find('A') local function set(t) other.script.set(t) end set(self) print(self.power)",
		"local function set(t) setmetatable(t, { __index = { power = 7 } }) end set(self) print(self.power)",
		"self.label = 5 S.show({ label = { x = 1 }, entity = { hp = 1 } }) end function S:show() print(self.label.x, self.entity.hp)",
		"self.label = 5 local b = { label = { x = 1 }, show = self.show } b:show() end function S:show() print(self.label.x)",
		"self.label = 5 local b = { label = { x = 1 } } b.show = self.show or print b:show() end function S:show() print(self.label.x)",
		"self.label = 5 local f = self.show if f then f({ label = { x = 1 } }) end end function S:show() print(self.label.x)",
		"local _ENV = { print = print, weather = 1 } print(weather)",
		// A shadowed name.
		"local engine = { gmae = 1 } print(engine.gmae)",
		"local Vec3 = function(x) return x end print(Vec3(1))",
		// A variable that changes, in a loop and in a closure.
		"local e = self.entity for i = 1, 2 do if i == 2 then print(e.nmae) end e = { nmae = 1 } end",
		"local e = self.entity local function set() e = { nmae = 1 } end set() print(e.nmae)",
		"self.thing = self.entity self.thing = { nmae = 1 } print(self.thing.nmae)",
		// Arguments that cannot be counted, or whose type is not known.
		"engine.game.add_score(table.unpack({ 1, 'a' }))",
		"engine.game.add_score(self.points, ...)",
		"engine.game.add_score(self.points)",
		"engine.game.add_score(self.rate)", // 1.5, but an entity may have it as 2.
		"engine.horde.damage(...)",
		"Vec3(...)",
		"engine.game.add_score(tonumber('5'))",
		"engine.game.add_score(math.floor(2.5))",
		"engine.game.add_score(engine.time() // 1)",
		"engine.game.announce(('a'):rep(3))",
		"Vec3(1, table.unpack({ 2, 3 }))",
		"Vec3((select(2, 1, 2, 3)), 1, 1)",
		"self.entity:play('Walk', nil, false)",
		"engine.spawn(self.entity, nil)",
		"engine.spawn(self.entity, false)",
		"Color(1, 1, 1)",
		"self.entity:damage(self.points > 1 and 5 or 'x')", // Refused only sometimes.
		"Entity.damage(self.entity, 5)",
		"self.entity.damage(self.entity, 5)",
		"pcall(self.entity.damage, self.entity, 5)",
		"self.entity.damage(table.unpack({ self.entity, 5 }))",
		// Functions of its own with `.`.
		"self.helper(5) end function S.helper(n) return n",
		"self.helper({}) end function S:helper() return self.points",
		"self.helper() end function S:helper() return 1",
		"self.helper() end function S:helper() return self and self.x",
		// Words that are no callback's.
		"end function S:on_start() end function S:on_step() end function S:kick() end function S:stick() end function S:star() end function S:on_hits()",
		"self:Tick() end function S:Tick()",
		"self.f = self['tcik'] end function S:tcik()",
		"end function S.tcik(x)",
		"end function S:on_triger_enter() end function S:on_trigger_enter()",
	};
	for (const char* body : bodies)
		expect_nothing(body, std::string("local S = { properties = { points = 5, rate = 1.5 } }\nfunction S:start(...)\n") + body + "\nend\nreturn S\n");
	// Whole scripts.
	for (const char* text : {
			 "", "return", "return nil", "return 5", "local S = {}", "local M = {}\nfunction M.go(e) return e.nmae end\nreturn M",
			 // A base for other scripts, which are to set its fields; and one that the engine does not run.
			 "local B = {}\nfunction B:go() return self.speed end\nreturn B",
			 "local B = {}\nfunction B:Start() return self.speed end\nreturn B",
			 // Not the table that is returned.
			 "local S = {}\nfunction S:start() print(self.a) end\nS = setmetatable(S, {})\nreturn S",
			 "local S = {}\nfunction S:start() print(self.a) end\nreturn setmetatable(S, { __index = {} })",
			 "local S = require('/Game/Scripts/base')\nfunction S:start() print(self.a) end\nreturn S",
			 "local S = { [1 + 1] = 2 }\nfunction S:start() print(self.a) end\nreturn S",
			 "local S = { properties = make() }\nfunction make() end\nfunction S:start() print(self.a) end\nreturn S",
			 // Properties in every form there is.
			 "local S = {}\nS.properties = { speed = 3 }\nfunction S:start() print(self.speed) end\nreturn S",
			 "local S = {}\nS['properties'] = { speed = 3 }\nfunction S:start() print(self.speed) end\nreturn S",
			 "local S = {}\nS.x, S.properties = make()\nfunction make() end\nfunction S:start() print(self.speed) end\nreturn S",
			 "local S = { properties = {} }\nfor _, n in ipairs({ 'a' }) do S.properties[n] = 1 end\nfunction S:start() print(self.a) end\nreturn S",
			 "local S = { properties = {} }\nS.properties.rate = 1.5\nfunction S:start() engine.game.add_score(self.rate) end\nreturn S",
			 // Objects the script makes of its own class.
			 "local B = {}\nB.__index = B\nfunction B.new(hp) return setmetatable({ entity = { hp = hp } }, B) end\nfunction B:health() return self.entity.hp end\nreturn B",
			 "local B = {}\nB.__index = B\nfunction B.new(e) return setmetatable({ entity = e }, B) end\nfunction B:Start() self.entity:play('Idle') end\nreturn B",
			 "local B = {}\nB.__index = B\nfunction B.new() return setmetatable({}, B) end\nfunction B:start() end\nfunction B:on_hit(other) return other.kind end\nreturn B",
			 // A module may add to the engine's types and Lua's tables.
			 "require('/Game/Scripts/more')\nprint(Vec3():normalize(), Vec3().length_sq, math.tau, math.flor(1))",
			 "require('/Game/Scripts/more')\nprint(Vec3():lerp(), math.pow(2, 3))",
			 // Another script may call a callback too.
			 "local S = {}\nfunction S:tick(dt) self:tick({ x = 1 }) print(dt.x) end\nreturn S",
		 })
		expect_nothing(text, text);
}

// Criterion 12 of Milestone 13's plan. The player and the games run scripts and never check them: words of each part of the
// checker (its rules, its parser, and the stub file it has in it) are in this program and not in theirs.
ENGINE_TEST(the_player_does_not_hold_the_checker)
{
	const std::vector<std::string> words{std::string("near-") + "callback", std::string("nested too ") + "deeply at ", std::string("---@alias engine.") + "SceneName"};
	const auto held = [&](const fs::path& program) {
		const std::string bytes = read_file(program);
		ENGINE_CHECK(bytes.size() > 100'000);
		return std::ranges::count_if(words, [&](const std::string& word) { return contains(bytes, word); });
	};
	ENGINE_CHECK_EQ(held(GAMEENGINE_TEST_THIS_PROGRAM), std::ptrdiff_t(words.size()));
	for (const char* program : {GAMEENGINE_TEST_PLAYERS ""}) {
		if (!*program) continue;
		std::printf("%s\n", program);
		if (held(program)) report(program, "holds the script checker");
	}
}

// The scopes: which local a name means, by what Lua's compiler makes of the same text. Every name that is no local is a
// global that nothing sets, so a finding.
ENGINE_TEST(names_mean_the_locals_lua_takes_them_for)
{
	Lua lua;
	std::mt19937 random(20'261'226);
	const auto pick = [&](std::size_t count) { return random() % count; };
	const auto name = [&] { return std::string(1, static_cast<char>('a' + pick(4))); };
	std::size_t globals = 0, locals = 0;
	for (int round = 0; round < 3000; ++round) {
		std::string text;
		int reads = 0;
		const auto line = [&](const std::string& written) { text += written + "\n"; };
		const auto block = [&](const auto& self, int depth) -> void {
			for (std::size_t left = 1 + pick(5); left > 0; --left) {
				++reads;
				const std::size_t kind = depth > 4 ? pick(5) : pick(15);
				// The names of a line, drawn into variables and the last one first, as MSVC did: within one expression each compiler
				// chooses its own order, and would write other scripts.
				std::string a, b, c;
				const auto two = [&] { b = name(); a = name(); };
				const auto three = [&] { c = name(); two(); };
				switch (kind) {
				case 0: case 1: line("print(" + name() + ")"); break;
				case 2: two(); line("local " + a + " = " + b); break;
				case 3: three(); line("local " + a + ", " + b + " = " + c); break;
				case 4: line("print({ a = " + name() + ", 1 })"); break;
				case 5: line("do"); self(self, depth + 1); line("end"); break;
				case 6: two(); line("for " + a + " = 1, " + b + " do"); self(self, depth + 1); line("end"); break;
				case 7: three(); line("for " + a + ", " + b + " in pairs(" + c + ") do"); self(self, depth + 1); line("end"); break;
				case 8: two(); line("local function " + a + "(" + b + ")"); self(self, depth + 1); line("end"); break;
				case 9: line("print(function(" + name() + ", ...)"); self(self, depth + 1); line("end)"); break;
				case 10: line("repeat"); self(self, depth + 1); line("until 1 < " + name()); break;
				case 11: line("while 1 < " + name() + " do"); self(self, depth + 1); line("end"); break;
				case 12: line("if 1 < " + name() + " then"); self(self, depth + 1); line("elseif 2 < " + name() + " then"); self(self, depth + 1); line("else"); self(self, depth + 1); line("end"); break;
				case 13: two(); line("local " + a + " = function() print(" + b + ") end"); break;
				default: two(); line("print(" + a + ".a[" + b + "])"); break;
				}
			}
		};
		block(block, 0);
		const Proto* const compiled = lua.compile(text);
		if (!compiled) {
			report(text, lua.error());
			continue;
		}
		std::set<int> wanted;
		const auto walk = [&](const auto& self, const Proto* function) -> void {
			for (int i = 0; i < function->sizecode; ++i) {
				const Instruction code = function->code[i];
				if (GET_OPCODE(code) != OP_GETTABUP) continue; // Also `up.field` of a local of a function outside this one.
				if (std::string_view(getstr(function->upvalues[GETARG_B(code)].name)) != "_ENV") continue;
				const std::string_view key = getstr(tsvalue(&function->k[GETARG_C(code)]));
				if (key.size() == 1) wanted.insert(luaG_getfuncline(function, i));
			}
			for (int i = 0; i < function->sizep; ++i) self(self, function->p[i]);
		};
		walk(walk, compiled);
		const Checked checked = check_script(text);
		std::set<int> found;
		for (const Finding& finding : checked.findings)
			if (finding.code == "undefined-global") found.insert(finding.line);
		globals += wanted.size();
		locals += static_cast<std::size_t>(reads) - std::min<std::size_t>(static_cast<std::size_t>(reads), wanted.size());
		if (found == wanted && checked.not_analysed.empty()) continue;
		std::string which;
		for (const int at : wanted) which += (found.contains(at) ? "" : " " + std::to_string(at));
		which += " |";
		for (const int at : found) which += (wanted.contains(at) ? "" : " " + std::to_string(at));
		report(text, "missed | false:" + which + " " + checked.not_analysed);
		break;
	}
	std::printf("%zu lines read a global, %zu do not\n", globals, locals);
	ENGINE_CHECK(globals > 5000);
	ENGINE_CHECK(locals > 5000);
}

ENGINE_TEST(names_the_project_lacks_are_found)
{
	const auto list = [](std::vector<std::string> names) {
		NameList made;
		made.names = [names] { return names; };
		made.has = [names](std::string_view name) { return std::find(names.begin(), names.end(), name) != names.end(); };
		return made;
	};
	ProjectNames project;
	project.scripts = list({"/Game/Scripts/util"});
	project.assets = list({"/Game/Sounds/ding"});
	project.scenes = list({"levels/two.scene"});
	project.actions = list({"Jump", "Fire"});
	project.axes = list({"move_x"});
	const std::string wrong = "require('/Game/Scripts/utli')\nlocal a = Asset('/Game/Sounds/dong')\nengine.game.load_scene('levels/tow.scene')\n"
							  "local i = engine.input\nprint(i.held('Jmup'), i.down('Fier'), i.pressed('Roll'), i.axis('move_z'))\n";
	const Checked checked = check_script(wrong, project);
	ENGINE_CHECK_EQ(written(checked.findings), std::string("1:9 unknown-name, 2:17 unknown-name, 3:24 unknown-name, 5:14 unknown-name, 5:30 unknown-name, "
														   "5:49 unknown-name, 5:65 unknown-name"));
	ENGINE_REQUIRE(checked.findings.size() == 7);
	std::vector<std::string> suggested;
	for (const Finding& finding : checked.findings) suggested.push_back(finding.suggestion);
	ENGINE_CHECK((suggested == std::vector<std::string>{"/Game/Scripts/util", "/Game/Sounds/ding", "levels/two.scene", "Jump", "Fire", "", "move_x"}));
	const std::string message = checked.findings[3].message;
	ENGINE_CHECK_EQ(message, std::string("the project has no action 'Jmup'; did you mean 'Jump'?"));
	// Not without the project's names, and only for a name that is written out.
	ENGINE_CHECK_EQ(written(check_script(wrong).findings), std::string());
	for (const char* fine : {"require('/Game/Scripts/util')", "print(Asset(''), Asset())", "local n = 'x' print(Asset(n), engine.input.held(n), engine.input.held('a' .. n))",
			 "print(engine.input.held('Jump'), engine.input.axis('move_x'))", "print(pcall(require, 'none'))", "print(pcall(function() return require('none') end))",
			 "engine.game.load_scene('levels/two.scene')"})
		ENGINE_CHECK_EQ(fine + written(check_script(fine, project).findings), std::string(fine));
}

// Of interactive objects (Milestone 14, slice 4): any name some file has, since which object a value is is not known.
ENGINE_TEST(names_no_object_file_has_are_found)
{
	const auto list = [](std::vector<std::string> names) {
		NameList made;
		made.names = [names] { return names; };
		made.has = [names](std::string_view name) { return std::find(names.begin(), names.end(), name) != names.end(); };
		return made;
	};
	ProjectNames project;
	project.object_keys = list({"desk_drawer"});
	project.object_actions = list({"open", "sit"});
	project.object_states = list({"drawer", "lock"});
	project.object_values = list({"open", "closed", "locked"});
	const std::string start = "local S = {}\nfunction S:tick(dt)\n\tlocal i, e, me = engine.interact, self.entity, engine.game.controlled()\n\t", end = "\nend\nreturn S\n";
	const auto found = [&](const std::string& line, bool known = true) { return check_script(start + line + end, known ? project : ProjectNames{}).findings; };
	const auto one = [&](const std::string& line, const std::string& message) {
		const auto findings = found(line);
		ENGINE_REQUIRE(findings.size() == 1);
		ENGINE_CHECK_EQ(findings[0].code, std::string("unknown-name"));
		ENGINE_CHECK_EQ(findings[0].message, message);
		ENGINE_CHECK(found(line, false).empty()); // Without the project nothing is said of its names.
	};
	one("if me then i.use(me, e, 'opne') end", "the project has no object file with the action 'opne'; did you mean 'open'?");
	one("if me then print(i.can(me, e, 'lie')) end", "the project has no object file with the action 'lie'");
	one("print(i.find('desk_drawr'))", "the project has no interactive object with the key 'desk_drawr'; did you mean 'desk_drawer'?");
	one("print(e:object_state('drawr'))", "the project has no object file with the state 'drawr'; did you mean 'drawer'?");
	one("e:set_object_state('lock', 'lokced')", "the project has no object file with a state that can be 'lokced'; did you mean 'locked'?");
	for (const char* fine : {"if me then i.use(me, e, 'sit') end", "print(i.find('desk_drawer'), i.target(), i.held(e, 'left'), i.current(e, 'hands'))", "e:set_object_state('lock', 'locked', true)",
			 "local ok, why, text = i.can(e, e, 'open') if not ok then print(why:upper(), text) end", "local now = i.current(e) if now then print(now.object, now.action, now.step, now.posture, now.leaving) end",
			 "print(e:object_state('dra' .. 'wer'))"})
		ENGINE_CHECK_EQ(fine + written(found(fine)), std::string(fine));
	// What the checker finds without the project: the shape of what comes back, and arguments.
	ENGINE_CHECK_EQ(written(found("local now = i.current(e) if now then print(now.stpe) end")), std::string("4:49 undefined-field"));
	ENGINE_CHECK_EQ(written(found("i.use(e, 'desk_drawer', 'open')")), std::string("4:11 param-type-mismatch"));
	ENGINE_CHECK_EQ(written(found("i.suspend()")), std::string("4:4 missing-parameter"));
	ENGINE_CHECK_EQ(written(check_script("local S = {}\nfunction S:on_intreact(action) print(self.entity, action) end\nreturn S\n").findings), std::string("2:12 near-callback"));
}

ENGINE_TEST(a_comment_silences_the_line_below_it)
{
	const auto found = [](const std::string& comment) { return written(check_script(comment + "\nprint(coutn, engine.gmae)\nprint(coutn)\n").findings); };
	const std::string global = "2:7 undefined-global", field = "2:21 undefined-field", last = "3:7 undefined-global";
	const std::string all = global + ", " + field + ", " + last;
	ENGINE_CHECK_EQ(found("--"), all);
	ENGINE_CHECK_EQ(found("---@diagnostic disable-next-line"), last);
	ENGINE_CHECK_EQ(found("---@diagnostic disable-next-line: undefined-global"), field + ", " + last);
	ENGINE_CHECK_EQ(found("---@diagnostic disable-next-line:undefined-field , undefined-global"), last);
	ENGINE_CHECK_EQ(found("---@diagnostic disable-next-line: undefined-field it comes later"), global + ", " + last);
	ENGINE_CHECK_EQ(found("---@diagnostic disable-next-line: read-only-field"), all);
	ENGINE_CHECK_EQ(found("---@diagnostic disable-next-line: undefined"), all);
	ENGINE_CHECK_EQ(found("-- @diagnostic disable-next-line"), all);
	ENGINE_CHECK_EQ(found("--[[-@diagnostic disable-next-line]]"), all);
}

// Text the parser does not read is no mistake of the script's.
ENGINE_TEST(what_is_not_analysed_has_no_findings)
{
	for (const std::string& text : {"x = coutn" + repeat(" .. coutn", 600), "print(coutn)" + std::string(256 * 1024, ' '), std::string("print(coutn) end"), repeat("do ", 300)}) {
		const Checked checked = check_script(text);
		ENGINE_CHECK(checked.findings.empty());
		ENGINE_CHECK(checked.not_analysed.starts_with("not analysed: "));
	}
	ENGINE_CHECK(check_script("print(coutn)" + std::string(1024, ' ')).not_analysed.empty());
}

// Whatever a script holds, checking it ends, and gives the same twice: cut off, with words of it exchanged, and long
// texts of one kind.
ENGINE_TEST(any_text_can_be_checked)
{
	std::vector<std::string> texts;
	for (const fs::path& file : shipped_scripts())
		if (file.filename() != "engine.lua") texts.push_back(read_file(file));
	for (const fs::path& file : lua_files(source_dir / "Tests/Scripting/unusual")) texts.push_back(read_file(file));
	std::vector<std::string> words;
	for (const std::string& text : texts) {
		std::string word;
		for (const char c : text) {
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
				word += c;
				continue;
			}
			if (!word.empty()) words.push_back(word);
			word.clear();
		}
	}
	std::mt19937 random(13);
	int read = 0;
	std::size_t findings = 0;
	for (int round = 0; round < 6000; ++round) {
		std::string text = texts[random() % texts.size()];
		for (std::size_t changes = 1 + random() % 4; changes > 0; --changes) {
			std::size_t at = random() % text.size();
			const auto letter = [&](std::size_t i) { return (text[i] >= 'a' && text[i] <= 'z') || (text[i] >= 'A' && text[i] <= 'Z') || text[i] == '_'; };
			while (at < text.size() && !letter(at)) ++at;
			std::size_t end = at;
			while (at > 0 && letter(at - 1)) --at;
			while (end < text.size() && letter(end)) ++end;
			text.replace(at, end - at, words[random() % words.size()]);
		}
		const Checked checked = check_script(text);
		read += checked.not_analysed.empty();
		findings += checked.findings.size();
		if (round % 10 == 0) ENGINE_CHECK(check_script(text).findings == checked.findings);
	}
	std::printf("%d of 6000 changed scripts are Lua, with %zu findings\n", read, findings);
	ENGINE_CHECK(read > 2000);
	ENGINE_CHECK(findings > 2000);

	const auto start = std::chrono::steady_clock::now();
	int kinds = 0;
	for (const char* part : {"a() ", "local a ", "a = b ", "a.b = a ", "local a = a ", "print(coutn) ", "engine.gmae() ", "engine.game.wn(1, 2) ", "Vec3(1) ", "do local a = b end ",
			 "function a() end ", "function a:b() self.c = self.d end ", "a = {b = 1} ", "x = 'a' ", "engine = engine.game ", "self = engine.find('a') ", "local e = engine.find('a') e:x() ",
			 "---@diagnostic disable-next-line\nprint(q)\n", "io.x() ", "for a, b in pairs(a) do end ", "a[b] = engine ", "if a then b() end "}) {
		const std::string text = repeat(part, 256 * 1024 / std::strlen(part));
		const Checked checked = check_script(text);
		// Lua too has no more than 200 locals in a function, but the parser does not look at meaning.
		report(part, checked.not_analysed);
		++kinds;
	}
	std::string chain = "local a0 = engine\n"; // Each takes its type from the one below it.
	for (int i = 9000; i > 0; --i) chain += "a" + std::to_string(i) + "=a" + std::to_string(i - 1) + "\n";
	chain = "local " + [] { std::string all = "a1"; for (int i = 2; i <= 9000; ++i) all += ",a" + std::to_string(i); return all; }() + "\n" + chain;
	if (chain.size() < 256 * 1024) report("a chain", check_script(chain).not_analysed);
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	std::printf("%d long texts in %.2f s\n", kinds + 1, seconds);
}

#ifdef _WIN32
ENGINE_TEST(checking_the_deepest_text_fits_half_the_editors_stack)
{
	const auto run = [](void* read) -> unsigned {
		for (const Nesting& nesting : nestings) {
			// As deep as is read at all.
			std::size_t good = 1, bad = 1000;
			while (bad - good > 1) {
				const std::size_t middle = (good + bad) / 2;
				(parse(nesting.text(middle), any_size) ? good : bad) = middle;
			}
			if (check_script(nesting.text(good)).not_analysed.empty()) ++*static_cast<int*>(read);
		}
		for (const char* part : {" + a", ".b", "[1]", " and a", " .. a", "()", ":m()"}) {
			for (std::size_t times = 500; times > 100; times -= 10) {
				const std::string text = "x = a" + repeat(part, times);
				if (!parse(text)) continue;
				static_cast<void>(check_script(text));
				break;
			}
		}
		return 0;
	};
	int read = 0;
#ifdef NDEBUG
	constexpr unsigned stack = 512 * 1024;
#else
	constexpr unsigned stack = 768 * 1024; // 640 KB for the worst shape in an unoptimised build, 320 KB in Release.
#endif
	const auto thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, stack, run, &read, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
	ENGINE_REQUIRE(thread != nullptr);
	WaitForSingleObject(thread, INFINITE);
	CloseHandle(thread);
	ENGINE_CHECK_EQ(read, static_cast<int>(std::size(nestings)));
}
#endif

// The plan's targets: under 5 ms for a script of 500 lines, under 50 ms at the size limit. An optimised build's; an
// unoptimised one takes about ten times as long.
ENGINE_TEST(a_script_is_checked_in_time)
{
	std::string five_hundred = long_script(64 * 1024);
	std::size_t end = 0;
	for (int line = 0; line < 500; ++line) end = five_hundred.find('\n', end) + 1;
	// Whole scripts only, so somewhat more than 500 lines.
	end = five_hundred.find("\nend end\n", end) + 9;
	five_hundred.resize(end);
	const std::string longest = long_script(256 * 1024);
	ENGINE_CHECK(longest.size() > 250 * 1024);
	static_cast<void>(check_script("")); // The stub file is read once.
	const auto median = [](const std::string& text) {
		std::vector<double> times;
		for (int i = 0; i < 11; ++i) {
			const auto start = std::chrono::steady_clock::now();
			const Checked checked = check_script(text);
			times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
			ENGINE_CHECK(checked.not_analysed.empty());
		}
		std::sort(times.begin(), times.end());
		return times[times.size() / 2];
	};
	const double at_500 = median(five_hundred), at_limit = median(longest);
	std::printf("%d lines (%zu bytes): %.2f ms; %d lines (%zu bytes): %.2f ms\n", static_cast<int>(std::count(five_hundred.begin(), five_hundred.end(), '\n')),
		five_hundred.size(), at_500, static_cast<int>(std::count(longest.begin(), longest.end(), '\n')), longest.size(), at_limit);
#ifdef NDEBUG
	ENGINE_CHECK(at_500 < 5.0);
	ENGINE_CHECK(at_limit < 50.0);
#endif
}
