# Milestone 12, slice 0: the baseline

Measured on 2026-12-22, on `afa0733` (fixes F1 to F5 in) plus this slice, which only measures. Every number below with
"5800X / 3080" was measured with the GPU drawing, "5800X / -" without it (AMD Ryzen 7 5800X, GeForce RTX 3080, driver
576.28, 128 GiB, Windows 10 19045; `../m12-audit/baseline/hardware.txt`). Release build,
`build-m8-windows-msvc-release`. No window was shown.

**Conditions.** All of it comes from one session with one build: `tools/run_baseline.py <bin> <scratch> all`, about 27
minutes, with nothing else started by the agent. The PC is the user's, and other programs used 7 to 14 % of the CPU
before each run. Each log ends with its command, that figure and the SHA-256 of the program. Most rows are one run: the
three standing runs at 20,000 pieces differ by 5 %, and runs of an earlier build the same day by up to 14 % (10,000
pieces on the tour), so a smaller difference between two builds means nothing without more runs.

The districts (`districts.txt`) are seed 1 of `tools/district/generate_district.py`. Since this slice its cars keep out of
the clear 6 m, so the scenes are not the audit's to the byte: at 5,000 pieces 962 cars moved and nothing else did.

## The player at 1080p (`player_1080p/`, 5800X / 3080)

`engine_player --hidden --perf-run`, 1920x1080, vsync off. "Standing" is 20 s at the player's place. "Tour" is the whole
fixed camera tour: the camera moves by ticks, so the run ends after 3,600 of them (`--perf-ticks 3600`) and not after
60 s. "Took" is how long that was; at full speed it is 60 s.

| Pieces | fps mean | frame ms mean / p95 / p99 / worst | CPU frame ms | update | UI + snapshot | render submit | GPU ms | ticks | took, s |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1,000 cubes, standing | 389.8 | 2.57 / 5.24 / 6.19 / 21.8 | 2.37 | 0.10 | 1.39 | 0.87 | 1.9 | 1,200 | 20 |
| 5,000 cubes, standing | 63.8 | 15.7 / 19.1 / 24.6 / 33.9 | 15.6 | 3.74 | 6.78 | 5.06 | 4.6 | 1,202 | 20 |
| 10,000 cubes, standing | 23.2 | 43.1 / 51.4 / 61.6 / 82.8 | 43.0 | 19.0 | 13.7 | 10.3 | 11.6 | 1,199 | 20 |
| 20,000 cubes, standing, 3 runs | 7.9, 7.6, 7.6 | 126.0 / 136.1 / 145.5 / 146.3 (first) | 125.7 | 75.4 | 29.3 | 21.0 | 18.0 | 787, 758, 757 | 20 |
| 1,000 cubes, tour | 405.9 | 2.46 / 5.13 / 6.13 / 20.3 | 2.29 | 0.11 | 1.39 | 0.79 | 1.8 | 3,600 | 60.0 |
| 5,000 cubes, tour | 71.1 | 14.1 / 16.5 / 22.0 / 28.5 | 14.0 | 3.17 | 6.55 | 4.28 | 4.9 | 3,600 | 60.0 |
| 10,000 cubes, tour | 22.4 | 44.7 / 54.6 / 61.8 / 82.8 | 44.5 | 20.4 | 14.7 | 9.33 | 8.0 | 3,601 | 60.1 |
| 20,000 cubes, tour | 7.6 | 130.8 / 160.4 / 202.7 / 234.6 | 130.4 | 80.2 | 30.5 | 19.7 | 16.4 | 3,603 | **94.5** |
| **20,000 from 200 models, tour** | **6.6** | 151.1 / 167.6 / 178.5 / 241.5 | 150.8 | 87.0 | 34.3 | 29.5 | 27.6 | 3,604 | **109.5** |
| **the same with 500 agents, tour** | **6.5** | 154.0 / **170.4** / 177.6 / 223.1 | 153.7 | 89.6 | 34.5 | 29.6 | 37.6 | 3,603 | **111.6** |

- Update, UI + snapshot and render submit are the counted frames' means and add up to the CPU frame.
- The last row is the milestone's target scene. Criterion 7 asks for p95 at or under 16.7 ms, a mean at or over 60 fps and
  all 3,600 ticks within 60 s. All three are missed: p95 is 10.2 times over, the mean is 6.5 fps, and the ticks take
  111.6 s (51.9 s of game time dropped). In 60 s the camera gets a little over half way round. The GPU's own share, 37.6
  ms, is over the target too.
- At 10,000 and more a drawn frame holds several ticks, so update is several ticks' cost; at 20,000 the game is in slow
  motion (five ticks a frame at most).
- 5,000 pieces meet a p95 of 16.7 ms on the tour (16.5 ms) but not standing (19.1 ms); 10,000 and more meet it nowhere.
- The 200 models: 90,784 triangles, 9,128,352 placed (`districts.txt`), two materials each, so 40,001 draws.
- **Filament's own messages** (`arena_messages.txt`, each run's lines counted). Its handle arena is full from 10,000 pieces
  in the player's runs and in the editor's Play, and from 20,000 while editing. In an earlier run of the player that did
  not start the scene anew at Play, 10,000 pieces did not fill it: a new run is a new scene to the renderer, which then
  holds more than one scene's handles for a moment (reasoned). The render pass arena is full at 20,000 on the tour, with
  cubes and with models. The command arena peaks at 88 % standing, 101 % on the tour with cubes and 168 to 169 % with
  models; the plan had seen 86 to 111 % with cubes.

**Where building a frame went** (`session_frame_*`, ms a frame, part of UI + snapshot):

| | snapshot | parts | extract | cleanup | all |
|---|---:|---:|---:|---:|---:|
| 10,000 cubes, tour | 5.76 | 3.58 | 3.07 | 2.03 | 14.55 |
| 20,000 cubes, tour | 11.89 | 7.53 | 6.33 | 4.36 | 30.35 |
| 20,000 models, 500 agents, tour | 12.81 | 9.56 | 6.47 | 5.36 | 34.50 |

`extract` is `renderer::extract_frame` alone. `cleanup` is freeing the frame's snapshot, bindings and maps, and in the
player the list of content problems.

## The start of Play (5800X / 3080)

`play_start_ms` is starting the run (scene copied, physics built, game and scripts). The next columns are until the first
frame of Play was drawn, and until the 11th, from which the frame times count.

| Pieces | player: start / first frame / 11th frame, ms | editor: start / first frame / 11th frame, ms |
|---|---:|---:|
| 1,000 | 12.4 / 18.4 / 47 | 13.3 / 22.3 / 168 |
| 5,000 | 90.4 / 125 / 300 | 69.3 / 130 / 466 |
| 10,000 | 155 / 249 / 763 | 152.6 / 311 / 1,269 |
| 20,000 (player: 3 runs) | 309, 328, 332 / 542, 573, 565 / 1,797, 1,849, 1,860 | 333.3 / 694 / 2,715 |
| 20,000 models, tour | 353 / 902 / 2,513 | - |
| the same, 500 agents | 389 / 1,047 / 2,672 | - |

A timed run of the player starts the scene anew at Play, so its first frames are a new scene's to the renderer, as the
editor's are; the models' files are on the GPU already in both. The person's Play button is quicker: it resumes the run
that started behind the start screen as the game opened, and that run has been drawn. The audit
derived about 8.2 s for the first 11 frames in the editor at 20,000 pieces, 2.6 s at 10,000 and 0.9 s at 5,000. F4 changed
that: it is 2.7 s, 1.3 s and 0.5 s now.

## The editor's Play, beside the audit (`editor/play_*.txt`, viewport 1221x742, vsync on, 5800X / 3080)

| Pieces | fps, audit (`7469abc`) | fps now | CPU frame ms, audit | now | ticks in 20 s, audit | now | physics ms a tick, audit | now |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 1,000 | 60.0 (vsync) | 59.9 (vsync) | 13.76 | 13.95 | 1,201 | 1,201 | 0.48 | 0.48 |
| 5,000 | 28.5 | 29.6 | 35.04 | 33.71 | 1,182 | 1,205 | 2.87 | 2.77 |
| 10,000 | 10.5 | 10.9 | 95.62 | 91.54 | 965 | 1,090 | 5.79 | 5.59 |
| 20,000 | 5.2 | 5.0 | 192.13 | 198.59 | 365 | 500 | 11.76 | 12.21 |

The extra ticks at 10,000 and 20,000 come mostly from the shorter start of Play (F4). The frame times are the audit's
within the spread of single runs.

## Editing at 20,000 pieces (`editor/edit_*.txt`, 5800X / 3080)

| | 1,000 | 5,000 | 10,000 | 20,000 |
|---|---:|---:|---:|---:|
| Editing frame, CPU ms | 16.0 (vsync) | 57.9 | 127.3 | **255.4** |
| of it `EditorSession::frame` | 1.6 | 9.2 | 21.9 | 44.7 |
| of it the Hierarchy panel | 2.7 | 15.7 | 33.7 | 65.5 |
| of it the Viewport panel, `EditorSession::frame` within | 4.4 | 24.5 | 55.3 | 114.2 |
| of it render submit | 3.4 | 11.1 | 22.2 | 43.1 |
| The same while a piece is dragged, frame ms | 16.7 (vsync) | 64.9 | 134.0 | **269.4** |
| `dirty()` in the window's title, each drag frame | 0.69 | 4.51 | 9.23 | 18.2 |
| One pick (a click), ms | 0.04 | 0.19 | 0.38 | 0.75 |

- `EditorSession::frame` at 20,000: physics brought in line 12.8 ms, snapshot 11.6, scene_parts 8.6, extract 6.4, cleanup 5.1.
- **Criterion 9 needs care.** The CPU frame leaves out what runs between the update and the UI: the window's title, which
  asks `dirty()`. A drag's CPU frame is 251.3 ms and its frame 269.4 ms. Judge criterion 9 on CPU frame plus
  `title_ms_mean`, a new line of the log.
- **Quick Open** open with an empty search: 25.7 ms a frame at 20,000 pieces, 28.8 ms with 200 models in the project too
  (`panel_picker_ms_mean`; 0.0003 ms closed).
- **Asset Browser** with 200 models: 0.15 ms a frame docked, 0.17 ms in the larger drawer; 0.04 ms with no assets.
- **One live drag step** and `dirty()` with no window (`editor/live_drag.txt`, 5800X / -): 12.7 to 13.1 ms at 20,000 pieces
  (`update_drag` 0.015 to 0.018 ms of it), 3.6 to 3.7 ms at 10,000 entities. Criterion 8 wants under 4 ms at 20,000.

## MCP round trips on the hidden editor (`mcp/`, median ms, 5800X / 3080)

| | 1,000 | 5,000 | 10,000 | 20,000 | audit at 20,000 | 20,000 models |
|---|---:|---:|---:|---:|---:|---:|
| `editor_status`, one editing frame | 11.7 | 58.1 | 119.7 | 254.5 | 263.4 | 307.1 |
| `scene_entities`, first page of 200 | 12.9 | 68.7 | 129.5 | 266.8 | 275.1 | 324.6 |
| `scene_entities`, last page | 12.5 | 65.9 | 127.4 | 279.8 | - | 323.0 |
| `scene_entities`, filtered by name | 12.0 | 61.8 | 127.6 | 287.9 | 275.9 | 310.5 |
| `entity_set`, one undo step | 12.0 | 60.9 | 128.4 | 273.7 | 274.5 | 310.8 |
| `undo` | 14.1 | 78.2 | 166.1 | 358.8 | 366.4 | 424.1 |
| `scene_save` | 33.8 | 163.2 | 326.4 | 652.7 | 687.2 | 711.5 |
| `scene_open` | 38.8 | 183.1 | 398.9 | 798.6 | 810.9 | 877.5 |

A round trip waits for a frame, so a `scene_entities` page costs about 12 to 33 ms of its own at 20,000 (reasoned: less
the median `editor_status`; five calls each, so the spread is mostly the frames').

## The headless player (`headless/per_tick.txt`, 5800X / -)

1.58 ms a tick at 1,000 pieces, 10.11 at 5,000, 21.58 at 10,000 and 46.14 at 20,000, with nothing held. The audit had 2.04,
13.43, 25.03 and 51.02 with the player walking, so the two are not the same run.

## Renderables to expect

The generator prints them. At 20,000 pieces from 200 kinds: 20,001 as entities; 201 as the plan's instance sets, times
the levels of detail in use; 11,927 with fixed 32 m tiles and 5,970 with 64 m. The average kind has 100 pieces, under the
128 a set needs before it is split, so nearly every set is one tile as large as the district: Filament's culling by box
will drop next to nothing, and the plan's CPU culling inside a tile has to do that work (reasoned).

## What was not measured

- An instance-form baseline: the generator writes it (`--mode instances`), and today's engine refuses it by name
  ("Unsupported component kind 'INSTANCES'"), as the plan's 2.1 says. Slice 2b measures it.
- The phone: not connected.
- The editor at 1080p: its hidden window keeps its size. Only the player's is 1920x1080.
- That the hidden window's GPU time is the shown window's: `gpu_frame_ms_mean` is Filament's, and the plan's note about
  waiting for the swap in a hidden window holds for the editor (vsync on). With vsync off the player's is 1.8 ms at 1,000
  pieces, so that wait is not in it (reasoned).
