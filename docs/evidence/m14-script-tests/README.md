# Milestone 14, slice T1: script tests

How to write and run them: `docs/SCRIPT_TESTS.md`. PC: Ryzen 7 5800X; nothing here uses the GPU. All of it was measured on
2026-12-28 on the final code, except where a line says otherwise.

| Target of the plan's row | Result |
|---|---|
| Third Person ships tests of its own that pass | Met: 5 tests in `Templates/ThirdPerson/Project/Tests/level.test`, 5 passed. The Physics Shooter has 4 in `Tests/scripts.test` for `Button.lua`, `Gate.lua` and `Pickup.lua`, 4 passed |
| The same run gives the same result twice | Met: 20 runs of each project, one results file each, byte for byte (`measure.txt`) |
| Each kind of mistake in a test has a clear message | Met: 54 mistakes, each with its line and its words, in `script_test_tests.a_mistake_in_a_test_is_told_apart_and_named_with_its_line` |
| A packed game does not contain them | Met: no test in the cook's list (`no_pack_holds_a_test`), nor in the five APKs' packs (`list_packs.py`, `apk_packs.txt`); the three packs are the same bytes as before the slice (below) |
| A failure names the file, the line, the tick, what was expected and what was there | Met: `a_failed_check_names_file_line_tick_what_was_expected_and_what_was_there`. An error in a script names the test's line, since no check of it is about the error |

## Do they catch bugs

`break_scripts.py` breaks a shipped script in a scratch copy, nine ways, and runs the copy's tests. All nine were noticed, and
`broken_scripts.txt` has what was said. For example, a pickup that is not taken away:

```
FAILED  Tests/scripts.test  "The ammunition is collected once and then gone"
    Tests/scripts.test:42: tick 70: expected "Ammo" is gone at some tick from 30 to 70; it was still there, at 0 0.9 8
```

The other way round, `break_runner.py` breaks the code that runs the tests, 18 lines one at a time, and builds and runs
`script_test_tests` for each: all 18 were noticed, and `broken_runner.txt` names the cases that did.

## What the review found

A test could pass that should not have, in these ways; each has a test now:

- a tick near 2^64 ran over and its check was skipped. Such a tick is a mistake, and a check never decided, for whatever reason, is an error;
- `"goal" is gone` passed when any script or scene had the word, in a comment too. Only the names of entities in scenes count (a script cannot
  give a name; what it spawns has the original's), and `entity 999 is gone` needs an entity that was there or is in a scene;
- a field that only another script has, and one that holds a table, read as `none`. The first is looked for in the entity's own script and the
  modules it names, both are mistakes now; a class's fields are read as the script reads them, and 0 / 0 is not `none`;
- a script file or a scene that is not there was only logged, or not even that. Both fail a test like an error in a script;
- after 2,000 printed lines `log has no` passed whatever came later. It is an error now;
- 1000001 `is` 1000000, by a tolerance that grew with the number. Whole numbers must be the same.

Also: results named the project's folder on this PC, a `within` check could be called a mistake before its last tick, one `expect error`
excused every later error, and `tests` in small letters was not found.

## Times

`measure.py`, 20 runs each. The PC was not quiet: 38 to 49 % load on the whole CPU before and 27 to 76 % after, by other programs
(`measure.txt`). At 8 to 10 % load, before the review's changes, the medians were 0.78 s and 0.31 s.

| Project | Play | Time, median and range |
|---|---|---|
| Third Person, 5 tests | 1,554 ticks, 25.9 s | 0.83 s, 0.79 to 0.90 |
| Physics Shooter, 4 tests | 1,130 ticks, 18.8 s | 0.31 s, 0.30 to 0.34 |

Each test opens the project again, so that no test can touch the next.

## Nothing else changed

SHA-256 of the packs made with `engine_editor --package` before the first change and after the last:

| Pack | Before and after |
|---|---|
| Third Person | `63d4ab493621ea5ff89de84cb7a9380fa0a7265f982cf851073707154a8e1f2e` |
| Physics Shooter | `c44ea6de03af33d060b08369051eabab34589d28356551cb1e5983db785c259c` |
| Dead Signal | `e5ea92b1df158116f84e350d760c69521c9f8541a31e880d0e13a08c88e5bea3` |

`headless_tests.reference_json_unchanged` and the scenes' references pass as they were.

Build: 0 warnings on Windows and Android. Full suite: 1,496 of 1,496 in 77 s, 8 at a time.

## Not checked

- The tests were built for Android, not run on the phone.
- That the open Script Editor's unsaved script is named by `tests_run`: tested with a stand-in for the editor's window, not in the window.
- A test that ends because physics failed: no scene was found that makes it fail on purpose.
