// The checker's rules. A script is walked four times: names are resolved to locals and globals, with everything written
// to each; the types of the variables are solved from those writes; what makes a type or a name uncertain is noted, and
// they are solved again until nothing new is; and then findings are made.
//
// Types do not follow the flow of the program: a variable's type covers everything the script writes to it, wherever that
// is, and a field may always be nil still. What is not certain is Unknown, about which nothing is said.

#include <engine/scripting/api_model.h>
#include <engine/scripting/lua_syntax.h>
#include <engine/scripting/script_check.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace engine::scripting::check {

using namespace syntax;

namespace {

struct Type {
	enum class Kind : std::uint8_t {
		Bottom,  // Not known yet, while solving: whatever it is joined with.
		Unknown, // May be anything.
		Nil,
		Basic,    // Any of `basic`
		Global,   // An owner itself: engine, engine.game, math, Vec3
		Value,    // A value of an owner: a Vec3, an Entity
		Array,    // A table of an owner's values
		Function, // One of the API's, or Lua's own
		Self,     // An instance of the script's class
		Class,    // The class itself
	};
	Kind kind = Kind::Bottom;
	std::uint8_t basic = 0;
	bool falsy = false; // It may be nil or false as well.
	int index = -1;     // Global, Value, Array: owners. Function: functions.
	friend bool operator==(const Type&, const Type&) = default;

	[[nodiscard]] bool is(Kind other) const { return kind == other; }
	[[nodiscard]] bool only(std::uint8_t kinds) const { return kind == Kind::Basic && (basic & ~kinds) == 0; }
	[[nodiscard]] bool can_be_falsy() const
	{
		return falsy || kind == Kind::Unknown || kind == Kind::Nil || (kind == Kind::Basic && (basic & Boolean));
	}
};
using Kind = Type::Kind;

constexpr Type unknown{Kind::Unknown, 0, false, -1};
constexpr Type nil{Kind::Nil, 0, false, -1};
constexpr Type basic(std::uint8_t kinds) { return {Kind::Basic, kinds, false, -1}; }

Type join(Type a, Type b)
{
	if (a.is(Kind::Bottom)) return b;
	if (b.is(Kind::Bottom)) return a;
	if (a.is(Kind::Unknown) || b.is(Kind::Unknown)) return unknown;
	if (a.is(Kind::Nil) && b.is(Kind::Nil)) return nil;
	if (a.is(Kind::Nil)) std::swap(a, b);
	if (b.is(Kind::Nil)) {
		a.falsy = true;
		return a;
	}
	if (a.kind != b.kind || a.index != b.index) return unknown;
	a.basic |= b.basic;
	a.falsy |= b.falsy;
	return a;
}

// How a value is used, for what that says about it.
enum class Use : std::uint8_t {
	Value,    // Goes somewhere this does not follow.
	Stored,   // Goes into a variable, whose type it is part of.
	Harmless, // Is read and forgotten: compared, printed, given to an engine function.
	Base,     // Of a field or a call.
	Truth,    // Asked whether it is true, so also whether it is there.
	Presence, // Asked whether it is there: `== nil`, type().
	StoredTruth,    // Goes into a variable that is asked so.
	StoredPresence,
};
bool stored(Use use) { return use == Use::Stored || use == Use::StoredTruth || use == Use::StoredPresence; }
bool asks_truth(Use use) { return use == Use::Truth || use == Use::StoredTruth; }
bool asks_presence(Use use) { return use == Use::Presence || use == Use::StoredPresence; }
bool asks(Use use) { return asks_truth(use) || asks_presence(use); }

// ---- Names that are nearly right ----

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// Without its case and underscores: worldPosition is world_position.
std::string plain(std::string_view name)
{
	std::string made;
	for (const char c : name)
		if (c != '_') made += lower(c);
	return made;
}

// Letters to add, take out, replace or exchange with their neighbour to make one of the other.
int distance(std::string_view a, std::string_view b)
{
	constexpr std::size_t longest = 64;
	if (a.size() > longest || b.size() > longest) return 99;
	std::array<std::array<int, longest + 1>, 3> rows{};
	for (std::size_t j = 0; j <= b.size(); ++j) rows[0][j] = static_cast<int>(j);
	for (std::size_t i = 1; i <= a.size(); ++i) {
		auto& row = rows[i % 3];
		const auto& above = rows[(i - 1) % 3];
		row[0] = static_cast<int>(i);
		for (std::size_t j = 1; j <= b.size(); ++j) {
			row[j] = std::min({above[j] + 1, row[j - 1] + 1, above[j - 1] + (a[i - 1] != b[j - 1])});
			if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) row[j] = std::min(row[j], rows[(i - 2) % 3][j - 2] + 1);
		}
	}
	return rows[a.size() % 3][b.size()];
}

// The nearest of the names offered to it, if one is near enough to be what was meant.
class Nearest {
public:
	explicit Nearest(std::string_view wanted) : wanted_(wanted), plain_(plain(wanted)), best_(wanted.size() <= 4 ? 2 : wanted.size() <= 8 ? 3 : 4) {}
	void offer(std::string_view name)
	{
		if (name == wanted_) return;
		const std::size_t apart = name.size() > wanted_.size() ? name.size() - wanted_.size() : wanted_.size() - name.size();
		int found = 99;
		if (plain(name) == plain_) found = 0;
		else if (apart < static_cast<std::size_t>(best_)) found = distance(wanted_, name);
		if (found < best_ || (found == best_ && !name_.empty() && name < name_)) {
			best_ = found;
			name_ = name;
		}
	}
	[[nodiscard]] const std::string& name() const { return name_; }

private:
	std::string_view wanted_;
	std::string plain_;
	int best_; // Under this.
	std::string name_;
};

// A slip of the hand that makes no word of its own: other case or underscores, two neighbours exchanged, a letter left out
// inside or written twice.
bool slip(std::string_view name, std::string_view meant)
{
	if (name == meant) return false;
	if (plain(name) == plain(meant)) return true;
	if (name.size() == meant.size()) {
		const auto i = static_cast<std::size_t>(std::ranges::mismatch(name, meant).in1 - name.begin());
		return i + 1 < name.size() && name[i] == meant[i + 1] && name[i + 1] == meant[i] && name.substr(i + 2) == meant.substr(i + 2);
	}
	const std::string_view shorter = name.size() < meant.size() ? name : meant;
	const std::string_view longer = name.size() < meant.size() ? meant : name;
	if (longer.size() != shorter.size() + 1) return false;
	const auto i = static_cast<std::size_t>(std::ranges::mismatch(shorter, longer).in1 - shorter.begin());
	if (longer.substr(i + 1) != shorter.substr(i)) return false;
	return name.size() < meant.size() ? i > 0 && i < shorter.size() : i > 0 && longer[i] == longer[i - 1];
}

// A misspelling of a callback, not a word of the script's own. Short names are close to too many words (kick, on_step),
// so for them only slips count.
bool near_callback(std::string_view name, std::string_view callback)
{
	if (name == callback) return false;
	if (callback.size() >= 8 && distance(name, callback) <= (callback.size() >= 12 ? 2 : 1)) return true;
	return slip(name, callback) && name != "star" && name != "stat" && name != "tic" && name != "on_top";
}

// ---- What to say for names a script is likely to try ----

struct Instead {
	std::string_view name, write;
};
constexpr Instead removed_globals[] = {{"io", ""}, {"os", ""}, {"debug", ""}, {"package", ""}, {"dofile", "require"},
	{"loadfile", "require"}, {"warn", "log.warn"}};
constexpr Instead old_globals[] = {{"unpack", "table.unpack"}, {"loadstring", "load"}, {"setfenv", ""}, {"getfenv", ""}, {"bit32", ""}};
// Of Lua's own tables, where a name that is not there may have been added by another script.
constexpr Instead missing_members[] = {{"string.dump", ""}, {"math.pow", "x ^ y"}, {"math.log10", "math.log(x, 10)"},
	{"table.getn", "#t"}, {"string.gfind", "string.gmatch"}};
// Words that a slip in one of Lua's names would make: another script may well have added them.
constexpr std::string_view likely_additions[] = {"coroutine.stats", "math.atn", "table.inset"};

template <std::size_t N>
const Instead* find_instead(const Instead (&list)[N], std::string_view name)
{
	const auto found = std::ranges::find(list, name, &Instead::name);
	return found == std::end(list) ? nullptr : &*found;
}

// Text of a script in a message: printable ASCII, and not all of it.
std::string shown(std::string_view text)
{
	std::string made;
	for (const char c : text.substr(0, 60)) made += c >= ' ' && c <= '~' ? c : '?';
	if (text.size() > 60) made += "...";
	return made;
}

std::string with_article(std::string_view name)
{
	const char first = lower(name.empty() ? 'x' : name.front());
	const bool vowel = first == 'a' || first == 'e' || first == 'i' || first == 'o';
	return (vowel ? "an " : "a ") + std::string(name);
}

class Checker {
public:
	Checker(const SyntaxTree& tree, const ProjectNames& project, const ApiModel& api) : tree_(tree), project_(project), api_(api) {}

	std::vector<Finding> run()
	{
		local_of_.assign(tree_.expr_count(), -1);
		memo_.assign(tree_.expr_count(), {});
		open_.assign(api_.owners.size(), false);
		find_class();
		resolve_block(tree_.main());
		class_open_ |= metatables_reached_; // getmetatable(self).__index is how an instance finds its fields.
		for (int round = 0;; ++round) {
			// Each round only adds to what is uncertain, so this ends; a script made to need many is left alone.
			if (round == 8) return {};
			solve();
			changed_ = false;
			visit_block(tree_.main());
			if (!changed_) break;
		}
		reporting_ = true;
		visit_block(tree_.main());
		if (has_class()) report_callbacks();
		return finish();
	}

private:
	// ---- The script's names ------------------------------------------------------------------------------------------

	// One thing written to a variable.
	struct Write {
		enum class Kind : std::uint8_t {
			Value,    // expr
			Result,   // A call's result number `index`
			Property, // expr, the default a scene may replace by another of its type
			Loop,     // What `for ... in expr` gives for its variable number `index`
			Argument, // Parameter number `index` of the callback number `callback`
			Fixed,    // type
		};
		Kind kind = Kind::Fixed;
		Id<Expr> expr;
		int index = 0;
		int callback = 0;
		Type type;
		int next = -1;
	};
	struct Variable {
		int writes = -1; // The last one, which leads to the others.
		Type type;
	};
	struct Local {
		std::string_view name;
		std::uint32_t declared = 0; // Where its name is.
		std::uint32_t end = 0;      // Of its block.
		int variable = -1;
		Use asked = Use::Stored; // Or StoredTruth or StoredPresence, when it is asked somewhere whether it is there.
		bool indexed = false; // Something in it is reached.
	};
	// A name set on some table of the script: the class, an instance, or one that might be.
	struct FieldInfo {
		int variable = -1;
		bool property = false;
		bool filled = false;  // Something but nil and false is written to it.
		bool takes_self = false; // A function of the class that has a self.
		int functions = 0;    // How often `function Class:name()` or the like defines it.
		Id<Function> method;  // The last of them written with `:`.
	};
	struct Definition { // A function of the class.
		std::string_view name;
		std::uint32_t offset = 0;
		bool takes_self = false;
	};

	int add_variable()
	{
		variables_.push_back({});
		return static_cast<int>(variables_.size()) - 1;
	}
	void add_write(int variable, Write write)
	{
		Variable& into = variables_[static_cast<std::size_t>(variable)];
		write.next = into.writes;
		into.writes = static_cast<int>(writes_.size());
		writes_.push_back(write);
	}
	void add_fixed(int variable, Type type)
	{
		Write write;
		write.type = type;
		add_write(variable, write);
	}
	int declare(std::string_view name, std::uint32_t offset)
	{
		Local made;
		made.name = name;
		made.declared = offset;
		made.end = static_cast<std::uint32_t>(tree_.source().size());
		made.variable = add_variable();
		const int index = static_cast<int>(locals_.size());
		local_at_.emplace(offset, index);
		first_of_name_.emplace(name, index);
		locals_.push_back(made);
		scope_.push_back(index);
		visible_[name].push_back(index);
		if (name == "_ENV") environment_replaced_ = true;
		return index;
	}
	int declare(const LocalName& name) { return declare(tree_.source(name.name), name.name.begin); }
	void leave_scope(std::size_t size, std::uint32_t end)
	{
		while (scope_.size() > size) {
			Local& local = locals_[static_cast<std::size_t>(scope_.back())];
			local.end = end;
			visible_[local.name].pop_back();
			scope_.pop_back();
		}
	}
	Local* local(Id<Expr> expr)
	{
		const int index = local_of_[expr.index];
		return index < 0 ? nullptr : &locals_[static_cast<std::size_t>(index)];
	}

	Id<Expr> bare(Id<Expr> expr) const
	{
		while (tree_[expr].kind == ExprKind::Paren) expr = tree_[expr].left;
		return expr;
	}
	[[nodiscard]] bool is_kind(Id<Expr> expr, ExprKind kind) const { return tree_[bare(expr)].kind == kind; }
	// May give any number of values: only as the last of a list.
	[[nodiscard]] bool gives_several(Id<Expr> expr) const
	{
		const ExprKind kind = tree_[expr].kind;
		return kind == ExprKind::Call || kind == ExprKind::MethodCall || kind == ExprKind::Vararg;
	}
	static bool is_name(std::string_view text)
	{
		if (text.empty() || text.size() > 64 || (text[0] >= '0' && text[0] <= '9')) return false;
		return std::ranges::all_of(text, [](char c) { return lower(c) >= 'a' ? lower(c) <= 'z' : (c >= '0' && c <= '9') || c == '_'; });
	}
	// The name of `a.name` or `a["name"]`, or nothing.
	[[nodiscard]] std::string_view field_name(const Expr& expr) const
	{
		if (expr.kind == ExprKind::Field || expr.kind == ExprKind::MethodCall) return tree_.source(expr.token);
		if (expr.kind != ExprKind::Index || tree_[expr.right].kind != ExprKind::String) return {};
		const std::string_view name = tree_.string(tree_[expr.right]);
		return is_name(name) ? name : std::string_view{};
	}
	[[nodiscard]] std::uint32_t field_offset(const Expr& expr) const
	{
		return expr.kind == ExprKind::Index ? tree_[expr.right].span.begin : expr.token.begin;
	}
	[[nodiscard]] bool is_global(Id<Expr> expr, std::string_view name) const
	{
		const Expr& e = tree_[bare(expr)];
		return e.kind == ExprKind::Name && local_of_[bare(expr).index] < 0 && tree_.source(e.token) == name;
	}
	[[nodiscard]] bool is_globals_table(Id<Expr> expr) const { return is_global(expr, "_G") || is_global(expr, "base"); }

	// The script's class: the table it returns, written out where its local is declared or in the return.
	void find_class()
	{
		const auto statements = tree_.all(tree_[tree_.main()].statements);
		if (statements.empty()) return;
		const Stmt& last = tree_[statements.back()];
		if (last.kind != StmtKind::Return || last.values.count != 1) return;
		main_return_ = &last;
		const Id<Expr> returned = bare(tree_.all(last.values)[0]);
		if (tree_[returned].kind == ExprKind::Table) {
			class_table_ = returned;
			return;
		}
		if (tree_[returned].kind != ExprKind::Name) return;
		const std::string_view name = tree_.source(tree_[returned].token);
		for (const Id<Stmt> id : statements) {
			const Stmt& stmt = tree_[id];
			if (stmt.kind != StmtKind::Local && stmt.kind != StmtKind::LocalFunction) continue;
			const auto names = tree_.all(stmt.names);
			const auto values = tree_.all(stmt.values);
			for (std::size_t i = 0; i < names.size(); ++i) {
				if (tree_.source(names[i].name) != name) continue;
				class_table_ = {};
				class_name_offset_.reset();
				if (i < values.size() && is_kind(values[i], ExprKind::Table)) {
					class_table_ = bare(values[i]);
					class_name_offset_ = names[i].name.begin;
				}
			}
		}
	}
	[[nodiscard]] bool has_class() const { return class_table_ && !class_replaced_; }
	[[nodiscard]] bool is_class_local(Id<Expr> expr) const
	{
		const int index = local_of_[expr.index];
		return index >= 0 && index == class_local_;
	}

	FieldInfo& field_info(std::string_view name)
	{
		FieldInfo& info = fields_[name];
		if (info.variable < 0) info.variable = add_variable();
		return info;
	}
	void write_to_field(std::string_view name, const Write& write)
	{
		FieldInfo& info = field_info(name);
		const bool nothing = write.kind == Write::Kind::Fixed ? write.type.is(Kind::Nil)
			: write.kind == Write::Kind::Value && (is_kind(write.expr, ExprKind::Nil) || is_kind(write.expr, ExprKind::False));
		info.filled |= !nothing;
		add_write(info.variable, write);
	}
	[[nodiscard]] int callback_index(std::string_view name) const
	{
		const auto found = std::ranges::find(api_.callbacks, name);
		return found == api_.callbacks.end() ? -1 : static_cast<int>(found - api_.callbacks.begin());
	}

	void resolve_block(Id<Block> id, Id<Expr> until = {})
	{
		const std::size_t size = scope_.size();
		for (const Id<Stmt> stmt : tree_.all(tree_[id].statements)) resolve_statement(tree_[stmt]);
		if (until) resolve(until); // It sees the block's locals.
		leave_scope(size, until ? tree_[until].span.end : tree_[id].span.end);
	}

	// A function, whose name in the class is `name` when it is one of the class's.
	void resolve_function(Id<Function> id, std::string_view name = {}, bool of_class = false)
	{
		const Function& function = tree_[id];
		const std::size_t size = scope_.size();
		const int callback = of_class ? callback_index(name) : -1;
		int position = 0; // Of a parameter after self.
		if (function.method) {
			const int self = declare("self", function.span.begin);
			add_fixed(locals_[static_cast<std::size_t>(self)].variable, of_class ? Type{Kind::Self, 0, false, -1} : unknown);
		} else if (callback >= 0) {
			position = -1;
		}
		for (const LocalName& parameter : tree_.all(function.parameters)) {
			const int variable = locals_[static_cast<std::size_t>(declare(parameter))].variable;
			if (callback < 0) {
				add_fixed(variable, unknown);
			} else if (position < 0) {
				add_fixed(variable, {Kind::Self, 0, false, -1});
			} else {
				Write write;
				write.kind = Write::Kind::Argument;
				write.index = position;
				write.callback = callback;
				add_write(variable, write);
			}
			++position;
		}
		resolve_block(function.body);
		leave_scope(size, function.span.end);
	}

	// `function Class:name()`, `Class.name = function() end` and `name = function() end` in the class's table.
	void define(std::string_view name, std::uint32_t offset, Id<Function> function)
	{
		FieldInfo& info = field_info(name);
		++info.functions;
		if (tree_[function].method) info.method = function;
		const auto parameters = tree_.all(tree_[function].parameters);
		const bool takes_self = tree_[function].method || (!parameters.empty() && tree_.source(parameters[0].name) == "self");
		definitions_.push_back({name, offset, takes_self});
		const bool callback = callback_index(name) >= 0;
		info.takes_self |= takes_self || callback;
		has_callback_ |= callback;
	}

	// Value number `index` of a list that is written to a variable.
	Write value_at(std::span<const Id<Expr>> values, std::size_t index) const
	{
		Write write;
		if (!values.empty() && index + 1 >= values.size() && gives_several(values.back())) {
			write.kind = Write::Kind::Result;
			write.expr = values.back();
			write.index = static_cast<int>(index - (values.size() - 1));
		} else if (index < values.size()) {
			write.kind = Write::Kind::Value;
			write.expr = values[index];
		} else {
			write.type = nil;
		}
		return write;
	}

	void write_name(Id<Expr> target, const Write& write)
	{
		const std::string_view name = tree_.source(tree_[target].token);
		resolve(target);
		if (Local* const found = local(target)) {
			if (is_class_local(target)) class_replaced_ = true;
			add_write(found->variable, write);
		} else {
			set_globals_.insert(name);
		}
	}

	// A field of anything, which may be the script's class or an instance under another name.
	void write_field(Id<Expr> target, const Write& write)
	{
		const Expr& expr = tree_[target];
		resolve(expr.left);
		if (expr.right) resolve(expr.right);
		const std::string_view name = field_name(expr);
		if (name.empty()) return;
		if (is_globals_table(expr.left)) set_globals_.insert(name);
		else write_to_field(name, write);
	}

	void resolve_statement(const Stmt& stmt)
	{
		const auto values = tree_.all(stmt.values);
		switch (stmt.kind) {
		case StmtKind::Local: {
			for (const Id<Expr> value : values) resolve(value);
			std::size_t i = 0;
			for (const LocalName& name : tree_.all(stmt.names)) {
				const int index = declare(name);
				if (class_name_offset_ && name.name.begin == *class_name_offset_) {
					class_local_ = index;
					add_fixed(locals_[static_cast<std::size_t>(index)].variable, {Kind::Class, 0, false, -1});
				} else {
					add_write(locals_[static_cast<std::size_t>(index)].variable, value_at(values, i));
				}
				++i;
			}
			break;
		}
		case StmtKind::LocalFunction:
			add_fixed(locals_[static_cast<std::size_t>(declare(tree_.all(stmt.names)[0]))].variable, basic(Callable));
			resolve_function(stmt.function);
			break;
		case StmtKind::Function: {
			const Id<Expr> target = tree_.all(stmt.targets)[0];
			Write write;
			write.type = basic(Callable);
			if (tree_[target].kind == ExprKind::Name) {
				write_name(target, write);
				resolve_function(stmt.function);
				break;
			}
			write_field(target, write);
			const bool of_class = is_class_local(tree_[target].left);
			const std::string_view name = field_name(tree_[target]);
			if (of_class) define(name, tree_[target].token.begin, stmt.function);
			resolve_function(stmt.function, name, of_class);
			break;
		}
		case StmtKind::Assign: {
			std::size_t i = 0;
			const auto targets = tree_.all(stmt.targets);
			for (const Id<Expr> target : targets) {
				const Expr& expr = tree_[target];
				const Write write = value_at(values, i);
				if (expr.kind == ExprKind::Name) write_name(target, write);
				else write_field(target, write);
				if (i < values.size()) {
					const Id<Expr> value = bare(values[i]);
					const std::string_view name = expr.kind == ExprKind::Name ? std::string_view{} : field_name(expr);
					const bool of_class = !name.empty() && is_class_local(expr.left);
					if (of_class && name == "properties") resolve_properties(value);
					if (of_class && tree_[value].kind == ExprKind::Function) {
						define(name, field_offset(expr), tree_[value].function);
						resolve_function(tree_[value].function, name, true);
					} else {
						resolve(values[i]);
					}
				} else if (expr.kind != ExprKind::Name && field_name(expr) == "properties" && is_class_local(expr.left)) {
					class_open_ = true;
				}
				++i;
			}
			for (; i < values.size(); ++i) resolve(values[i]);
			break;
		}
		case StmtKind::Call: resolve(values[0]); break;
		case StmtKind::Do: resolve_block(stmt.block); break;
		case StmtKind::While:
			resolve(stmt.condition);
			resolve_block(stmt.block);
			break;
		case StmtKind::Repeat: resolve_block(stmt.block, stmt.condition); break;
		case StmtKind::If:
			for (const Clause& clause : tree_.all(stmt.clauses)) {
				if (clause.condition) resolve(clause.condition);
				resolve_block(clause.block);
			}
			break;
		case StmtKind::NumericFor:
		case StmtKind::GenericFor: {
			for (const Id<Expr> value : values) resolve(value);
			const std::size_t size = scope_.size();
			int i = 0;
			for (const LocalName& name : tree_.all(stmt.names)) {
				const int variable = locals_[static_cast<std::size_t>(declare(name))].variable;
				if (stmt.kind == StmtKind::NumericFor) {
					add_fixed(variable, basic(Number));
				} else {
					Write write;
					write.kind = Write::Kind::Loop;
					write.expr = values[0];
					write.index = i++;
					if (values.size() > 1) write = {Write::Kind::Fixed, {}, 0, 0, unknown, -1};
					add_write(variable, write);
				}
			}
			resolve_block(stmt.block);
			leave_scope(size, stmt.span.end);
			break;
		}
		case StmtKind::Return:
			for (const Id<Expr> value : values) resolve(value);
			break;
		case StmtKind::Break:
		case StmtKind::Goto:
		case StmtKind::Label: break;
		}
	}

	void resolve(Id<Expr> id)
	{
		const Expr& expr = tree_[id];
		switch (expr.kind) {
		case ExprKind::Name: {
			const std::string_view name = tree_.source(expr.token);
			const auto found = visible_.find(name);
			if (found != visible_.end() && !found->second.empty()) {
				local_of_[id.index] = found->second.back();
			} else {
				if (name == "_ENV") environment_replaced_ = true;
				if (name == "load") globals_unknown_ = true; // What it loads can set globals.
				if (name == "getmetatable") metatables_reached_ = true;
				if (name == "require") requires_ = true;
			}
			break;
		}
		case ExprKind::String: {
			const std::string_view text = tree_.string(expr);
			if (is_name(text)) mentioned_.insert(text);
			break;
		}
		case ExprKind::Function: resolve_function(expr.function); break;
		case ExprKind::Table: resolve_table(id); break;
		default:
			if (expr.kind == ExprKind::Field || expr.kind == ExprKind::MethodCall) mentioned_.insert(tree_.source(expr.token));
			if (expr.left) resolve(expr.left);
			if (expr.right) resolve(expr.right);
			// `Class.properties.speed = 1.5`, or its table on its way to where it is changed.
			if (field_name(expr) == "properties" && is_class_local(expr.left)) class_open_ = true;
			for (const Id<Expr> argument : tree_.all(expr.arguments)) resolve(argument);
			break;
		}
	}

	void resolve_table(Id<Expr> id)
	{
		const bool of_class = class_table_ && id == class_table_;
		for (const TableField& field : tree_.all(tree_[id].fields)) {
			if (field.key) resolve(field.key);
			const Id<Expr> value = bare(field.value);
			const std::string_view name = field.kind == TableField::Kind::Named ? tree_.source(field.name) : std::string_view{};
			if (!of_class) {
				resolve(field.value);
				continue;
			}
			if (name.empty()) {
				// An item is no field; a key that is worked out may be any.
				if (field.kind == TableField::Kind::Keyed) class_open_ = true;
				resolve(field.value);
				continue;
			}
			Write write;
			write.kind = Write::Kind::Value;
			write.expr = field.value;
			write_to_field(name, write);
			if (tree_[value].kind == ExprKind::Function) {
				define(name, field.name.begin, tree_[value].function);
				resolve_function(tree_[value].function, name, true);
			} else {
				resolve(field.value);
			}
			if (name == "properties") resolve_properties(value);
		}
	}

	void resolve_properties(Id<Expr> table)
	{
		has_property_ = true;
		if (tree_[table].kind != ExprKind::Table) {
			class_open_ = true;
			return;
		}
		for (const TableField& field : tree_.all(tree_[table].fields)) {
			std::string_view name;
			if (field.kind == TableField::Kind::Named) name = tree_.source(field.name);
			else if (field.key && tree_[field.key].kind == ExprKind::String) name = tree_.string(tree_[field.key]);
			if (!is_name(name)) {
				class_open_ = true;
				continue;
			}
			Write write;
			write.kind = Write::Kind::Property;
			write.expr = field.value;
			FieldInfo& info = field_info(name);
			info.property = true;
			add_write(info.variable, write);
		}
	}

	// ---- Types -------------------------------------------------------------------------------------------------------

	const Owner& owner(int index) const { return api_.owners[static_cast<std::size_t>(index)]; }
	const ApiFunction& function(int index) const { return api_.functions[static_cast<std::size_t>(index)]; }

	Type from_stub(const StubType& written) const
	{
		if (written.any) return unknown;
		Type made;
		if (written.element >= 0) {
			made = {Kind::Array, 0, false, written.element};
		} else if (written.owners.size() == 1 && written.basic == 0) {
			// What another script made of its instance is not known here.
			if (written.owners[0] == api_.script) return unknown;
			made = {Kind::Value, 0, false, written.owners[0]};
		} else if (written.owners.empty() && written.basic != 0) {
			made = basic(written.basic);
		} else {
			return written.nil && written.owners.empty() ? nil : unknown;
		}
		made.falsy = written.nil;
		return made;
	}
	Type from_member(const Member& member) const
	{
		if (member.kind == Member::Kind::Function) return {Kind::Function, 0, false, member.index};
		if (member.kind == Member::Kind::Table) return {Kind::Global, 0, false, member.index};
		return from_stub(member.type);
	}

	// Whether an owner, or its values, has a name; Unsure when the script or another may have changed that.
	enum class Has : std::uint8_t { Yes, No, Unsure };
	Has has(int index, std::string_view name) const
	{
		const Owner& of = owner(index);
		if (open_[static_cast<std::size_t>(index)] || name.starts_with("__") || (!changed_members_.empty() && changed_members_.contains({index, std::string(name)})))
			return Has::Unsure;
		if (metatables_reached_ && (of.kind == Owner::Kind::Type || index == api_.text)) return Has::Unsure;
		if (api_.member(index, name)) return Has::Yes;
		return of.kind == Owner::Kind::Type && (name == "class_check" || name == "class_cast") ? Has::Unsure : Has::No;
	}

	Type global_type(std::string_view name) const
	{
		if (environment_replaced_ || set_globals_.contains(name)) return unknown;
		const Member* const member = api_.global(name);
		return member ? from_member(*member) : unknown;
	}

	Type field_type(const Type& base, std::string_view name) const
	{
		int in = -1;
		switch (base.kind) {
		case Kind::Bottom: return {};
		case Kind::Global:
		case Kind::Value: in = base.index; break;
		case Kind::Basic:
			if (!base.only(Text)) return unknown;
			in = api_.text;
			break;
		case Kind::Self:
		case Kind::Class: return own_field_type(base, name);
		default: return unknown;
		}
		if (has(in, name) != Has::Yes) return unknown;
		const Member& member = *api_.member(in, name);
		// Vec3.x is an error: only a value has it.
		if (base.is(Kind::Global) && owner(in).kind == Owner::Kind::Type && member.kind == Member::Kind::Value) return unknown;
		return from_member(member);
	}
	Type own_field_type(const Type& base, std::string_view name) const
	{
		if (!has_class()) return unknown;
		const bool entity = name == "entity" && base.is(Kind::Self);
		if (entity ? !engine_runs() : class_open_) return unknown;
		const auto found = fields_.find(name);
		if (entity) return found == fields_.end() ? entity_type() : join(variables_[static_cast<std::size_t>(found->second.variable)].type, entity_type());
		if (found == fields_.end() || (base.is(Kind::Class) && found->second.property)) return unknown;
		// `self.target = false` alone is a place kept for something that another script puts there.
		if (!found->second.filled && !found->second.property) return unknown;
		Type made = variables_[static_cast<std::size_t>(found->second.variable)].type;
		if (!made.is(Kind::Bottom) && !made.is(Kind::Unknown) && !made.is(Kind::Nil)) made.falsy = true; // Where it is read, it may not be set yet.
		return made;
	}
	// Whether every self is an instance the engine made: it calls the class, and the script makes none of its own.
	[[nodiscard]] bool engine_runs() const { return !class_given_away_ && (has_callback_ || has_property_); }
	Type entity_type() const
	{
		const Member* const member = api_.member(api_.script, "entity");
		return member ? from_member(*member) : unknown;
	}

	// What a call gives as its result number `index`.
	Type result(Id<Expr> call, int index)
	{
		const Expr& expr = tree_[call];
		if (expr.kind != ExprKind::Call && expr.kind != ExprKind::MethodCall) return unknown;
		Type called = type(expr.left);
		if (expr.kind == ExprKind::MethodCall) called = field_type(called, tree_.source(expr.token));
		if (called.is(Kind::Bottom)) return {};
		if (called.is(Kind::Global) && owner(called.index).kind == Owner::Kind::Type)
			return index == 0 ? Type{Kind::Value, 0, false, called.index} : nil;
		if (!called.is(Kind::Function)) return unknown;
		const ApiFunction& of = function(called.index);
		if (index < static_cast<int>(of.returns.size())) return from_stub(of.returns[static_cast<std::size_t>(index)]);
		return of.result_count >= 0 ? nil : unknown;
	}

	Type type(Id<Expr> id)
	{
		// What stands on the left first, from the innermost out: a chain, `f()()()`, may be hundreds long, and this must not
		// call itself that deep.
		const std::size_t mine = chain_.size();
		for (Id<Expr> inner = id; inner && memo_[inner.index].pass != pass_; inner = tree_[inner].left) chain_.push_back(inner);
		while (chain_.size() > mine) {
			const Id<Expr> next = chain_.back();
			chain_.pop_back();
			const Type made = work_out(next);
			memo_[next.index] = {made, pass_};
		}
		return memo_[id.index].type;
	}

	Type work_out(Id<Expr> id)
	{
		const Expr& expr = tree_[id];
		switch (expr.kind) {
		case ExprKind::Nil: return nil;
		case ExprKind::True:
		case ExprKind::False: return basic(Boolean);
		case ExprKind::Integer: return basic(Integer);
		case ExprKind::Number: return basic(Float);
		case ExprKind::String: return basic(Text);
		case ExprKind::Vararg: return unknown;
		case ExprKind::Function: return basic(Callable);
		case ExprKind::Table: return has_class() && id == class_table_ ? Type{Kind::Class, 0, false, -1} : basic(Table);
		case ExprKind::Paren: return type(expr.left);
		case ExprKind::Name:
			if (const Local* const found = local(id)) {
				const Type made = variables_[static_cast<std::size_t>(found->variable)].type;
				return (made.is(Kind::Self) || made.is(Kind::Class)) && !has_class() ? unknown : made;
			}
			return global_type(tree_.source(expr.token));
		case ExprKind::Field: return field_type(type(expr.left), tree_.source(expr.token));
		case ExprKind::Index: {
			const Type base = type(expr.left);
			if (const std::string_view name = field_name(expr); !name.empty()) return field_type(base, name);
			if (base.is(Kind::Bottom)) return {};
			return base.is(Kind::Array) && !arrays_open_ ? Type{Kind::Value, 0, true, base.index} : unknown;
		}
		case ExprKind::Call:
		case ExprKind::MethodCall: return result(id, 0);
		case ExprKind::Unary: return unary(expr);
		case ExprKind::Binary: return binary(expr);
		}
		return unknown;
	}

	Type unary(const Expr& expr)
	{
		const Type of = type(expr.left);
		if (expr.op == Operator::Not) return basic(Boolean);
		if (of.is(Kind::Bottom)) return {};
		if (expr.op == Operator::Length) return of.only(Text) || of.is(Kind::Array) ? basic(Integer) : unknown;
		if (of.only(Number)) return expr.op == Operator::BitNot ? basic(Integer) : basic(of.basic);
		return expr.op == Operator::Negate && of.is(Kind::Value) ? operated(of, "unm", unknown) : unknown;
	}

	Type binary(const Expr& expr)
	{
		const Type a = type(expr.left), b = type(expr.right);
		switch (expr.op) {
		case Operator::And:
			if (a.is(Kind::Bottom) || a.is(Kind::Nil) || !a.can_be_falsy()) return a.is(Kind::Bottom) || a.is(Kind::Nil) ? a : b;
			return b.is(Kind::Bottom) ? b : join(b, nil);
		case Operator::Or: {
			if (a.is(Kind::Bottom) || !a.can_be_falsy()) return a;
			if (a.is(Kind::Nil)) return b;
			Type kept = a;
			kept.falsy = false;
			return join(kept, b);
		}
		case Operator::Equal: case Operator::NotEqual: case Operator::Less: case Operator::LessEqual: case Operator::Greater:
		case Operator::GreaterEqual: return basic(Boolean);
		default: break;
		}
		if (a.is(Kind::Bottom) || b.is(Kind::Bottom)) return {};
		const bool numbers = a.only(Number) && b.only(Number);
		switch (expr.op) {
		case Operator::Concat: return a.only(Number | Text) && b.only(Number | Text) ? basic(Text) : unknown;
		case Operator::Add: return numbers ? arithmetic(a, b) : operated(a, "add", b);
		case Operator::Sub: return numbers ? arithmetic(a, b) : operated(a, "sub", b);
		case Operator::Mul: {
			if (numbers) return arithmetic(a, b);
			const Type made = operated(a, "mul", b);
			// A number may come first; script_stub_tests tries every `mul(number)` both ways round.
			return made.is(Kind::Unknown) && a.only(Number) ? operated(b, "mul", a) : made;
		}
		case Operator::Div: return numbers ? basic(Float) : operated(a, "div", b);
		case Operator::Pow: return numbers ? basic(Float) : unknown;
		case Operator::Mod:
		case Operator::FloorDiv: return numbers ? arithmetic(a, b) : unknown;
		default: return numbers ? basic(Integer) : unknown;
		}
	}
	static Type arithmetic(const Type& a, const Type& b)
	{
		if (a.basic == Integer && b.basic == Integer) return basic(Integer);
		return basic(a.basic == Float || b.basic == Float ? Float : Number);
	}
	Type operated(const Type& a, std::string_view name, const Type& b) const
	{
		if (!a.is(Kind::Value) || metatables_reached_ || open_[static_cast<std::size_t>(a.index)]) return unknown;
		for (const TypeOperator& known : owner(a.index).operators)
			if (known.name == name && (name == "unm" || (!b.is(Kind::Unknown) && !b.is(Kind::Nil) && fits(known.operand, b)))) return from_stub(known.result);
		return unknown;
	}

	// Whether a value may be what is wanted. Its nil and false are not looked at.
	bool fits(const StubType& wanted, const Type& given) const
	{
		if (wanted.any) return true;
		switch (given.kind) {
		case Kind::Bottom:
		case Kind::Unknown:
		case Kind::Nil: return true;
		case Kind::Basic: return (given.basic & wanted.basic) != 0;
		case Kind::Value:
			if (std::ranges::find(wanted.owners, given.index) != wanted.owners.end()) return true;
			return owner(given.index).kind == Owner::Kind::Shape && (wanted.basic & Table);
		case Kind::Function: return (wanted.basic & Callable) != 0;
		case Kind::Array: return (wanted.basic & Table) || wanted.element == given.index;
		case Kind::Global:
		case Kind::Self:
		case Kind::Class: return (wanted.basic & Table) || std::ranges::find(wanted.owners, api_.script) != wanted.owners.end();
		}
		return true;
	}

	Type written_type(const Write& write)
	{
		switch (write.kind) {
		case Write::Kind::Value: return type(write.expr);
		case Write::Kind::Result: return result(write.expr, write.index);
		case Write::Kind::Property: {
			Type made = type(write.expr);
			if (made.is(Kind::Basic) && (made.basic & Number)) made.basic |= Number;
			return made.is(Kind::Basic) || made.is(Kind::Value) || made.is(Kind::Bottom) ? made : unknown;
		}
		case Write::Kind::Loop: {
			const Expr& call = tree_[write.expr];
			if (call.kind != ExprKind::Call || call.arguments.empty() || write.index > 1) return unknown;
			const Type called = type(call.left);
			if (called.is(Kind::Bottom)) return {};
			if (!called.is(Kind::Function) || (function(called.index).name != "ipairs" && function(called.index).name != "pairs")) return unknown;
			const Type over = type(tree_.all(call.arguments)[0]);
			if (over.is(Kind::Bottom)) return {};
			if (!over.is(Kind::Array) || arrays_open_) return unknown;
			return write.index == 0 ? basic(Integer) : Type{Kind::Value, 0, false, over.index};
		}
		case Write::Kind::Argument: {
			// The script may call it too, with anything.
			const std::string& name = api_.callbacks[static_cast<std::size_t>(write.callback)];
			if (mentioned_.contains(name) || !engine_runs()) return unknown;
			const Member* const member = api_.member(api_.script, name);
			const auto& params = function(member->index).signature.params;
			return static_cast<std::size_t>(write.index) < params.size() ? from_stub(params[static_cast<std::size_t>(write.index)].type) : unknown;
		}
		case Write::Kind::Fixed: break;
		}
		return write.type;
	}

	void solve()
	{
		for (Variable& variable : variables_) variable.type = {};
		// Few scripts need more than four passes. One that does is taken as knowing nothing, which is never wrong.
		constexpr int most = 10;
		bool moving = true;
		for (int i = 0; i < most && moving; ++i) {
			moving = false;
			++pass_;
			for (Variable& variable : variables_) {
				Type made = variable.type;
				for (int at = variable.writes; at >= 0; at = writes_[static_cast<std::size_t>(at)].next)
					made = join(made, written_type(writes_[static_cast<std::size_t>(at)]));
				if (made == variable.type) continue;
				variable.type = made;
				moving = true;
			}
		}
		if (moving)
			for (Variable& variable : variables_) variable.type = unknown;
		++pass_;
	}

	// ---- What makes a name or a type uncertain, and the findings: one walk for both ----------------------------------

	void note(bool& flag)
	{
		changed_ |= !flag;
		flag = true;
	}
	void open_owner(int index)
	{
		if (open_[static_cast<std::size_t>(index)]) return;
		open_[static_cast<std::size_t>(index)] = true;
		changed_ = true;
		for (const auto& [name, member] : owner(index).members)
			if (member.kind == Member::Kind::Table) open_owner(member.index);
	}
	void change_member(int index, std::string_view name) { changed_ |= changed_members_.emplace(index, std::string(name)).second; }
	// It can be changed from now on by something this does not follow.
	void escape(const Type& type)
	{
		if (type.is(Kind::Global)) open_owner(type.index);
		if (type.is(Kind::Value) && owner(type.index).kind == Owner::Kind::Shape) open_owner(type.index);
		if (type.is(Kind::Array)) note(arrays_open_);
		if (type.is(Kind::Self) || type.is(Kind::Class)) note(class_open_);
		if (type.is(Kind::Class)) note(class_given_away_); // `setmetatable({}, Class)` makes an instance.
	}
	// A function of the class that goes where it may be called with another self: `button.on_click = self.open`.
	void hand_on(Id<Expr> value)
	{
		const Expr& expr = tree_[bare(value)];
		const std::string_view name = expr.kind == ExprKind::Field || expr.kind == ExprKind::Index ? field_name(expr) : std::string_view{};
		if (name.empty()) return;
		const Type base = type(expr.left);
		if (base.is(Kind::Self) || base.is(Kind::Class)) strange_self(name);
	}
	void strange_self(std::string_view name)
	{
		const auto found = fields_.find(name);
		if (found == fields_.end() || !found->second.takes_self) return;
		note(class_open_);
		note(class_given_away_);
	}

	void visit_block(Id<Block> id)
	{
		for (const Id<Stmt> stmt : tree_.all(tree_[id].statements)) visit_statement(tree_[stmt]);
	}

	// A value on its way into a variable.
	void visit_stored(Id<Expr> value, const Type& into, Use use)
	{
		if (!reporting_) {
			hand_on(value);
			const Type given = type(value);
			if (given.is(Kind::Self) || given.is(Kind::Class) || ((into.kind != given.kind || into.index != given.index) && !given.is(Kind::Bottom))) escape(given);
		}
		visit(value, use);
	}

	void visit_statement(const Stmt& stmt)
	{
		const auto values = tree_.all(stmt.values);
		switch (stmt.kind) {
		case StmtKind::Local: {
			const auto names = tree_.all(stmt.names);
			for (std::size_t i = 0; i < values.size(); ++i) {
				if (i >= names.size()) {
					visit(values[i], Use::Harmless);
				} else if (class_name_offset_ && names[i].name.begin == *class_name_offset_) {
					visit(values[i], Use::Harmless);
				} else {
					const Local& into = declared_at(names[i].name.begin);
					visit_stored(values[i], variables_[static_cast<std::size_t>(into.variable)].type, into.asked);
				}
			}
			break;
		}
		case StmtKind::LocalFunction: visit_block(tree_[stmt.function].body); break;
		case StmtKind::Function:
			visit_target(tree_.all(stmt.targets)[0], {});
			visit_block(tree_[stmt.function].body);
			break;
		case StmtKind::Assign: {
			const auto targets = tree_.all(stmt.targets);
			for (std::size_t i = 0; i < targets.size(); ++i) {
				visit_target(targets[i], i < values.size() ? values[i] : Id<Expr>{});
			}
			for (std::size_t i = 0; i < values.size(); ++i) {
				const Local* const into = i < targets.size() && tree_[targets[i]].kind == ExprKind::Name ? local(targets[i]) : nullptr;
				const Type base = i < targets.size() && !into && tree_[targets[i]].left ? type(tree_[targets[i]].left) : unknown;
				if (into) visit_stored(values[i], variables_[static_cast<std::size_t>(into->variable)].type, into->asked);
				else if (base.is(Kind::Self)) visit_stored(values[i], own_field_type(base, field_name(tree_[targets[i]])), field_asked(field_name(tree_[targets[i]])));
				else if (base.is(Kind::Class) && field_name(tree_[targets[i]]) == "__index" && type(values[i]).is(Kind::Class)) note(class_open_); // Alone this makes no instance.
				else visit(values[i], Use::Value);
			}
			break;
		}
		case StmtKind::Call: visit(values[0], Use::Harmless); break;
		case StmtKind::Do: visit_block(stmt.block); break;
		case StmtKind::While:
			visit(stmt.condition, Use::Truth);
			visit_block(stmt.block);
			break;
		case StmtKind::Repeat:
			visit_block(stmt.block);
			visit(stmt.condition, Use::Truth);
			break;
		case StmtKind::If:
			for (const Clause& clause : tree_.all(stmt.clauses)) {
				if (clause.condition) visit(clause.condition, Use::Truth);
				visit_block(clause.block);
			}
			break;
		case StmtKind::NumericFor:
		case StmtKind::GenericFor:
			for (const Id<Expr> value : values) visit(value, Use::Harmless);
			visit_block(stmt.block);
			break;
		case StmtKind::Return:
			for (const Id<Expr> value : values) {
				// The script's last line gives the class to the engine.
				visit(value, &stmt == main_return_ ? Use::Harmless : Use::Value);
			}
			break;
		case StmtKind::Break:
		case StmtKind::Goto:
		case StmtKind::Label: break;
		}
	}
	// A `self` stands at its `function`.
	const Local& declared_at(std::uint32_t offset) const { return locals_[static_cast<std::size_t>(local_at_.at(offset))]; }

	// What is written to; `value` when it is certain which one goes there.
	void visit_target(Id<Expr> target, Id<Expr> value)
	{
		const Expr& expr = tree_[target];
		if (expr.kind == ExprKind::Name) return;
		visit(expr.left, Use::Base);
		const std::string_view name = field_name(expr);
		const Type base = type(expr.left);
		if (name.empty()) {
			if (expr.right) visit(expr.right, Use::Harmless);
			if (reporting_) return;
			// `t[key] = value`: any name of t may have been set.
			escape(base);
			if (is_globals_table(expr.left)) note(globals_unknown_);
			return;
		}
		if (reporting_) {
			if (base.is(Kind::Value)) report_assignment(expr, base, name, value);
			return;
		}
		if (base.is(Kind::Global)) {
			change_member(base.index, name);
		} else if (base.is(Kind::Value)) {
			const Member* const member = api_.member(base.index, name);
			if (owner(base.index).kind == Owner::Kind::Shape || (member && member->kind == Member::Kind::Function)) change_member(base.index, name);
		} else if (base.only(Text)) {
			change_member(api_.text, name);
		}
	}

	void visit(Id<Expr> id, Use use)
	{
		const Expr& expr = tree_[id];
		if (!reporting_ && use == Use::Value) {
			escape(type(id));
			hand_on(id);
		}
		switch (expr.kind) {
		case ExprKind::Name: visit_name(id, use); break;
		case ExprKind::Paren: visit(expr.left, use); break;
		case ExprKind::Field:
		case ExprKind::Index:
			visit(expr.left, Use::Base);
			if (field_name(expr).empty()) visit(expr.right, Use::Harmless);
			else visit_field(expr, use);
			break;
		case ExprKind::Call:
		case ExprKind::MethodCall: visit_calls(id); break;
		case ExprKind::Function: visit_block(tree_[expr.function].body); break;
		case ExprKind::Table:
			for (const TableField& field : tree_.all(expr.fields)) {
				if (field.key) visit(field.key, Use::Harmless);
				visit(field.value, Use::Value);
			}
			break;
		case ExprKind::Unary: visit(expr.left, expr.op == Operator::Not ? Use::Truth : Use::Harmless); break;
		case ExprKind::Binary: visit_binary(id, use); break;
		default: break;
		}
	}

	void visit_binary(Id<Expr> id, Use use)
	{
		const Expr& expr = tree_[id];
		if (expr.op == Operator::And || expr.op == Operator::Or) {
			if (!reporting_ && (use == Use::Value || stored(use))) {
				// A table that is one of several things the whole may be is lost sight of.
				const Type whole = type(id);
				hand_on(expr.left);
				hand_on(expr.right);
				for (const Id<Expr> side : {expr.left, expr.right})
					if (const Type given = type(side); given.kind != whole.kind || given.index != whole.index) escape(given);
			}
			visit(expr.left, Use::Truth);
			visit(expr.right, use);
			return;
		}
		const bool equality = expr.op == Operator::Equal || expr.op == Operator::NotEqual;
		visit(expr.left, equality && is_kind(expr.right, ExprKind::Nil) ? Use::Presence : Use::Harmless);
		visit(expr.right, equality && is_kind(expr.left, ExprKind::Nil) ? Use::Presence : Use::Harmless);
	}

	// A variable is asked for, and so is what was written to it, which must then be looked at again.
	void ask(Use& asked, Use use)
	{
		const Use now = asks_presence(use) || asked == Use::StoredPresence ? Use::StoredPresence : Use::StoredTruth;
		changed_ |= asked != now;
		asked = now;
	}
	[[nodiscard]] Use field_asked(std::string_view name) const
	{
		const auto found = tested_fields_.find(name);
		return found == tested_fields_.end() ? Use::Stored : found->second;
	}

	void visit_name(Id<Expr> id, Use use)
	{
		const std::string_view name = tree_.source(tree_[id].token);
		const bool test = asks(use);
		if (Local* const found = local(id)) {
			if (test) ask(found->asked, use);
			if (use == Use::Base) found->indexed = true;
			return;
		}
		if (!reporting_) {
			if (test) tested_globals_.insert(name);
			if ((name == "_G" || name == "base") && (use == Use::Value || stored(use))) note(globals_unknown_);
			return;
		}
		if (test || environment_replaced_ || globals_unknown_ || set_globals_.contains(name) || tested_globals_.contains(name) || api_.global(name)) return;
		report_global(id, name);
	}

	void visit_field(const Expr& expr, Use use)
	{
		const std::string_view name = field_name(expr);
		const Type base = type(expr.left);
		const bool test = asks(use);
		if (base.is(Kind::Self)) {
			if (!reporting_ && test) ask(tested_fields_.emplace(name, Use::Stored).first->second, use);
			if (reporting_ && !test) report_unset(expr, name);
			return;
		}
		int in = -1;
		if (base.is(Kind::Global) || base.is(Kind::Value)) in = base.index;
		else if (base.only(Text)) in = api_.text;
		if (in < 0) {
			if (reporting_ && base.only(Boolean | Number)) report_no_fields(expr, base, name);
			return;
		}
		if (has(in, name) != Has::No) return;
		if (!reporting_) {
			// Asking for a name is how a script finds out whether there is one, so it knows. Unless it is one letter off a
			// yes or no, `if entity.dynamc then`: that is asked for its value.
			if (asks_presence(use) || (asks_truth(use) && !nearly_a_value(in, name))) tested_members_.emplace(in, std::string(name));
			return;
		}
		if (asks_presence(use) || (asks_truth(use) && !nearly_a_value(in, name))) return;
		if (!tested_members_.contains({in, std::string(name)})) report_member(expr, base, in, name);
	}
	[[nodiscard]] std::string nearest_member(int in, std::string_view name) const
	{
		Nearest nearest(name);
		for (const auto& [known, member] : owner(in).members) nearest.offer(known);
		return nearest.name();
	}
	[[nodiscard]] bool nearly_a_value(int in, std::string_view name) const
	{
		const Member* const meant = api_.member(in, nearest_member(in, name));
		return meant && meant->kind == Member::Kind::Value;
	}

	// A script that asks for the type of a variable expects more than is seen here: another may have written to it.
	void doubt(Id<Expr> id)
	{
		if (reporting_) return;
		const Expr& expr = tree_[bare(id)];
		int variable = -1;
		if (const Local* const found = local(bare(id))) {
			variable = found->variable;
		} else if (const std::string_view name = field_name(expr); !name.empty() && type(expr.left).is(Kind::Self)) {
			if (const auto field = fields_.find(name); field != fields_.end()) variable = field->second.variable;
		}
		if (variable < 0 || variables_[static_cast<std::size_t>(variable)].type.is(Kind::Unknown)) return;
		add_fixed(variable, unknown);
		changed_ = true;
	}

	// `f(1)(2):g(3)`, from the first call on: a loop, for the reason type() has one.
	void visit_calls(Id<Expr> id)
	{
		const std::size_t mine = calls_.size();
		for (;; id = tree_[id].left) {
			const ExprKind kind = tree_[id].kind;
			if (kind != ExprKind::Call && kind != ExprKind::MethodCall) break;
			calls_.push_back(id);
		}
		visit(id, Use::Base);
		while (calls_.size() > mine) {
			const Id<Expr> next = calls_.back();
			calls_.pop_back();
			visit_call(next);
		}
	}
	// A call, but for what is called, which has been visited.
	void visit_call(Id<Expr> id)
	{
		const Expr& expr = tree_[id];
		const auto arguments = tree_.all(expr.arguments);
		Type called = type(expr.left);
		if (expr.kind == ExprKind::MethodCall) {
			visit_field(expr, Use::Base);
			called = field_type(called, tree_.source(expr.token));
		}
		std::string_view lua; // Which of Lua's own functions it is.
		if (called.is(Kind::Function) && !function(called.index).checked) lua = function(called.index).name;
		const bool reads = called.is(Kind::Function) &&
			(function(called.index).checked || lua == "type" || lua == "tostring" || lua == "pairs" || lua == "ipairs" || lua == "next" ||
				lua == "rawequal" || lua == "rawlen" || lua == "rawget" || lua == "tonumber" || lua == "table.concat" ||
				lua == "table.sort" || lua == "table.unpack" || lua == "table.remove" || lua == "select");
		if (!reporting_ && expr.kind == ExprKind::Call && !arguments.empty()) {
			// `Class.update(other)`; but `self.open(5)` is a `.` written for `:`.
			const Expr& callee = tree_[bare(expr.left)];
			const std::string_view name = callee.kind == ExprKind::Field || callee.kind == ExprKind::Index ? field_name(callee) : std::string_view{};
			const Type first = type(arguments[0]);
			if (!name.empty() && !first.is(Kind::Self) && (!first.only(Number | Boolean | Text) || first.falsy))
				if (const Type base = type(callee.left); base.is(Kind::Self) || base.is(Kind::Class)) strange_self(name);
		}
		const bool forgives = lua == "pcall" || lua == "xpcall";
		for (std::size_t i = 0; i < arguments.size(); ++i) {
			Use use = reads ? Use::Harmless : Use::Value;
			if (lua == "type" || (lua == "assert" && i == 0)) use = Use::Presence;
			const bool caught = forgives && is_kind(arguments[i], ExprKind::Function);
			caught_ += caught;
			visit(arguments[i], use);
			caught_ -= caught;
			if (lua == "type" || lua == "math.type") doubt(arguments[i]);
		}
		if (reporting_) report_call(expr, called);
	}

	// ---- Findings ----------------------------------------------------------------------------------------------------

	void add(std::uint32_t offset, const char* code, std::string message, std::string suggestion = {}, Severity severity = Severity::Warning)
	{
		if (!reported_.emplace(offset, code).second) return;
		found_.push_back({offset, {1, 1, code, severity, std::move(message), std::move(suggestion)}});
	}
	static std::string did_you_mean(const std::string& name) { return name.empty() ? std::string() : "; did you mean '" + name + "'?"; }

	[[nodiscard]] std::string describe(const Type& type) const
	{
		switch (type.kind) {
		case Kind::Nil: return "nil";
		case Kind::Basic: {
			if (type.basic == Float) return "a fraction";
			std::string made;
			const auto put = [&](const char* name) { made += made.empty() ? name : std::string(" or ") + name; };
			if (type.basic & Number) put("a number");
			if (type.basic & Text) put("a text");
			if (type.basic & Boolean) put("true or false");
			if (type.basic & Table) put("a table");
			if (type.basic & Callable) put("a function");
			return made;
		}
		case Kind::Value: return owner(type.index).kind == Owner::Kind::Shape ? "a table (" + owner(type.index).name + ")" : with_article(owner(type.index).name);
		case Kind::Array: return "a table of " + owner(type.index).name + " values";
		case Kind::Function: return "the function " + function(type.index).name;
		case Kind::Global: return "the table " + owner(type.index).name;
		case Kind::Self:
		case Kind::Class: return "the script's own table";
		default: return "something else";
		}
	}
	[[nodiscard]] std::string describe(const StubType& type) const
	{
		std::string made;
		const auto put = [&](const std::string& name) { made += made.empty() ? name : " or " + name; };
		if ((type.basic & Number) == Integer) put("a whole number");
		else if (type.basic & Number) put("a number");
		if (type.basic & Text) put("a text");
		if (type.basic & Boolean) put("true or false");
		if (type.basic & Table) put("a table");
		if (type.basic & Callable) put("a function");
		for (const int index : type.owners) put(with_article(owner(index).name));
		return made.empty() ? "something else" : made;
	}

	// Enough for any script; one of nothing but wrong names must not take long.
	static constexpr int most_searches = 50;

	void report_global(Id<Expr> id, std::string_view name)
	{
		const std::uint32_t offset = tree_[id].token.begin;
		if (const Instead* const removed = find_instead(removed_globals, name)) {
			const std::string write(removed->write);
			return add(offset, "undefined-global", "scripts have no '" + std::string(name) + "' (the sandbox)" + did_you_mean(write), write);
		}
		if (const Instead* const old = find_instead(old_globals, name)) {
			const std::string write(old->write);
			return add(offset, "undefined-global", "Lua 5.4 has no '" + std::string(name) + "'" + did_you_mean(write), write);
		}
		std::string message = "'" + shown(name) + "' is not set anywhere in this script, so it is nil here";
		// One of that name that is not in reach.
		if (name == "self")
			return add(offset, "undefined-global", "there is no 'self' here: a function has one when it is written with ':', as in function Class:name()");
		if (const auto known = first_of_name_.find(name); known != first_of_name_.end()) {
			const Local& local = locals_[static_cast<std::size_t>(known->second)];
			const bool below = local.declared > offset;
			message += "; the local '" + shown(name) + "' of line " + std::to_string(tree_.place(local.declared).line) +
				(below ? " is declared after it" : " ends before it");
			return add(offset, "undefined-global", std::move(message));
		}
		if (const auto own = fields_.find(name); has_class() && own != fields_.end() && (own->second.property || own->second.functions > 0)) {
			const std::string write = "self." + std::string(name);
			return add(offset, "undefined-global", message + did_you_mean(write), write);
		}
		std::string nearest;
		if (searches_ < most_searches) {
			++searches_;
			Nearest search(name);
			std::size_t offered = 0;
			for (const Local& local : locals_)
				if (local.declared < offset && offset < local.end && ++offered <= 2000) search.offer(local.name);
			for (const std::string_view known : set_globals_)
				if (++offered <= 2000) search.offer(known);
			for (const auto& [known, member] : api_.globals)
				if (!known.starts_with('_') && known != "base") search.offer(known);
			nearest = search.name();
		}
		add(offset, "undefined-global", message + did_you_mean(nearest), nearest);
	}

	// `base` lacks `name`, which `in` would hold.
	void report_member(const Expr& expr, const Type& base, int in, std::string_view name)
	{
		const Owner& of = owner(in);
		const bool lua = of.kind == Owner::Kind::Library;
		std::string nearest = nearest_member(in, name);
		std::string message;
		if (lua) {
			const std::string full = of.name + "." + std::string(name);
			if (requires_) return; // A module may have added it, as may any other script: `string.split`, `math.tau`.
			if (const Instead* const known = find_instead(missing_members, full)) {
				const std::string write(known->write);
				return add(field_offset(expr), "undefined-field", "there is no " + full + did_you_mean(write), write);
			}
			nearest = name.size() < 3 || std::ranges::find(likely_additions, full) != std::end(likely_additions) ? std::string() : slip_of(in, name);
			if (nearest.empty()) return;
		} else if (requires_ && of.kind != Owner::Kind::Shape) {
			nearest = slip_of(in, name); // Likewise: `Vec3.normalize`, close to `normalized`.
			if (nearest.empty()) return;
		}
		std::string suggestion = nearest;
		if (nearest.empty() && of.kind == Owner::Kind::Table) suggestion = elsewhere(name);
		if (base.is(Kind::Global)) message = of.name + " has no '" + shown(name) + "'";
		else message = (lua ? std::string("a text") : describe(base)) + " has no '" + shown(name) + "'";
		add(field_offset(expr), "undefined-field", message + did_you_mean(suggestion), suggestion);
	}
	// The member that a name is a slip of. One of three letters that lacks a letter (`chr`, `lg`) may be a name of its own.
	[[nodiscard]] std::string slip_of(int in, std::string_view name) const
	{
		for (const auto& [known, member] : owner(in).members)
			if (slip(name, known) && (name.size() > 3 || name.size() >= known.size())) return known;
		return {};
	}
	// The same name in another of the engine's tables: engine.load_scene is engine.game.load_scene.
	[[nodiscard]] std::string elsewhere(std::string_view name) const
	{
		for (std::size_t i = 0; i < api_.owners.size(); ++i)
			if (api_.owners[i].kind == Owner::Kind::Table && api_.member(static_cast<int>(i), name)) return api_.owners[i].name + "." + std::string(name);
		return {};
	}

	void report_no_fields(const Expr& expr, const Type& base, std::string_view name)
	{
		add(field_offset(expr), "undefined-field", describe(base) + " has no fields, so no '" + shown(name) + "'");
	}

	void report_unset(const Expr& expr, std::string_view name)
	{
		if (class_open_ || fields_.contains(name) || tested_fields_.contains(name) || name == "entity" || name.starts_with("__")) return;
		// Only in a script the engine runs: a table for other scripts to build on may leave a field to them.
		if (!has_callback_) return;
		Nearest nearest(name);
		nearest.offer("entity");
		if (searches_ < most_searches) {
			++searches_;
			std::size_t offered = 0;
			for (const auto& [known, info] : fields_)
				if (++offered <= 2000) nearest.offer(known);
		}
		add(field_offset(expr), "unset-field", "self." + shown(name) + " is read but never set in this script" + did_you_mean(nearest.name()),
			nearest.name(), Severity::Hint);
	}

	void report_assignment(const Expr& expr, const Type& base, std::string_view name, Id<Expr> value)
	{
		const Owner& of = owner(base.index);
		if (of.kind != Owner::Kind::Type) return;
		const Has found = has(base.index, name);
		if (found == Has::No) return report_member(expr, base, base.index, name);
		if (found == Has::Unsure) return;
		const Member& member = *api_.member(base.index, name);
		if (member.kind != Member::Kind::Value) return;
		if (member.read_only) {
			const bool all = std::ranges::all_of(of.members, [](const auto& m) { return m.second.kind != Member::Kind::Value || m.second.read_only; });
			return add(field_offset(expr), "read-only-field", "'" + shown(name) + "' of " + describe(base) + " cannot be set" +
				(all ? ": make a new " + of.name + " instead" : ""));
		}
		if (!value) return;
		const Type given = type(value);
		const bool nothing = is_kind(value, ExprKind::Nil) && !member.type.nil;
		if (nothing || !fits(member.type, given))
			add(tree_[value].span.begin, "assign-type-mismatch", "'" + shown(name) + "' of " + describe(base) + " takes " + describe(member.type) + ", not " + describe(given));
	}

	void report_call(const Expr& expr, const Type& called)
	{
		const auto arguments = tree_.all(expr.arguments);
		const bool by_colon = expr.kind == ExprKind::MethodCall;
		const Expr& callee = by_colon ? expr : tree_[expr.left];
		const bool in_field = by_colon || callee.kind == ExprKind::Field;
		const std::uint32_t place = in_field ? callee.token.begin : callee.span.begin;
		const Type base = in_field ? type(callee.left) : unknown;

		if (called.is(Kind::Global) && owner(called.index).kind == Owner::Kind::Type) return report_constructor(owner(called.index), arguments, place);
		if (base.is(Kind::Value) && has(base.index, field_name(callee)) == Has::Yes && !called.is(Kind::Function)) {
			// `entity:name()`: a field, not a function. One that holds a table or nothing certain is left alone.
			if (called.is(Kind::Basic) || called.is(Kind::Value))
				add(place, "method-call", "'" + shown(field_name(callee)) + "' of " + describe(base) + " is a field, not a function: write it without the brackets",
					std::string(field_name(callee)));
			return;
		}
		if (!by_colon && (base.is(Kind::Self) || base.is(Kind::Class))) return report_own_call(callee, arguments, place);
		if (!called.is(Kind::Function)) return;
		const ApiFunction& of = function(called.index);
		// `self.find = engine.find` and then `self:find()`: rare, and not looked into.
		if (by_colon && !base.is(Kind::Global) && !base.is(Kind::Value)) return;
		if (by_colon && !of.method) {
			const std::string write = of.name.substr(0, of.name.rfind('.')) + "." + shown(tree_.source(callee.token));
			return add(place, "method-call", of.name + " is called with '.', not ':'", write);
		}
		if (!of.checked) return;
		auto given = arguments;
		if (of.method && !by_colon) {
			// `entity.damage(entity, 5)` is the same as `entity:damage(5)`.
			if (given.size() == 1 && argument_count(given) != 1) return; // All that is needed may be in it.
			StubType self;
			self.owners.push_back(of.owner);
			const bool wrong = given.empty() || !fits(self, type(given[0])) || is_kind(given[0], ExprKind::Nil);
			if (wrong)
				return add(place, "method-call", of.name + " is called with ':', not '.'",
					base.is(Kind::Value) ? shown(tree_.source(tree_[callee.left].span)) + ":" + shown(tree_.source(callee.token)) : of.name);
			given = given.subspan(1);
		}
		report_arguments(of.name, of.signature, given, place);
	}

	// `self.open()` where `function Class:open()` uses its self, which is then nil.
	void report_own_call(const Expr& callee, std::span<const Id<Expr>> arguments, std::uint32_t place)
	{
		const std::string_view name = field_name(callee);
		const auto found = fields_.find(name);
		if (class_open_ || found == fields_.end() || found->second.functions != 1 || !found->second.method) return;
		if (writes_of(found->second.variable) != 1) return; // Something else may be there.
		const Function& method = tree_[found->second.method];
		const Local& self = declared_at(method.span.begin);
		if (!self.indexed || self.asked != Use::Stored) return;
		const Type given = arguments.empty() ? nil : type(arguments[0]);
		if (!arguments.empty() && !(given.only(Number | Boolean | Text) && !given.falsy)) return;
		const std::string write = shown(tree_.source(tree_[callee.left].span)) + ":" + std::string(name);
		add(place, "method-call", "'" + shown(name) + "' uses self, so it is called with ':', not '.'", write);
	}
	[[nodiscard]] int writes_of(int variable) const
	{
		int count = 0;
		for (int at = variables_[static_cast<std::size_t>(variable)].writes; at >= 0; at = writes_[static_cast<std::size_t>(at)].next) ++count;
		return count;
	}

	// How many arguments a call gives; -1 when its last one may be any number of them.
	int argument_count(std::span<const Id<Expr>> arguments)
	{
		const int count = static_cast<int>(arguments.size());
		if (arguments.empty() || !gives_several(arguments.back())) return count;
		const Expr& last = tree_[arguments.back()];
		if (last.kind == ExprKind::Vararg) return -1;
		Type called = type(last.left);
		if (last.kind == ExprKind::MethodCall) called = field_type(called, tree_.source(last.token));
		if (called.is(Kind::Global) && owner(called.index).kind == Owner::Kind::Type) return count;
		if (!called.is(Kind::Function) || function(called.index).result_count < 0) return -1;
		return count - 1 + function(called.index).result_count;
	}

	static std::string counted(int count, const char* thing) { return std::to_string(count) + " " + thing + (count == 1 ? "" : "s"); }

	void report_constructor(const Owner& of, std::span<const Id<Expr>> arguments, std::uint32_t place)
	{
		const int count = argument_count(arguments);
		const Signature* largest = nullptr;
		const Signature* fitting = nullptr;
		for (const Signature& signature : of.constructors) {
			if (!largest || signature.params.size() > largest->params.size()) largest = &signature;
			const auto required = std::ranges::count(signature.params, false, &Param::optional);
			if (count >= required && count <= static_cast<int>(signature.params.size())) fitting = &signature;
		}
		if (!largest) return;
		if (!fitting && count >= 0 && count < static_cast<int>(largest->params.size())) {
			std::string wanted;
			for (const Param& param : largest->params)
				wanted += (wanted.empty() ? "" : ", ") + param.name + (param.optional ? "?" : "");
			return add(place, "missing-parameter", of.name + " takes (" + wanted + ") or nothing: " + (count == 1 ? "1 argument is" : std::to_string(count) + " arguments are") + " given");
		}
		report_arguments(of.name, fitting ? *fitting : *largest, arguments, place, true);
	}

	void report_arguments(const std::string& name, const Signature& signature, std::span<const Id<Expr>> arguments, std::uint32_t place, bool constructor = false)
	{
		const auto& params = signature.params;
		const int count = argument_count(arguments);
		std::size_t required = params.size();
		while (required > 0 && params[required - 1].optional) --required;
		if (count >= 0 && count < static_cast<int>(required) && !constructor) {
			const Param& missing = params[static_cast<std::size_t>(count)];
			add(place, "missing-parameter", name + " needs " + (required == params.size() ? "" : "at least ") + counted(static_cast<int>(required), "argument") + ": '" +
				missing.name + "', " + describe(missing.type) + ", is missing");
		}
		// Those that are certainly one value each.
		const std::size_t sure = arguments.size() - (!arguments.empty() && (count < 0 || count != static_cast<int>(arguments.size())) ? 1 : 0);
		if (!signature.vararg && sure > params.size()) {
			const auto extra = arguments.subspan(params.size(), sure - params.size());
			if (!std::ranges::all_of(extra, [this](Id<Expr> e) { return is_kind(e, ExprKind::Nil); }))
				add(tree_[extra[0]].span.begin, "redundant-parameter", name + (params.empty() ? " takes no arguments" : " takes at most " + counted(static_cast<int>(params.size()), "argument")) +
					(constructor ? ": this one is an error" : ": this one is ignored"));
		}
		for (std::size_t i = 0; i < std::min(sure, params.size()); ++i) report_argument(name, params[i], arguments[i], constructor);
	}

	void report_argument(const std::string& name, const Param& param, Id<Expr> argument, bool constructor)
	{
		const Id<Expr> value = bare(argument);
		const Expr& expr = tree_[value];
		if (param.type.names != NameKind::None && expr.kind == ExprKind::String) return report_name(param.type.names, tree_.string(expr), expr.span.begin);
		const Type given = type(argument);
		const bool optional = param.optional || param.type.nil || param.type.any;
		if (optional && (expr.kind == ExprKind::False || given.is(Kind::Nil))) return; // As good as leaving it out.
		if (expr.kind != ExprKind::Nil && fits(param.type, given)) return;
		std::string message = "'" + param.name + "' of " + name + " is " + describe(param.type) + ", not " + describe(given);
		std::string suggestion;
		if (given.only(Float) && (param.type.basic & Number) == Integer) {
			const std::string_view written = tree_.source(expr.span);
			message = "'" + param.name + "' of " + name + " is a whole number, and " + shown(written) + " is a fraction (to Lua, 5.0 and 10 / 2 are too)";
			if (written.size() <= 40 && shown(written) == written) suggestion = "math.floor(" + std::string(written) + ")";
		}
		if (optional && !constructor) message += "; it is ignored, as if it were not given";
		add(expr.span.begin, "param-type-mismatch", std::move(message), std::move(suggestion));
	}

	void report_name(NameKind kind, std::string_view name, std::uint32_t offset)
	{
		const NameList* list = nullptr;
		const char* what = "";
		switch (kind) {
		case NameKind::Action: list = &project_.actions; what = "action"; break;
		case NameKind::Axis: list = &project_.axes; what = "axis"; break;
		case NameKind::Script: list = &project_.scripts; what = "script"; break;
		case NameKind::Asset: list = &project_.assets; what = "asset"; break;
		case NameKind::Scene: list = &project_.scenes; what = "scene"; break;
		case NameKind::ObjectKey: list = &project_.object_keys; what = "interactive object with the key"; break;
		case NameKind::ObjectAction: list = &project_.object_actions; what = "object file with the action"; break;
		case NameKind::ObjectState: list = &project_.object_states; what = "object file with the state"; break;
		case NameKind::ObjectValue: list = &project_.object_values; what = "object file with a state that can be"; break;
		case NameKind::None: return;
		}
		// Inside pcall(function() ... end) a name that is not there is allowed for.
		if (!list->has || caught_ > 0 || (name.empty() && kind == NameKind::Asset) || list->has(name)) return;
		std::string nearest;
		if (searches_ < most_searches) {
			++searches_;
			Nearest search(name);
			// The project's files are looked through once a check, not once a name.
			auto [known, fresh] = project_names_.try_emplace(kind);
			if (fresh && list->names) known->second = list->names();
			for (const std::string& name_there : known->second) search.offer(name_there);
			nearest = search.name();
		}
		add(offset, "unknown-name", std::string("the project has no ") + what + " '" + shown(name) + "'" + did_you_mean(shown(nearest)), nearest);
	}

	void report_callbacks()
	{
		// Only in a script the engine runs. A module's table, such as a timer with a Start of its own, looks much the same.
		if (class_given_away_ || (!engine_runs() && !mentioned_.contains("entity"))) return;
		for (const Definition& made : definitions_) {
			if (!made.takes_self || callback_index(made.name) >= 0 || mentioned_.contains(made.name)) continue;
			for (const std::string& callback : api_.callbacks) {
				if (!near_callback(made.name, callback)) continue;
				if (std::ranges::none_of(definitions_, [&](const Definition& d) { return d.name == callback; }))
					add(made.offset, "near-callback", "the engine does not call '" + shown(made.name) + "'" + did_you_mean(callback), callback);
				break;
			}
		}
	}

	// ---- Silencing: ---@diagnostic disable-next-line: code, code -----------------------------------------------------

	std::vector<Finding> finish()
	{
		std::map<int, std::string_view> off; // By the line silenced: which codes, or none for all.
		for (const Comment& comment : tree_.comments()) {
			std::string_view text = tree_.source(comment.text);
			constexpr std::string_view start = "-@diagnostic disable-next-line";
			if (comment.long_form || !text.starts_with(start)) continue;
			text.remove_prefix(start.size());
			while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
			const int line = tree_.place(comment.span.begin).line + 1;
			if (text.empty() || text.front() != ':') off.emplace(line, std::string_view{});
			else off.emplace(line, text.substr(1));
		}
		const auto silenced = [&](const Finding& finding) {
			const auto found = off.find(finding.line);
			return found != off.end() && (found->second.empty() || names(found->second, finding.code));
		};
		std::ranges::stable_sort(found_, {}, [](const auto& f) { return f.first; });
		std::vector<Finding> made;
		for (auto& [offset, finding] : found_) {
			const Place place = tree_.place(offset);
			finding.line = place.line;
			finding.column = place.column;
			if (off.empty() || !silenced(finding)) made.push_back(std::move(finding));
		}
		return made;
	}
	// Whether a list, `code, code`, holds a code. What follows the list is a remark.
	static bool names(std::string_view list, std::string_view code)
	{
		for (;;) {
			while (!list.empty() && list.front() == ' ') list.remove_prefix(1);
			std::size_t end = 0;
			while (end < list.size() && ((list[end] >= 'a' && list[end] <= 'z') || list[end] == '-')) ++end;
			if (list.substr(0, end) == code) return true;
			list.remove_prefix(end);
			while (!list.empty() && list.front() == ' ') list.remove_prefix(1);
			if (list.empty() || list.front() != ',') return false;
			list.remove_prefix(1);
		}
	}

	const SyntaxTree& tree_;
	const ProjectNames& project_;
	const ApiModel& api_;

	// Names.
	std::vector<int> local_of_; // By expression: the local a Name means, or -1.
	std::vector<Local> locals_;
	std::vector<int> scope_;
	std::unordered_map<std::string_view, std::vector<int>> visible_;
	std::unordered_map<std::uint32_t, int> local_at_; // By where it is declared.
	std::unordered_map<std::string_view, int> first_of_name_;
	std::vector<Variable> variables_;
	std::vector<Write> writes_;
	std::set<std::string_view> set_globals_;
	std::map<std::string_view, FieldInfo> fields_;
	std::unordered_set<std::string_view> mentioned_; // Fields read or called, and texts that could name one.

	// The class.
	Id<Expr> class_table_;
	const Stmt* main_return_ = nullptr;
	std::optional<std::uint32_t> class_name_offset_;
	int class_local_ = -1;
	bool class_replaced_ = false;
	std::vector<Definition> definitions_;
	bool has_callback_ = false;
	bool has_property_ = false;

	// Types.
	struct Memo {
		Type type;
		int pass = 0;
	};
	std::vector<Memo> memo_;
	std::vector<Id<Expr>> chain_; // Of type(): what is still to be worked out.
	std::vector<Id<Expr>> calls_; // Of visit_calls(): likewise.
	int pass_ = 0;

	// What is uncertain.
	bool changed_ = false;
	bool environment_replaced_ = false; // _ENV: any global may be anything.
	bool globals_unknown_ = false;      // Globals may be set in ways that are not seen.
	bool metatables_reached_ = false;   // Types' values may have been given more.
	bool requires_ = false;
	bool class_open_ = false; // The class or an instance may be changed in ways that are not seen.
	bool class_given_away_ = false; // Not every self need be an instance the engine made.
	bool arrays_open_ = false; // A list the engine gave may hold other things by now.
	std::vector<bool> open_; // Owners that may have been.
	std::set<std::pair<int, std::string>> changed_members_;
	std::set<std::pair<int, std::string>> tested_members_;
	std::unordered_set<std::string_view> tested_globals_;
	std::unordered_map<std::string_view, Use> tested_fields_;

	// Findings.
	bool reporting_ = false;
	int caught_ = 0;
	int searches_ = 0;
	std::map<NameKind, std::vector<std::string>> project_names_;
	std::set<std::pair<std::uint32_t, std::string_view>> reported_;
	std::vector<std::pair<std::uint32_t, Finding>> found_;
};

} // namespace

Checked check_script(std::string_view source, const ProjectNames& project, const ApiModel& api)
{
	Checked made;
	const Parsed parsed = parse(source);
	if (parsed) made.findings = Checker(*parsed.tree, project, api).run();
	else made.not_analysed = parsed.problem.message();
	return made;
}

std::string located(std::string_view script, const Finding& finding)
{
	return std::string(script) + ":" + std::to_string(finding.line) + ":" + std::to_string(finding.column) + ": " + finding.message + " (" + finding.code + ")";
}

Checked check_script(std::string_view source, const ProjectNames& project) { return check_script(source, project, engine_api()); }

} // namespace engine::scripting::check
