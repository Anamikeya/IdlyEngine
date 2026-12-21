"""Issue 9 again (fix F3): hordewrap projects of 256, 257 and 300 spawners, 60 headless ticks each; prints the score
and kills from the last state. Spawner 0 gives 7 points, spawner 256 gives 1000; each makes 5 agents.

    python -I hordewrap_run.py <bin> <scratch> <log>
"""
import json
import pathlib
import subprocess
import sys

BIN, SCRATCH, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
GEN = pathlib.Path(__file__).resolve().parents[3] / "horde-scripting" / "tools" / "gen.py"
lines = []
for spawners in (256, 257, 300):
    project = subprocess.run([sys.executable, "-I", str(GEN), str(SCRATCH), "hordewrap", str(spawners)], capture_output=True, text=True,
                             check=True).stdout.strip()
    state = SCRATCH / f"hordewrap_{spawners}.json"
    run = subprocess.run([str(BIN / "engine_player.exe"), "--headless", project, "--ticks", "60", "--state", str(state)], capture_output=True, text=True)
    game = json.loads(state.read_text().splitlines()[-1])["game"]
    expected = 35 + (5000 if spawners > 256 else 0)
    lines.append(f"{spawners} spawners | exit {run.returncode} | score {game['score']} (spawner 0: 5 x 7, spawner 256: 5 x 1000 -> {expected}) | "
                 f"kills {game['horde_kills']} | alive {game['horde_alive']} | stderr {run.stderr.strip()!r}")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
print("\n".join(lines))
