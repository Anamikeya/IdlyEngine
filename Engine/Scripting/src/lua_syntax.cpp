// The lexer follows Lua 5.4's llex.c and the parser the grammar of its lparser.c, function by function, so that they agree
// on every text; script_check_tests compares the two.

#include <engine/scripting/lua_syntax.h>

#include <algorithm>
#include <clocale>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>

namespace engine::scripting::syntax {

namespace {

enum class Tok : std::uint8_t {
	// Lua's words, in the order of `words`.
	And, Break, Do, Else, ElseIf, End, False, For, Function, Goto, If, In, Local, Nil, Not, Or, Repeat, Return, Then, True,
	Until, While,
	IntDiv, Concat, Dots, Equal, GreaterEqual, LessEqual, NotEqual, ShiftLeft, ShiftRight, DoubleColon,
	EndOfText, Number, Integer, Name, String,
	Symbol, // Any other single character: Token::symbol.
};

constexpr std::string_view words[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if",
	"in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};

struct Token {
	Tok kind = Tok::EndOfText;
	char symbol = 0;
	Span span;
	List<char> text;
	std::int64_t integer = 0;
	double number = 0;
};

// Lua's own idea of characters (lctype.h): ASCII only, whatever the locale.
constexpr bool is_digit(int c) { return c >= '0' && c <= '9'; }
constexpr bool is_letter(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
constexpr bool is_newline(int c) { return c == '\n' || c == '\r'; }
constexpr bool is_space(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
constexpr int hex_value(int c)
{
	if (is_digit(c)) return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// Leaves the parser from any depth; parse() turns it into the answer.
struct Stop {
	NotAnalysed::Reason reason;
	std::uint32_t offset;
	std::string detail;
};

[[noreturn]] void not_understood(std::uint32_t offset, std::string detail)
{
	throw Stop{NotAnalysed::Reason::NotUnderstood, offset, std::move(detail)};
}

} // namespace

class Lexer {
public:
	explicit Lexer(SyntaxTree& tree) : tree_(tree), text_(tree.source_) { tree_.line_starts_.push_back(0); }

	Token next()
	{
		for (;;) {
			Token token;
			token.span.begin = at_;
			const int c = peek();
			if (c == end) {
				token.span.end = at_;
				return token;
			}
			if (is_newline(c)) {
				newline();
				continue;
			}
			if (is_space(c)) {
				++at_;
				continue;
			}
			if (c == '-' && peek(1) == '-') {
				comment();
				continue;
			}
			read(token, c);
			token.span.end = at_;
			return token;
		}
	}

private:
	static constexpr int end = -1;
	static constexpr std::uint32_t not_a_bracket = UINT32_MAX;

	[[nodiscard]] int peek(std::uint32_t ahead = 0) const
	{
		const std::size_t i = std::size_t{at_} + ahead;
		return i < text_.size() ? static_cast<unsigned char>(text_[i]) : end;
	}
	bool take(char c)
	{
		if (peek() != c) return false;
		++at_;
		return true;
	}

	// \n, \r, \r\n and \n\r are one line's end each.
	void newline()
	{
		const int first = peek();
		++at_;
		if (is_newline(peek()) && peek() != first) ++at_;
		tree_.line_starts_.push_back(at_);
	}

	void read(Token& token, int c)
	{
		if (is_letter(c)) return name(token);
		if (is_digit(c) || (c == '.' && is_digit(peek(1)))) return numeral(token);
		if (c == '"' || c == '\'') return quoted(token, c);
		if (c == '[') {
			const std::uint32_t level = bracket_level('[');
			if (level != not_a_bracket) {
				token.kind = Tok::String;
				token.text.first = strings_size();
				long_text(level, true);
				token.text.count = strings_size() - token.text.first;
				return;
			}
			if (peek(1) == '=') not_understood(at_, "a long string's opening bracket is not complete");
		}
		++at_;
		const auto symbol = [&](Tok kind) { token.kind = kind; };
		switch (c) {
		case '=': if (take('=')) return symbol(Tok::Equal); break;
		case '<':
			if (take('=')) return symbol(Tok::LessEqual);
			if (take('<')) return symbol(Tok::ShiftLeft);
			break;
		case '>':
			if (take('=')) return symbol(Tok::GreaterEqual);
			if (take('>')) return symbol(Tok::ShiftRight);
			break;
		case '/': if (take('/')) return symbol(Tok::IntDiv); break;
		case '~': if (take('=')) return symbol(Tok::NotEqual); break;
		case ':': if (take(':')) return symbol(Tok::DoubleColon); break;
		case '.':
			if (take('.')) return symbol(take('.') ? Tok::Dots : Tok::Concat);
			break;
		default: break;
		}
		token.kind = Tok::Symbol;
		token.symbol = static_cast<char>(c);
	}

	void name(Token& token)
	{
		const std::uint32_t begin = at_;
		while (is_letter(peek()) || is_digit(peek())) ++at_;
		const std::string_view text = text_.substr(begin, at_ - begin);
		token.kind = Tok::Name;
		for (std::size_t i = 0; i < std::size(words); ++i)
			if (words[i] == text) token.kind = static_cast<Tok>(i);
	}

	// Takes more than a number can be, as Lua does, and then asks what it is worth: `3x` is one malformed number.
	void numeral(Token& token)
	{
		const std::uint32_t begin = at_;
		const bool hex = peek() == '0' && (peek(1) == 'x' || peek(1) == 'X');
		if (hex) at_ += 2;
		const char exponent = hex ? 'p' : 'e';
		for (;;) {
			const int c = peek();
			if (c == exponent || c == exponent - 'a' + 'A') {
				++at_;
				if (peek() == '+' || peek() == '-') ++at_;
			} else if (hex_value(c) >= 0 || c == '.') {
				++at_;
			} else {
				break;
			}
		}
		if (is_letter(peek())) ++at_;
		const std::string_view text = text_.substr(begin, at_ - begin);
		if (whole_number(text, hex, token.integer)) {
			token.kind = Tok::Integer;
			return;
		}
		// strtod, as Lua uses: it reads hexadecimal ones too, and the phone's library has no from_chars for a double. It wants
		// the decimal point of the program's locale, which Lua also allows for.
		std::string number(text);
		if (const auto point = number.find('.'); point != std::string::npos) number.replace(point, 1, std::localeconv()->decimal_point);
		char* stopped = nullptr;
		token.number = std::strtod(number.c_str(), &stopped);
		if (stopped != number.c_str() + number.size()) not_understood(begin, "malformed number");
		token.kind = Tok::Number;
	}

	// A decimal one too large is a float instead; a hexadecimal one wraps around.
	static bool whole_number(std::string_view text, bool hex, std::int64_t& out)
	{
		if (hex) text.remove_prefix(2);
		if (text.empty()) return false;
		constexpr std::uint64_t largest = std::numeric_limits<std::int64_t>::max();
		std::uint64_t value = 0;
		for (const char c : text) {
			const int digit = hex_value(c);
			if (digit < 0 || (!hex && digit > 9)) return false;
			const auto add = static_cast<std::uint64_t>(digit);
			if (hex) {
				value = value * 16 + add;
			} else {
				if (value > (largest - add) / 10) return false;
				value = value * 10 + add;
			}
		}
		out = static_cast<std::int64_t>(value);
		return true;
	}

	void quoted(Token& token, int quote)
	{
		const std::uint32_t begin = at_;
		token.kind = Tok::String;
		token.text.first = strings_size();
		++at_;
		for (;;) {
			const int c = peek();
			if (c == end || is_newline(c)) not_understood(begin, "unfinished string");
			if (c == quote) break;
			if (c == '\\') {
				escape();
				continue;
			}
			put(c);
			++at_;
		}
		++at_;
		token.text.count = strings_size() - token.text.first;
	}

	void escape()
	{
		const std::uint32_t begin = at_;
		++at_;
		const int c = peek();
		if (c == end) return; // The string is unfinished; quoted() says so.
		if (is_newline(c)) {
			newline();
			return put('\n');
		}
		if (is_digit(c)) {
			int value = 0;
			for (int i = 0; i < 3 && is_digit(peek()); ++i, ++at_) value = value * 10 + (peek() - '0');
			if (value > 255) not_understood(begin, "decimal escape too large");
			return put(value);
		}
		++at_;
		switch (c) {
		case 'a': return put('\a');
		case 'b': return put('\b');
		case 'f': return put('\f');
		case 'n': return put('\n');
		case 'r': return put('\r');
		case 't': return put('\t');
		case 'v': return put('\v');
		case '\\':
		case '"':
		case '\'': return put(c);
		case 'x': {
			const int high = hex_digit();
			return put(high * 16 + hex_digit());
		}
		case 'u': return utf8_escape();
		case 'z':
			while (is_space(peek())) {
				if (is_newline(peek())) newline();
				else ++at_;
			}
			return;
		default: not_understood(begin, "invalid escape sequence");
		}
	}

	int hex_digit()
	{
		const int value = hex_value(peek());
		if (value < 0) not_understood(at_, "hexadecimal digit expected");
		++at_;
		return value;
	}

	// \u{...} up to 2^31, in the older, longer UTF-8 where it needs it.
	void utf8_escape()
	{
		if (!take('{')) not_understood(at_, "missing '{'");
		auto value = static_cast<std::uint32_t>(hex_digit());
		while (hex_value(peek()) >= 0) {
			if (value > (0x7FFFFFFFu >> 4)) not_understood(at_, "UTF-8 value too large");
			value = value * 16 + static_cast<std::uint32_t>(hex_digit());
		}
		if (!take('}')) not_understood(at_, "missing '}'");
		if (value < 0x80) return put(static_cast<int>(value));
		int bytes[6];
		int count = 0;
		std::uint32_t fits = 0x3f; // The largest value the first byte still has room for.
		do {
			bytes[count++] = static_cast<int>(0x80 | (value & 0x3f));
			value >>= 6;
			fits >>= 1;
		} while (value > fits);
		put(static_cast<int>(((~fits << 1) | value) & 0xff));
		while (count > 0) put(bytes[--count]);
	}

	// The number of `=` when a long bracket (`[[`, `[==[`) stands here.
	[[nodiscard]] std::uint32_t bracket_level(char bracket) const
	{
		std::uint32_t level = 0;
		while (peek(1 + level) == '=') ++level;
		return peek(1 + level) == bracket ? level : not_a_bracket;
	}

	// From the opening long bracket to after the closing one. Gives the span between them.
	Span long_text(std::uint32_t level, bool keep)
	{
		const std::uint32_t begin = at_;
		at_ += level + 2;
		if (is_newline(peek())) newline(); // A line's end right after the bracket is not part of it.
		Span inside{at_, at_};
		for (;;) {
			const int c = peek();
			if (c == end) not_understood(begin, keep ? "unfinished long string" : "unfinished long comment");
			if (is_newline(c)) {
				newline();
				if (keep) put('\n');
				continue;
			}
			if (c == ']') {
				const std::uint32_t closing = bracket_level(']');
				if (closing == level) {
					inside.end = at_;
					at_ += level + 2;
					return inside;
				}
				// Past the `=`, but not past a second bracket: it may open the right one. Each is looked at once or twice.
				do {
					if (keep) put(peek());
					++at_;
				} while (peek() == '=');
				continue;
			}
			if (keep) put(c);
			++at_;
		}
	}

	void comment()
	{
		Comment made;
		made.span.begin = at_;
		at_ += 2;
		const std::uint32_t level = peek() == '[' ? bracket_level('[') : not_a_bracket;
		if (level != not_a_bracket) {
			made.long_form = true;
			made.text = long_text(level, false);
		} else {
			made.text.begin = at_;
			while (peek() != end && !is_newline(peek())) ++at_;
			made.text.end = at_;
		}
		made.span.end = at_;
		tree_.comments_.push_back(made);
	}

	void put(int c) { tree_.strings_.push_back(static_cast<char>(c)); }
	[[nodiscard]] std::uint32_t strings_size() const { return static_cast<std::uint32_t>(tree_.strings_.size()); }

	SyntaxTree& tree_;
	std::string_view text_;
	std::uint32_t at_ = 0;
};

namespace {

struct Precedence {
	int left = 0;
	int right = 0; // Lower than the left one: a ^ b ^ c is a ^ (b ^ c).
};
constexpr int unary_precedence = 12;

constexpr Precedence precedence_of(Operator op)
{
	switch (op) {
	case Operator::Or: return {1, 1};
	case Operator::And: return {2, 2};
	case Operator::Equal:
	case Operator::NotEqual:
	case Operator::Less:
	case Operator::LessEqual:
	case Operator::Greater:
	case Operator::GreaterEqual: return {3, 3};
	case Operator::BitOr: return {4, 4};
	case Operator::BitXor: return {5, 5};
	case Operator::BitAnd: return {6, 6};
	case Operator::ShiftLeft:
	case Operator::ShiftRight: return {7, 7};
	case Operator::Concat: return {9, 8};
	case Operator::Add:
	case Operator::Sub: return {10, 10};
	case Operator::Mul:
	case Operator::Div:
	case Operator::FloorDiv:
	case Operator::Mod: return {11, 11};
	case Operator::Pow: return {14, 13};
	default: return {};
	}
}

Operator unary_operator(const Token& token)
{
	if (token.kind == Tok::Not) return Operator::Not;
	if (token.kind != Tok::Symbol) return Operator::None;
	switch (token.symbol) {
	case '-': return Operator::Negate;
	case '~': return Operator::BitNot;
	case '#': return Operator::Length;
	default: return Operator::None;
	}
}

Operator binary_operator(const Token& token)
{
	switch (token.kind) {
	case Tok::And: return Operator::And;
	case Tok::Or: return Operator::Or;
	case Tok::IntDiv: return Operator::FloorDiv;
	case Tok::Concat: return Operator::Concat;
	case Tok::Equal: return Operator::Equal;
	case Tok::NotEqual: return Operator::NotEqual;
	case Tok::LessEqual: return Operator::LessEqual;
	case Tok::GreaterEqual: return Operator::GreaterEqual;
	case Tok::ShiftLeft: return Operator::ShiftLeft;
	case Tok::ShiftRight: return Operator::ShiftRight;
	case Tok::Symbol: break;
	default: return Operator::None;
	}
	switch (token.symbol) {
	case '+': return Operator::Add;
	case '-': return Operator::Sub;
	case '*': return Operator::Mul;
	case '%': return Operator::Mod;
	case '^': return Operator::Pow;
	case '/': return Operator::Div;
	case '&': return Operator::BitAnd;
	case '|': return Operator::BitOr;
	case '~': return Operator::BitXor;
	case '<': return Operator::Less;
	case '>': return Operator::Greater;
	default: return Operator::None;
	}
}

// Collects a list while what is in it is read, which may make lists of its own: all of them share one stack.
template <typename T>
class Gather {
public:
	explicit Gather(std::vector<T>& stack) : stack_(stack), base_(stack.size()) {}
	void add(const T& item) { stack_.push_back(item); }
	List<T> put_into(std::vector<T>& all)
	{
		const auto begin = stack_.begin() + static_cast<std::ptrdiff_t>(base_);
		const List<T> list{static_cast<std::uint32_t>(all.size()), static_cast<std::uint32_t>(stack_.size() - base_)};
		all.insert(all.end(), begin, stack_.end());
		stack_.erase(begin, stack_.end());
		return list;
	}

private:
	std::vector<T>& stack_;
	std::size_t base_;
};

} // namespace

class Parser {
public:
	Parser(SyntaxTree& tree, const ParseLimits& limits) : tree_(tree), limits_(limits), lexer_(tree) {}

	void run()
	{
		advance();
		tree_.main_ = block();
		if (!is(Tok::EndOfText)) unexpected("the end of the script");
	}

private:
	// One level of nesting, counted where Lua's enterlevel counts it: every way to recurse goes through a statement or an
	// expression.
	class Level {
	public:
		explicit Level(Parser& parser) : parser_(parser)
		{
			if (parser.nesting_ >= parser.limits_.nesting) parser.too_deep(parser.token_.span.begin);
			++parser.nesting_;
		}
		~Level() { --parser_.nesting_; }
		Level(const Level&) = delete;
		Level& operator=(const Level&) = delete;

	private:
		Parser& parser_;
	};

	// ---- Tokens ----

	void advance()
	{
		last_end_ = token_.span.end;
		if (has_ahead_) {
			token_ = ahead_;
			has_ahead_ = false;
		} else {
			token_ = lexer_.next();
		}
	}
	const Token& ahead()
	{
		if (!has_ahead_) {
			ahead_ = lexer_.next();
			has_ahead_ = true;
		}
		return ahead_;
	}
	[[nodiscard]] bool is(Tok kind) const { return token_.kind == kind; }
	[[nodiscard]] bool is(char symbol) const { return token_.kind == Tok::Symbol && token_.symbol == symbol; }
	template <typename What>
	bool take(What what)
	{
		if (!is(what)) return false;
		advance();
		return true;
	}
	void expect(char symbol)
	{
		if (!take(symbol)) unexpected(std::string{'\'', symbol, '\''});
	}
	void expect(Tok word)
	{
		if (!take(word)) unexpected("'" + std::string(words[static_cast<std::size_t>(word)]) + "'");
	}
	// What closes the thing opened at `open`.
	template <typename What>
	void close(What what, std::uint32_t open)
	{
		if (take(what)) return;
		std::string name;
		if constexpr (std::is_same_v<What, char>) name = what;
		else name = words[static_cast<std::size_t>(what)];
		unexpected("'" + name + "' for what line " + std::to_string(tree_.place(open).line) + " opens");
	}
	Span expect_name()
	{
		if (!is(Tok::Name)) unexpected("a name");
		const Span span = token_.span;
		advance();
		return span;
	}
	[[noreturn]] void unexpected(const std::string& wanted) const
	{
		// At most a few words of the text: a token can be the whole of it. A byte that is not printable ASCII is written as
		// Lua writes one, <\239>, so that a message is one line of valid UTF-8 wherever it is cut.
		std::string found;
		for (const char c : tree_.source(token_.span)) {
			if (found.size() >= 40) {
				found += "...";
				break;
			}
			if (c >= ' ' && c <= '~') found += c;
			else found += "<\\" + std::to_string(static_cast<unsigned char>(c)) + ">";
		}
		not_understood(token_.span.begin,
			wanted + " expected, " + (is(Tok::EndOfText) ? "the text ends" : "not '" + found + "'"));
	}
	[[noreturn]] void too_deep(std::uint32_t offset) const { throw Stop{NotAnalysed::Reason::TooDeep, offset, {}}; }

	// ---- Nodes ----

	template <typename T>
	static Id<T> put(std::vector<T>& all, const T& made)
	{
		all.push_back(made);
		return {static_cast<std::uint32_t>(all.size() - 1)};
	}
	template <typename T>
	void cover(int& height, Id<T> child) const
	{
		if (child) height = std::max(height, int{tree_[child].height});
	}
	void cover(int& height, Id<Function> child) const
	{
		if (child) cover(height, tree_[child].body);
	}
	template <typename T>
	void cover(int& height, List<Id<T>> children) const
	{
		for (const Id<T> child : tree_.all(children)) cover(height, child);
	}
	std::uint16_t above(int height, Span span) const
	{
		if (height >= limits_.height) too_deep(span.begin);
		return static_cast<std::uint16_t>(height + 1);
	}

	Id<Expr> add(Expr& made, std::uint32_t begin)
	{
		made.span = {begin, last_end_};
		int height = 0;
		cover(height, made.left);
		cover(height, made.right);
		cover(height, made.arguments);
		cover(height, made.function);
		for (const TableField& field : tree_.all(made.fields)) {
			cover(height, field.key);
			cover(height, field.value);
		}
		made.height = above(height, made.span);
		return put(tree_.exprs_, made);
	}
	Id<Stmt> add(Stmt& made, std::uint32_t begin)
	{
		made.span = {begin, last_end_};
		int height = 0;
		cover(height, made.targets);
		cover(height, made.values);
		cover(height, made.condition);
		cover(height, made.block);
		cover(height, made.function);
		for (const Clause& clause : tree_.all(made.clauses)) {
			cover(height, clause.condition);
			cover(height, clause.block);
		}
		made.height = above(height, made.span);
		return put(tree_.stmts_, made);
	}

	// ---- Statements ----

	[[nodiscard]] bool block_ends() const
	{
		return is(Tok::Else) || is(Tok::ElseIf) || is(Tok::End) || is(Tok::Until) || is(Tok::EndOfText);
	}

	Id<Block> block()
	{
		Block made;
		made.span.begin = last_end_;
		Gather<Id<Stmt>> statements(stmt_stack_);
		int height = 0;
		while (!block_ends()) {
			if (take(';')) continue;
			const Id<Stmt> read = statement();
			statements.add(read);
			cover(height, read);
			if (tree_[read].kind == StmtKind::Return) break; // Nothing may follow it.
		}
		made.span.end = token_.span.begin;
		made.statements = statements.put_into(tree_.stmt_lists_);
		made.height = above(height, made.span);
		return put(tree_.blocks_, made);
	}

	Id<Stmt> statement()
	{
		const Level level(*this);
		const std::uint32_t begin = token_.span.begin;
		Stmt made;
		switch (token_.kind) {
		case Tok::If: if_statement(made, begin); break;
		case Tok::While:
			advance();
			made.kind = StmtKind::While;
			made.condition = expression();
			expect(Tok::Do);
			made.block = block();
			close(Tok::End, begin);
			break;
		case Tok::Do:
			advance();
			made.kind = StmtKind::Do;
			made.block = block();
			close(Tok::End, begin);
			break;
		case Tok::For: for_statement(made, begin); break;
		case Tok::Repeat:
			advance();
			made.kind = StmtKind::Repeat;
			made.block = block();
			close(Tok::Until, begin);
			made.condition = expression();
			break;
		case Tok::Function: function_statement(made, begin); break;
		case Tok::Local: local_statement(made); break;
		case Tok::DoubleColon:
			advance();
			made.kind = StmtKind::Label;
			made.name = expect_name();
			if (!take(Tok::DoubleColon)) unexpected("'::'");
			break;
		case Tok::Return:
			advance();
			made.kind = StmtKind::Return;
			if (!block_ends() && !is(';')) made.values = expressions();
			take(';');
			break;
		case Tok::Break:
			advance();
			made.kind = StmtKind::Break;
			break;
		case Tok::Goto:
			advance();
			made.kind = StmtKind::Goto;
			made.name = expect_name();
			break;
		default: expression_statement(made); break;
		}
		return add(made, begin);
	}

	void if_statement(Stmt& made, std::uint32_t begin)
	{
		made.kind = StmtKind::If;
		Gather<Clause> clauses(clause_stack_);
		do {
			advance(); // `if` or `elseif`
			Clause clause;
			clause.condition = expression();
			expect(Tok::Then);
			clause.block = block();
			clauses.add(clause);
		} while (is(Tok::ElseIf));
		if (take(Tok::Else)) clauses.add({{}, block()});
		close(Tok::End, begin);
		made.clauses = clauses.put_into(tree_.clauses_);
	}

	void for_statement(Stmt& made, std::uint32_t begin)
	{
		advance();
		Gather<LocalName> names(name_stack_);
		names.add({expect_name()});
		if (take('=')) {
			made.kind = StmtKind::NumericFor;
			Gather<Id<Expr>> values(expr_stack_);
			values.add(expression());
			expect(',');
			values.add(expression());
			if (take(',')) values.add(expression());
			made.values = values.put_into(tree_.expr_lists_);
		} else {
			made.kind = StmtKind::GenericFor;
			while (take(',')) names.add({expect_name()});
			if (!is(Tok::In)) unexpected("'=' or 'in'");
			advance();
			made.values = expressions();
		}
		made.names = names.put_into(tree_.names_);
		expect(Tok::Do);
		made.block = block();
		close(Tok::End, begin);
	}

	void function_statement(Stmt& made, std::uint32_t begin)
	{
		advance();
		made.kind = StmtKind::Function;
		const std::uint32_t name_begin = token_.span.begin;
		Id<Expr> target = plain_name();
		bool method = false;
		while (!method && (is('.') || is(':'))) {
			method = is(':');
			advance();
			target = field(target, name_begin);
		}
		Gather<Id<Expr>> targets(expr_stack_);
		targets.add(target);
		made.targets = targets.put_into(tree_.expr_lists_);
		made.function = function_rest(begin, method);
	}

	void local_statement(Stmt& made)
	{
		advance();
		Gather<LocalName> names(name_stack_);
		if (is(Tok::Function)) {
			const std::uint32_t begin = token_.span.begin;
			advance();
			made.kind = StmtKind::LocalFunction;
			names.add({expect_name()});
			made.names = names.put_into(tree_.names_);
			made.function = function_rest(begin, false);
			return;
		}
		made.kind = StmtKind::Local;
		do {
			LocalName name{expect_name()};
			if (take('<')) {
				const Span attribute = expect_name();
				const std::string_view word = tree_.source(attribute);
				if (word == "const") name.attribute = Attribute::Const;
				else if (word == "close") name.attribute = Attribute::Close;
				else not_understood(attribute.begin, "unknown attribute");
				expect('>');
			}
			names.add(name);
		} while (take(','));
		made.names = names.put_into(tree_.names_);
		if (take('=')) made.values = expressions();
	}

	// A call or an assignment.
	void expression_statement(Stmt& made)
	{
		Id<Expr> first = suffixed();
		Gather<Id<Expr>> parts(expr_stack_);
		parts.add(first);
		if (!is('=') && !is(',')) {
			const ExprKind kind = tree_[first].kind;
			if (kind != ExprKind::Call && kind != ExprKind::MethodCall) unexpected("a statement");
			made.kind = StmtKind::Call;
			made.values = parts.put_into(tree_.expr_lists_);
			return;
		}
		made.kind = StmtKind::Assign;
		require_target(first);
		while (take(',')) {
			const Id<Expr> next = suffixed();
			require_target(next);
			parts.add(next);
		}
		made.targets = parts.put_into(tree_.expr_lists_);
		expect('=');
		made.values = expressions();
	}
	void require_target(Id<Expr> id) const
	{
		const Expr& expr = tree_[id];
		if (expr.kind != ExprKind::Name && expr.kind != ExprKind::Field && expr.kind != ExprKind::Index)
			not_understood(expr.span.begin, "this cannot be assigned to");
	}

	// ---- Expressions ----

	List<Id<Expr>> expressions()
	{
		Gather<Id<Expr>> list(expr_stack_);
		do list.add(expression());
		while (take(','));
		return list.put_into(tree_.expr_lists_);
	}

	// Reads on while the operators bind tighter than `limit`. The nodes are made in functions of their own, here and in
	// suffixed(), so that none lies on the stack while what is inside it is read.
	Id<Expr> expression(int limit = 0)
	{
		const Level level(*this);
		const std::uint32_t begin = token_.span.begin;
		const Operator prefix = unary_operator(token_);
		Id<Expr> left = prefix == Operator::None ? simple() : unary(prefix);
		for (;;) {
			const Operator op = binary_operator(token_);
			if (op == Operator::None || precedence_of(op).left <= limit) return left;
			const Span sign = token_.span;
			advance();
			const Id<Expr> right = expression(precedence_of(op).right);
			left = add_binary(op, sign, left, right, begin);
		}
	}
	Id<Expr> unary(Operator op)
	{
		const Span sign = token_.span;
		advance();
		const Id<Expr> of = expression(unary_precedence);
		return add_unary(op, sign, of);
	}
	Id<Expr> add_unary(Operator op, Span sign, Id<Expr> of)
	{
		Expr made;
		made.kind = ExprKind::Unary;
		made.op = op;
		made.token = sign;
		made.left = of;
		return add(made, sign.begin);
	}
	Id<Expr> add_binary(Operator op, Span sign, Id<Expr> left, Id<Expr> right, std::uint32_t begin)
	{
		Expr made;
		made.kind = ExprKind::Binary;
		made.op = op;
		made.token = sign;
		made.left = left;
		made.right = right;
		return add(made, begin);
	}

	Id<Expr> simple()
	{
		if (is(Tok::Function)) return function_expression();
		if (is('{')) return table();
		if (is(Tok::Name) || is('(')) return suffixed();
		return literal();
	}
	Id<Expr> function_expression()
	{
		const std::uint32_t begin = token_.span.begin;
		advance();
		const Id<Function> function = function_rest(begin, false);
		Expr made;
		made.kind = ExprKind::Function;
		made.function = function;
		return add(made, begin);
	}
	Id<Expr> literal()
	{
		Expr made;
		switch (token_.kind) {
		case Tok::Number:
			made.kind = ExprKind::Number;
			made.number = token_.number;
			break;
		case Tok::Integer:
			made.kind = ExprKind::Integer;
			made.integer = token_.integer;
			break;
		case Tok::String:
			made.kind = ExprKind::String;
			made.text = token_.text;
			break;
		case Tok::Nil: made.kind = ExprKind::Nil; break;
		case Tok::True: made.kind = ExprKind::True; break;
		case Tok::False: made.kind = ExprKind::False; break;
		case Tok::Dots: made.kind = ExprKind::Vararg; break;
		default: unexpected("an expression");
		}
		const std::uint32_t begin = token_.span.begin;
		advance();
		return add(made, begin);
	}

	// A name or a parenthesis, and every .name, [key], :name(...) and (...) after it.
	Id<Expr> suffixed()
	{
		const std::uint32_t begin = token_.span.begin;
		Id<Expr> so_far;
		if (is(Tok::Name)) {
			so_far = plain_name();
		} else if (take('(')) {
			const Id<Expr> inside = expression();
			close(')', begin);
			so_far = add_part(ExprKind::Paren, inside, {}, {}, {}, begin);
		} else {
			unexpected("an expression");
		}
		for (;;) {
			if (take('.')) {
				so_far = field(so_far, begin);
			} else if (is('[')) {
				const std::uint32_t open = token_.span.begin;
				advance();
				const Id<Expr> key = expression();
				close(']', open);
				so_far = add_part(ExprKind::Index, so_far, {}, key, {}, begin);
			} else if (take(':')) {
				const Span name = expect_name();
				if (!at_arguments()) unexpected("a method's arguments");
				const List<Id<Expr>> given = arguments();
				so_far = add_part(ExprKind::MethodCall, so_far, name, {}, given, begin);
			} else if (at_arguments()) {
				const List<Id<Expr>> given = arguments();
				so_far = add_part(ExprKind::Call, so_far, {}, {}, given, begin);
			} else {
				return so_far;
			}
		}
	}
	Id<Expr> plain_name()
	{
		const Span name = expect_name();
		return add_part(ExprKind::Name, {}, name, {}, {}, name.begin);
	}
	// The name after a `.` (or a method's `:`) that was just read.
	Id<Expr> field(Id<Expr> of, std::uint32_t begin)
	{
		const Span name = expect_name();
		return add_part(ExprKind::Field, of, name, {}, {}, begin);
	}
	Id<Expr> add_part(ExprKind kind, Id<Expr> left, Span token, Id<Expr> right, List<Id<Expr>> given, std::uint32_t begin)
	{
		Expr made;
		made.kind = kind;
		made.left = left;
		made.token = token;
		made.right = right;
		made.arguments = given;
		return add(made, begin);
	}

	[[nodiscard]] bool at_arguments() const { return is('(') || is('{') || is(Tok::String); }
	List<Id<Expr>> arguments()
	{
		const std::uint32_t open = token_.span.begin;
		if (take('(')) {
			if (take(')')) return {};
			const List<Id<Expr>> list = expressions();
			close(')', open);
			return list;
		}
		// One string or one table, without parentheses.
		Gather<Id<Expr>> only(expr_stack_);
		only.add(simple());
		return only.put_into(tree_.expr_lists_);
	}

	Id<Expr> table()
	{
		const std::uint32_t begin = token_.span.begin;
		advance();
		Gather<TableField> fields(field_stack_);
		while (!is('}')) {
			TableField made;
			if (is('[')) {
				const std::uint32_t open = token_.span.begin;
				advance();
				made.kind = TableField::Kind::Keyed;
				made.key = expression();
				close(']', open);
				expect('=');
			} else if (is(Tok::Name) && ahead().kind == Tok::Symbol && ahead().symbol == '=') {
				made.kind = TableField::Kind::Named;
				made.name = token_.span;
				advance();
				advance();
			}
			made.value = expression();
			fields.add(made);
			if (!take(',') && !take(';')) break;
		}
		close('}', begin);
		Expr made;
		made.kind = ExprKind::Table;
		made.fields = fields.put_into(tree_.fields_);
		return add(made, begin);
	}

	// Everything after `function` and its name, which began at `begin`.
	Id<Function> function_rest(std::uint32_t begin, bool method)
	{
		Function made;
		made.method = method;
		expect('(');
		Gather<LocalName> parameters(name_stack_);
		if (!is(')')) {
			do {
				if (take(Tok::Dots)) made.vararg = true;
				else parameters.add({expect_name()});
			} while (!made.vararg && take(','));
		}
		made.parameters = parameters.put_into(tree_.names_);
		expect(')');
		made.body = block();
		close(Tok::End, begin);
		made.span = {begin, last_end_};
		return put(tree_.functions_, made);
	}

	SyntaxTree& tree_;
	ParseLimits limits_;
	Lexer lexer_;
	Token token_;
	Token ahead_;
	bool has_ahead_ = false;
	std::uint32_t last_end_ = 0;
	int nesting_ = 0;
	std::vector<Id<Expr>> expr_stack_;
	std::vector<Id<Stmt>> stmt_stack_;
	std::vector<LocalName> name_stack_;
	std::vector<TableField> field_stack_;
	std::vector<Clause> clause_stack_;
};

Place SyntaxTree::place(std::uint32_t offset) const
{
	// The last line that starts at or before it; the first starts at 0.
	const auto after = std::upper_bound(line_starts_.begin(), line_starts_.end(), offset);
	const std::uint32_t start = after == line_starts_.begin() ? 0 : *std::prev(after);
	return {std::max(1, static_cast<int>(after - line_starts_.begin())), static_cast<int>(offset - start) + 1};
}

std::string NotAnalysed::message() const
{
	const std::string at = "line " + std::to_string(place.line) + ", column " + std::to_string(place.column);
	switch (reason) {
	case Reason::TooLarge: return "not analysed: too large (" + detail + ")";
	case Reason::TooDeep: return "not analysed: nested too deeply at " + at;
	case Reason::NotUnderstood: break;
	}
	return "not analysed: " + at + ": " + detail;
}

Parsed parse(std::string_view source, const ParseLimits& limits)
{
	Parsed result;
	// Offsets are 32 bits and heights 16, whatever the limits ask for.
	ParseLimits held = limits;
	held.bytes = std::min<std::size_t>(held.bytes, std::numeric_limits<std::int32_t>::max());
	held.height = std::min<int>(held.height, std::numeric_limits<std::uint16_t>::max());
	if (source.size() > held.bytes) {
		result.problem.reason = NotAnalysed::Reason::TooLarge;
		result.problem.detail = std::to_string(source.size()) + " bytes, at most " + std::to_string(held.bytes);
		return result;
	}
	SyntaxTree& tree = result.tree.emplace();
	tree.source_ = source;
	try {
		Parser(tree, held).run();
	} catch (Stop& stop) {
		result.problem = {stop.reason, tree.place(stop.offset), std::move(stop.detail)};
		result.tree.reset();
	}
	return result;
}

} // namespace engine::scripting::syntax
