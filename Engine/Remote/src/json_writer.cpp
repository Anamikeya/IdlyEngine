#include <engine/remote/json.h>
#include <array>
#include <cassert>
#include <charconv>
#include <cmath>

namespace engine::remote {

namespace {

// The length of the well-formed UTF-8 sequence of 2 to 4 bytes at the start of `text`, or 0: no overlong forms, no
// surrogates, nothing above U+10FFFF (RFC 3629).
std::size_t utf8_sequence(std::string_view text) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const auto lead = byte(0);
    std::size_t length = 0;
    unsigned char low = 0x80, high = 0xbf; // The allowed range of the second byte.
    if (lead >= 0xc2 && lead <= 0xdf) length = 2;
    else if (lead >= 0xe0 && lead <= 0xef) {
        length = 3;
        if (lead == 0xe0) low = 0xa0;
        if (lead == 0xed) high = 0x9f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
        length = 4;
        if (lead == 0xf0) low = 0x90;
        if (lead == 0xf4) high = 0x8f;
    } else return 0;
    if (text.size() < length || byte(1) < low || byte(1) > high) return 0;
    for (std::size_t i = 2; i < length; ++i)
        if (byte(i) < 0x80 || byte(i) > 0xbf) return 0;
    return length;
}

void append_quoted(std::string &out, std::string_view text) {
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const auto u = static_cast<unsigned char>(c);
        // Text from scripts and content can hold any bytes; JSON must be UTF-8, so a byte that does not start a
        // well-formed sequence becomes U+FFFD, the replacement character, and the text after it is read on.
        if (u >= 0x80) {
            if (const auto length = utf8_sequence(text.substr(i))) {
                out.append(text.substr(i, length));
                i += length - 1;
            } else out += "\xEF\xBF\xBD";
            continue;
        }
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (u < 0x20 || u == 0x7f) {
                out += "\\u00";
                out += hex[u >> 4];
                out += hex[u & 15];
            } else out += c;
        }
    }
    out += '"';
}

template <class T> std::string shortest(T value) {
    if (!std::isfinite(value)) return "null";
    if (value == 0) return "0"; // -0 too: JSON readers differ on it, and a state never means it.
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (error != std::errc{}) return "null";
    return std::string(buffer.data(), end);
}

} // namespace

std::string json_quote(std::string_view text) {
    std::string out;
    append_quoted(out, text);
    return out;
}
std::string json_number(double value) { return shortest(value); }
std::string json_number(float value) { return shortest(value); }

void JsonWriter::before_value() {
    if (stack_.empty()) {
        assert(text_.empty() && "JsonWriter: one value at the top");
        return;
    }
    if (stack_.back() == Frame::Object) {
        assert(after_key_ && "JsonWriter: a member needs its key first");
        after_key_ = false;
        return;
    }
    if (!first_.back()) text_ += ',';
    first_.back() = false;
}

JsonWriter &JsonWriter::begin_object() {
    before_value();
    text_ += '{';
    stack_.push_back(Frame::Object);
    first_.push_back(true);
    return *this;
}
JsonWriter &JsonWriter::end_object() {
    assert(!stack_.empty() && stack_.back() == Frame::Object && !after_key_);
    text_ += '}';
    stack_.pop_back();
    first_.pop_back();
    return *this;
}
JsonWriter &JsonWriter::begin_array() {
    before_value();
    text_ += '[';
    stack_.push_back(Frame::Array);
    first_.push_back(true);
    return *this;
}
JsonWriter &JsonWriter::end_array() {
    assert(!stack_.empty() && stack_.back() == Frame::Array);
    text_ += ']';
    stack_.pop_back();
    first_.pop_back();
    return *this;
}
JsonWriter &JsonWriter::key(std::string_view name) {
    assert(!stack_.empty() && stack_.back() == Frame::Object && !after_key_);
    if (!first_.back()) text_ += ',';
    first_.back() = false;
    append_quoted(text_, name);
    text_ += ':';
    after_key_ = true;
    return *this;
}
JsonWriter &JsonWriter::string(std::string_view text) {
    before_value();
    append_quoted(text_, text);
    return *this;
}
JsonWriter &JsonWriter::number(double value) {
    before_value();
    text_ += shortest(value);
    return *this;
}
JsonWriter &JsonWriter::number(float value) {
    before_value();
    text_ += shortest(value);
    return *this;
}
JsonWriter &JsonWriter::integer(std::int64_t value) {
    before_value();
    text_ += std::to_string(value);
    return *this;
}
JsonWriter &JsonWriter::unsigned_integer(std::uint64_t value) {
    before_value();
    text_ += std::to_string(value);
    return *this;
}
JsonWriter &JsonWriter::boolean(bool value) {
    before_value();
    text_ += value ? "true" : "false";
    return *this;
}
JsonWriter &JsonWriter::null() {
    before_value();
    text_ += "null";
    return *this;
}

} // namespace engine::remote
