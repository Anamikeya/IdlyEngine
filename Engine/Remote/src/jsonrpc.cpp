// JSON-RPC 2.0 messages, one a line (Milestone 10, slice 2).
#include <engine/remote/jsonrpc.h>

namespace engine::remote::rpc {

namespace {

bool valid_id(const Json &id) { return id.is_string() || id.is_number(); }

std::string message_text(Json message) { return to_json(message); }

} // namespace

std::variant<Message, Fault> read_message(std::string_view line, const JsonLimits &limits) {
    auto parsed = parse_json(line, limits);
    if (!parsed) return Fault{parse_error, parsed.error().message, {}};
    const Json &value = parsed.value();
    if (value.is_array()) return Fault{invalid_request, "Batches (arrays of messages) are not supported", {}};
    if (!value.is_object()) return Fault{invalid_request, "A message must be a JSON object", {}};
    const Json *id = value.find("id");
    // The id, when there is a usable one, so that even a refusal answers the right request.
    const Json reply_id = id && valid_id(*id) ? *id : Json();
    const Json *version = value.find("jsonrpc");
    if (!version || !version->is_string() || version->as_string() != "2.0")
        return Fault{invalid_request, "A message needs \"jsonrpc\": \"2.0\"", reply_id};
    if (id && !valid_id(*id) && !(id->is_null() && !value.find("method")))
        return Fault{invalid_request, "An id must be a string or a number", {}};
    Message message;
    if (const Json *method = value.find("method")) {
        if (!method->is_string() || method->as_string().empty()) return Fault{invalid_request, "\"method\" must be a non-empty string", reply_id};
        message.method = method->as_string();
        if (const Json *params = value.find("params")) {
            if (!params->is_object() && !params->is_array()) return Fault{invalid_request, "\"params\" must be an object or an array", reply_id};
            message.params = *params;
        }
        if (id) {
            message.kind = Message::Kind::Request;
            message.id = *id;
        } else
            message.kind = Message::Kind::Notification;
        return message;
    }
    // A response: an id, and exactly one of result and error.
    if (!id) return Fault{invalid_request, "A message needs a \"method\", or an \"id\" with a \"result\" or an \"error\"", {}};
    const Json *result = value.find("result");
    const Json *error = value.find("error");
    if ((result != nullptr) == (error != nullptr)) return Fault{invalid_request, "A response needs exactly one of \"result\" and \"error\"", reply_id};
    message.kind = Message::Kind::Response;
    message.id = *id;
    if (result) message.result = *result;
    else {
        const Json *code = error->find("code");
        const Json *text = error->find("message");
        if (!error->is_object() || !code || !code->as_integer() || !text || !text->is_string())
            return Fault{invalid_request, "An error needs an integer \"code\" and a string \"message\"", reply_id};
        message.error = *error;
    }
    return message;
}

std::string request(const Json &id, std::string_view method, Json params) {
    Json message = Json::object({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}});
    if (!params.is_null()) message.set("params", std::move(params));
    return message_text(std::move(message));
}

std::string notification(std::string_view method, Json params) {
    Json message = Json::object({{"jsonrpc", "2.0"}, {"method", method}});
    if (!params.is_null()) message.set("params", std::move(params));
    return message_text(std::move(message));
}

std::string response(const Json &id, Json result) {
    return message_text(Json::object({{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}));
}

std::string error_response(const Json &id, int code, std::string_view text, Json data) {
    Json error = Json::object({{"code", code}, {"message", text}});
    if (!data.is_null()) error.set("data", std::move(data));
    return message_text(Json::object({{"jsonrpc", "2.0"}, {"id", id}, {"error", std::move(error)}}));
}

void LineReader::feed(std::string_view bytes) {
    while (!bytes.empty()) {
        const auto end = bytes.find('\n');
        const auto piece = bytes.substr(0, end);
        if (!skipping_) {
            if (partial_.size() + piece.size() > max_line_) {
                // Over the limit: forget what came so far and skip to the line's end.
                partial_.clear();
                partial_.shrink_to_fit();
                skipping_ = true;
            } else
                partial_.append(piece);
        }
        if (end == std::string_view::npos) return;
        bytes.remove_prefix(end + 1);
        if (skipping_) {
            ready_.push_back({{}, true});
            skipping_ = false;
            continue;
        }
        if (!partial_.empty() && partial_.back() == '\r') partial_.pop_back();
        ready_.push_back({std::move(partial_), false});
        partial_.clear();
    }
}

std::optional<LineReader::Line> LineReader::next() {
    if (next_ready_ >= ready_.size()) {
        ready_.clear();
        next_ready_ = 0;
        return std::nullopt;
    }
    return std::move(ready_[next_ready_++]);
}

} // namespace engine::remote::rpc
