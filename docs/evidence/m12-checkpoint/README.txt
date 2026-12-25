Milestone 12, the checkpoint after slice 3: drawing only, 2026-12-26 (fc5acb8)
AMD Ryzen 7 5800X, NVIDIA RTX 3080 (driver 576.28), hidden player at 1920x1080, vsync off.
20,000 pieces of 200 models as instance sets, no horde, no collision for the pieces (slice 4), the whole tour, 3,600 ticks.

No new run was made for this. The runs are slice 3's undisturbed ones, ../m12-lod/player_1080p/instances_levels_{off,on}_run{4,5}.txt.
Slice 3 changed the import after them, not the drawing (../m12-lod/README.txt).

                      fps mean   p95 ms   p99 ms   worst ms   CPU ms   GPU ms   renderables   draws
without levels, run 4    278.6     6.47     7.33      10.56     2.52     2.56           402     798
without levels, run 5    276.4     6.63     7.36      10.40     2.53     2.59           402     798
with levels, run 4       264.0     7.33     7.84       8.98     2.75     1.96           596   1,038
with levels, run 5       263.2     7.34     7.87       8.79     2.77     1.97           596   1,038

Decision 10's target: p95 at or under 16.7 ms and mean at or over 60 fps. Drawing alone meets it.

Slice 8, occlusion culling: NO-GO on the PC. Decision 7 asks for both a missed target and at least 30 % of drawn instances
hidden; the first does not hold, so the second was not counted.
Not known: the phone. It was not connected, so its provisional budget could not be tried. If it misses the budget there, the
question is open again for the phone.
