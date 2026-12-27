# Milestone 13, slice 2a: the script checker's lexer and parser

`Engine/Scripting/include/engine/scripting/lua_syntax.h` and `src/lua_syntax.cpp`, in `engine_script_check`. It reads a
script into a tree; there are no rules and no findings yet. Measured 2026-12-26 on a Ryzen 7 5800X (no GPU work), MSVC,
Release unless said otherwise. The CPU was 6 to 8 % busy with other programs just before and just after the times (sampled in
`probe.txt`).

| File | What it is |
|---|---|
| `mutations.py`, `mutations.txt` | The parser broken in 43 places, one at a time, on copies: which test fails for each (without the nesting limit the test program crashes) |
| `parse_times.cpp`, `stack_use.cpp`, `probe.cmd`, `probe.txt` | How long parsing takes and how much stack it needs, and how to run it again |

**How it is compared with Lua** (`script_check_tests`, 19 cases). Lua's own compiler is the judge. For a text it accepts,
the tree is written out as Lua again, with a parenthesis wherever the tree's shape needs one, and both texts are compiled:
instructions, constants, upvalues and nested functions must be the same, and each function must end on the same line. So a
wrong precedence, a lost `;` or a wrong escape is seen, not only a refusal. What was compared:

| Texts | Result |
|---|---|
| The 7 shipped scripts and `docs/lua/engine.lua` | the same code |
| The 33 files of `lua/testes` in the resources folder | Lua accepts all 33; the same code for each |
| Every shipped script but the stub file, and one line full of odd tokens, cut off after every byte | the same answer at every length |
| 6,000 shipped scripts with 1 to 3 words taken out, doubled, exchanged or replaced | 1,848 are still Lua: the same code; the others are refused by both |
| 200,000 texts of 1 to 8 random words | 3,070 are Lua: the same code; the others are refused by both |

"Refused by both" leaves out what Lua refuses for its meaning or for a limit of its compiler (a goto without its label, `break`
outside a loop, a `<const>` assigned to, `...` outside a vararg function, too many locals, registers): the parser reads these on purpose.

**Depth.** 28 ways to nest, three of them mixed: the deepest Lua accepts is read each time; 1,000 and 100,000 levels, closed or cut off, are "not
analysed: nested too deeply". Lua reads chains (`a + b + ...`, `a.b.c...`, `f()()...`) at any length, but as a tree they are
as high as they are long, and the tree may be 500 high, so one of more than about 500 links is not analysed either. Nesting
and what follows each level add up: `f(f(...).a.b).a.b` is three higher a level, so 180 levels of it, which Lua accepts, are not
analysed (160 are). That is a real gap, though a small one: such text is Lua, and the checker will say nothing about its file.
**Stack** at the depth limit, in steps of 64 KB: at most 320 KB for the 27 shapes tried, five of them mixed (`probe.txt`), in Release and
in an unoptimised build. It is a measurement of these shapes, not a proof for all; the editor's main thread has 1 MB. A test
runs its 28 shapes in 512 KB.

**Numbers and the locale.** Lua reads `0.5` also where the program's locale writes `0,5`, and so does the parser; a test sets such a
locale (or says that none is installed, and passes).

**Size.** 66 kinds of a megabyte of one thing repeated, and long strings, comments, numbers and strings of a megabyte: each
ends, all of them together in 0.7 s.

**Times**, for slice 2b, whose limits (5 ms for 500 lines, 50 ms at 256 KB) are for parser and rules together. No limit is set
on the parser alone, and no test asserts a time yet. Median of 101 runs, our own scripts repeated:

| Text | Median | Most |
|---|---|---|
| 660 lines, 20 KB | 0.28 ms | 0.39 ms |
| 8,250 lines, 254,025 bytes (just under the limit) | 2.82 ms | 3.86 ms |
| 33,990 lines, 1,046,583 bytes | 9.96 ms | 13.44 ms |

So 256 KB leaves the rules about 47 ms of their 50; whether it stays the limit is slice 2b's to say.

**Lua's test files** are read where they are and nothing of them is in the repository. Their licence is Lua's own, MIT (the
notice at the end of `testes/all.lua`), so copying them would be allowed, with the notice; it was not needed. Without the
folder that one test says so and passes.

**The player and the games do not link it:** no link command of `engine_player`, `dead_signal` or the phone's three
packages names the library (looked up with `ninja -t commands`). Nor does the editor's yet: slice 2c. The test of the shipped file's symbols that criterion 12
asks for is not written.

# Slice 2b: the rules

`script_check.cpp` (the rules), `api_model.cpp` (what is known of the engine and of Lua's libraries), and the tests in
`script_check_tests` and `script_stub_tests`. Measured 2026-12-26 on the same PC, Release; the load of the CPU is beside the
times in `check_probe.txt` (6 to 9 % just before and after). `docs/SCRIPTING.md`, "What the checker finds", has the rules and their limits.

| File | What it is |
|---|---|
| `rule_mutations.py`, `rule_mutations.txt` | The rules, the API's reader and the stub file broken in 108 places, one at a time, on copies: which test fails for each |
| `check_probe.cpp`, `check_probe.cmd`, `check_probe.txt` | Times and stack use, and how to run it again |
| `bindings.txt` | What the bindings let pass that the stub file forbids: each call that was tried |

**False findings: none over the three sets.** That is what was tried, not a proof for all scripts. The first 14 files of set 3 were written together with
the rules, and a review then found seven kinds of correct script that got a finding: `Class.properties = {...}`; `self.x or default` before `self.x` is set;
a class whose objects the script makes itself, with an `entity` of their own; `self` handed on by a function of the script; `local m = engine.sound`
and then `if m`; plausible additions to Lua's tables (`math.tau`); and `self.target = false` for another script to fill. 107 short scripts
written around these (a run by hand, not kept): the first 62 gave 81 findings with the old rules, 80 of them false, and none with the new; the other 45, tried
with the new rules only, gave one, a true one (`add_score(self.n / 2)`). Those that stand for a kind are now in `what_is_not_certain_is_not_a_finding` or in the last 3 files of set 3.
The mutations show that each part of the rules is tested, not that the rules are right.

| Set | Scripts | Findings |
|---|---|---|
| 1. Every `.lua` of `Samples`, `Games` and `Templates`, the stub file, and the New Script text | 7 + 1 + 1 | none |
| 2. The evidence scripts | 4 | none |
| 2. The scripts inside tests, taken out of the C++ files by the test | 181 | 3, all expected (below) |
| 3. Correct but unusual code, `Tests/Scripting/unusual` | 17 | none; each also runs without an error in a real runtime (`script_stub_tests`) |

The three: `self.offset.x = 5` and `e:set_param("speed", "fast")` are mistakes their tests make on purpose. The third is a true one:
`self.step()` in `Tests/Scripting/script_runtime_tests.cpp`, script `/Game/Scripts/Other` of the test about marks for coroutines, reads a field
nothing sets. It never runs (it stands under `if step then`, and the engine gives `tick` no second argument), so the test is
right all the same; it was left as it is. Not in set 2: the plain Lua of the parser's, sol2's and the fibers' tests, which has none of the engine's names,
10 texts that are no Lua (scripts broken on purpose, and JSON), and pieces of a script that a program puts together, but for those of `script_benchmark.cpp`.

**Beside the sets.** Of Lua's own 33 test files the checker reads 31 (two start with a `#` line). But for `io`, `os` and the like, which
scripts do not have, it found three things in them, all in `code.lua`: `undef`, compared with but never set, and `f`, twice, called in functions that the
file compiles and never runs. All three are read and never set, as the finding says. A run by hand, not a test.
Which local a name means is compared with Lua's compiler on 3,000 random programs (about 570,000 lines): the same on every line.
Close to each rule there is a list of what it must leave alone (`what_is_not_certain_is_not_a_finding`).

**The stub file against the bindings** (1,140 calls). 594 arguments of a wrong type and 54 calls without a needed one: all
refused, as the file says. Two things pass, and the bindings were left as they are, as games run with them:
- 126 optional arguments of a wrong type (`play("Walk", "fast")`): they count as not given. The plan expected them to be refused.
- One argument too many: ignored by all 69 functions and methods, refused by the 4 types' constructors.

No type in the stub file had to be corrected. One mistake in the checker's own table of Lua's libraries was found this way:
`math.modf` gives a whole number, not a fraction, where its result fits one.

**Times** (medians; 101 runs for the first two, 11 for the others):

| Text | Check | Of it, parsing |
|---|---|---|
| 558 lines, 17,676 bytes | 0.68 ms (most 0.77) | 0.29 ms |
| 7,987 lines, 260,818 bytes, just under the limit | 7.8 ms (most 9.4) | 2.6 ms |
| The slowest of 5 texts at the limit made to be slow: 10,937 lines, each with a new wrong field | 30 ms (most 30) | |

The targets are 5 ms for 500 lines and 50 ms at the limit; `a_script_is_checked_in_time` holds them, with no test beside it. So
256 KB stays the limit: 1 MB would take about 30 ms for ordinary scripts and over 100 ms for the slow one (reasoned from
these). The first check also reads the stub file, 0.4 ms. An unoptimised build takes about ten times as long, and no target is meant for it.

**Stack** at the parser's depth limit, 27 shapes, in steps of 64 KB: at most 320 KB in Release and 640 KB unoptimised, of the
1 MB the editor's main thread has. A measurement of these shapes, not a proof for all.

**Who links it:** still only the two test programs. `the_player_does_not_hold_the_checker` looks for a word of the checker in the files `engine_player.exe` and `dead_signal.exe`. No link command of `engine_player`, `dead_signal`, `engine_editor` or the phone's three
packages names it (`ninja -t commands`). It compiles for Android without a warning; it was not run there.

# Slice 2c: where the findings are shown

Measured 2026-12-26 on the same PC (Ryzen 7 5800X; the hidden editor draws with a GeForce RTX 3080), Release. No window was shown.

| File | What it is |
|---|---|
| `panel_capture.py`, `editor_findings.png`, `editor_findings_played.png`, `message_log.png` | A project with six slips in its one script, in a hidden editor: the Script Editor; the same after the running script stopped at line 9; the Message Log when Play starts. It also prints what `--package` says |
| `package_output.txt` | That output, without the list of files |
| `mcp_times.py`, `mcp_times.txt` | How long the checks take in the editor, asked over MCP |
| `panel_follows_project.py`, `project_before.png`, `project_after.png` | The Script Editor when the project changes and the text does not (below) |
| `shown_mutations.py`, `shown_mutations.txt` | What this slice adds broken in 40 places, one at a time, on copies: which test fails for each |

**Looked at in the captures.** The list has the warnings in amber and the hint in grey, its lines are amber in the text, and line 9, which has a finding and
an error, is red. The Message Log's line links to `/Game/Scripts/Gate:9`. **A first version hid the text:** the list took five
rows, and in the panel's usual low place under the viewport that left one row of the script. It now takes at most a third of the room, so there it
shows one row and scrolls. Clicks were not tried with a mouse: a row's click sets the line and column that a tested function works out, and `--open-script` goes to a line the same way.

**After the review.** The panel checked again only when the text changed, so a finding about the project's names stayed after the project had been mended. Now it follows the
project: in `project_before.png` the script has 3 warnings, a missing action, scene and script; in `project_after.png` the action was written into `Game.project` and the scene made while the editor
ran, 8.7 s before the picture, and only the script's is left. And `scripts_check` counted findings it did not list against its limit, so with a script of over 100 findings it left scripts out too early. Both have tests.
The times below are from before these two changes; `script_check`, `scripts_check` and Play do the same work as then. What the look once a second costs was not measured: it reads one file time and looks for the scenes named.

**Times** (load 6 to 9 % just before), medians, with the relay and the wait for the editor's next frame in them:

| | Median | Most |
|---|---|---|
| A call that does next to nothing (`editor_status`) | 1.0 ms | 2.5 ms |
| `script_check` of 52 lines, Lua's check and the checker | 1.5 ms | 3.6 ms |
| `scripts_check` of 200 scripts | 134 ms | 136 ms |
| Play of a scene that runs these 200 scripts | 80 ms | 82 ms |

The editor does nothing else during the 134 ms: it runs MCP calls between two frames. How much of the 80 ms is the checker was not measured apart; it is less than the
134 (reasoned: `scripts_check` compiles and runs each script in a Lua state of its own as well). The Script Editor makes the same check as `script_check` once after
each pause in typing. No target was set for any of these.

**Not a finding but a refusal:** Package Project has refused a scene that `load_scene` names and the project lacks since
Milestone 7, and still does; the checker's `unknown-name` for it is listed beside that.
