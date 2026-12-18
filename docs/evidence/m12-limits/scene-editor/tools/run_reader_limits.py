"""Loads each reader-limit case (gen.py limits) in the headless player for one tick and records what happened.

    python -I run_reader_limits.py <bin folder> <limits project folder> <log file>
"""
import pathlib
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

BIN, PROJECT, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
lines = ["case | bytes | exit | wall ms | peak working set | stderr (first line) | state phase"]
for scene in sorted(PROJECT.glob("*.scene")):
    if scene.name == "district.scene":
        continue
    state = PROJECT / "state.json"
    if state.exists():
        state.unlink()
    r = measure.run([str(BIN / "engine_player.exe"), "--headless", str(PROJECT), "--scene", scene.name, "--ticks", "1",
                     "--state", str(state), "--user-dir", str(PROJECT / "user")], cwd=str(BIN), timeout=300)
    phase = ""
    if state.exists():
        text = state.read_text(encoding="utf-8")
        at = text.find('"phase":"')
        phase = text[at + 9:text.find('"', at + 9)] if at >= 0 else "?"
    err = r["stderr"].strip().splitlines()
    line = (f"{scene.stem} | {scene.stat().st_size} | {r['exit']} | {r['wall_ms']:.0f} | {measure.mib(r['peak_ws'])} | "
            f"{err[0] if err else ''} | {phase}{' | KILLED ' + r['killed'] if r['killed'] else ''}")
    lines.append(line)
    print(line, flush=True)
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
