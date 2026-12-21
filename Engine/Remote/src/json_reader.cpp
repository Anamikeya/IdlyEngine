// The JSON value type and its strict reader (Milestone 10, slice 2).
#include <engine/remote/json.h>
#include "utf8.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>
#include <unordered_set>

namespace engine::remote {

Json::Json(std::uint64_t value) : type_(Type::Number), number_(static_cast<double>(value)) {
    if (value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        integral_ = true;
        integer_ = static_cast<std::int64_t>(value);
    } else {
        above_signed_ = true;
        unsigned_ = value;
    }
}

Json Json::array(std::vector<Json> items) {
    Json j;
    j.type_ = Type::Array;
    j.items_ = std::move(items);
    return j;
}

Json Json::object(std::initializer_list<std::pair<std::string, Json>> members) {
    Json j;
    j.type_ = Type::Object;
    for (const auto &[key, value] : members) j.set(key, value);
    return j;
}

std::optional<std::int64_t> Json::as_integer() const {
    if (type_ != Type::Number) return std::nullopt;
    if (integral_) return integer_;
    // 2^63 is the first double past int64's range.
    if (std::trunc(number_) != number_ || !(number_ >= -9223372036854775808.0 && number_ < 9223372036854775808.0)) return std::nullopt;
    return static_cast<std::int64_t>(number_);
}

std::optional<std::uint64_t> Json::as_unsigned() const {
    if (type_ != Type::Number) return std::nullopt;
    if (above_signed_) return unsigned_;
    if (integral_) return integer_ >= 0 ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(integer_)) : std::nullopt;
    // 2^64 is the first double past uint64's range.
    if (std::trunc(number_) != number_ || !(number_ >= 0 && number_ < 18446744073709551616.0)) return std::nullopt;
    return static_cast<std::uint64_t>(number_);
}

const std::string &Json::as_string() const {
    static const std::string empty;
    return type_ == Type::String ? string_ : empty;
}

const Json *Json::find(std::string_view key) const {
    if (type_ != Type::Object) return nullptr;
    for (std::size_t i = 0; i < keys_.size(); ++i)
        if (keys_[i] == key) return &items_[i];
    return nullptr;
}

Json *Json::find(std::string_view key) {
    return const_cast<Json *>(static_cast<const Json &>(*this).find(key));
}

Json &Json::set(std::string key, Json value) {
    if (type_ == Type::Null) type_ = Type::Object;
    if (auto *existing = find(key)) {
        *existing = std::move(value);
        return *this;
    }
    keys_.push_back(std::move(key));
    items_.push_back(std::move(value));
    return *this;
}

Json &Json::push(Json value) {
    if (type_ == Type::Null) type_ = Type::Array;
    items_.push_back(std::move(value));
    return *this;
}

bool Json::operator==(const Json &other) const {
    if (type_ != other.type_) return false;
    switch (type_) {
    case Type::Null: return true;
    case Type::Bool: return bool_ == other.bool_;
    case Type::Number:
        if (above_signed_ || other.above_signed_) {
            if (above_signed_ && other.above_signed_) return unsigned_ == other.unsigned_;
            if (integral_ || other.integral_) return false; // Below 2^63 against 2^63 or more.
        }
        if (integral_ && other.integral_) return integer_ == other.integer_;
        return number_ == other.number_;
    case Type::String: return string_ == other.string_;
    case Type::Array: return items_ == other.items_;
    case Type::Object: return keys_ == other.keys_ && items_ == other.items_;
    }
    return false;
}

// A recursive descent over the text, one byte at a time. Every refusal says what and where.
class JsonReader {
public:
    JsonReader(std::string_view text, const JsonLimits &limits) : text_(text), limits_(limits) {}

    Result<Json> read() {
        if (text_.size() > limits_.max_bytes)
            return fail(ErrorCode::ParseError, "JSON: the text is " + std::to_string(text_.size()) + " bytes, over the limit of " + std::to_string(limits_.max_bytes));
        Json value;
        skip_space();
        if (!value_into(value, 0)) return error();
        skip_space();
        if (pos_ != text_.size()) {
            set_error("unexpected text after the value");
            return error();
        }
        return value;
    }

private:
    std::string_view text_;
    JsonLimits limits_;
    std::size_t pos_ = 0;
    std::string problem_;
    std::size_t problem_at_ = 0;

    Error error() const {
        // Line and column of the byte where the problem is, both from 1; a column counts bytes.
        std::size_t line = 1, column = 1;
        for (std::size_t i = 0; i < problem_at_ && i < text_.size(); ++i) {
            if (text_[i] == '\n') {
                ++line;
                column = 1;
            } else ++column;
        }
        return fail(ErrorCode::ParseError, "JSON: " + problem_ + " at line " + std::to_string(line) + ", column " + std::to_string(column));
    }
    bool set_error(std::string what) { return set_error_at(std::move(what), pos_); }
    bool set_error_at(std::string what, std::size_t at) {
        if (problem_.empty()) {
            problem_ = std::move(what);
            problem_at_ = at;
        }
        return false;
    }
    bool at_end() const { return pos_ >= text_.size(); }
    char peek() const { return at_end() ? '\0' : text_[pos_]; }
    void skip_space() {
        while (!at_end() && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r')) ++pos_;
    }
    bool literal(std::string_view word) {
        if (text_.substr(pos_, word.size()) != word) return set_error("unexpected character");
        pos_ += word.size();
        return true;
    }
    static std::string describe(char c) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u >= 0x7f) {
            static constexpr char hex[] = "0123456789ABCDEF";
            return std::string("byte 0x") + hex[u >> 4] + hex[u & 15];
        }
        return std::string("'") + c + "'";
    }

    bool value_into(Json &out, std::size_t depth) {
        if (at_end()) return set_error("the text ends where a value should be");
        switch (peek()) {
        case '{': return object_into(out, depth + 1);
        case '[': return array_into(out, depth + 1);
        case '"':
            out.type_ = Json::Type::String;
            return string_into(out.string_);
        case 't':
            if (!literal("true")) return false;
            out = Json(true);
            return true;
        case 'f':
            if (!literal("false")) return false;
            out = Json(false);
            return true;
        case 'n':
            if (!literal("null")) return false;
            out = Json();
            return true;
        default:
            if (peek() == '-' || (peek() >= '0' && peek() <= '9')) return number_into(out);
            return set_error("unexpected " + describe(peek()) + " where a value should be");
        }
    }

    bool deeper(std::size_t depth) {
        if (depth > limits_.max_depth) return set_error("arrays and objects nested deeper than " + std::to_string(limits_.max_depth) + " levels");
        return true;
    }

    bool array_into(Json &out, std::size_t depth) {
        if (!deeper(depth)) return false;
        out = Json::array();
        ++pos_; // '['
        skip_space();
        if (peek() == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            Json item;
            skip_space();
            if (!value_into(item, depth)) return false;
            out.items_.push_back(std::move(item));
            skip_space();
            if (peek() == ',') {
                ++pos_;
                skip_space();
                if (peek() == ']') return set_error("a trailing comma before ']'");
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return true;
            }
            return set_error(at_end() ? "the text ends inside an array" : "expected ',' or ']' but found " + describe(peek()));
        }
    }

    bool object_into(Json &out, std::size_t depth) {
        if (!deeper(depth)) return false;
        out = Json::object();
        ++pos_; // '{'
        skip_space();
        if (peek() == '}') {
            ++pos_;
            return true;
        }
        std::unordered_set<std::string> seen; // Only once the object is large; a few keys are compared directly.
        for (;;) {
            skip_space();
            if (peek() != '"') return set_error(at_end() ? "the text ends inside an object" : "expected a key in quotes but found " + describe(peek()));
            const auto key_at = pos_;
            std::string key;
            if (!string_into(key)) return false;
            const bool duplicate = out.keys_.size() < 16 ? std::find(out.keys_.begin(), out.keys_.end(), key) != out.keys_.end() : seen.contains(key);
            if (duplicate) return set_error_at("the key \"" + key + "\" appears twice in one object", key_at);
            if (out.keys_.size() >= 15) {
                if (seen.empty()) seen.insert(out.keys_.begin(), out.keys_.end());
                seen.insert(key);
            }
            skip_space();
            if (peek() != ':') return set_error(at_end() ? "the text ends inside an object" : "expected ':' after a key but found " + describe(peek()));
            ++pos_;
            skip_space();
            Json value;
            if (!value_into(value, depth)) return false;
            out.keys_.push_back(std::move(key));
            out.items_.push_back(std::move(value));
            skip_space();
            if (peek() == ',') {
                ++pos_;
                skip_space();
                if (peek() == '}') return set_error("a trailing comma before '}'");
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return true;
            }
            return set_error(at_end() ? "the text ends inside an object" : "expected ',' or '}' but found " + describe(peek()));
        }
    }

    static int hex_digit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    // Four hex digits after "\u".
    bool hex4(unsigned &code) {
        code = 0;
        for (int i = 0; i < 4; ++i) {
            const int d = at_end() ? -1 : hex_digit(text_[pos_]);
            if (d < 0) return set_error("\\u needs four hex digits");
            code = code * 16 + unsigned(d);
            ++pos_;
        }
        return true;
    }
    static void append_utf8(std::string &out, unsigned code) {
        if (code < 0x80) out += char(code);
        else if (code < 0x800) {
            out += char(0xc0 | (code >> 6));
            out += char(0x80 | (code & 0x3f));
        } else if (code < 0x10000) {
            out += char(0xe0 | (code >> 12));
            out += char(0x80 | ((code >> 6) & 0x3f));
            out += char(0x80 | (code & 0x3f));
        } else {
            out += char(0xf0 | (code >> 18));
            out += char(0x80 | ((code >> 12) & 0x3f));
            out += char(0x80 | ((code >> 6) & 0x3f));
            out += char(0x80 | (code & 0x3f));
        }
    }

    bool string_into(std::string &out) {
        const auto start = pos_;
        ++pos_; // '"'
        for (;;) {
            if (at_end()) return set_error_at("a string that never ends", start);
            const char c = text_[pos_];
            const auto u = static_cast<unsigned char>(c);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (u < 0x20) return set_error("a control character (" + describe(c) + ") inside a string; it must be escaped");
            if (u >= 0x80) {
                const auto length = detail::utf8_sequence(text_.substr(pos_));
                if (!length) return set_error("bytes that are not UTF-8 inside a string");
                out.append(text_.substr(pos_, length));
                pos_ += length;
                continue;
            }
            if (c != '\\') {
                out += c;
                ++pos_;
                continue;
            }
            ++pos_;
            if (at_end()) return set_error_at("a string that never ends", start);
            const char e = text_[pos_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                const auto escape_at = pos_ - 2;
                unsigned code = 0;
                if (!hex4(code)) return false;
                if (code >= 0xdc00 && code <= 0xdfff) return set_error_at("\\u escape of a lone low surrogate", escape_at);
                if (code >= 0xd800 && code <= 0xdbff) {
                    unsigned low = 0;
                    if (text_.substr(pos_, 2) != "\\u") return set_error_at("\\u escape of a high surrogate without its low surrogate", escape_at);
                    pos_ += 2;
                    if (!hex4(low)) return false;
                    if (low < 0xdc00 || low > 0xdfff) return set_error_at("\\u escape of a high surrogate without its low surrogate", escape_at);
                    code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
                }
                append_utf8(out, code);
                break;
            }
            default: return set_error_at("an unknown escape \\" + std::string(1, e), pos_ - 2);
            }
        }
    }

    bool number_into(Json &out) {
        const auto start = pos_;
        const auto digit = [&] { return !at_end() && text_[pos_] >= '0' && text_[pos_] <= '9'; };
        if (peek() == '-') ++pos_;
        if (!digit()) return set_error("a number needs a digit after '-'");
        if (text_[pos_] == '0') {
            ++pos_;
            if (digit()) return set_error_at("a number with a leading zero", start);
        } else
            while (digit()) ++pos_;
        bool integral = true;
        if (peek() == '.') {
            integral = false;
            ++pos_;
            if (!digit()) return set_error("a number needs a digit after '.'");
            while (digit()) ++pos_;
        }
        if (peek() == 'e' || peek() == 'E') {
            integral = false;
            ++pos_;
            if (peek() == '+' || peek() == '-') ++pos_;
            if (!digit()) return set_error("a number needs a digit in its exponent");
            while (digit()) ++pos_;
        }
        const auto number = text_.substr(start, pos_ - start);
        double value = 0;
        const auto [end, failure] = std::from_chars(number.data(), number.data() + number.size(), value);
        if (failure == std::errc::result_out_of_range || (failure == std::errc{} && !std::isfinite(value)))
            return set_error_at("a number outside the range of a double", start);
        if (failure != std::errc{} || end != number.data() + number.size()) return set_error_at("a number that cannot be read", start);
        out = Json(value);
        if (integral) {
            std::int64_t whole = 0;
            const auto [whole_end, whole_failure] = std::from_chars(number.data(), number.data() + number.size(), whole);
            if (whole_failure == std::errc{} && whole_end == number.data() + number.size()) out = Json(whole);
            else if (whole_failure == std::errc::result_out_of_range && number.front() != '-') {
                // 2^63 to 2^64 - 1: an entity id can be that big (Milestone 12, fix F3).
                std::uint64_t big = 0;
                const auto [big_end, big_failure] = std::from_chars(number.data(), number.data() + number.size(), big);
                if (big_failure == std::errc{} && big_end == number.data() + number.size()) out = Json(big);
            }
            out.number_ = value;
        }
        return true;
    }
};

Result<Json> parse_json(std::string_view text, const JsonLimits &limits) {
    return JsonReader(text, limits).read();
}

void write_json(JsonWriter &w, const Json &value) {
    switch (value.type()) {
    case Json::Type::Null: w.null(); break;
    case Json::Type::Bool: w.boolean(value.as_bool()); break;
    case Json::Type::Number:
        if (value.above_signed_) w.unsigned_integer(value.unsigned_);
        else if (const auto whole = value.as_integer(); whole && std::abs(value.as_number()) < 9007199254740992.0) w.integer(*whole);
        else if (whole && static_cast<double>(*whole) == value.as_number()) w.integer(*whole);
        else w.number(value.as_number());
        break;
    case Json::Type::String: w.string(value.as_string()); break;
    case Json::Type::Array:
        w.begin_array();
        for (const auto &item : value.items()) write_json(w, item);
        w.end_array();
        break;
    case Json::Type::Object:
        w.begin_object();
        for (std::size_t i = 0; i < value.size(); ++i) {
            w.key(value.key(i));
            write_json(w, value[i]);
        }
        w.end_object();
        break;
    }
}

std::string to_json(const Json &value) {
    JsonWriter w;
    write_json(w, value);
    return w.text();
}

} // namespace engine::remote
