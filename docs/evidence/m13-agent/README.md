# Milestone 13, criterion 13: an agent, a planted bug and a planted slow script

Run once, 2026-12-26, on a Ryzen 7 5800X (the hidden editor draws with a GeForce RTX 3080), Release.

| File | What it is |
|---|---|
| `plant.py` | Makes the project from the Physics Shooter: the 500 movers of `script_stress.scene` run ten scripts, `Lift0` to `Lift9`. A draw picks one name in one script and exchanges two of its letters, and gives one Lift needless work in its tick. It starts a hidden editor on the project |
| `call.py` | One MCP call through `engine_mcp.exe`, as a client makes it |
| `calls.txt` | Every call of the run and its answer, long ones cut |
| `planted.json` | What was planted, read after the last call |

**Both were found and mended with the MCP tools alone, in 23 calls** (one of them refused, for a mistaken argument):
- **The bug:** the first `scripts_check` named it: `Scripts/Lift2.lua`, line 14, column 18, "an Entity has no 'dynamci'; did you mean
  'dynamic'?". Play gave no error for it, as reading a field an entity does not have gives nil, so only the checker shows it. (The line it
  guards, a warning, would never have been printed.)
- **The slow script:** after 130 ticks of Play the first row of `script_profile` was `/Game/Scripts/Lift1`, `tick`, 1.382 ms a tick, 48.3 % of
  the scripts' time; the next script took 0.112. `script_read` showed a text joined 139 times in each tick and never used.
- **After two `script_write`:** `scripts_check` has 15 of 15 clean, `Lift1` takes 0.093 ms a tick and the same instructions as the other nine, all scripts
  1.57 ms instead of 2.86, and Play has no error. The PC's load was not noted; the instructions do not depend on it.

What it does not show: the agent was the one that wrote `plant.py`, in the same session. It did not know which script, which name or which
work was drawn, but it knew the kinds. One run of one draw; a slip that the checker is silent about would have taken longer or been missed.
