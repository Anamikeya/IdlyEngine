# Milestone 13, slice 0: the baseline

Measured 2026-12-26 on an AMD Ryzen 7 5800X (8 cores, 16 threads; no GPU work), Windows 10 19045, Release,
`build-m8-windows-msvc-release`, on `7edad12` plus this slice, which changes only the benchmark. No window was shown.

| File | What it is |
|---|---|
| `bench.py`, `runs.txt` | `script_benchmark`, ten runs: every number, medians, spread, load |
| `references.txt` | The hash of each reference run, made again on this build |

```
cmd /c "tools\msvc.cmd cmake --build build-m8-windows-msvc-release"
cd build-m8-windows-msvc-release\bin
python -I ..\..\docs\evidence\m13-baseline\bench.py script_benchmark.exe > ..\..\docs\evidence\m13-baseline\runs.txt
    which runs, ten times:  script_benchmark --entities 500 --ticks 600
cd ..\..
python -I docs\evidence\m12-baseline\tools\record_references.py build-m8-windows-msvc-release\bin\engine_player.exe <scratch>
```

**Load:** 6 % of the CPU just before, 7 % just after (other programs, one core of it `syncthing`), 13 % during, the
benchmark's own thread included.

## What scripts cost

500 instances, milliseconds a tick, each run the mean of 600 ticks. "Before physics" is the `tick` calls and applying what
they changed; "after" is `late_tick`, which none of these scripts has.

| Script | Before physics: median [min..max] | Spread (max - min) | Spread as ns a call | After physics: median |
|---|---|---|---|---|
| empty tick | 0.2051 [0.2035..0.2117] | 0.0082 (4.0 %) | 16 | 0.0264 |
| arithmetic | 0.7178 [0.7114..0.7463] | 0.0349 (4.9 %) | 70 | 0.0300 |
| read a position | 0.4256 [0.4213..0.4316] | 0.0103 (2.4 %) | 21 | 0.0321 |
| move | 0.9952 [0.9859..1.0085] | 0.0226 (2.3 %) | 45 | 0.0423 |
| Mover | 1.4354 [1.4055..1.4579] | 0.0524 (3.7 %) | 105 | 0.0420 |
| no `tick` at all | 0.0234 [0.0227..0.0241] | 0.0014 (6.0 %) | 3 | 0.0233 |

500 moves through the command bus alone: 0.4553 [0.4408..0.4877]. A scene snapshot: 0.1452 [0.1330..0.2742]; it is mostly
near 0.133 or near 0.271, so it is no use for small comparisons.

The ten runs were taken in turn as two groups of five of the **same** program, to see what comparing two medians of 5 shows
by chance. A range grows with the number of runs, so the range of five is given apart (worked out from `runs.txt`):

| Script | Spread of 5 runs: A, B | Their mean | As ns a call | Chance difference of the two medians |
|---|---|---|---|---|
| empty tick | 0.0008, 0.0082 | 0.0045 (2.2 %) | 9 | 0.0005 (1 ns a call) |
| arithmetic | 0.0159, 0.0317 | 0.0238 (3.3 %) | 48 | 0.0063 (13) |
| read a position | 0.0103, 0.0035 | 0.0069 (1.6 %) | 14 | 0.0007 (1) |
| move | 0.0226, 0.0089 | 0.0158 (1.6 %) | 32 | 0.0099 (20) |
| Mover | 0.0428, 0.0444 | 0.0436 (3.0 %) | 87 | 0.0103 (21) |
| no `tick` at all | 0.0013, 0.0012 | 0.0013 (5.3 %) | 3 | 0.0004 (1) |

## What the clock costs

| | ns: median [min..max] |
|---|---|
| One `steady_clock::now()` | 19.8 [19.7..19.9] |
| Two reads and adding the time to a row (calls, sum, longest) | 40.3 [40.1..40.7] |
| The smallest step the clock makes | 100 |

So timing a call cannot cost less than about 40 ns in all, and a single call is known only to 100 ns: an empty `tick` takes
0.41 us (0.2051 ms / 500). Sums over many calls are not affected (reasoned: the start falls anywhere in a step), but the
"longest" of a short callback is coarse.

## The limits set from this

| Limit | Before | Set to | From |
|---|---|---|---|
| Recording a call (slice 1a, criterion 6) | 100 ns, provisional | **100 ns**, on the **empty** script **and** on **Mover**, medians of 5 with recording on and off | Measured: 40 ns of it is the clock. That leaves 60 ns for the instruction countdown, the bytes and the rows (reasoned to be enough; nothing of it exists yet). Two medians of 5 of one program differed by 1 ns a call on the empty script and 21 on Mover (one comparison each), so 100 ns can be told from noise on both; Mover also shows what library work and memory add |
| Unexplained rest on the Mover scene (slice 1b) | under 10 %, provisional | **under 10 %** | Work around the calls: 0.0234 ms before physics (the script with no `tick`) and 0.0420 after (Mover has no `late_tick`), 0.0654 of Mover's 1.4774 ms: 4.4 %. The recorder's own clock reads that fall outside its rows would add up to about 0.7 % (reasoned: one read a call). `PlaySession` adds a little that this benchmark does not run |
| "No measurable cost" (section 3) | the spread of slice 0 | **the mean spread of 5 runs** in the second table, script by script | Like for like: a median of 5 against ranges of 5, not the wider range of 10. See below |
| Largest text the checker reads (2.2) | 256 KB, provisional | **stays provisional** | Nothing here says anything about a parser that does not exist. Slice 2b measures it |

No limit was made looser. **"No measurable cost" is a coarse test:** a real 3 % on Mover would pass it. So a slice also gives
its difference beside the chance difference above, which is the finer check, and says so when it is clearly larger.
**And** the spread is of one program run again. A new build of
the interpreter moves the numbers by itself: slice gc's comparison (`../m13-gc/benchmark.txt`) had +2.0 % on the empty
script and +2.7 % on reading, and the latter is more than the spread here (1.6 %). A later slice slightly over the spread
should say so, and compare with a program built from this slice's commit: `bench.py <old> <new>`.

## The reference JSON

All six runs (the Physics Shooter, the horde arena and Third Person, idle and with input) gave the bytes of
`../m12-baseline/reference_json`, compared file by file, so that folder stays the reference and
`headless_tests.reference_json_unchanged` compares with it. The two runs kept as hashes only, `script_stress` and Dead
Signal, match `../m12-baseline/references.txt` too.
