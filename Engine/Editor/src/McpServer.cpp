// The editor's end of the MCP pipe (Milestone 10, slices 2 and 3): the pipe, the discovery file, and calls run between
// frames, a change held while the user is busy.
#include <engine/editor/RemoteTools.hpp>

#include <engine/remote/jsonrpc.h>
#include <engine/remote/pipe.h>

#include <deque>

namespace engine::editor {

struct McpServer::State {
    remote::PipeServer pipe;
    std::filesystem::path folder;
    remote::EditorEndpoint endpoint;
    // Lines taken from the pipe and not answered yet, in order: a change held while the user is busy holds those after
    // it too, so a client's calls always run in the order sent.
    struct Waiting {
        std::uint64_t connection = 0;
        remote::rpc::LineReader::Line line;
        RemoteTools::Clock::time_point arrived;
    };
    std::deque<Waiting> waiting;
};

McpServer::McpServer() = default;

McpServer::~McpServer() { stop(); }

Result<void> McpServer::start(std::filesystem::path discovery_folder, bool elevated) {
    if (state_) return {};
    if (discovery_folder.empty()) discovery_folder = remote::default_discovery_folder();
    if (discovery_folder.empty()) return fail(ErrorCode::NotFound, "Windows does not say where %LOCALAPPDATA% is, so MCP clients could not find this editor");
    auto state = std::make_unique<State>();
    state->folder = discovery_folder;
    state->endpoint.pid = remote::current_process_id();
    state->endpoint.pipe = remote::editor_pipe_name(state->endpoint.pid);
    state->endpoint.elevated = elevated;
    if (auto opened = state->pipe.start(state->endpoint.pipe); !opened) return opened;
    remote::remove_stale_endpoints(state->folder);
    if (auto written = remote::write_endpoint(state->folder, state->endpoint); !written) return written;
    state_ = std::move(state);
    return {};
}

void McpServer::stop() {
    if (!state_) return;
    state_->pipe.stop();
    remote::remove_endpoint(state_->folder, state_->endpoint.pid);
    state_.reset();
}

bool McpServer::running() const { return state_ != nullptr; }

bool McpServer::connected() const { return state_ && state_->pipe.connected(); }

void McpServer::describe(const std::filesystem::path &project, const std::string &scene) {
    if (!state_) return;
    // Absolute: the relay compares it with its own --project, resolved against its own working directory.
    auto next = state_->endpoint;
    next.project = remote::absolute_utf8(project);
    next.scene = scene;
    if (next.project == state_->endpoint.project && next.scene == state_->endpoint.scene) return;
    // Kept only once written, so a rewrite that failed (a reader or a virus scanner holding the file) is tried again
    // next time. A client still finds the pipe by the pid meanwhile.
    if (remote::write_endpoint(state_->folder, next)) state_->endpoint = std::move(next);
}

std::size_t McpServer::pump(RemoteTools &tools) {
    if (!state_) return 0;
    std::size_t handled = 0;
    auto batch = state_->pipe.take_batch();
    const auto now = tools.clock();
    for (auto &line : batch.lines) state_->waiting.push_back({batch.connection, std::move(line), now});
    auto &waiting = state_->waiting;
    while (!waiting.empty()) {
        auto &next = waiting.front();
        // The client went: the rest of its calls are not run, and no answer goes to whoever connects next.
        if (!state_->pipe.attached(next.connection)) {
            waiting.pop_front();
            continue;
        }
        if (next.line.too_long) {
            state_->pipe.send_to(next.connection, remote::rpc::error_response({}, remote::rpc::parse_error, "A message over 16 MiB"));
            waiting.pop_front();
            ++handled;
            continue;
        }
        auto answer = tools.handle_when_free(next.line.text, next.arrived);
        if (!answer) break; // A change waiting for the user: asked again next frame.
        if (!answer->empty()) state_->pipe.send_to(next.connection, std::move(*answer));
        waiting.pop_front();
        ++handled;
    }
    return handled;
}

void McpServer::set_wake(std::function<void()> wake) {
    if (state_) state_->pipe.set_wake(std::move(wake));
}

const std::string &McpServer::pipe_name() const {
    static const std::string none;
    return state_ ? state_->endpoint.pipe : none;
}

std::filesystem::path McpServer::discovery_file() const {
    return state_ ? state_->folder / (std::to_string(state_->endpoint.pid) + ".json") : std::filesystem::path();
}

McpControl::McpControl(EditorSession &session, RemoteHost &host, Note note) : session_(session), tools_(session, host), note_(std::move(note)) {}

McpControl::~McpControl() = default;

void McpControl::set(bool on) {
    if (on == this->on()) return;
    if (!on) {
        const bool cut_off = server_->connected();
        server_.reset();
        was_connected_ = false;
        if (cut_off) note_(Severity::Info, "The MCP client was disconnected: MCP control is off.");
        note_(Severity::Info, "MCP control is off: the pipe is closed.");
        // What an agent set for the script debugger goes too: nobody could take it away, and it would stop the person's game.
        // It stays while a client only leaves, as one comes back after a restart.
        session_.forget_debugging(EditorSession::BreakpointOwner::Agent);
        return;
    }
    auto server = std::make_unique<McpServer>();
    if (const auto started = server->start(discovery_folder, session_.elevated); !started) {
        note_(Severity::Error, "MCP control could not start: " + started.error().message);
        return;
    }
    if (wake_) server->set_wake(wake_);
    server_ = std::move(server);
    was_connected_ = false;
    server_->describe(session_.project(), session_.scene_name());
    note_(Severity::Info, "MCP control is on for this session: engine_mcp can connect through " + server_->pipe_name() + ".");
    // The pipe is not opened wider: Windows keeps programs that are not elevated out of an elevated one's objects.
    if (session_.elevated)
        note_(Severity::Warning, "The editor runs as administrator: only an MCP client started as administrator too can connect. Start Claude Code "
                                 "the same way, or the editor without elevation.");
}

bool McpControl::on() const { return server_ && server_->running(); }

bool McpControl::connected() const { return server_ && server_->connected(); }

void McpControl::pump() {
    if (!on()) return;
    server_->describe(session_.project(), session_.scene_name());
    server_->pump(tools_);
    const bool now = server_->connected();
    if (now != was_connected_) note_(Severity::Info, now ? "An MCP client connected." : "The MCP client disconnected.");
    was_connected_ = now;
}

void McpControl::set_wake(std::function<void()> wake) {
    wake_ = std::move(wake);
    if (server_) server_->set_wake(wake_);
}

} // namespace engine::editor
