// engine_mcp.exe, the MCP relay (Milestone 10, slice 2). Claude Code (or any MCP client) starts it as a child process and
// speaks MCP's stdio transport with it: JSON-RPC 2.0, one message a line, on stdin and stdout. It answers the handshake,
// ping and tools/list itself, from the tool table it shares with the editor, and the tool `guide` (Milestone 14), which needs no
// editor. It forwards every other tools/call over the named pipe to the running editor that allows MCP control. Only protocol goes to stdout; anything said goes to stderr.
//
//   engine_mcp [--project <folder>] [--discovery-dir <folder>] [--call-timeout <seconds>]
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include <engine/remote/guide.h>
#include <engine/remote/jsonrpc.h>
#include <engine/remote/pipe.h>
#include <engine/remote/tools.h>

#include <array>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <string>
#include <variant>

namespace {

using namespace engine;
using namespace engine::remote;

constexpr std::string_view version = "0.10.0";
// The newest MCP revision this relay speaks, and the older ones a client may ask for.
constexpr std::array<std::string_view, 3> protocol_versions{"2025-06-18", "2025-03-26", "2024-11-05"};

const char *const start_an_editor =
    "No editor allows MCP control. Start one with `engine_editor --mcp --project <folder>`, or choose Edit > Allow MCP "
    "Control in a running editor, then call the tool again.";

void say(const std::string &text) {
    std::fputs(("engine_mcp: " + text + "\n").c_str(), stderr);
    std::fflush(stderr);
}

std::string utf8(const std::wstring &text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// Where this program is, and the player and editor beside it, which the guide's commands start.
std::filesystem::path program_folder() {
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), DWORD(name.size())));
    return std::filesystem::path(name).parent_path();
}

class Relay {
public:
    std::filesystem::path project, discovery;
    int call_timeout_ms = 120'000;

    // Writes one message and its newline to stdout, whole.
    void write(const std::string &message) {
        const std::string line = message + "\n";
        const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD written = 0;
        for (std::size_t at = 0; at < line.size(); at += written)
            if (!WriteFile(out, line.data() + at, DWORD(line.size() - at), &written, nullptr) || written == 0) {
                say("stdout is closed");
                ExitProcess(1);
            }
    }

    void handle(const std::string &line) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) return; // Blank lines are not messages.
        auto read = rpc::read_message(line);
        if (auto *fault = std::get_if<rpc::Fault>(&read)) {
            say("refused a message: " + fault->message);
            write(rpc::error_response(fault->id, fault->code, fault->message));
            return;
        }
        const auto &message = std::get<rpc::Message>(read);
        if (message.is_response()) return;      // The relay never asks the client anything.
        if (message.is_notification()) return; // notifications/initialized, notifications/cancelled...
        const auto &method = message.method;
        if (method == "initialize") write(rpc::response(message.id, initialize(message.params)));
        else if (method == "ping") write(rpc::response(message.id, Json::object()));
        else if (method == "tools/list") write(rpc::response(message.id, tool_list()));
        else if (method == "tools/call") call(message);
        else write(rpc::error_response(message.id, rpc::method_not_found, "No method " + method));
    }

private:
    PipeClient editor_;
    std::uint32_t editor_pid_ = 0;
    std::int64_t next_id_ = 1;

    Json initialize(const Json &params) {
        std::string_view chosen = protocol_versions.front();
        if (const Json *asked = params.find("protocolVersion"))
            for (const auto v : protocol_versions)
                if (asked->as_string() == v) chosen = v;
        return Json::object({{"protocolVersion", chosen},
                             {"capabilities", Json::object({{"tools", Json::object({{"listChanged", false}})}})},
                             {"serverInfo", Json::object({{"name", "engine_mcp"}, {"title", "GameEngine editor"}, {"version", version}})},
                             {"instructions",
                              "Tools that read and change the scene open in a running GameEngine editor (engine_editor --mcp, or "
                              "Edit > Allow MCP Control). Start with editor_status. Ask guide how to do something, or for a Lua function "
                              "by name, before guessing; it works without an editor. Each change to the scene or to a material's values is "
                              "one undo step named \"MCP: ...\". Files written are not: scene_save, script_write and material_create "
                              "cannot be undone, and what changes in the scene during Play is gone after stop."}});
    }

    Result<void> attach() {
        if (editor_.is_open()) return {};
        auto chosen = choose_endpoint(find_endpoints(discovery), project);
        if (!chosen) return chosen.error();
        const auto &endpoint = chosen.value();
        if (auto connected = editor_.connect(endpoint.pipe, endpoint.pid, 1000); !connected) {
            // An elevated editor's pipe is out of reach of a relay that is not: say why, not that the user is not let in.
            if (const auto problem = access_problem(endpoint, connected.error().code, process_elevated()); !problem.empty()) {
                say("the editor (pid " + std::to_string(endpoint.pid) + ") runs as administrator and this relay does not");
                return fail(ErrorCode::PermissionDenied, problem);
            }
            if (connected.error().code == ErrorCode::Conflict)
                return fail(ErrorCode::Conflict, "Another MCP client is connected to the editor (pid " + std::to_string(endpoint.pid) +
                                                     "); it takes one client at a time. Close that client, then call the tool again.");
            // Not let in for another reason, but the editor's file says it is elevated: the usual answer, and that.
            const auto hint = elevated_editor_hint(endpoint, connected.error().code, process_elevated());
            const auto with_hint = [&](std::string text) { return hint.empty() ? text : text + " " + hint; };
            if (connected.error().code == ErrorCode::NotFound) return fail(ErrorCode::NotFound, with_hint(start_an_editor));
            return fail(connected.error().code, with_hint(connected.error().message));
        }
        editor_pid_ = endpoint.pid;
        say("connected to the editor, pid " + std::to_string(endpoint.pid) + (endpoint.project.empty() ? "" : ", project " + endpoint.project));
        return {};
    }

    void answer_error(const Json &id, const std::string &text) { write(rpc::response(id, ToolResult::error(text).to_json())); }

    void call(const rpc::Message &message) {
        const Json *name = message.params.find("name");
        if (!name || !name->is_string()) {
            write(rpc::error_response(message.id, rpc::invalid_params, "tools/call needs the tool's \"name\""));
            return;
        }
        const ToolSpec *tool = find_tool(name->as_string());
        if (!tool) {
            write(rpc::error_response(message.id, rpc::invalid_params, "No tool " + name->as_string()));
            return;
        }
        Json arguments = Json::object();
        if (const Json *given = message.params.find("arguments"); given && !given->is_null()) arguments = *given;
        if (auto checked = check_arguments(*tool, arguments); !checked) {
            answer_error(message.id, checked.error().message);
            return;
        }
        if (tool->name == "guide") {
            const Json *about = arguments.find("about");
            write(rpc::response(message.id, ToolResult::text(guide::answer(about ? about->as_string() : std::string(), program_folder())).to_json()));
            return;
        }
        if (auto attached = attach(); !attached) {
            answer_error(message.id, attached.error().code == ErrorCode::NotFound && attached.error().message == "No editor allows MCP control" ? start_an_editor : attached.error().message);
            return;
        }
        const Json id(next_id_++);
        const auto request = rpc::request(id, "tools/call", Json::object({{"name", name->as_string()}, {"arguments", std::move(arguments)}}));
        if (!editor_.send(request)) {
            // The editor went since the last call: once more, with whichever editor is there now.
            editor_.close();
            if (auto again = attach(); !again || !editor_.send(request)) {
                answer_error(message.id, again ? "The editor closed the connection" : again.error().message);
                return;
            }
        }
        for (;;) {
            auto line = editor_.receive(call_timeout_ms);
            if (!line) {
                const bool gone = line.error().code == ErrorCode::InvalidState;
                if (!gone) editor_.close(); // A late answer must not be taken for the next call's.
                say(gone ? "the editor closed the connection during a call" : "the editor did not answer in time");
                answer_error(message.id, gone ? "The editor closed the connection during the call (it may have quit); nothing more is known about "
                                                "what the call did. Check with editor_status once an editor is running again."
                                              : "The editor did not answer within " + std::to_string(call_timeout_ms / 1000) + " s.");
                return;
            }
            if (line.value().too_long) {
                // The editor answers one call at a time and sends nothing else, so this was the answer: say so rather
                // than wait for the timeout.
                say("the editor's answer was over 16 MiB");
                answer_error(message.id, "The editor's answer was over 16 MiB, more than a message may be.");
                return;
            }
            auto read = rpc::read_message(line.value().text);
            const auto *reply = std::get_if<rpc::Message>(&read);
            if (!reply || !reply->is_response() || !(reply->id == id)) continue; // Not this call's answer.
            if (reply->error) {
                const Json *code = reply->error->find("code");
                const Json *text = reply->error->find("message");
                write(rpc::error_response(message.id, int(code ? code->as_integer().value_or(rpc::internal_error) : rpc::internal_error), text ? text->as_string() : "The editor failed"));
            } else
                write(rpc::response(message.id, reply->result));
            return;
        }
    }
};

} // namespace

int wmain(int argc, wchar_t **argv) {
    // Binary stdout: no CRLF, nothing else on it.
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
    Relay relay;
    relay.discovery = default_discovery_folder();
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--project" && i + 1 < argc) relay.project = argv[++i];
        else if (arg == L"--discovery-dir" && i + 1 < argc) relay.discovery = argv[++i];
        else if (arg == L"--call-timeout" && i + 1 < argc) {
            const double seconds = std::wcstod(argv[++i], nullptr);
            if (!(seconds >= 1 && seconds <= 3600)) {
                say("--call-timeout takes seconds, from 1 to 3600");
                return 2;
            }
            relay.call_timeout_ms = int(seconds * 1000);
        } else if (arg == L"--version") {
            say(std::string(version));
            return 0;
        } else {
            say("unknown argument " + utf8(arg) + "\nUsage: engine_mcp [--project <folder>] [--discovery-dir <folder>] [--call-timeout <seconds>]");
            return 2;
        }
    }
    say(std::string("relay ") + std::string(version) + " started; editors are found in " + utf8(relay.discovery.wstring()));
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    rpc::LineReader reader;
    std::array<char, 64 * 1024> buffer{};
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(in, buffer.data(), DWORD(buffer.size()), &count, nullptr) || count == 0) break; // The client closed stdin.
        reader.feed({buffer.data(), count});
        while (auto line = reader.next()) {
            if (line->too_long) {
                say("refused a message over 16 MiB");
                relay.write(rpc::error_response({}, rpc::parse_error, "A message over 16 MiB"));
                continue;
            }
            relay.handle(line->text);
        }
    }
    return 0;
}
