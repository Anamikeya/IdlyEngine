<!-- Kept 2026-12-12 from an untracked file in the main checkout (dated 2026-11-10): an earlier Milestone 8 idea, superseded by Dead Signal, kept as input for Milestone 10. -->

# Milestone 8 plan: an MCP server for the editor

Branch `milestone-8`, to be created in `D:\AI\GameEngine-Integration` from `main` once Milestone 7 is merged (decision 6).
**Status: draft, 2026-11-10, waiting for the user's decisions in section 6.** This file is written in the `main` checkout
and is not committed; it moves to the branch when the plan is approved. Do not merge into `main` without the user's
approval.

Goal: an AI assistant such as Claude Code can work in the editor the way a person does, but through the Model Context
Protocol (MCP) instead of the mouse. It can read the scene, the assets and the editor's log, change the scene through
the same undoable commands the UI uses, write and check scripts, play the game with input it sends itself, look at the
viewport, and package the project. The user watches it happen in their own editor window and can undo any of it. Nothing
listens unless the user asks for it, and nothing is reachable from outside this PC.

Why now: every milestone so far was checked by real-input scripts that move the user's own mouse on a shared desktop
(`Tests/RealInput`). They need the focus and idle guards, break when a widget moves, and read results back through
`--game-log` and screenshots. A game built in this engine would need many such runs. With MCP, the assistant calls the
editor directly, and the real-input runs are kept for checking what a person sees and does.

## 1. Audit

### Git

| Check | Result |
|---|---|
| `main` | `0f378c0` *Merge Milestone 6: scripting*, pushed to `origin` |
| `milestone-7` | `32b3e9b` *Milestone 7 report and slice 6 evidence*, local, done, not merged or pushed. This plan builds on it: `Engine/Runtime`, `--package` and the player are Milestone 7's |
| Tests | 665 CTest entries pass at `milestone-7` (Milestone 7 report) |
| Builds | `build-m7-windows-msvc-release` and `-ci` in the Integration worktree, built from `5277197`; nothing in `Engine` or `Samples` has changed since |

### What exists

| Area | State after Milestone 7 | What MCP needs |
|---|---|---|
| Outside control | None. The editor reads command-line switches at start (`--scene`, `--game-log`, `--perf-run`, `--package` and others, `Engine/Editor/src/Main.cpp`) and writes logs, but nothing talks to a running editor | A local channel into the running editor |
| Scene changes | Every edit goes through `EditorSession::execute` and the `CommandBus` (`Engine/Commands`), with undo steps, labels and transactions | The same path, so the assistant's changes are undoable and named in the history |
| Editor commands | 129 commands with IDs such as `Viewport.FocusSelected`, described as data by `default_command_table()` and run by `CommandRegistry::run(id)` (`EditorCommands.hpp`). The UI binds their behavior in `EditorUI::bind_commands` | The list and a way to run them, minus the few that must stay the user's |
| Properties | `PropertyTables.cpp`: each component reads and writes as text (`component_to_text`, `component_from_text`), the same text the Details panel and copy/paste use | Component values in and out as text |
| Scripts | `create_script`, `script_text`, `check_script`, `save_script`, `assign_script`, `set_script_property`; hot reload while playing | The same calls |
| Play | `play`, `simulate`, `pause`, `step`, `stop`, `restart`; `set_game_input(InputFrame)` feeds the game held and pressed actions each tick, which is how `GameInput` drives it today | Input the assistant sends, tick by tick |
| What happened | `MessageLog` (the editor's log), script errors since Play, and `player::write_game_fields` and `write_script_fields`, which `--game-log` already uses | Readable on request, not only as a file |
| Seeing | `DesktopRenderer::readback` returns the window as RGBA8, used by `--smoke`; `capture` writes PPM | The viewport as a PNG image |
| Packaging | `EditorSession::begin_package` runs Package Project as a task; `--package` does it without a window | Started and followed from MCP |
| JSON | No JSON reader or writer in the engine. `cgltf` parses glTF's JSON for the importer | A JSON reader and writer for MCP's messages |

### Tools

Nothing new needs fetching. MCP's messages are JSON-RPC 2.0 over standard input and output, which needs no library. PNG
writing comes from `stb_image_write.h` in `resources/filament/third_party/stb`, beside the `stb_image.h` the importer
already uses. Named pipes and their security descriptors are in the Windows SDK. The MCP specification is text; the
revision to implement is checked on modelcontextprotocol.io when slice 0 starts.

## 2. Architecture

```text
Claude Code ──stdio──► engine_mcp.exe ──named pipe──► engine_editor.exe (started with --mcp, or Edit > Allow MCP)
                       relay: MCP handshake,          RemoteChannel: a pipe server on its own thread, a queue,
                       the tool list, forwards        drained by the main loop between frames
                       each call, starts or finds     ToolExecutor: runs a call on EditorSession and the UI,
                       an editor                      returns text, JSON or an image
Engine/Remote (new)    JSON value, reader and writer; JSON-RPC framing; the tool table (names, descriptions, input
                       schemas), shared by the relay and the editor so both list the same tools
```

**D1. The editor runs the tools; a small relay speaks MCP.** Claude Code starts MCP servers as child processes and
talks to them over standard input and output. If the editor itself were that server, Claude Code would own the editor
window and the user could not keep their own open. So `engine_mcp.exe` is a small console program that Claude Code
starts. It answers MCP's handshake and `tools/list` itself, from the shared tool table, and forwards each `tools/call`
to an editor over a named pipe. The editor runs the call and sends back the result. With no editor to talk to, a call
returns an error saying how to start one, and the `editor_launch` tool starts one with `--mcp` on the project given.

**D2. The channel.** A named pipe, `\\.\pipe\GameEngine.Editor.<process id>`, created with a security descriptor that
lets only the current Windows user connect. The editor writes `%LOCALAPPDATA%\GameEngine\mcp\<process id>.json` naming
the pipe, the project and the scene, and removes it when it closes; the relay connects to the one for the project it was
given, or the only one there is. One client at a time; a second is refused with a message. Nothing listens on a network
port.

**D3. Calls run on the editor's thread, between frames.** The pipe's thread only reads and writes messages. The main
loop in `Main.cpp`, after `glfwPollEvents`, takes the calls that arrived and runs them before `session.update`, so a call
sees the same state the UI does and never races it. A call that takes longer than a frame (an import, Package Project)
starts the editor's existing background task and returns its ID; `task_status` follows it. While the user is dragging a
gizmo, typing in a field or answering a dialog (`InputBlock`), calls that change things wait, up to two seconds, then
return "the editor is busy" so the user always wins.

**D4. Changes are the user's to undo.** Every change goes through `EditorSession::execute`, or the session call the UI
itself makes, inside a transaction labelled `MCP: <what>`, so one call is one step in **Window > Undo History**. The
main menu bar shows **MCP connected** at its right while a client is attached (the editor has no status bar today), and
the Message Log gets a line for each change, linked to the
entity or asset it touched. Opening another scene with unsaved changes, deleting an asset and overwriting a file need an
explicit `confirm: true`; without it the call says what would be lost.

**D5. The tools.** Names are short and grouped by prefix. Inputs and outputs are JSON; lists are paged (200 items a
page), and component values travel as the property-table text the Details panel uses, so the assistant and the user see
the same values.

| Group | Tools |
|---|---|
| Editor | `editor_status` (project, scene, dirty, play state, selection, undo position, revision), `editor_launch`, `task_status`, `log_read` (Message Log and script errors since a cursor) |
| Scene | `scene_entities` (ID, name, parent, components; filter by name or component), `entity_get`, `entity_create`, `entity_set` (transform, or a component's text), `entity_delete`, `entity_reparent`, `entity_duplicate`, `select`, `undo`, `redo`, `scene_new`, `scene_open`, `scene_save` |
| Assets | `assets_list` (by package name, `/Game/...`, and type), `asset_info`, `asset_import` (a file inside the project, or one the user named), `asset_assign` (mesh, material, effect or script to an entity), `material_create`, `material_set` |
| Scripts | `script_create`, `script_read`, `script_check` (compiles and returns errors and properties without saving), `script_write` (checks, then saves; hot reloads while playing), `script_set_property` |
| Play | `play`, `simulate`, `pause`, `step` (n ticks), `stop`, `restart`, `game_input` (actions held and pressed for n ticks, then released), `game_state` (phase, score, timers, script instances and errors: the `--game-log` fields) |
| View | `viewport_capture` (PNG, at most 1024 pixels wide), `camera_set` (target, yaw, pitch, distance), `camera_focus` (an entity) |
| Commands | `commands_list` (ID, label, enabled), `command_run`. Refused: quitting, closing the project, the keymap and layout commands, and anything that opens a file dialog, which would wait for a person |
| Project | `project_settings`, `project_package` (a folder the call names, run as a task) |

**D6. Files.** Paths are project-relative or package names. A path that leads outside the project is refused, except the
two a call names on purpose: the file `asset_import` brings in and the folder `project_package` writes. The tools never
run programs, shell commands or Lua outside the game's own sandbox.

**D7. Setting it up.** The relay ships beside the editor. `docs/MCP.md` says how to add it to Claude Code
(`claude mcp add` or a `.mcp.json` in the project) and lists every tool. A new item, **Edit > Allow MCP Control**,
turns the channel on for this session; `--mcp` turns it on at start. Neither is remembered between runs.

**D8. Out of scope:** network access from other machines, more than one client at a time, MCP resources and prompts
(tools only), a headless editor with no window, and the player taking MCP calls. Each can follow later.

## 3. Slices

| # | Slice | Done when |
|---|---|---|
| 0 | **Protocol:** `Engine/Remote` (JSON reader and writer, JSON-RPC framing, the tool table), `engine_mcp.exe` answering the handshake and `tools/list`, binary-safe stdio | `remote_tests`: JSON round trips, bad and deep input refused, every tool's schema valid; the relay's handshake and list checked through its stdio |
| 1 | **The channel:** the pipe server with its security descriptor, the discovery file, the queue drained by the main loop, `--mcp` and the menu item, **MCP connected** in the menu bar, `editor_status`, `editor_launch` | `remote_tests` against an `EditorSession` with no window; a relay connected to a real editor answers `editor_status`; a second client refused; the pipe refuses another user's token |
| 2 | **Reading:** `scene_entities`, `entity_get`, `assets_list`, `asset_info`, `commands_list`, `log_read`, `game_state` | Each tool's result checked against the sample's scenes |
| 3 | **Changing:** entities, components, scenes, assets, materials, scripts, undo and redo, `command_run` with its refusals, the busy wait, `confirm` | Each change undone and redone; the history names each `MCP:` step; paths outside the project refused; a call during a drag waits, then reports busy |
| 4 | **Playing and seeing:** play controls, `game_input`, `viewport_capture`, the camera tools | The sample's shooter won through `game_input` alone; a capture decodes as PNG of the viewport's size |
| 5 | **Packaging, the whole run, the guide, report:** `project_package` and `task_status`; a level built from an empty project through MCP alone, played and packaged; `docs/MCP.md`; the report | An end-to-end test drives `engine_mcp.exe` against a real editor; Claude Code itself is connected once and builds a small level, and the report says what it did |

Cut order if time runs short: `project_package`, then the camera tools, then `command_run`.

## 4. Tests

| Area | Where |
|---|---|
| JSON, JSON-RPC framing, the tool table and schemas | `remote_tests` (new) |
| The relay: handshake, list, forwarding, no editor, editor gone mid-call | `remote_tests`, with the relay run as a child process over pipes |
| Every tool on an `EditorSession` with no window: results, undo labels, refusals | `remote_tests`, `editor_remote_tests` (new) |
| The channel in a real editor: connect, one client, the security descriptor, calls between frames | `editor_remote_tests`, GPU like `--smoke` |
| A level built, played, captured and packaged through `engine_mcp.exe` | `Tests/Integration/mcp_end_to_end` (new), CTest |
| Everything before this milestone | Unchanged; none removed or weakened |
| Real input: Edit > Allow MCP Control and **MCP connected** in the menu bar, with the focus and idle guards | `Tests/RealInput/milestone8_mcp.ps1` |

## 5. Risks

- **Two hands on one editor.** The user and the assistant can act at once. Calls run between frames on the main thread,
  wait for drags, typing and dialogs, and every change is an undo step, so neither half-applies the other's work.
- **Standard output on Windows.** MCP needs exact bytes on stdout: the relay sets binary mode, writes one message a
  line, flushes each, and logs only to stderr. A stray print would break the session, so a test reads the relay's whole
  stdout.
- **The protocol moves.** MCP revisions change. The relay states the revision it speaks in the handshake and the tests
  pin it; tools are the stable part.
- **Big answers.** A large scene or a full-size capture can be too big for a model's context. Lists are paged, captures
  capped at 1024 pixels wide, and long logs read from a cursor.
- **Who may connect.** The pipe admits only the current Windows user and nothing listens on the network. A program the
  user runs could still connect, which is why the channel is off until the user turns it on.
- **Real input** still needs a free desktop for the one run that checks the menu item and the menu bar's indicator.

## 6. Decisions for the user

1. **Where the tools run.** Recommended: in the editor, with a small relay that speaks MCP (D1), so the assistant works
   in the user's own editor window and the user sees each change. Alternative: the relay runs its own `EditorSession`
   with no window. That is simpler and needs no channel, but the user cannot watch or share the scene with it.
2. **The channel.** Recommended: a named pipe only the current Windows user can open (D2). Alternative: a localhost TCP
   port, which WSL and other tools reach more easily but which any local program can find.
3. **When the editor listens.** Recommended: only when started with `--mcp` or after **Edit > Allow MCP Control**, for
   that session (D7). Alternative: whenever the editor runs.
4. **What the assistant may change.** Recommended: everything the UI can, through undoable commands, scripts, scene
   saves and Package Project, inside the project (D4, D6). Alternative: this milestone reads, plays and captures only, and
   changes come in the next.
5. **JSON.** Recommended: a small reader and writer of our own in `Engine/Remote`, about 400 lines, tested like the scene
   format. Alternative: `jsmn` from `resources/filament/third_party`, which only splits text into tokens, so a writer and
   the value type would still be ours.
6. **The branch.** Recommended: merge Milestone 7 into `main` first, then start `milestone-8` from it. Alternative: start
   `milestone-8` from `milestone-7` now, and merge both later.

## 7. Acceptance

- Both MSVC presets build from fresh folders. Every existing test passes, and none is removed or weakened.
- With the channel off, the editor behaves exactly as before and opens no pipe.
- Claude Code, set up as `docs/MCP.md` says, lists the tools and calls them against a running editor.
- From an empty project, a small level is built through MCP alone: entities, materials, a script, a lighting setup; it
  is played with `game_input` until the game reports a win, captured, saved and packaged.
- Every change made through MCP is one named step in the undo history, and undoing all of them returns the scene to where
  it started.
- Paths outside the project, the refused commands, a second client and another user's connection are refused with a
  message, not a crash.
- The report lists each tool, what was verified, how, and what was not.
