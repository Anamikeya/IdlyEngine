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
