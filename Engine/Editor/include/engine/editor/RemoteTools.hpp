#pragma once
// The editor's end of the MCP bridge (Milestone 10, slices 2 and 3; docs/MCP.md). RemoteTools runs the tools of
// engine::remote's table on an EditorSession; McpServer serves them over the named pipe that engine_mcp.exe connects to.
// Neither needs a window: the editor's UI supplies a RemoteHost, tests their own. Every call runs on the thread that calls
// pump(), the editor's main thread between frames, so a tool never races the UI.
#include <engine/core/Result.hpp>
#include <engine/editor/EditorCommands.hpp>
#include <engine/editor/EditorSession.hpp>
#include <engine/editor/Feedback.hpp>
#include <engine/remote/json.h>
#include <engine/remote/tools.h>
#include <engine/renderer/DesktopRenderer.hpp> // What it counts only: no Filament here.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::editor {

// What the viewport's renderer holds on the GPU (Milestone 14, slice 0), for editor_status.
struct DrawnMemory {
    renderer::RendererStats gpu;
    std::vector<renderer::AssetBytes> largest;
    renderer::TextureFormats formats;
};

// What the tools need from around the session.
struct RemoteHost {
    virtual ~RemoteHost() = default;
    // The Message Log, for log_read; null when there is none.
    virtual const MessageLog *messages() const { return nullptr; }
    // The editor's commands with their behavior, for commands_list; null lists the default table, none runnable.
    virtual const CommandRegistry *registry() const { return nullptr; }
    // The user is in the middle of something (a drag, typing in a field, a dialog, playing the game with the mouse
    // held). Reported by editor_status; tools that change things wait for it to end, two seconds at most.
    virtual bool busy() const { return false; }
    // A line for the Message Log: every change a tool makes is reported there.
    virtual void log(Severity, std::string, LogLink = {}) {}
    // scene_open and scene_save opened or saved this file: the editor's Scene file field follows it.
    virtual void document_changed(const std::filesystem::path &) {}
    // The script or graph whose text in the Script Editor is not saved yet; empty when there is none.
    virtual std::string unsaved_script() const { return {}; }
    // Nothing where there is no renderer (an editor with no window).
    virtual std::optional<DrawnMemory> drawn_memory() const { return std::nullopt; }
    // log() was told of the latest script stop (EditorSession::script_stops), so nobody else has to.
    virtual void stop_logged() {}
    // The viewport as the last frame drew it, as a PNG at most `max_width` pixels wide. Fails where there is no viewport
    // (an editor with no window). With `ui`, what was drawn over it too, as the window has it: the game's HUD in Play.
    virtual Result<std::vector<std::uint8_t>> capture_viewport(std::uint32_t max_width, bool ui) {
        (void)max_width, (void)ui;
        return fail(ErrorCode::InvalidState, "This editor draws no viewport: it has no window");
    }
    // The scene as the session shows it now, from its camera, drawn for this alone: not what the last frame had.
    virtual Result<std::vector<std::uint8_t>> capture_scene(std::uint32_t max_width) {
        (void)max_width;
        return fail(ErrorCode::InvalidState, "This editor draws no picture: it has no window");
    }
};

// RGBA8 pixels (rows top to bottom) shrunk to at most `max_width` wide by box averages, keeping the shape; unchanged
// when they are no wider. For viewport_capture.
std::vector<std::uint8_t> shrink_rgba(const std::vector<std::uint8_t> &rgba, std::uint32_t width, std::uint32_t height, std::uint32_t max_width,
                                      std::uint32_t &out_width, std::uint32_t &out_height);

class RemoteTools {
public:
    using Clock = std::chrono::steady_clock;
    RemoteTools(EditorSession &, RemoteHost &);
    // Runs one tool now. Unknown tools and arguments that do not fit the tool's schema are error results. A tool that
    // changes something while the user is busy (RemoteHost::busy) is refused as "the editor is busy". A tool that throws
    // is answered with an error; the exception never reaches the editor's loop.
    remote::ToolResult call(std::string_view name, const remote::Json &arguments);
    // One JSON-RPC message from the pipe, and the message to answer it with (empty for a notification). Runs it now.
    std::string handle(std::string_view line);
    // The same for a message that arrived at `arrived`, except that a call that would change something while the user
    // is busy is held: empty while it waits (ask again next frame), then run once the user is done, or answered "the
    // editor is busy" once `busy_wait` has passed since it arrived.
    std::optional<std::string> handle_when_free(std::string_view line, Clock::time_point arrived);
    // How long a change waits for a busy user, and the clock that measures it (tests set their own).
    std::chrono::milliseconds busy_wait{2000};
    std::function<Clock::time_point()> clock = [] { return Clock::now(); };
    // How long tests_run goes on to a further test, and after how long it gives up one: the editor stands still meanwhile.
    std::chrono::milliseconds tests_time{2000}, test_time{10000};

private:
    remote::ToolResult dispatch(std::string_view name, const remote::Json &arguments);
    EditorSession &session_;
    RemoteHost &host_;
};

class McpServer {
public:
    McpServer();
    ~McpServer();
    McpServer(const McpServer &) = delete;
    McpServer &operator=(const McpServer &) = delete;
    // Opens \\.\pipe\GameEngine.Editor.<pid> and writes <pid>.json into `discovery_folder` (empty: the default,
    // %LOCALAPPDATA%\GameEngine\mcp), removing files of editors that have gone. Nothing is opened before this is called.
    // `elevated`: the editor runs as administrator, and the file says so (the relay explains why it cannot get in).
    Result<void> start(std::filesystem::path discovery_folder = {}, bool elevated = false);
    // Closes the pipe and removes the discovery file. Also done by the destructor.
    void stop();
    bool running() const;
    // A client (engine_mcp.exe) is attached now.
    bool connected() const;
    // What the discovery file says is open, rewritten only when it changes.
    void describe(const std::filesystem::path &project, const std::string &scene);
    // Runs the calls that have arrived, in order, and sends each answer; a change that waits for a busy user holds the
    // rest until a later pump(). Returns how many messages were handled.
    std::size_t pump(RemoteTools &);
    // Called on the pipe's thread when something arrives or a client comes or goes, to wake the editor's loop.
    void set_wake(std::function<void()>);
    const std::string &pipe_name() const;
    std::filesystem::path discovery_file() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Edit > Allow MCP Control, without the window: whether MCP is on, its server and tools, and the notes the Message Log
// gets about it. Off until set(true) (--mcp, or the menu item): until then no pipe is opened and no file is written.
class McpControl {
public:
    // How the control tells the user what happened: the editor logs it to the Message Log.
    using Note = std::function<void(Severity, std::string)>;
    McpControl(EditorSession &, RemoteHost &, Note);
    // Closes the pipe quietly: the editor's log may already be gone.
    ~McpControl();
    McpControl(const McpControl &) = delete;
    McpControl &operator=(const McpControl &) = delete;
    // Turns MCP on (opens the pipe, writes the discovery file) or off (closes and removes them), with a note either way.
    // A client attached when it goes off is noted as cut off. Turned on in an elevated editor (EditorSession::elevated),
    // the discovery file says so and a warning is noted: only an elevated relay can connect.
    void set(bool on);
    bool on() const;
    bool connected() const;
    // Between frames: keeps the discovery file current, runs the calls that have arrived, and notes a client coming or
    // going.
    void pump();
    // Given to each server started from now on (McpServer::set_wake).
    void set_wake(std::function<void()>);
    // Where the discovery file goes; empty: the default (McpServer::start).
    std::filesystem::path discovery_folder;
    // The server while MCP is on, else null.
    const McpServer *server() const { return server_.get(); }

private:
    EditorSession &session_;
    RemoteTools tools_;
    Note note_;
    std::function<void()> wake_;
    std::unique_ptr<McpServer> server_;
    bool was_connected_ = false; // What the last pump() saw: a client coming or going is noted once.
};

} // namespace engine::editor
