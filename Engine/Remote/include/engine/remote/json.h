#pragma once
// JSON for programs outside the engine (Milestone 10): the headless runner's state lines now, the MCP bridge's
// messages from slice 2. Written compact, one value, keys in the order the caller gives them, so the same state gives
// the same bytes on every run and machine: numbers through std::to_chars (shortest round trip, no locale).
#include <cstdint>
#include <string>
#include <string_view>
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
// A number as JsonWriter::number writes it.
std::string json_number(double value);
std::string json_number(float value);

} // namespace engine::remote
