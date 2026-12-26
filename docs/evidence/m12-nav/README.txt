Milestone 12, slice 6: horde navigation in tiles, and the full target, 2026-12-26 (1e9bcf9 plus this slice, before it was committed)
AMD Ryzen 7 5800X, NVIDIA RTX 3080 (driver 576.28). No window was shown. Everything here was made on the final code, after the review.
Other programs used 6 to 9 % of the CPU before each timed run, and tools/run_navigation.py watched while it ran: no kept run had a second
over 45 %. A first series was thrown away: another session's district_pictures.exe took up to 16 cores in bursts during it (p95 10.1 to
10.7 ms with navigation even so, but single frames of up to 455 ms). One of the short runs was taken again for the same reason.

player_1080p/tour_*   tools/run_navigation.py: the hidden 1920x1080 player over the whole tour, 3,600 ticks, vsync off, 20,000 pieces of 200
                     models as sets, 500 agents. Levels of detail on and pieces colliding by box unless the name says otherwise.
                                             fps    frame ms p95 / p99 / worst    horde's step ms mean / worst    navigation worst
                          navigation run 1   173.0  10.49 / 11.13 / 52.1          0.215 / 0.521                    0.312
                                     run 2   170.7  10.55 / 11.13 / 52.7          0.217 / 0.514                    0.260
                                     run 3   170.5  10.48 / 11.12 / 55.6          0.216 / 0.701                    0.260
                          whole field run 1  164.2  10.89 / 17.49 / 43.9          0.944 / 12.50                    12.41
                                      run 2  162.8  10.86 / 17.45 / 51.6          0.945 / 16.06                    16.03
                          levels off, nav.   163.9   9.95 / 11.67 / 14.5          0.212 / 0.471                    0.283
                          levels off, whole  156.3  11.14 / 17.35 / 24.6          0.941 / 11.92                    11.81
                          by hull, nav.      170.1  10.54 / 11.12 / 52.4          0.216 / 0.528                    0.257
                          by mesh, nav.      171.1  10.44 / 11.12 / 13.9          0.217 / 0.488                    0.262
                      Before the review the same tours gave 135.6 to 137.3 fps with navigation and the same p95 and p99 (10.4 and 11.0). The horde's
                      step cost the same; the mean time of a frame on the GPU was 6.0 ms then and 5.1 now. Why was not looked for.
                      Most tours with levels on have one frame of 44 to 56 ms. It is not the horde's step: its update took 0.6 ms in the
                      navigation runs, the rest was building and drawing the frame. With levels off there is none, and none in slice 4's
                      tours with levels and no horde (8.6 and 11.2 ms). Its cause was not looked for.
player_1080p/start_*  the same district for 5 s, three runs each, with navigation: play_start_ms is PlaySession::start, all of it.
                      Box 109 to 110, hull 125 to 127, mesh 515 to 518. Without a horde slice 4 had 58 to 61, 73 to 74 and 115 to 117.
nav_bench.txt         tools/nav_bench.cpp on a district of 20,000 cubes: the horde by itself. What each line says is in the program.
timed_tests.txt       timed cases of horde_tests and gameplay_tests, three runs
twice.txt             headless, 3,600 ticks, each case twice: the JSON is the same. The JSON has the horde's counters but not where its agents
                      are, so nav_bench's sums over every agent's place, way and state are below, from two runs of the program
broken_on_purpose.txt thirty-three parts broken, one at a time, and the tests that failed. In a first round three of the parts in flow_tiles.cpp,
                      the case when no velocity is allowed, and a model collider's own place failed none; tests were added or extended
                      until they did. A part that failed none and turned out to do nothing useful was taken out.

Found on the way, on earlier states of this slice; those logs were not kept:
- The profile before anything was chosen: worst horde step 13.16 ms on the tour, 12.91 of it the rebuild of the whole flow field.
- Avoidance as the paper has it shuts the player off: agents that make room for each other never close in. Of 500, 89 % attacked within
  60 s with a look ahead of 1 s, 97 % with 0.5 s; with a player who stands and is never killed 202 to 255 agents stood still for over 10 s.
  Agents within 3 m of a target do not make room any more, and look 0.3 s ahead: 100 % and none.
- Pieces that collide by mesh: Play started in 1,668 ms before walls were added one at a time and faster; now in 515 to 527.
- The cost of an agent among 4,000 against 500 with the push alone: +20 to +29 % in runs before the review; +19.3 to +21 % now.

The review found, and tests now hold: with cells over 0.6 m thin walls blocked nothing and agents walked through closed rooms (a wall now
blocks every cell it touches); a tile the target had stepped into and out of again could go on leading to it; a target over 16 cells from
open ground got no search; closed models that collide by mesh were hollow, and what spawned in them stayed there.

tools/build_bench.cmd <folder>   builds nav_bench.exe against the working build
