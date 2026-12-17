# Milestone 12 plan: adversarial review against the brief

Reviewed 2026-12-17: `docs/MILESTONE_12_PLAN.md` (830 lines, untracked) against the user's brief
`MILESTONE_12_PROMPT.md` (109 lines) and the research notes. Read-only: no engine code changed, nothing built, no
window shown. "Read" = checked in the code at the cited line; "computed" = a one-line Python calculation; "reasoned" =
inferred, not run.

## A. Requirement checklist (brief line -> plan)

| Brief requirement (brief line) | Plan | Verdict |
|---|---|---|
| Target 300x300 m, 20,000 pieces, ~200 meshes, 500 agents, 60 fps 1080p Release on this PC (20-22) | Why, 1.8, crit. 7 | Met, but "60 fps" is read as a mean (defect 1) |
| Gizmo step under 4 ms (22-23) | 1.8, dec. 8, crit. 8 | Met as a definition; see defect 12 |
| Phone: measure same district, propose budget (pieces, agents, fps) in the plan; user chooses (23-24) | 1.9, dec. 6 | Partly: not measured, one provisional option only (defect 3) |
| CPU, GPU and phone model beside every number (26) | header + tags | Partly: many untagged numbers (defect 4) |
| Target out of reach: say so and propose another; do not lower quietly (26-27) | 1.8 | Partly (defects 1, 2, 9) |
| Plan contents: audit, slices, decisions with a recommendation each, acceptance, cut list; stop (31-33) | 1-9 | Met; dec. 1-9 each have a recommendation |
| Audit: Filament submission, instancing, cap and number (36-37) | 1.2 | Met (32,767 / 64, cited) |
| Audit: vertex-stage texture with a small proof (38-40) | 1.3 | Met on PC (compile + existing crowd capture); phone open |
| Audit: cost growth at each listed site (41-42) | 1.4 | Met; Quick Open, `scene_entities`, picking only reasoned (defect 14) |
| Audit: Box3D with thousands of statics; Mesh/Hull build cost (43-44) | 1.5 | Met |
| Audit: horde pathing today and needs (45) | 1.6 | Met |
| Audit: axes/handedness/units vs Houdini (46) | 1.7 | Met; Houdini side from memory (defect 17) |
| Audit: baseline generator, `--perf-run` at 1k/5k/10k/20k before any change; keep generator (47-49) | 1.1 | Met at 1221x742, not 1080p; 1k vsync-capped (defect 6) |
| Slice 1: no whole-scene copy per command, lazy dirty, clipped lists; undo/transactions/saves exact (53-54) | 2.2, 1a-1d | Met in design; acceptance gaps (defect 8) |
| Slice 2: instance set; pick/select/hide/edit; scene file and packs (56-57) | 2.1, 2a-2c | Met in design; defects 10, 11, 13 |
| Slice 3: LOD by quadric simplification, screen size; ask for meshoptimizer with licence and the write-ourselves alternative; drawing only (58-62) | 2.3, dec. 3 | Met; build-integration error (defect 5), default-on risk (defect 15) |
| Slice 4: collision for placed pieces (63) | 2.4 | Met |
| Slice 5: documented format, editor importer, MCP tool, CLI switch, one undo step, bad line refused with number, nothing changes (64-66) | 2.5, dec. 5 | Met |
| Slice 6: flow-field tiles + reciprocal avoidance, flat per-agent cost, deterministic, or better fit (67-70) | 2.6, dec. 4 | Met; acceptance too loose (defect 9) |
| Slice 7: fuzzer, flags script error, physics error, issue, out of bounds; failure keeps input and replays; run on district; report (71-75) | 2.7 | Partly: physics error defined wrongly (defect 7) |
| Slice 8: optional occlusion, first on cut list, only if target missed after 2 and 3 (76-78) | 2.8, dec. 7, cut 1 | Met, but adds a second go condition and a checkpoint without slices 4/6 (defect 2) |
| Slice 9: docs incl. Houdini guide (79-80) | slice 9 | Met |
| Out of scope list; "anything else you would cut first" (82-85) | 9, 10 | Met; cut list contradicts "Not cut" line (defect 16) |
| Rules: no test removed/weakened; zero warnings Win+Android (89) | 5, crit. 1-2 | Met |
| Rules: byte-for-byte saves; older versions still read (90-91) | 5, dec. 2 | Test as worded would fail today (defect 10) |
| Rules: headless JSON of three games unchanged every slice; Dead Signal (92-93) | 5, crit. 4, 6 | Met |
| Rules: deterministic (94) | 5, crit. 5 | Met |
| Rules: no new dependency without asking (95) | dec. 3 | Met; but fuzz CTest adds Python to the test run (defect 18) |
| Rules: no merge, no push (96) | 5 | Met |
| Report: M11 shape, evidence under `docs/evidence/m12-*` per criterion, measured vs reasoned (100-104) | slice 9 only | Not planned in detail (defect 19) |
| Background reading (108-109) | 10 mentions notes | Open question "replacing/forking Filament" not answered (defect 20) |

## B. Defects, each with a fix

1. **"60 fps" is quietly interpreted as a mean.** Criterion 7 passes on "mean at or over 60 fps ... p99 recorded"
   (plan:776). A mean of 60 fps allows a large share of frames over 16.7 ms, which is a weaker reading of the brief's
   "at 60 frames a second" (brief:22) and is not flagged as an interpretation. *Fix:* make it a decision for the user
   (dec. 10) with a recommendation, e.g. "p95 frame time <= 16.7 ms and mean >= 60 fps over the 60 s tour", or state in
   1.8 that "mean" is a proposed reading and ask.

2. **The checkpoint that decides slice 8 runs before collision and the new navigation exist.** The checkpoint sits
   between slices 3 and 4 (plan:606) but measures "500 agents" (plan:606); at that point the horde is still on today's
   path, whose level build is 2,466 ms and whose field rebuild spikes reach 31.2 ms (plan:280-282), and the tile
   bodies of slice 4 do not exist. The numbers that decide "go/no-go" therefore include costs slices 4 and 6 change in
   both directions. Also, decision 7 adds a second go condition (>= 30 % hidden, plan:745-746) that the brief does
   not have (brief:76-78): if the target is missed and the condition fails, the plan says "no-go" but never says the
   target is then reported missed with a replacement proposed. *Fix:* measure the checkpoint as render-only (horde off,
   or agents present but `--state`/tick costs reported separately), state that the full target is re-judged after slice
   6; and add "if no-go while the target is missed, the plan's 60 fps target is reported missed and a new one is
   proposed to the user", per brief:26-27.

3. **The phone part of the brief is not met and the gap is not stated as a deviation.** The brief asks to measure the
   district on the phone and propose a budget *in the plan* (brief:23-24). The plan defers the measurement to slice 9
   (plan:365-371) and offers one provisional budget derived "from memory" CPU/GPU ratios (plan:358-361). *Fix:* (a) say
   in 1.9 and dec. 6, in one sentence, that this is a deviation from the brief and why (phone not connected); (b) ask the
   user to pair the phone before approval so a measurement can be taken with the existing APKs (for example Dead
   Signal's or the shooter's play frame rate, or a district pack if the existing APK path can load one) — that changes
   no engine code; (c) give two or three budget options (e.g. 4,000/100/30, 6,000/150/30, 3,000/100/60) since the brief
   says "I will choose".

4. **Numbers without the CPU/GPU/phone tag** (brief:26 says "beside every number"). Untagged in the plan: "about
   260 ms" (plan:110), "0.0023 ms" and "263 ms" (plan:330-332), the Box3D bridge "16.7 ms" and "425 ms ... 58 ms"
   (plan:245-246), `b3CreateMesh` "3.3 ms / 34 ms", "58 µs / 7 µs", hull "52-393 ms", "537 ms" (plan:251-258), "0.15
   µs per agent" (plan:284, 362), the M11 phone "59.8-59.9 fps" (plan:343, needs "Xiaomi 24116RNC1I / Adreno 611"),
   slice targets "< 2 ms", "< 300 ms", "< 1 s" (plan:599-608), criterion 10's "today about 548 and 429 ms" and "78 ms"
   (plan:779), "1.3 MB" upload is not hardware-dependent and is fine. The phone row names a GPU and model but no SoC
   (`getprop ro.soc.model` when paired). *Fix:* add the tag to every measured or target number; for targets, "on
   5800X / 3080" or "on Xiaomi 24116RNC1I".

5. **Decision 3's build plan for meshoptimizer is wrong for this build tree.** The plan says it would "compile its
   `src/` from our own CMake target" (plan:704). Read: Filament's top CMakeLists already runs
   `add_subdirectory(${EXTERNAL}/meshoptimizer/tnt)` unconditionally (`resources/filament/CMakeLists.txt:982`), which
   defines a target named `meshoptimizer` (`third_party/meshoptimizer/tnt/CMakeLists.txt`, project 0.18), and the
   working build has it configured (`build-m8-windows-msvc-release/Engine/Editor/filament/third_party/meshoptimizer/tnt/`,
   no `.lib` because nothing links it yet). A second target compiling the same sources would need another name, and if
   any Filament library that links `meshoptimizer` (`gltfio_core`, `geometry`, `filameshio`) is ever linked too, the
   symbols are duplicated. *Fix:* link the existing `meshoptimizer` target (Windows and Android), and say so; note it is
   compiled with Filament's flags, so our zero-warning rule must be checked on it (or its warnings isolated as other
   third-party targets are). Also give the version as 0.18 from `meshoptimizer.h:15` (`MESHOPTIMIZER_VERSION 180`) and
   the licence file as `third_party/meshoptimizer/LICENSE` (MIT, Copyright (c) 2016-2022 Arseny Kapoulkine), both read.

6. **The baseline is not at 1080p and its 1,000-piece row is vsync-capped.** Brief:47-48 asks for a baseline "before
   any change"; the plan's 1080p baseline needs slice 0's engine change (a hidden perf run in the player, plan:597), and
   slice 0's "done when" also needs the instance form "after slice 2" (plan:597), so slice 0 cannot be finished as its
   own commit. The 1,000 row reads exactly 60.0 fps (plan:80): it shows the cap, not headroom. *Fix:* record the
   1221x742 run as the pre-change baseline and say the 1080p one is taken after a measuring-only change (a deviation);
   move "instance form" out of slice 0's done-when into slice 2b's; rerun the 1,000 row with vsync off (`Game.project`
   `vsync 0`) or mark it "capped, no headroom known".

7. **The fuzzer's "physics error" ignores the field that exists.** The plan defines a physics error as "a non-finite
   number appears in the state" (plan:571). Read: the headless state already writes `physics_error`
   (`Engine/Player/src/headless.cpp:219`), and the JSON writer turns every non-finite number into `null`
   (`Engine/Remote/src/json_writer.cpp:49`), so "non-finite" would have to be detected as `null` where a number is
   expected. Also "issues" is `issue_count` (`headless.cpp:211`), not "content_problems or game issues". The level's
   bounds the fuzzer checks against have no stated source. *Fix:* flag on non-empty `physics_error`, `issue_count > 0`,
   `script_error_count > 0`, a `null` in a numeric field; define bounds as the generator's district rectangle written
   next to the project (or the `horde_navigation` area), and say so.

8. **Slice 1's brief items have no acceptance criterion unless decision 8 is taken.** "No whole-scene copy per command"
   has measurable targets only for undo (2 ms) and a 20,000 import (1 s). Single create, delete, duplicate, reparent
   and Esc on a drag at 20,000 (today 126 / 119 / ... / 76 ms, plan:202-204) have none. "Clipped lists" (Hierarchy,
   Quick Open, Asset Browser) are only judged through criterion 9, which exists only "if decision 8 takes it"
   (plan:778). *Fix:* add criteria: each of create, delete, duplicate, reparent, abort at 20,000 entities under a stated
   bound (e.g. 2 ms); Hierarchy draw at 20,000 under a stated bound (the audit measured 0.038 ms with a clipper,
   plan:444); Quick Open open-frame under a bound; tagged 5800X.

9. **Some acceptance and done-when items are not measurable or are too loose.**
   - Slice 3 "no visible pop at the thresholds (captures)" (plan:605): not measurable. *Fix:* a pixel metric, e.g.
     mean absolute difference between captures one frame either side of a threshold under N, or "reviewed by the user".
   - Criterion 16 "no step over 16.7 ms from navigation" (plan:785): navigation alone using the whole 60 Hz frame
     cannot coexist with criterion 7. *Fix:* a navigation budget such as worst step <= 2 ms at 500 agents, 5800X.
   - Criterion 16 / slice 6 "500 agents reach the player" (plan:609, 785): undefined. *Fix:* e.g. ">= 95 % of agents
     within 60 s from spawn at a fixed seed, none stuck > 10 s".
   - Criterion 7 "fixed tour" with "500 agents": agents need the new navigation to be present; say which slices must be
     in.
   - Slice-level targets missing from section 8: static 20,000-box tick < 2 ms of physics (1b), Play start at 20,000
     < 300 ms (4), no Filament arena warning (2b). *Fix:* copy them into section 8 so the report's table covers them.
   - Criterion 10 is measured by "a test that prints" (plan:779): not a gate. *Fix:* say it is judged from printed
     numbers in `m12-scale/`, or assert with a margin.

10. **The byte-for-byte test as worded would fail on the current engine.** Section 4 says every repo `.scene` is "read
    and written, compared with its bytes at `7469abc`" (plan:620). Read: the writer prints doubles at
    `max_digits10` = 17 significant digits (`Serialization.cpp:303-304`; scene values are `double`,
    `Scene.hpp:20-24, 68`), while the generators write Python `repr` (shortest form,
    `Samples/PhysicsShooter/tools/generate_project.py:30`). `physics_shooter.scene` has 99 tokens `0.65`; computed:
    `'%.17g' % 0.65` = `0.65000000000000002`. So generator-written scenes do not round-trip to their own bytes today
    (reasoned from the code; not run). *Fix:* compare the new writer's output with the **old writer's output** for each
    repo scene, produced by the `7469abc` binaries (e.g. an editor `--hidden` MCP `scene_open`/`scene_save`, or a small
    tool at 7469abc) and stored under `m12-baseline/`, not with the files' bytes.

11. **The renderable count of the instanced design is not bounded and may break the arena limit the plan itself
    measured.** Each (set, tile, level) is one renderable with 32 m tiles (plan:422-423). A 300 m district is about
    10 x 10 = 100 tiles. With 20,000 pieces over 200 kinds (about 100 per kind) scattered over the district, the
    expected occupied tiles per kind are 100 x (1 - 0.99^100) = 63.4 (computed), so about 12,700 (set, tile) pairs, and
    about 38,000 renderables if each level has its own. The audit measured Filament's handle arena full at 10,000
    renderables (plan:142), and today's 20,000 draws cost 103 ms of render submit (plan:83). Section 1.8's "a few
    thousand instanced renderables" (plan:323) is therefore not supported. Also a dense tile can exceed the 32,767
    instance cap that is "silently clamped" (plan:151) while a set allows 65,536 (plan:391). *Fix:* state the count for
    the generated district before approval (the generator can print it); choose tile size per set by count (e.g.
    larger tiles for sparse sets, a minimum instances per renderable), keep levels inside one renderable per tile
    (switching by `setInstanceCount` ranges or by index range) rather than one renderable per level, split any tile over
    32,767, and add "renderables and draw calls on the tour" to criterion 7's evidence; move "raising Filament's arena
    sizes" from out-of-scope into the risk list with its trigger.

12. **The 4 ms step definition excludes work a step causes.** Decision 8 measures `update_drag + dirty()` only
    (plan:750-751). The physics sync of a moved static entry and the cache invalidations triggered by revision changes
    run in the next frame and are not counted. Decision 8 states this, so it is not hidden, but criterion 8 should name
    the excluded costs and criterion 9 should not be optional if the 4 ms definition is kept this narrow. Also say
    today's full step at 20,000 (dirty() alone measured 21.9 ms, plan:201) so the user sees the gap.

13. **Instance identity by index is fragile.** Selection is `(entity, instance index)` and hiding is "keyed by set and
    index" (plan:408-410). `RemoveInstances{set, indices}` (plan:399) shifts every later index, so a saved hide state
    and an MCP client's cached indices point at other instances after a delete, and undo must restore order exactly.
    *Fix:* either give instances a stable id written in the `I` line, or state the rule (removal swaps nothing, later
    indices shift, hide state is remapped by the command, MCP indices valid only at a given revision) and test it.

14. **Three of the brief's listed cost sites were not measured.** Quick Open ("over 20 ms (reasoned)"), MCP
    `scene_entities` ("about 15 ms a page (reasoned)"), and picking ("O(N), small (reasoned)") (plan:215-217); the Asset
    Browser was not measured with ~200 model assets. The brief says "from the code, not from assumption" (brief:35) —
    reasoning from code is allowed, but these are cheap to measure with the hidden editor and MCP. *Fix:* measure them
    with the existing binaries (MCP `scene_entities` pages and `editor_status` with Quick Open run by `--run`) before
    approval, or label them in the table as "not measured" in plain words.

15. **LOD defaults change existing content silently.** `.meta` default `lod.count` 3 for models over 500 triangles
    (plan:477) applies to every existing model in the shooter, Third Person and Dead Signal. Drawing changes there may
    alter existing capture tests (a test weakened if its reference is re-recorded) and add load time on the phone for
    games outside this milestone. *Fix:* default `lod.count` to 1 unless the `.meta` asks, or make the default on only
    for projects that opt in; state that no existing `.meta` is rewritten and that existing capture references are not
    re-recorded.

16. **The cut list contradicts its own "Not cut" line.** "Not cut: slices 1a-1c, 2a-2c, 3" (plan:804), but cut items 2
    (parts of 2c), 5 (parts of 3) and 7 (parts of 1a) cut from them. Item 2 also cuts "per-instance hide", which the
    brief names in slice 2 (brief:57) and criterion 12 requires (plan:781); item 7 cuts the Asset Browser clipper, which
    the brief names in slice 1 ("clipped lists", brief:53). *Fix:* reword to "Not cut, except the parts named above";
    for each cut item name the acceptance criterion it fails and that the report will list it as a deviation; consider
    moving per-instance hide and the Asset Browser clipper below items 3-6, since the brief asks for them explicitly.

17. **Houdini conventions are "from memory" and decide the import format.** Y up, right-handed, `orient` x y z w,
    SRT order (plan:306) are not verified, and a wrong quaternion order or pivot convention breaks every import.
    *Fix:* in slice 5, require a real Houdini export sample (or the user's confirmation) as evidence, and add a test file
    with a known rotation (e.g. 90 degrees about Y) whose expected engine transform is asserted.

18. **The fuzz CTest makes Python a test-time requirement.** No existing test calls Python (`Tests/CMakeLists.txt`,
    `cmake/GameEngineTesting.cmake`: no match, read). `fuzz_tests.district_smoke` (plan:579) and generator-based tests
    would be the first. Not a third-party library, but a new build/test requirement. *Fix:* say so in decision 3's
    neighbourhood or a new decision, with `find_package(Python3)` and the test skipped (not failed) when Python is
    absent; or write the smoke case in C++ that calls the generator's output committed as a fixture.

19. **The report is not planned in the brief's shape.** Slice 9 only says the report is written and "Section 8 table
    filled" (plan:612). The brief lists: verdict, built by slice and commit, decisions taken, acceptance table with
    result and evidence under `docs/evidence/m12-*` for each criterion, deviations, not verified and why, known issues,
    decisions left, build and test results, measured vs reasoned vs not checked (brief:100-104). Several criteria point
    to tests only, not to an `m12-*` folder (crit. 2, 3, 4, 8, 11, 12, 13, 20). *Fix:* list the report's sections in
    slice 9, and give every criterion in section 8 an evidence folder (test logs saved under `m12-builds/` or the
    slice's folder).

20. **Smaller points.**
    - Criterion 10's "today about 548 and 429 ms" (plan:779) come from `baseline.md:117` (MCP round trips minus
      overhead, reasoned) while 1.4 reports measured 349 + 147 = 496 ms load and 441 ms save (plan:206-207,
      `scale_costs.md:59-60`). Use the measured figures, or say why the other.
    - 1.5 calls the bridge "the same finding as 1.4 #9" but gives 16.7 ms against 12.2 ms (plan:209, 245); say the
      first is a headless tick difference with and without colliders (`physics_horde_axes.md:110`) and the second the
      `sync_entry` call alone.
    - Research notes' open question "whether replacing/forking Filament is ever on the table" is not answered; one
      line in 1.2 or section 10 would close it.
    - The generator under `tools/district/` is untracked until slice 0 (plan:56); the brief says keep it. A loss before
      approval would lose the baseline's source; commit it with the plan if the user allows, or note it.
    - Timing asserts (criterion 8, "asserted < 4 ms") under `ctest -j 8` are exposed to load from other tests. Mark
      those cases `RUN_SERIAL` or assert with a stated margin, and record the measured value.
    - The `INSTANCES` record: an older reader refuses it by name — read and correct (`Serialization.cpp:495-497`,
      "Unsupported component kind '<kind>'"); the `I` lines sit inside one counted record, so the reader's
      `components > per_entity * entities` limit (`:478`) is unaffected; say so in 2.1.
    - Decision 4's alternative C dismisses Continuum Crowds as "too heavy for 500 agents on a phone" with no number;
      mark it reasoned.

## C. Internal consistency checked and found fine

- Slice numbering follows the brief's 1-9, with 0 and lettered sub-slices; every cross-reference (cut list 2, 3, 6;
  decision 7; slice 9; section 11) points at the right item.
- Every decision (1-9) has a recommended option and at least one alternative.
- The cut list puts slice 8 first, as the brief requires.
- The out-of-scope list repeats the brief's list in full.
