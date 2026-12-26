#pragma once
// The channel between engine_mcp.exe and a running editor (Milestone 10, slice 2), Windows only: a named pipe that only
// the current Windows user can open and that refuses other machines, with one client at a time, and a discovery file per
// editor that says which pipe belongs to which project.
//
//   \\.\pipe\GameEngine.Editor.<pid>                    the pipe, made by the editor while MCP control is allowed
//   %LOCALAPPDATA%\GameEngine\mcp\<pid>.json            {"pid", "pipe", "project", "scene", "elevated"}, removed when it stops
//
// Messages on the pipe are JSON-RPC 2.0, one a line (jsonrpc.h), at most 16 MiB each.
#include <engine/core/Result.hpp>
#include <engine/remote/jsonrpc.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace engine::remote {

// What a discovery file says about one editor.
struct EditorEndpoint {
    std::uint32_t pid = 0;
    std::string pipe;    // UTF-8.
    std::string project; // The project folder, UTF-8; empty when none is open.
    std::string scene;   // The open scene as the project names it; may be empty.
    // The editor runs as administrator (Milestone 11). Its pipe then refuses a relay that is not elevated too: Windows keeps
    // a process of lower integrity out of a higher one's objects. Absent in older files: false.
    bool elevated = false;
};

std::string editor_pipe_name(std::uint32_t pid);
std::uint32_t current_process_id();
// This process runs elevated (as administrator, past UAC).
bool process_elevated();
// What the relay says when it cannot reach an editor whose discovery file says it is elevated, and it is not itself.
std::string elevated_editor_message();
// The relay's answer when connecting to `endpoint` failed with `error` and the relay is (`relay_elevated`) or is not
// elevated: the elevation message when Windows refused access (PermissionDenied) to an elevated editor's pipe and the
// relay is not elevated; otherwise empty.
std::string access_problem(const EditorEndpoint &endpoint, ErrorCode error, bool relay_elevated);
// For any other failure but a busy pipe (Conflict) in that case (the pipe is not there yet or has gone, say), a hint the
// relay appends to its usual answer, since the editor's file says it is elevated; otherwise empty.
std::string elevated_editor_hint(const EditorEndpoint &endpoint, ErrorCode error, bool relay_elevated);
// `path` as UTF-8, made absolute against this process's working directory and normalized; empty stays empty. Discovery
// files and editor_status say a project this way, since the relay resolves paths against a working directory of its own.
std::string absolute_utf8(const std::filesystem::path &path);
// %LOCALAPPDATA%\GameEngine\mcp; empty when Windows does not say where %LOCALAPPDATA% is.
std::filesystem::path default_discovery_folder();

std::string endpoint_json(const EditorEndpoint &);
Result<EditorEndpoint> parse_endpoint(std::string_view text);
// <folder>/<pid>.json, written whole (a temporary file renamed over it), so a reader never sees half of one.
Result<void> write_endpoint(const std::filesystem::path &folder, const EditorEndpoint &);
void remove_endpoint(const std::filesystem::path &folder, std::uint32_t pid);
// The endpoints of editors still running; files of processes that have gone are left out.
std::vector<EditorEndpoint> find_endpoints(const std::filesystem::path &folder);
// Removes the files of processes that have gone (an editor that crashed leaves its file behind).
void remove_stale_endpoints(const std::filesystem::path &folder);
// The editor for `project` (any spelling of the same folder), or with no project the only one running. NotFound when
// there is none, InvalidArgument when several match and one must be named.
Result<EditorEndpoint> choose_endpoint(const std::vector<EditorEndpoint> &, const std::filesystem::path &project);

// The editor's end: one pipe instance, so a second client cannot connect while one is attached. A thread of its own
// connects, reads lines and writes what send() queues; the owner takes the lines between frames.
class PipeServer {
public:
    PipeServer();
    ~PipeServer();
    PipeServer(const PipeServer &) = delete;
    PipeServer &operator=(const PipeServer &) = delete;

    // Makes the pipe (its DACL lets in only this Windows user; remote clients are refused) and starts listening.
    // Conflict when another program already has a pipe of that name.
    Result<void> start(const std::string &pipe_name);
    // Disconnects any client, closes the pipe and joins the thread. Also done by the destructor.
    void stop();
    bool running() const;
    bool connected() const { return connected_.load(); }
    // The lines received since the last call, in order. A line over the limit arrives as a too_long Line.
    std::vector<rpc::LineReader::Line> take_lines();
    // Queues one message for the client attached now; dropped when none is. The newline is added.
    void send(std::string message);

    // Clients are numbered from 1 as they attach. Lines of a client that has gone are dropped, never handed out, and an
    // answer meant for it never reaches the next one: each relay numbers its requests from 1, so it would take a stale
    // answer for its own.
    struct Batch {
        std::uint64_t connection = 0; // 0: no client is attached (and there are no lines).
        std::vector<rpc::LineReader::Line> lines;
    };
    // Like take_lines(), with the client the lines came from.
    Batch take_batch();
    // `connection` is the client attached now.
    bool attached(std::uint64_t connection) const;
    // Queues one message for client `connection`; dropped when that client is no longer the one attached.
    void send_to(std::uint64_t connection, std::string message);
    // Called on the pipe's thread when lines arrive or a client comes or goes: the editor wakes its loop with it.
    void set_wake(std::function<void()> wake);

private:
    struct State;
    std::unique_ptr<State> state_;
    std::atomic<bool> connected_{false};
};

// The relay's end.
class PipeClient {
public:
    PipeClient();
    ~PipeClient();
    PipeClient(const PipeClient &) = delete;
    PipeClient &operator=(const PipeClient &) = delete;

    // Opens the pipe and checks that the process serving it is `expected_pid` (0: any). NotFound when there is no such
    // pipe; Conflict when another client is attached (the one instance is busy); PermissionDenied when the pipe is not
    // this user's or belongs to another process.
    Result<void> connect(const std::string &pipe_name, std::uint32_t expected_pid, int timeout_ms = 1000);
    bool is_open() const;
    void close();
    Result<void> send(std::string_view message);
    // The next line; InvalidState when the other end closed the pipe, Conflict after `timeout_ms` with nothing.
    Result<rpc::LineReader::Line> receive(int timeout_ms);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace engine::remote
