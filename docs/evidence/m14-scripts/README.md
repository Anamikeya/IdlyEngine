# Milestone 14, slice 4: scripts

2026-12-30, windows-msvc-release (GNS on), Ryzen 7 5800X, RTX 3080 (nothing is drawn but the two pictures). What scripts can do with interactive objects: `docs/INTERACTIONS.md`, `docs/SCRIPTING.md`.

| Target of the slice's row | Measured | Test |
|---|---|---|
| A script's request acts in its tick | The first step of the walk is taken, and `on_interact` "begin" told, in the tick whose `tick()` asked | `script_world_tests.a_scripts_request_acts_in_its_tick` |
| The examples of the document run as tests | Its files written out: 4 object files, 3 scripts, 1 scene; its 3 script tests pass, also with the mannequin for the boxes by the document's own lines; Package's plan is good, no finding in its scripts | `script_test_tests.the_examples_in_interactions_md_are_played` |
| Still no false finding on the shipped scripts | 0 findings | `script_check_tests.shipped_scripts_have_no_findings` |

**Nobody stays held, nothing stays reserved** (`script_world_tests`): a chair whose script fails, destroys the chair, destroys who sits on it, both, cancels, or asks for something else, in each of 7 moments from "pull begin" to "sit end"; the
chair or the person destroyed in `tick` at 6 moments; a script stopped by the debugger in every callback, and one given up while it is stopped. The chair and the person have children, as real ones do, and each case looks that the callback came to its deed and that what was to go is gone, children too. The first version of
these cases had neither: a script's `destroy` of anything with children failed and took the tick's other removals with it (since Milestone 6), and no case noticed. With that fault put back, 6 cases fail.

`crash_probe.txt` and `crash_sweep.txt`: `docs/evidence/m13-gc/crash_probe.py`, without and with `sweep`, on the final player: 0 of 61 cases and 0 of the functions a script reaches (`engine.interact` among them) crash. One, `table.concat`, is stopped by its budget, as it should be.

`bench.txt`, made by `bench.py`: headless, 300 things with a script each, whole runs timed, so the numbers wander by some 0.05 ms. The PC was at 34 to 53 % from other programs. From the medians, less the run that does nothing:

| | a tick | each |
|---|---|---|
| `set_object_state` on all 300, and their 300 `on_object_state` | 0.88 ms | 2.9 us |
| `object_state` of all 300 | 0.12 ms | 0.4 us |
| `can`, 30 times | 0.18 ms | 5.8 us |
| One change | not to be told from nothing | |

`mannequin_tries_the_cabinet.png` and `mannequin_sits.png`: the document's room after its section "Making it look right", from `engine_player --headless --capture` (ticks 190 and 420). Stills only.

`bench.txt` is from before the review's corrections, which touch `destroy`, the end of an action and the sentence of a refusal, and none of what it times but the sentence. Not measured: the phone.
