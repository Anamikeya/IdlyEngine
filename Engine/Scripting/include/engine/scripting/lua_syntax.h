#pragma once

// Lua 5.4's syntax as a tree, for the script checker (Milestone 13, engine_script_check; the player does not link it).
//
// Lua's own compiler stays the judge of what a script may say. This parser is asked only about text Lua accepted, and
// where it cannot follow, for whatever reason, it answers NotAnalysed, which is never an error in the script. So it is
// lenient where Lua is strict about meaning and not about form: a goto without its label, a break outside a loop, an
// assignment to a <const>, a `...` outside a vararg function and Lua's counts of locals and upvalues are not looked at.
//
// No Lua state, no file access, no globals: the same text always gives the same answer, whatever the program's locale.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting::syntax {

// Bytes [begin, end) of the text.
struct Span {
	std::uint32_t begin = 0;
	std::uint32_t end = 0;
};

// Both count from 1. A column is a byte of the line, as Lua reads bytes: a tab is one, a letter outside ASCII several.
struct Place {
	int line = 1;
	int column = 1;
	friend bool operator==(const Place&, const Place&) = default;
};

// One T of the tree, or none (false).
template <typename T>
struct Id {
	std::uint32_t index = UINT32_MAX;
	explicit operator bool() const noexcept { return index != UINT32_MAX; }
	friend bool operator==(const Id&, const Id&) = default;
};

// Several T beside one another in the tree: SyntaxTree::all().
template <typename T>
struct List {
	std::uint32_t first = 0;
	std::uint32_t count = 0;
	[[nodiscard]] bool empty() const noexcept { return count == 0; }
};

struct Expr;
struct Stmt;
struct Block;
struct Function;
struct ParseLimits;
struct Parsed;

enum class Attribute : std::uint8_t { None, Const, Close };

// A name a script declares: a local, a parameter or a loop's variable.
struct LocalName {
	Span name;
	Attribute attribute = Attribute::None;
};

// One entry of a table: `value`, `name = value` or `[key] = value`.
struct TableField {
	enum class Kind : std::uint8_t { Item, Named, Keyed };
	Kind kind = Kind::Item;
	Span name;    // Named
	Id<Expr> key; // Keyed
	Id<Expr> value;
};

enum class ExprKind : std::uint8_t {
	Nil,
	True,
	False,
	Integer,    // integer
	Number,     // number
	String,     // text
	Vararg,     // ...
	Function,   // function
	Name,       // token: a local, an upvalue or a global; the tree does not say which
	Field,      // left.token
	Index,      // left[right]
	Call,       // left(arguments), also left"text" and left{...}
	MethodCall, // left:token(arguments)
	Paren,      // (left), kept because it cuts several values to one
	Table,      // fields
	Unary,      // op left
	Binary,     // left op right
};

enum class Operator : std::uint8_t {
	None,
	Add, Sub, Mul, Mod, Pow, Div, FloorDiv, BitAnd, BitOr, BitXor, ShiftLeft, ShiftRight, Concat,
	Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual, And, Or,
	Negate, BitNot, Not, Length,
};

struct Expr {
	ExprKind kind = ExprKind::Nil;
	Operator op = Operator::None;
	std::uint16_t height = 1; // Levels of the tree from here down, this one included.
	Span span;
	Span token; // The name of Name, Field and MethodCall; the operator of Unary and Binary.
	Id<Expr> left;
	Id<Expr> right;
	List<Id<Expr>> arguments;
	List<TableField> fields;
	List<char> text; // With its escapes replaced: SyntaxTree::string().
	union {
		std::int64_t integer = 0;
		double number;
	};
	Id<Function> function;
};

// One `if`, `elseif` or `else` (no condition) with its block.
struct Clause {
	Id<Expr> condition;
	Id<Block> block;
};

enum class StmtKind : std::uint8_t {
	Local,         // local names [= values]
	LocalFunction, // local function names[0]: the name can be used inside
	Function,      // function targets[0]: a Name, or a Field also where a method's `:` is written
	Assign,        // targets = values
	Call,          // values[0], a Call or a MethodCall
	Do,            // block
	While,         // condition, block
	Repeat,        // block, condition: the condition sees the block's locals
	If,            // clauses
	NumericFor,    // names[0] = values[0], values[1] [, values[2]], block
	GenericFor,    // names in values, block
	Return,        // values
	Break,
	Goto,  // name
	Label, // name
};

struct Stmt {
	StmtKind kind = StmtKind::Do;
	std::uint16_t height = 1;
	Span span;
	Span name;
	List<LocalName> names;
	List<Id<Expr>> targets;
	List<Id<Expr>> values;
	List<Clause> clauses;
	Id<Expr> condition;
	Id<Block> block;
	Id<Function> function;
};

struct Block {
	Span span; // From the end of the word that opens it to the start of the one that closes it.
	List<Id<Stmt>> statements;
	std::uint16_t height = 1;
};

struct Function {
	Span span; // From `function` to its `end`.
	List<LocalName> parameters;
	bool vararg = false;
	bool method = false; // Written with `:`, so it has a `self` that is not among the parameters.
	Id<Block> body;
};

// `-- text` or `--[[ text ]]`, in the order of the text.
struct Comment {
	Span span;
	Span text;
	bool long_form = false;
};

// Holds a copy of the text, so it may outlive what it was made from. A tree is never higher than ParseLimits::height, so
// walking it by recursion is safe.
class SyntaxTree {
public:
	[[nodiscard]] Id<Block> main() const noexcept { return main_; } // The whole script; it may use `...`.

	[[nodiscard]] const Expr& operator[](Id<Expr> id) const { return exprs_[id.index]; }
	[[nodiscard]] const Stmt& operator[](Id<Stmt> id) const { return stmts_[id.index]; }
	[[nodiscard]] const Block& operator[](Id<Block> id) const { return blocks_[id.index]; }
	[[nodiscard]] const Function& operator[](Id<Function> id) const { return functions_[id.index]; }
	// Every Id<Expr> is below it, for a table of one's own beside the tree.
	[[nodiscard]] std::size_t expr_count() const noexcept { return exprs_.size(); }

	[[nodiscard]] std::span<const Id<Expr>> all(List<Id<Expr>> list) const { return part(expr_lists_, list); }
	[[nodiscard]] std::span<const Id<Stmt>> all(List<Id<Stmt>> list) const { return part(stmt_lists_, list); }
	[[nodiscard]] std::span<const LocalName> all(List<LocalName> list) const { return part(names_, list); }
	[[nodiscard]] std::span<const TableField> all(List<TableField> list) const { return part(fields_, list); }
	[[nodiscard]] std::span<const Clause> all(List<Clause> list) const { return part(clauses_, list); }
	[[nodiscard]] std::span<const Comment> comments() const noexcept { return comments_; }

	[[nodiscard]] std::string_view source() const noexcept { return source_; }
	[[nodiscard]] std::string_view source(Span span) const { return source().substr(span.begin, span.end - span.begin); }
	// What a String is worth, which may hold any byte.
	[[nodiscard]] std::string_view string(const Expr& expr) const
	{
		return std::string_view(strings_).substr(expr.text.first, expr.text.count);
	}
	[[nodiscard]] Place place(std::uint32_t offset) const;
	[[nodiscard]] std::size_t line_count() const noexcept { return line_starts_.size(); }

private:
	friend class Lexer;
	friend class Parser;
	friend Parsed parse(std::string_view source, const ParseLimits& limits);
	template <typename T>
	static std::span<const T> part(const std::vector<T>& from, List<T> list)
	{
		return std::span<const T>(from).subspan(list.first, list.count);
	}

	std::string source_;
	std::string strings_;
	std::vector<std::uint32_t> line_starts_;
	std::vector<Comment> comments_;
	std::vector<Expr> exprs_;
	std::vector<Stmt> stmts_;
	std::vector<Block> blocks_;
	std::vector<Function> functions_;
	std::vector<Id<Expr>> expr_lists_;
	std::vector<Id<Stmt>> stmt_lists_;
	std::vector<LocalName> names_;
	std::vector<TableField> fields_;
	std::vector<Clause> clauses_;
	Id<Block> main_;
};

// Sizes, never times, so that the answer is the same on every PC.
struct ParseLimits {
	std::size_t bytes = 256 * 1024;
	// How deep statements and expressions may lie in one another, counted where Lua counts it for its own limit of 200
	// (LUAI_MAXCCALLS), so text Lua accepts never goes over it. The parser recurses this deep; of the shapes tried, the
	// worst needs 320 KB of stack for it (docs/evidence/m13-check).
	int nesting = 200;
	// The tree's height. One level of nesting can add several to it (f(...).a.b adds three), and a chain (a + b + c...,
	// a.b.c..., f()()...), which Lua reads in a loop and so allows at any length, adds one a link. So Lua accepts text that
	// goes over it: chains of about 500 links, or about 170 of its 200 levels with two suffixes on each.
	int height = 500;
};

struct NotAnalysed {
	enum class Reason : std::uint8_t { TooLarge, TooDeep, NotUnderstood };
	Reason reason = Reason::NotUnderstood;
	Place place; // Of TooDeep and NotUnderstood.
	std::string detail;
	[[nodiscard]] std::string message() const; // "not analysed: ...", one line of printable ASCII
};

struct Parsed {
	std::optional<SyntaxTree> tree;
	NotAnalysed problem; // Without a tree: why there is none.
	explicit operator bool() const noexcept { return tree.has_value(); }
};

// Reads a script as the engine loads it: no first line starting with '#' and no byte order mark, which Lua refuses there
// too. Any text gives an answer; only memory running out throws.
[[nodiscard]] Parsed parse(std::string_view source, const ParseLimits& limits = {});

} // namespace engine::scripting::syntax
