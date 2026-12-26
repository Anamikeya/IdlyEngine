# Milestone 13, slice 1a: the recorder

Measured 2026-12-26 on an AMD Ryzen 7 5800X (8 cores, 16 threads; no GPU work), Windows 10 19045, Release,
`build-m8-windows-msvc-release`. No window was shown.

| File | What it is |
|---|---|
| `bench.py`, `runs.txt` | What recording costs, medians of 5: `script_benchmark` of slice 0's commit, of this slice with recording off, and on. The committed code |
| `runs_before_review.txt`, `runs_20.txt` | The same series of 5, and one of 20, before the review's fixes, which touched no code that a call runs |
| `runs_missed_124.txt` | The series of 5 of an earlier version, which missed the target on Mover |
| `recording_on.txt` | The reference games with recording on: the change that did it, what was recorded, the hashes, and those with it off |
| `mutations.txt` | Nineteen parts broken on purpose, one at a time, and the tests that failed for each |

```
cd build-m8-windows-msvc-release\bin
python -I ..\..\docs\evidence\m13-profile\bench.py script_benchmark.exe <slice 0's script_benchmark.exe> > ..\..\docs\evidence\m13-profile\runs.txt
python -I ..\..\docs\evidence\m13-profile\bench.py script_benchmark.exe <slice 0's script_benchmark.exe> 20 > ..\..\docs\evidence\m13-profile\runs_20.txt
    which run, in turn:  script_benchmark --entities 500 --ticks 600 [--record]
```

Slice 0's program was the one built from `460d20f`, copied before this slice changed anything.

## Recording a call: at most 100 ns

500 instances, ns a call, on less off:

| Script | Median of 5, committed code (the criterion) | Median of 5, before the review | Median of 20, before the review |
|---|---|---|---|
| **empty** | **57** | 41 | 43 |
| **Mover** | **94** | 98 | 71 |
| arithmetic | 88 | 78 | 88 |
| read a position | 50 | 56 | 60 |
| move | 103 | 88 | 75 |
| CPU load before, during, after | 8, 15, 10 % | 8, 16, 7 % | 14, 17, 7 % |

**Met on both scripts it is set on, on Mover by 6 ns**, where chance alone moves such a difference by about 20 (slice 0): the
code a call runs is the same in all three series. "Move" is not part of the target; it was 103 once. `syncthing` used 1.6 to 2
cores throughout.

Two earlier versions of the recorder **missed it on Mover, with 119 and 124 ns** in a series of 5 each. The second is
`runs_missed_124.txt` (load 8, 16, 9 %); the first series was not kept, so 119 is only remembered. What changed, for
real and not by running again: a call in `tick` or `late_tick` begins where the one before ended, which saves a read of the
clock (20 ns); what a call writes of its instance's row lies in one cache line, and is first written when the call begins,
so that the line has come by its end; and whether a script has a callback is a bit, not a search through names.

## Not recording: no measurable cost

Off is faster than slice 0's program on every script: by 0.019 ms a tick on the empty one and 0.047 on Mover (medians of
5; 0.018 and 0.015 before the review), since a call no longer looks its script up by name. So the counters that always run (instructions a hook left, library
work, bytes) cost less than that saves; what they cost alone was not measured.

## The rest

On the Mover scene, 4.8 % of the scripts' time in the ticks is explained by no row (0.0716 of 1.4912 ms, the recorded run
at the end of `runs.txt`). The limit of 10 % is slice 1b's.

## The same game

`headless_tests.reference_json_unchanged` gives the reference JSON of the Physics Shooter, the horde arena and Third Person
with recording off, as it ships. With recording switched on inside `PlaySession`, by a change that was taken out again, every
case gives the same hash (`recording_on.txt`), `script_stress` with its 301,702 recorded calls too. The horde arena and Dead
Signal have no scripts, so for them it says nothing.

## The full suite

| Run | Result | What else ran |
|---|---|---|
| 1, before the review | 1,217 of 1,218 in 100.08 s; failed: `editor_ux_tests.editing_twenty_thousand_pieces_meets_its_times` | other sessions' `district_cost`, `AI_Filament` (about 24 cores wanted) |
| 2, before the review | 1,215 of 1,218 in 102.87 s; failed: the same, `editor_ux_tests.opening_and_saving_twenty_thousand_pieces_meets_its_times`, `horde_tests.a_thousand_agents_step_quickly` | the same |
| 3, before the review | 1,218 of 1,218 in 55.17 s | quiet |
| 4, the committed code | 1,219 of 1,219 in 54.74 s | quiet: 6 to 8 % before |

The failures are time limits, in tests that run no script.

# Slice 1b: the report

Measured 2026-12-26 on the same PC (Ryzen 7 5800X) and build folder; CPU work, no window shown. **The PC was not quiet:** the
load in the files is 20 to 79 % (`syncthing` about one core all the time), and what is compared was run in turn.

| File | What it is |
|---|---|
| `slow_script.py`, `slow_script.txt` | One script of a scene made slow, asked for over MCP in a hidden editor, paused and after Stop |
| `report_bench.py`, `report_runs.txt` | The unexplained rest on the Mover scene, recording on and off in the editor, 10 runs each, and the player's perf log lines. The committed code |
| `report_runs_before_review.txt`, `report_runs_loaded.txt` | The same, 5 runs each, before the review's fixes |
| `report_benchmark.py`, `report_benchmark.txt` | `script_benchmark` with recording off and on, 15 rounds, the committed code |
| `report_benchmark_5.txt`, `report_benchmark_before_review.txt` | The same with 5 rounds: just before, and before the review's fixes (made by an earlier form of the script) |
| `mutations.txt`, at its end | The parts of this slice broken on purpose |

- **One call names the slow script.** Of 50 scripted entities, one Guard looks 2,000 times where the others look 5 times.
  `script_profile` with no argument has `/Game/Scripts/Guard`, `late_tick` and `Guard 7` (entity 48) in its first row.
- **Unexplained rest, limit 10 %:** median 5.19 % (5.10 to 5.36) of 10 runs without a window; before the review 5.18 and
  5.25 %. In the editor's timed run 5.62 to 6.22 %.
- **Recording in the editor**, Mover scene, 502 scripted entities: medians 1.8593 ms a tick off, 1.9195 on, so 0.060 ms or
  **120 ns an entity; but one pair of runs says anything from -200 to 208**, and the runs with recording off alone spread by
  0.2 ms. Before the review both series gave 145, their pairs 48 to 332 and 93 to 171. That it costs something is shown;
  how much, only roughly.
- **`script_benchmark`, limit 100 ns a call (criterion 6 of the milestone): not settled.** The empty script costs 55 to 57 ns
  in every series. The Mover script, by medians:

  | Series | Mover | Load |
  |---|---|---|
  | Slice 1a, 5 rounds | 94 ns | quiet |
  | Before the review, 5 rounds | 109 ns | 41 and 74 % |
  | The reviewer's, 5 rounds (his output is not kept) | 135 ns | 43 and 62 % |
  | `report_benchmark_5.txt` | 121 ns, a round 10 to 180 | 24 to 71 % |
  | `report_benchmark.txt`, 15 rounds | 68 ns, a round -75 to 256 | 20 to 61 % |

  Three of today's four are over the limit and the longest is under it. The rounds differ by more than what is measured, so
  none of them decides; it has to be measured again on a quiet PC. The fixes after the review added one test of a flag to
  what a recorded call does, twice; its cost was not measured apart.
