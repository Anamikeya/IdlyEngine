# Milestone 10, slice 8: Claude Code drives the editor over MCP

Run on 2026-12-13 on the Windows working build (`build-m8-windows-msvc-release`, branch `milestone-10` at `a93b94c`
plus the `script_check` fix below). Plan section 7, third item.

## What was run

1. **A project from the Third Person template**, in a scratch folder, copied as `create_project_from_template` does
   (`scripts/make_project.py`: the same folders left out, `Game.project` given its name and `template "ThirdPerson"`,
   `.mcp.json`'s `"command": "engine_mcp.exe"` pointed at the build's relay). `Scenes/level.scene` sha256
   `1eece2d2...38e1` (`start_hash.txt`), the template's file unchanged.
2. **The editor**, with no window shown: `engine_editor.exe --hidden --mcp --mcp-dir <scratch>/disc --config-dir
   <scratch>/cfg --project <project> --scene <project>/Scenes/level.scene`, stopped by its pid at the end. (`--scene` is
   needed: with `--project` alone the editor opens an empty scene, not the start scene, so the level was opened as a user
   would have it open.)
3. **Claude Code** (CLI 2.1.318), non-interactive, from the project folder:
   `claude -p "<claude_code_prompt.txt>" --mcp-config claude_code_mcp_config.json --strict-mcp-config --tools ""
   --allowedTools "mcp__gameengine__*" --disallowedTools Bash PowerShell Edit Write Read Glob Grep NotebookEdit WebFetch
   WebSearch Task Agent --no-session-persistence --output-format stream-json --verbose`.
   The config names the relay: `engine_mcp.exe --project . --discovery-dir <scratch>/disc`.
4. **The same session's steps through the relay** with a small JSON-RPC client over `engine_mcp.exe`'s stdio
   (`scripts/mcpc.py`, `scripts/e2e_*.py`), since step 3 could not run a model turn (below).
5. **The checks** through the relay and the headless player: undo labels, the saved scene, undo of every MCP step,
   the entities against the start.

## Results

| Acceptance item | Result |
|---|---|
| Claude Code lists the tools | **Pass** for the MCP side: Claude Code started the relay from the config, the server is `connected` and its 31 tools are listed in the session's init (`claude_code_cli_runs.jsonl`). **Not run** further: both CLI runs (the task and one retry) stopped before the first model turn with "Failed to authenticate: this login reached its time limit" (`claude auth status`: not logged in). The CLI login on this PC has expired; someone has to sign in again (`claude auth login`) before the CLI part can be rerun. |
| Platform, ramp, scripted door made | **Pass** (through the relay): `Platform 1 m` (3 x 1 x 3 m box, x -6, z -53), `Ramp 27` (a 27 degree box up to it), `Door` (kinematic box across the corridor's entrance) with `Scripts/Door.lua` (`scripts/Door.lua`), checked with `script_check` and then written with `script_write`, assigned with `asset_assign` |
| Goal reached through `game_input` | **Pass**: Play, Pause, then 12 `game_input` chunks, a fixed list in `scripts/e2e_play.py` (the prompt's route), with `game_state` read after each (a 13th chunk after the win turned the view); the door rose 3 m when the Player came within 5 m (y 1.3 to 4.3 by tick 379); at tick 800 `phase` `won`, `last_event` `Goal reached` |
| Capture looked at | **Pass**: `capture_at_goal.png` (the Mannequin past the goal at the north wall, in Play) and `capture_editor_view.png` (after Stop and `camera_focus` on the three new entities: the door outlined at the corridor, platform and ramp in the yard) |
| Saved | **Pass**: `scene_save`; `level_saved.scene` has entities 31-33 and the door's `SCRIPT` record. `engine_player --headless <project> --ticks 60` exits 0; the template's `Tests/walk_to_goal.txt` still wins with the door in place (`headless_after_save.txt`) |
| Every change a named undo step | **Pass**: `MCP: Create Platform 1 m`, `MCP: Create Ramp 27`, `MCP: Create Door`, `MCP: Assign Door.lua to Door` (`undo_labels.txt`; the first two lines are the editor's own start-up steps). Writing the script and saving are files, not undo steps, as `docs/MCP.md` says |
| Undo all returns the start | **Pass**: four `undo` calls undid exactly those steps in reverse; `entity_get` of all 30 entities equals the dump taken before any change (`undo_result.json`). Saved to `Scenes/after_undo.scene`: every value equals the original file's, the only differences being number spelling (the writer's 17 digits) and the header's next id (34, not 31: ids are not reused after an undo) (`scene_compare.txt`), so the file hash differs by design |

## Engine bug found and fixed

`script_check` refused any script that was not yet in the project ("No asset Scripts/Door.lua in the project"), so a
client could not check a new script before `script_write` made it, which is the order the tools invite. Now a path
`script_write` would create (`Scripts/<name>.lua`) is checked under the name it will have, without making anything; the
result says `"new": true`. `EditorSession::check_new_script` (new), `script_check` and `script_write` share the
path rule in `RemoteTools.cpp`; tool description and `docs/MCP.md` updated. Test:
`editor_remote_tests.script_check_checks_a_new_script_before_script_write_makes_it`.

## Files

- `claude_code_cli_runs.jsonl`: the two CLI runs, trimmed to the init event (MCP server, tools) and the result
- `claude_code_prompt.txt`, `claude_code_mcp_config.json`: what the CLI was given
- `mcp_transcript.jsonl`: every tool call and result of the relay run (`game_state` trimmed to the tick, phase, Player
  and Door; scratch paths as `<scratch>`)
- `undo_labels.txt`, `undo_result.json`, `scene_compare.txt`, `start_hash.txt`, `headless_after_save.txt`,
  `level_saved.scene`
- `capture_at_goal.png`, `capture_editor_view.png`
- `scripts/`: the client and the steps, to run again
