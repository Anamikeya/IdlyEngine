"""Plays the sandbox projects of gen.py headless and reports what the sandbox did (Milestone 12 limits, horde-scripting).

    python -I sandbox.py <bin> <scratch> <log> <ticks> <case>...

A case is `name:key=value,key=value` (the options of `gen.py sandbox`), e.g. `loop:mode=loop` or
`near4:mode=near,arg=4900000,copies=4`. Each is played for <ticks> ticks (and for 1 tick, to subtract loading). Prints and
appends one block per case: wall times, the extra time per tick over the 1-tick run, peak working set, exit, the script
error count and the first distinct error texts, and the instances' properties (Sandbox: ticks it got through, note;
Victim: ticks it got through).
"""
import json
import pathlib
import subprocess
import sys

sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import measure  # noqa: E402

bin_, scratch, log, ticks = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]), int(sys.argv[4])
out = []
for case in sys.argv[5:]:
    name, _, opts = case.partition(":")
    args = [o for o in opts.split(",") if o]
    project = pathlib.Path(subprocess.run([sys.executable, "-I", str(HERE / "gen.py"), str(scratch), "sandbox", "1"] + args,
                                          capture_output=True, text=True, check=True).stdout.strip())
    rows = {}
    for t in (1, ticks):
        state = project / f"state_{t}.json"
        r = measure.run([str(bin_ / "engine_player.exe"), "--headless", str(project), "--ticks", str(t), "--state", str(state)],
                        cwd=str(bin_), timeout=600)
        data = json.loads(state.read_text(encoding="utf-8")) if state.exists() and state.stat().st_size else None
        rows[t] = (r, data)
    r, data = rows[ticks]
    lines = [f"== {name} ({', '.join(args)}), {ticks} ticks",
             f"wall@1 {rows[1][0]['wall_ms']:.0f} ms, wall@{ticks} {r['wall_ms']:.0f} ms, extra per tick "
             f"{(r['wall_ms'] - rows[1][0]['wall_ms']) / max(ticks - 1, 1):.1f} ms, peak working set {measure.mib(r['peak_ws'])}, "
             f"exit {r['exit']}{' KILLED ' + r['killed'] if r['killed'] else ''}"]
    if r["stderr"].strip():
        lines.append("stderr: " + r["stderr"].strip()[:400])
    if data:
        lines.append(f"script_error_count {data.get('script_error_count')}")
        seen = []
        for e in data.get("script_errors", []):
            text = f"{e.get('script')}:{e.get('line')}: {e.get('text', e.get('message'))}"[:300]
            if text not in seen:
                seen.append(text)
        lines += ["  error: " + s for s in seen[:4]]
        for s in data.get("scripts", []):
            p = dict(s.get("properties", {}))
            p.pop("template", None)
            if isinstance(p.get("note"), str) and len(p["note"]) > 60:
                p["note"] = p["note"][:60] + "..."
            lines.append(f"  instance {s.get('entity')} {s.get('script')}: {json.dumps(p)}")
    else:
        lines.append("no state written")
    print("\n".join(lines), flush=True)
    out += lines
with open(log, "a", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(out) + "\n")
