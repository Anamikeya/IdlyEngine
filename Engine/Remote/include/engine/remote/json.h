#pragma once
// JSON for programs outside the engine (Milestone 10): the headless runner's state lines now, the MCP bridge's
// messages from slice 2. Written compact, one value, keys in the order the caller gives them, so the same state gives
// the same bytes on every run and machine: numbers through std::to_chars (shortest round trip, no locale).
//
// Slice 2 adds a value type and a strict reader (RFC 8259) for the MCP bridge's messages: anything that is not exactly
// JSON is refused with where and why, and limits on size and depth keep a broken or hostile peer from exhausting memory
// or the stack.
#include <engine/core/Result.hpp>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::remote {

class JsonWriter {
public:
    JsonWriter &begin_object();
    JsonWriter &end_object();
    JsonWriter &begin_array();
    JsonWriter &end_array();
    // A member's name, in an object; the value follows.
    JsonWriter &key(std::string_view name);
    // Valid UTF-8 kept as it is, any other byte of 0x80 and above written as U+FFFD; '"', '\\' and control characters
    // escaped (\n, \t... or \u00XX).
    JsonWriter &string(std::string_view text);
    // The shortest text that reads back as the same number; NaN and infinities, which JSON cannot hold, as null.
    JsonWriter &number(double value);
    JsonWriter &number(float value);
    JsonWriter &integer(std::int64_t value);
    JsonWriter &unsigned_integer(std::uint64_t value);
    JsonWriter &boolean(bool value);
    JsonWriter &null();

    const std::string &text() const { return text_; }
    // True once one whole value is written, every object and array closed.
    bool complete() const { return stack_.empty() && !text_.empty(); }

private:
    enum class Frame : std::uint8_t { Object, Array };
    // Before a value: the comma between members or elements. Misuse (a value with no key in an object, a second value
    // at the top) is a programming error, caught by assert.
    void before_value();
    std::string text_;
    std::vector<Frame> stack_;
    std::vector<bool> first_; // Per open frame: nothing written in it yet.
    bool after_key_ = false;
};

// The text of a JSON string, quotes included.
std::string json_quote(std::string_view text);
bool is_utf8(std::string_view text);
// The front of the text, at most so many bytes (4 or more) and not ending within a UTF-8 character.
std::string_view cut_text(std::string_view text, std::size_t at_most);
// The text with every byte that is no part of a UTF-8 character as Lua writes it, \ddd, where JSON could only have U+FFFD.
// `backslashes`: each backslash doubled too, so that the text can be told from one that held "\255" as it stands.
std::string escape_bytes(std::string_view text, bool backslashes);
// A number as JsonWriter::number writes it.
std::string json_number(double value);
std::string json_number(float value);

// A JSON value. Objects keep their members in the order they were read or added; a key appears at most once (the reader
// refuses duplicates, set() replaces). A number read without a fraction or exponent that fits 64 bits, signed or
// unsigned, is also kept exactly as an integer, so a JSON-RPC id such as 9007199254740993, or an entity id of 2^63 or
// more (Milestone 12, fix F3), is read and written back unchanged.
class Json {
public:
    enum class Type : std::uint8_t { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool value) : type_(Type::Bool), bool_(value) {}
    Json(double value) : type_(Type::Number), number_(value) {}
    Json(int value) : Json(static_cast<std::int64_t>(value)) {}
    Json(std::int64_t value) : type_(Type::Number), integral_(true), number_(static_cast<double>(value)), integer_(value) {}
    Json(std::uint64_t value);
    Json(const char *text) : type_(Type::String), string_(text) {}
    Json(std::string text) : type_(Type::String), string_(std::move(text)) {}
    Json(std::string_view text) : type_(Type::String), string_(text) {}
    static Json array(std::vector<Json> items = {});
    // Members in this order; a key given twice keeps the last value, in the first one's place.
    static Json object(std::initializer_list<std::pair<std::string, Json>> members = {});

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    // The value as that type; a default (false, 0, "") for another type.
    bool as_bool() const { return type_ == Type::Bool && bool_; }
    double as_number() const { return type_ == Type::Number ? number_ : 0; }
    // A number that is a whole number within 64 bits; empty otherwise (2.5, 1e300, a string).
    std::optional<std::int64_t> as_integer() const;
    // A whole number from 0 to 2^64 - 1, as an entity id is; empty otherwise (-1, 2.5, 2^64, a string).
    std::optional<std::uint64_t> as_unsigned() const;
    const std::string &as_string() const;

    // Array elements or object member values, in order.
    std::size_t size() const { return items_.size(); }
    const Json &operator[](std::size_t index) const { return items_[index]; }
    Json &operator[](std::size_t index) { return items_[index]; }
    const std::vector<Json> &items() const { return items_; }
    // An object member's key, by index.
    const std::string &key(std::size_t index) const { return keys_[index]; }
    const std::vector<std::string> &keys() const { return keys_; }
    // An object's member; null for a missing key or a value that is not an object.
    const Json *find(std::string_view key) const;
    Json *find(std::string_view key);
    // Sets an object's member (a null value turns into an empty object first), replacing one with the same key.
    Json &set(std::string key, Json value);
    // Adds to an array (a null value turns into an empty array first).
    Json &push(Json value);

    // Same type and value; objects compare in member order, numbers as doubles (and integers exactly).
    bool operator==(const Json &other) const;

private:
    friend class JsonReader;
    friend void write_json(JsonWriter &, const Json &);
    Type type_ = Type::Null;
    bool bool_ = false;
    bool integral_ = false;
    bool above_signed_ = false; // A whole number from 2^63 to 2^64 - 1, exactly in unsigned_.
    double number_ = 0;
    std::int64_t integer_ = 0;
    std::uint64_t unsigned_ = 0;
    std::string string_;
    std::vector<std::string> keys_; // Objects: one per element of items_.
    std::vector<Json> items_;
};

struct JsonLimits {
    std::size_t max_bytes = 16u << 20; // The whole text.
    std::size_t max_depth = 64;        // Arrays and objects inside one another.
};
// Exactly one JSON value (RFC 8259), with whitespace around it and nothing else. ParseError for anything else, naming
// what is wrong and where ("line 1, column 9"): bad syntax, comments, trailing commas, leading zeros, control characters
// in strings, bytes that are not UTF-8 or escapes that make no character (a lone surrogate), a duplicate key, a number
// outside a double's range, more than `max_depth` levels, more than `max_bytes` bytes.
Result<Json> parse_json(std::string_view text, const JsonLimits &limits = {});

// Compact JSON text: members in their order, numbers as JsonWriter writes them (integers exactly).
void write_json(JsonWriter &, const Json &);
std::string to_json(const Json &);

} // namespace engine::remote
