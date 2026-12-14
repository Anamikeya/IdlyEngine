// The named pipe between engine_mcp.exe and the editor, and the discovery files (Milestone 10, slice 2). Windows only.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>

#include <engine/remote/pipe.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace engine::remote {

namespace {

constexpr DWORD buffer_bytes = 64 * 1024;

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring out(std::size_t(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size);
    return out;
}

std::string utf8(const std::filesystem::path &path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}

std::filesystem::path from_utf8(std::string_view text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}

std::string windows_error(DWORD code) {
    wchar_t *text = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                                        reinterpret_cast<wchar_t *>(&text), 0, nullptr);
    std::wstring message(text ? text : L"", length);
    if (text) LocalFree(text);
    while (!message.empty() && (message.back() == L'\n' || message.back() == L'\r' || message.back() == L'.')) message.pop_back();
    const int size = WideCharToMultiByte(CP_UTF8, 0, message.data(), int(message.size()), nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, message.data(), int(message.size()), out.data(), size, nullptr, nullptr);
    return out + " (" + std::to_string(code) + ")";
}

bool process_alive(std::uint32_t pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return GetLastError() == ERROR_ACCESS_DENIED; // It exists, but is not ours to look at.
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
}

// "D:P(A;;GA;;;<this user's SID>)": all access for this user, nobody else, nothing inherited.
Result<std::wstring> owner_only_sddl() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return fail(ErrorCode::Internal, "The process token cannot be read: " + windows_error(GetLastError()));
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buffer(size);
    const bool read = size && GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
    CloseHandle(token);
    if (!read) return fail(ErrorCode::Internal, "The user's SID cannot be read: " + windows_error(GetLastError()));
    wchar_t *sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid, &sid)) return fail(ErrorCode::Internal, "The user's SID cannot be written: " + windows_error(GetLastError()));
    std::wstring sddl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")";
    LocalFree(sid);
    return sddl;
}

// Waits for an overlapped operation that was cancelled, so its OVERLAPPED and buffer can be reused or freed.
void cancel_and_wait(HANDLE handle, OVERLAPPED &overlapped) {
    CancelIoEx(handle, &overlapped);
    DWORD ignored = 0;
    GetOverlappedResult(handle, &overlapped, &ignored, TRUE);
}

std::wstring lowered(std::wstring text) {
    std::ranges::transform(text, text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

bool same_folder(const std::filesystem::path &a, const std::filesystem::path &b) {
    std::error_code ignored;
    const auto left = std::filesystem::weakly_canonical(a, ignored).lexically_normal();
    const auto right = std::filesystem::weakly_canonical(b, ignored).lexically_normal();
    auto l = lowered(left.generic_wstring()), r = lowered(right.generic_wstring());
    while (l.size() > 1 && l.back() == L'/') l.pop_back();
    while (r.size() > 1 && r.back() == L'/') r.pop_back();
    return l == r;
}

std::string list_of(const std::vector<EditorEndpoint> &endpoints) {
    std::string text;
    for (const auto &e : endpoints) text += "\n  pid " + std::to_string(e.pid) + ": " + (e.project.empty() ? std::string("no project") : e.project) + (e.scene.empty() ? "" : ", " + e.scene);
    return text;
}

} // namespace

std::string editor_pipe_name(std::uint32_t pid) { return "\\\\.\\pipe\\GameEngine.Editor." + std::to_string(pid); }

std::uint32_t current_process_id() { return GetCurrentProcessId(); }

bool process_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const bool read = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) != FALSE;
    CloseHandle(token);
    return read && elevation.TokenIsElevated != 0;
}

std::string elevated_editor_message() {
    return "The editor runs as administrator; start Claude Code the same way, or the editor without elevation. (Windows keeps a "
           "program that is not elevated out of an elevated editor's MCP pipe.)";
}

std::string access_problem(const EditorEndpoint &endpoint, ErrorCode error, bool relay_elevated) {
    if (!endpoint.elevated || relay_elevated || error != ErrorCode::PermissionDenied) return {};
    return elevated_editor_message();
}

std::string elevated_editor_hint(const EditorEndpoint &endpoint, ErrorCode error, bool relay_elevated) {
    if (!endpoint.elevated || relay_elevated || error == ErrorCode::Conflict || error == ErrorCode::PermissionDenied) return {};
    return "(The editor's discovery file says it runs as administrator: if it does, start Claude Code the same way, or the "
           "editor without elevation.)";
}

std::string absolute_utf8(const std::filesystem::path &path) {
    if (path.empty()) return {};
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    if (error) absolute = path;
    auto canonical = std::filesystem::weakly_canonical(absolute, error);
    if (error) canonical = absolute;
    return utf8(canonical.lexically_normal());
}

std::filesystem::path default_discovery_folder() {
    const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), size));
    if (value.empty()) return {};
    return std::filesystem::path(value) / "GameEngine" / "mcp";
}

std::string endpoint_json(const EditorEndpoint &e) {
    return to_json(Json::object({{"version", 1}, {"pid", std::int64_t(e.pid)}, {"pipe", e.pipe}, {"project", e.project}, {"scene", e.scene}, {"elevated", e.elevated}}));
}

Result<EditorEndpoint> parse_endpoint(std::string_view text) {
    auto parsed = parse_json(text, {64 * 1024, 4});
    if (!parsed) return parsed.error();
    const Json &j = parsed.value();
    const Json *pid = j.find("pid");
    const Json *pipe = j.find("pipe");
    if (!pid || !pid->as_integer() || *pid->as_integer() <= 0 || *pid->as_integer() > 0xffffffffll || !pipe || !pipe->is_string())
        return fail(ErrorCode::ParseError, "A discovery file needs a \"pid\" and a \"pipe\"");
    EditorEndpoint e;
    e.pid = std::uint32_t(*pid->as_integer());
    e.pipe = pipe->as_string();
    if (const Json *project = j.find("project")) e.project = project->as_string();
    if (const Json *scene = j.find("scene")) e.scene = scene->as_string();
    if (const Json *elevated = j.find("elevated")) e.elevated = elevated->as_bool();
    // Only this editor's own pipe name: a file cannot send the relay to some other pipe.
    if (e.pipe != editor_pipe_name(e.pid)) return fail(ErrorCode::ParseError, "A discovery file names a pipe that is not its editor's");
    return e;
}

Result<void> write_endpoint(const std::filesystem::path &folder, const EditorEndpoint &e) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) return fail(ErrorCode::PermissionDenied, "The MCP discovery folder " + utf8(folder) + " cannot be made: " + error.message());
    const auto file = folder / (std::to_string(e.pid) + ".json");
    const auto temporary = folder / (std::to_string(e.pid) + ".json.tmp");
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << endpoint_json(e) << '\n';
        if (!out) return fail(ErrorCode::PermissionDenied, "The MCP discovery file " + utf8(temporary) + " cannot be written");
    }
    std::filesystem::rename(temporary, file, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        return fail(ErrorCode::PermissionDenied, "The MCP discovery file " + utf8(file) + " cannot be written");
    }
    return {};
}

void remove_endpoint(const std::filesystem::path &folder, std::uint32_t pid) {
    std::error_code ignored;
    std::filesystem::remove(folder / (std::to_string(pid) + ".json"), ignored);
    std::filesystem::remove(folder / (std::to_string(pid) + ".json.tmp"), ignored);
}

namespace {
template <class Visit> void each_endpoint_file(const std::filesystem::path &folder, Visit visit) {
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        const auto &path = it->path();
        if (path.extension() != ".json") continue;
        std::stringstream text;
        {
            std::ifstream in(path, std::ios::binary); // Closed before the visit, which may remove the file.
            text << in.rdbuf();
        }
        auto endpoint = parse_endpoint(text.str());
        if (endpoint && path.stem() == std::to_string(endpoint.value().pid)) visit(path, endpoint.value());
    }
}
} // namespace

std::vector<EditorEndpoint> find_endpoints(const std::filesystem::path &folder) {
    std::vector<EditorEndpoint> found;
    each_endpoint_file(folder, [&](const std::filesystem::path &, const EditorEndpoint &e) {
        if (process_alive(e.pid)) found.push_back(e);
    });
    std::ranges::sort(found, {}, &EditorEndpoint::pid);
    return found;
}

void remove_stale_endpoints(const std::filesystem::path &folder) {
    each_endpoint_file(folder, [&](const std::filesystem::path &path, const EditorEndpoint &e) {
        std::error_code ignored;
        if (!process_alive(e.pid)) std::filesystem::remove(path, ignored);
    });
}

Result<EditorEndpoint> choose_endpoint(const std::vector<EditorEndpoint> &endpoints, const std::filesystem::path &project) {
    if (endpoints.empty()) return fail(ErrorCode::NotFound, "No editor allows MCP control");
    if (project.empty()) {
        if (endpoints.size() == 1) return endpoints.front();
        return fail(ErrorCode::InvalidArgument, "Several editors allow MCP control; start engine_mcp with --project <folder> to choose one:" + list_of(endpoints));
    }
    std::vector<EditorEndpoint> matching;
    for (const auto &e : endpoints)
        if (!e.project.empty() && same_folder(from_utf8(e.project), project)) matching.push_back(e);
    if (matching.size() == 1) return matching.front();
    if (matching.empty()) return fail(ErrorCode::NotFound, "No editor that allows MCP control has the project " + utf8(project) + " open. Running:" + list_of(endpoints));
    return fail(ErrorCode::InvalidArgument, "Several editors have the project " + utf8(project) + " open:" + list_of(matching));
}

// ---- The server ----

struct PipeServer::State {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE stop_event = nullptr, write_event = nullptr, connect_event = nullptr, read_event = nullptr, written_event = nullptr;
    std::thread thread;
    mutable std::mutex mutex;
    // Under the mutex: the client attached now (0: none), and how many have attached. `received` and `outgoing` only
    // ever hold the current client's lines, so both are emptied whenever a client comes or goes.
    std::uint64_t current = 0, attached_count = 0;
    std::vector<rpc::LineReader::Line> received;
    std::deque<std::string> outgoing;
    std::function<void()> wake;

    ~State() {
        for (HANDLE h : {stop_event, write_event, connect_event, read_event, written_event})
            if (h) CloseHandle(h);
        if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    }
    void notify() {
        std::function<void()> call;
        {
            const std::scoped_lock lock(mutex);
            call = wake;
        }
        if (call) call();
    }
    bool stopping() const { return WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0; }

    // Writes one message whole; false when the client went or the server is stopping.
    bool write_all(const std::string &message) {
        OVERLAPPED overlapped{};
        overlapped.hEvent = written_event;
        ResetEvent(written_event);
        if (!WriteFile(pipe, message.data(), DWORD(message.size()), nullptr, &overlapped) && GetLastError() != ERROR_IO_PENDING) return false;
        const HANDLE wait[2] = {written_event, stop_event};
        if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0) {
            cancel_and_wait(pipe, overlapped);
            return false;
        }
        DWORD written = 0;
        return GetOverlappedResult(pipe, &overlapped, &written, FALSE) && written == message.size();
    }

    // One client, until it goes or the server stops.
    void serve() {
        rpc::LineReader reader;
        std::vector<char> buffer(buffer_bytes);
        OVERLAPPED overlapped{};
        bool reading = false;
        const auto finish = [&] {
            if (reading) cancel_and_wait(pipe, overlapped);
        };
        for (;;) {
            if (!reading) {
                overlapped = {};
                overlapped.hEvent = read_event;
                ResetEvent(read_event);
                if (!ReadFile(pipe, buffer.data(), DWORD(buffer.size()), nullptr, &overlapped) && GetLastError() != ERROR_IO_PENDING) return finish();
                reading = true;
            }
            const HANDLE wait[3] = {read_event, write_event, stop_event};
            const DWORD woke = WaitForMultipleObjects(3, wait, FALSE, INFINITE);
            if (woke == WAIT_OBJECT_0) {
                DWORD count = 0;
                const bool ok = GetOverlappedResult(pipe, &overlapped, &count, FALSE);
                reading = false;
                if (!ok) return finish(); // The client closed its end.
                reader.feed({buffer.data(), count});
                bool any = false;
                while (auto line = reader.next()) {
                    const std::scoped_lock lock(mutex);
                    received.push_back(std::move(*line));
                    any = true;
                }
                if (any) notify();
            } else if (woke == WAIT_OBJECT_0 + 1) {
                for (;;) {
                    std::string message;
                    {
                        const std::scoped_lock lock(mutex);
                        if (outgoing.empty()) break;
                        message = std::move(outgoing.front());
                        outgoing.pop_front();
                    }
                    if (!write_all(message)) return finish();
                }
            } else
                return finish();
        }
    }

    void run(std::atomic<bool> &connected) {
        while (!stopping()) {
            OVERLAPPED overlapped{};
            overlapped.hEvent = connect_event;
            ResetEvent(connect_event);
            bool attached = ConnectNamedPipe(pipe, &overlapped) != FALSE;
            const DWORD error = attached ? ERROR_SUCCESS : GetLastError();
            if (error == ERROR_IO_PENDING) {
                const HANDLE wait[2] = {connect_event, stop_event};
                if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0) {
                    cancel_and_wait(pipe, overlapped);
                    return;
                }
                DWORD ignored = 0;
                attached = GetOverlappedResult(pipe, &overlapped, &ignored, FALSE) != FALSE;
            } else if (error == ERROR_PIPE_CONNECTED)
                attached = true;
            if (!attached) {
                // A client that came and went before it was seen: start again, without spinning.
                DisconnectNamedPipe(pipe);
                if (WaitForSingleObject(stop_event, 20) == WAIT_OBJECT_0) return;
                continue;
            }
            {
                const std::scoped_lock lock(mutex);
                current = ++attached_count;
                received.clear();
                outgoing.clear();
            }
            connected = true;
            notify();
            serve();
            DisconnectNamedPipe(pipe);
            // What the client sent and was not yet taken is not run, and what was queued for it is not sent to the next.
            {
                const std::scoped_lock lock(mutex);
                current = 0;
                received.clear();
                outgoing.clear();
            }
            connected = false;
            notify();
        }
    }
};

PipeServer::PipeServer() = default;

PipeServer::~PipeServer() { stop(); }

Result<void> PipeServer::start(const std::string &pipe_name) {
    if (state_) return fail(ErrorCode::InvalidState, "The pipe is already open");
    auto state = std::make_unique<State>();
    auto sddl = owner_only_sddl();
    if (!sddl) return sddl.error();
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.value().c_str(), SDDL_REVISION_1, &descriptor, nullptr))
        return fail(ErrorCode::Internal, "The pipe's security descriptor cannot be made: " + windows_error(GetLastError()));
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    state->pipe = CreateNamedPipeW(widen(pipe_name).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, buffer_bytes, buffer_bytes, 0, &attributes);
    const DWORD error = GetLastError();
    LocalFree(descriptor);
    if (state->pipe == INVALID_HANDLE_VALUE) {
        if (error == ERROR_ACCESS_DENIED || error == ERROR_PIPE_BUSY) return fail(ErrorCode::Conflict, "Another program already has the pipe " + pipe_name);
        return fail(ErrorCode::Internal, "The pipe " + pipe_name + " cannot be made: " + windows_error(error));
    }
    state->stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    state->write_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    state->connect_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    state->read_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    state->written_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!state->stop_event || !state->write_event || !state->connect_event || !state->read_event || !state->written_event)
        return fail(ErrorCode::Internal, "The pipe's events cannot be made: " + windows_error(GetLastError()));
    auto *raw = state.get();
    state->thread = std::thread([raw, this] { raw->run(connected_); });
    state_ = std::move(state);
    return {};
}

void PipeServer::stop() {
    if (!state_) return;
    SetEvent(state_->stop_event);
    if (state_->thread.joinable()) state_->thread.join();
    state_.reset();
    connected_ = false;
}

bool PipeServer::running() const { return state_ != nullptr; }

std::vector<rpc::LineReader::Line> PipeServer::take_lines() {
    if (!state_) return {};
    const std::scoped_lock lock(state_->mutex);
    return std::exchange(state_->received, {});
}

void PipeServer::send(std::string message) {
    if (!state_ || !connected_) return;
    message += '\n';
    {
        const std::scoped_lock lock(state_->mutex);
        state_->outgoing.push_back(std::move(message));
    }
    SetEvent(state_->write_event);
}

PipeServer::Batch PipeServer::take_batch() {
    if (!state_) return {};
    const std::scoped_lock lock(state_->mutex);
    return {state_->current, std::exchange(state_->received, {})};
}

bool PipeServer::attached(std::uint64_t connection) const {
    if (!state_ || connection == 0) return false;
    const std::scoped_lock lock(state_->mutex);
    return state_->current == connection;
}

void PipeServer::send_to(std::uint64_t connection, std::string message) {
    if (!state_ || connection == 0) return;
    message += '\n';
    {
        const std::scoped_lock lock(state_->mutex);
        if (state_->current != connection) return;
        state_->outgoing.push_back(std::move(message));
    }
    SetEvent(state_->write_event);
}

void PipeServer::set_wake(std::function<void()> wake) {
    if (!state_) return;
    const std::scoped_lock lock(state_->mutex);
    state_->wake = std::move(wake);
}

// ---- The client ----

struct PipeClient::State {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE event = nullptr;
    rpc::LineReader reader;
    std::vector<char> buffer = std::vector<char>(buffer_bytes);
    ~State() {
        if (event) CloseHandle(event);
        if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    }
};

PipeClient::PipeClient() = default;
PipeClient::~PipeClient() = default;

Result<void> PipeClient::connect(const std::string &pipe_name, std::uint32_t expected_pid, int timeout_ms) {
    close();
    const auto name = widen(pipe_name);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(timeout_ms, 0));
    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (;;) {
        // SECURITY_IDENTIFICATION: the editor may learn who connected, but cannot act as this process.
        pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) break;
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return fail(ErrorCode::NotFound, "There is no pipe " + pipe_name);
        if (error == ERROR_ACCESS_DENIED) return fail(ErrorCode::PermissionDenied, "The pipe " + pipe_name + " does not let this user in");
        if (error != ERROR_PIPE_BUSY) return fail(ErrorCode::Internal, "The pipe " + pipe_name + " cannot be opened: " + windows_error(error));
        // Its one instance is taken: another client is attached, or the editor is between two clients.
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) return fail(ErrorCode::Conflict, "Another MCP client is connected to that editor; it takes one at a time");
        WaitNamedPipeW(name.c_str(), DWORD(std::min<long long>(left, 250)));
    }
    ULONG server = 0;
    if (expected_pid != 0 && (!GetNamedPipeServerProcessId(pipe, &server) || server != expected_pid)) {
        CloseHandle(pipe);
        return fail(ErrorCode::PermissionDenied, "The pipe " + pipe_name + " is not served by the editor its discovery file names");
    }
    auto state = std::make_unique<State>();
    state->pipe = pipe;
    state->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!state->event) return fail(ErrorCode::Internal, "An event cannot be made: " + windows_error(GetLastError()));
    state_ = std::move(state);
    return {};
}

bool PipeClient::is_open() const { return state_ != nullptr; }

void PipeClient::close() { state_.reset(); }

Result<void> PipeClient::send(std::string_view message) {
    if (!state_) return fail(ErrorCode::InvalidState, "Not connected to an editor");
    std::string line(message);
    line += '\n';
    OVERLAPPED overlapped{};
    overlapped.hEvent = state_->event;
    ResetEvent(state_->event);
    DWORD written = 0;
    if (!WriteFile(state_->pipe, line.data(), DWORD(line.size()), nullptr, &overlapped) && GetLastError() != ERROR_IO_PENDING) {
        close();
        return fail(ErrorCode::InvalidState, "The editor closed the connection");
    }
    if (!GetOverlappedResult(state_->pipe, &overlapped, &written, TRUE) || written != line.size()) {
        close();
        return fail(ErrorCode::InvalidState, "The editor closed the connection");
    }
    return {};
}

Result<rpc::LineReader::Line> PipeClient::receive(int timeout_ms) {
    if (!state_) return fail(ErrorCode::InvalidState, "Not connected to an editor");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(timeout_ms, 0));
    for (;;) {
        if (auto line = state_->reader.next()) return std::move(*line);
        OVERLAPPED overlapped{};
        overlapped.hEvent = state_->event;
        ResetEvent(state_->event);
        if (!ReadFile(state_->pipe, state_->buffer.data(), DWORD(state_->buffer.size()), nullptr, &overlapped) && GetLastError() != ERROR_IO_PENDING) {
            close();
            return fail(ErrorCode::InvalidState, "The editor closed the connection");
        }
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        const bool done = WaitForSingleObject(state_->event, DWORD(std::max<long long>(left, 0))) == WAIT_OBJECT_0;
        if (!done) CancelIoEx(state_->pipe, &overlapped);
        DWORD count = 0;
        const bool ok = GetOverlappedResult(state_->pipe, &overlapped, &count, TRUE);
        if (ok) state_->reader.feed({state_->buffer.data(), count});
        else if (GetLastError() != ERROR_OPERATION_ABORTED) {
            close();
            return fail(ErrorCode::InvalidState, "The editor closed the connection");
        }
        if (!done && !ok) {
            if (auto line = state_->reader.next()) return std::move(*line);
            return fail(ErrorCode::Conflict, "The editor did not answer in time");
        }
    }
}

} // namespace engine::remote
