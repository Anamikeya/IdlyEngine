# Milestone 14, slice T2: starter instructions in every new project

What a new project has and where it comes from: `docs/MCP.md`, "In a new project". The guide itself: `Templates/Starter/AGENTS.md.in`,
about 1,120 words. PC: Ryzen 7 5800X, GeForce RTX 3080 (it draws the picture the guide's second command takes). Run on 2026-12-28.

| Target of the plan's row | Result |
|---|---|
| A project made from each template has the guide, the list of Lua functions and an `.mcp.json` that finds the relay | Met for Blank, Physics Shooter, Horde and Third Person: `project_template_tests.a_project_from_every_template_gets_the_guide_the_function_list_and_the_bridge`. The relay, started as the made `.mcp.json` says, reached an editor started with the guide's switches (`--hidden` and scratch folders added): `a_new_project_s_mcp_json_reaches_the_editor_its_guide_starts` |
| Every command and path in them works as written | Met. PowerShell ran the guide's three windowless commands word for word in a project of each template, after its examples were written to the files they name: 12 of 12 ended with 0 (`..._guide_works_as_written`, four cases). The fourth command opens a window, so only the switches were tried, hidden. Every switch, tool, path, function, action and key it names is looked up: `everything_the_guide_names_exists` |
| A person's own files are never overwritten | Met: a file the template has is kept, a folder that holds anything is refused as before: `files_the_template_has_itself_are_kept` |

`a_script_put_on_by_hand_plays_and_the_guide_s_check_shows_its_mistakes` does what the guide says about a scene file: its `SCRIPT` line and `.meta` put the example
script on the floor of a Blank project, which rises in the headless player. The guide's third command says nothing of that script, and with a
misspelled field in it starts with "The script checker says" and still ends with 0, as the guide warns.

## Do the tests notice

`break_guide.py` broke the starter files and the sample's README 20 ways and the code that copies them 7 ways, one at a time: all 27 were noticed
(`broken_guide.txt` names the cases).

## Tried by hand

- The three windowless commands with the programs reached through folders named `It's a $HOME bin` and `John’s $HOME bin` (a curly
  quote), in a Blank project. In PowerShell as they stand; in Git Bash changed only as the guide says: without the `&` and the part from the `|`
  on, `''` as `'\''`, the doubled curly quote once. All ended with 0. (The guide first said nothing of the quote marks for Git Bash; a path with an
  apostrophe then failed there with 127, and what stood here before was wrong. Curly quotes broke the commands in PowerShell too.)
- A scene with a wrong number after `COMPONENTS`: the headless player refuses it with exit code 1, "Malformed component record". It does not
  say which line, as `docs/AGENT_FIRST_REPORT.md` notes.
- `engine_player.exe` is a Windows program and `engine_editor.exe` a console one, so PowerShell waits for the second without a pipe.

## Nothing else changed

SHA-256 of the packs made with `engine_editor --package` before the first change and after the last, the same as in slice T1:

| Pack | Before and after |
|---|---|
| Third Person | `63d4ab493621ea5ff89de84cb7a9380fa0a7265f982cf851073707154a8e1f2e` |
| Physics Shooter | `c44ea6de03af33d060b08369051eabab34589d28356551cb1e5983db785c259c` |
| Dead Signal | `e5ea92b1df158116f84e350d760c69521c9f8541a31e880d0e13a08c88e5bea3` |

The sample's folder and `Templates/` hold the same bytes after projects were made from them. `headless_tests.reference_json_unchanged` and the
scenes' references pass as they were.

Build: 0 warnings on Windows and Android. The Windows log has the compiling of every changed source. Full suite: 1,507 of 1,507
in 80 s, 8 at a time, with 12 % CPU load just before. The run before it, started at 85 % load from other programs, missed one timed case this slice
does not touch, `editor_ux_tests.editing_twenty_thousand_pieces_meets_its_times` (Quick Open, median 3.4 ms of 2 allowed).

## Not checked

- No AI agent has worked from the guide yet. Which mistakes agents make most is taken from the earlier runs, the engine's documents and its code, not counted.
- The list in the Lua Language Server: `.luarc.json` is read as JSON and names a folder that has the list; the server was not run.
- The Project Browser's button was not pressed; it calls the function the tests call, with the same relay.
- Claude Code taking in `AGENTS.md` through `CLAUDE.md`'s line `@AGENTS.md`: its documented way, not run.
- Android: built, not run on the phone.
