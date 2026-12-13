#pragma once
// JSON-RPC 2.0 as the MCP bridge speaks it (Milestone 10, slice 2): one message per line, as MCP's stdio transport
// requires. Compact JSON never holds a raw newline (JsonWriter escapes every control character), so a line is a message.
// The relay uses this on its stdin and stdout and on the pipe to the editor; the editor on its end of the pipe.
#include <engine/remote/json.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace engine::remote::rpc {

// The error codes JSON-RPC 2.0 reserves.
inline constexpr int parse_error = -32700;
inline constexpr int invalid_request = -32600;
inline constexpr int method_not_found = -32601;
inline constexpr int invalid_params = -32602;
inline constexpr int internal_error = -32603;

struct Message {
    enum class Kind : std::uint8_t { Request, Notification, Response };
    Kind kind = Kind::Request;
    Json id;            // Requests and responses: a string or a number (null only in a response to a broken request).
    std::string method; // Requests and notifications.
    Json params;        // Requests and notifications: an object, an array or null when there were none.
    Json result;        // Responses that succeeded.
    std::optional<Json> error; // Responses that failed: {code, message, data?}.
    bool is_request() const { return kind == Kind::Request; }
    bool is_notification() const { return kind == Kind::Notification; }
    bool is_response() const { return kind == Kind::Response; }
};

// What could not be read, and how to answer it: the code, why, and the request's id when it could be found (null
// otherwise, as JSON-RPC says).
struct Fault {
    int code = invalid_request;
    std::string message;
    Json id;
};

// One message from one line. A batch (an array) is refused: MCP's 2025-06-18 revision has none.
std::variant<Message, Fault> read_message(std::string_view line, const JsonLimits &limits = {});

// The text of one message, without the newline that ends its line.
std::string request(const Json &id, std::string_view method, Json params = {});
std::string notification(std::string_view method, Json params = {});
std::string response(const Json &id, Json result);
std::string error_response(const Json &id, int code, std::string_view message, Json data = {});

// Splits a byte stream into lines. A '\r' before the '\n' is dropped, so CRLF works too. A line longer than the limit is
// dropped as it comes in (it never all sits in memory) and reported once, as a Line with `too_long` set.
class LineReader {
public:
    explicit LineReader(std::size_t max_line = 16u << 20) : max_line_(max_line) {}
    void feed(std::string_view bytes);
    struct Line {
        std::string text;
        bool too_long = false;
    };
    // The next whole line, in order; empty when none is complete yet.
    std::optional<Line> next();
    // Bytes of a line not yet ended.
    std::size_t pending() const { return partial_.size(); }

private:
    std::size_t max_line_;
    std::string partial_;
    bool skipping_ = false; // Inside a line over the limit: its bytes go nowhere until its newline.
    std::vector<Line> ready_;
    std::size_t next_ready_ = 0;
};

} // namespace engine::remote::rpc
