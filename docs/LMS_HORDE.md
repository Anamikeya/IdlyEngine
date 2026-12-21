# Hordes for Last Man Standing

Last Man Standing (LMS) needs zombie hordes on levels far larger than the Physics Shooter's arena: thousands of agents
over a district, most of them unaware until something draws them, limbs shot off, and pacing that builds and breaks
like Left 4 Dead's. This note compares what the engine has with what LMS needs, ranks the gaps, and says what this
branch built. It is work on top of Milestone 11, not a milestone of its own.

## What the engine had

`Engine/Horde` (Milestone 9) simulates a horde as one group: a flow field over the whole level rebuilt five times a
second, a spatial hash that keeps agents apart, spawners with rates and limits, attacks, flinches and deaths,
deterministic from a seed. `Engine/Runtime/horde_parts` draws the nearest agents skinned and the rest as instanced
crowds from baked vertex animation, and Milestone 11 draws them between ticks. Scripts reach it through
`engine.horde`; MCP reaches it only through `game_state`'s counts and through `entity_set` on a `horde_spawner`.

Measured here (GCC 13, `-O2`, a container, not the user's PC; the `a_district_sized_level_stays_cheap_with_a_range`
test prints its own): 1,000 to 4,000 agents step in 1 to 3 ms, but one flow-field rebuild took about 13 ms on a
200 m level and about 90 ms on a 500 m level, five times a second.

## The gaps, ranked

| # | Gap | Impact on LMS | Effort | This branch |
|---|---|---|---|---|
| 1 | Every agent always knows where every player is. No idle, wander, sight, hearing or losing a target | High: the core of a believable zombie city, and of its cost | Medium | **Built** |
| 2 | The flow field covers the whole level at 0.5 m, rebuilt 5 times a second: a district costs tens of ms | High: blocks district-sized levels | Low | **Built** (a range) |
| 3 | No limbs: damage is one health number. No crawlers, no head shots, no events for gore | High: dismemberment is an LMS pillar | Medium | **Built** (simulation and events) |
| 4 | No AI director: spawners run at fixed rates | High: pacing decides whether hordes feel good | Medium | **Built** |
| 5 | Finding an agent by id walked the arrays: every hit was O(n) | Medium at thousands of agents | Low | **Built** |
| 6 | No gore on screen: missing limbs are not hidden on the model, no gibs, no wound decals | High | High (renderer, assets) | Next |
| 7 | MCP sees no horde detail: no tool for agents, the director or a noise | High for an agent-first engine | Low to medium | Next |
| 8 | No district streaming: one scene, one horde grid, loaded whole | High for the Mumbai districts | High | Next (Milestone 12's district work) |
| 9 | Agents act alone: no contagion (one sees you, the pack turns), no climbing or vaulting, no doors | Medium | Medium | Later |
| 10 | No horde profiling view in the editor (agents, aware count, step and flow times over time) | Medium | Low | Later |

`horde.cpp` also failed to compile with GCC (`std::exchange` without `<utility>`); fixed.

## What was built

All of it in `engine_horde` (plain C++, still deterministic) and wired into the game rules and Lua. Every new
`horde_spawner` value is off by default, so existing scenes play exactly as before: an always-aware horde draws the
same random numbers and moves bit for bit as it did (checked against Milestone 11's code).

**Noticing** (`AgentKind::sight_range` and friends). An agent with a sight range starts `Idle`, shuffling about. It
notices a target that is in range, in its view and not behind a wall, or one within touching distance in any
direction; a hit makes it aware too. Unaware agents look round four times a second, spread over the horde. A
`noise(at, radius, alert)` sends unaware agents within reach to look (`Investigate`), or with `alert` makes them chase.
An aware agent that loses its target for `forget_seconds` goes to where it last saw one, then gives up. New states
`Idle` and `Investigate` and the event `Alerted` come after the old values, so nothing that stored them changes.

**Range** (`Settings::flow_range`). The flow field stops that far from the targets; agents beyond it head straight for
their target. On a 400 m level with a block every 20 m, 2,000 agents and four players, a 40 m range reaches about
9,500 of 640,000 cells and one rebuild takes about 1.5 ms here.

**Limbs** (`damage_part`, `part_at`, `lost_parts`). A head hit takes `head_multiplier` times the damage. An arm or a
leg has its own `limb_health`; when it runs out the limb comes off (a `Dismembered` event with the part) and the agent
takes `limb_share` of each hit there. A leg off makes a crawler (`crawl_speed`, half that with both); each arm off
takes a quarter off its attacks. `Hit` and `Died` events now say where. In the game, when a spawner has
`limb_health` or `head_multiplier` set, a shot lands on the part at the height and side it struck.

**The AI director** (`engine/horde/director.h`, the `horde_director` behavior). Intensity from 0 to 1 rises with
damage the players take, kills close to them and agents crowding them, and decays. Phases: build up (spawners at their
own rate), peak (three times, and a call that sends unaware agents within 40 m of each player to look), fade and relax
(no spawning). It changes only rates, never whether a spawner is on, so scripts keep control.

### Scene values

`horde_spawner` adds: `sight_range` (0: always aware), `sight_angle` (140), `hearing` (1), `forget` (6),
`wander_speed` (0.45), `shot_noise` (30: metres a shot is heard; the loudest spawner's counts), `limb_health`
(0: no limbs come off), `head_multiplier` (1), `crawl_speed` (0.6) and `flow_range` (0: the whole level; the largest
any spawner gives).

`horde_director`, one per scene: `peak_at` (0.8), `peak_seconds` (12), `relax_below` (0.3), `relax_seconds` (25),
`build_up_rate` (1), `peak_rate` (3), `call_radius` (40), `call_alerts` (0), `per_damage` (0.02), `per_kill` (0.03),
`per_near` (0.01), `near_radius` (6), `decay` (0.06). It runs only while the round is on.

### Lua

`engine.horde.noise(point, radius[, alert])`, `engine.horde.director()` (`phase`, `intensity`, `peaks`, or `nil`)
and `engine.horde.add_intensity(amount)`; see `docs/SCRIPTING.md` and `docs/lua/engine.lua`.

## Verification

| What | Status |
|---|---|
| `horde_tests`: 31 cases (8 old, 16 noticing, limbs, range and lookup, 7 director) | Runtime verified on Linux GCC 13 with the engine's warning flags, no warnings |
| Always-aware horde identical to Milestone 11's from the same seed | Runtime verified (a hash of 900 ticks of positions and yaws) |
| `gameplay_tests`: 4 new cases (defaults unchanged, a shot heard, shots on parts, the director) | Runtime verified on Linux |
| `script_world_tests` (1 new), `scripting_tests`, `script_stub_tests` | Runtime verified on Linux |
| Windows MSVC build and the full CTest run | Not tested: this was done away from the Windows machine. Run `tools\msvc.cmd` builds and `ctest` before merging |
| Editor, player, renderer, Android | Not built (no Filament here); none of their files changed |

On Linux, `gameplay_tests.a_horde_spawns_once_the_round_starts_goes_round_a_wall_and_hurts_the_player` fails with and
without this branch (the Linux preset is unverified), as do 10 cases in `physics_scene_tests`, `remote_tests` and
`asset_tests`, which do not link the horde.

## Next

1. **MCP.** A `horde_state` tool (agents by state, aware and crawling counts, the director's phase and intensity, step
   and flow times) and `horde_noise` / `director_set`, plus the same in `game_state` (`Engine/Player/src/headless.cpp`).
2. **Gore on screen.** Hide lost limbs per agent in `horde_parts` (bone scale to zero on the skinned copies, a mask
   attribute on the crowd), a crawl clip for crawlers, and `horde_dismember_effect` for the `Dismembered` event.
3. **Contagion and packs.** An aware agent alerts unaware ones near it through the spatial hash.
4. **District streaming** with Milestone 12: horde cells that sleep and wake with the player, agents kept as counts
   in sleeping cells, and a flow field per streamed area.
