# Milestone 13, slice 3e: what a frame of the editor takes while a script is stopped, with the Script Debugger and the Script
# Editor open, beside the same scene playing with the Script Editor open. The hidden editor (no window, no settings) plays the
# Physics Shooter; stopped, its Gate is held at line 56 for the whole run. In turn, each run a process of its own.
#   python -I panel_bench.py <folder of engine_editor.exe> [runs of each, 5] [seconds, 10]
import os, pathlib, shutil, statistics, subprocess, sys, tempfile

bin = os.path.abspath(sys.argv[1])
runs, seconds = int(sys.argv[2]) if len(sys.argv) > 2 else 5, sys.argv[3] if len(sys.argv) > 3 else "10"
sample = pathlib.Path(__file__).resolve().parents[3] / "Samples" / "PhysicsShooter"
scratch = tempfile.mkdtemp(prefix="m13-stopped-")
log = os.path.join(scratch, "perf.txt")
load = lambda: subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).LoadPercentage"], capture_output=True, text=True).stdout.strip()
names = {"mean": "frame_ms_mean", "p99": "frame_ms_p99", "longest": "frame_ms_max", "debugger": "panel_script_debugger_ms_mean", "editor": "panel_script_editor_ms_mean", "drawn": "frames_drawn"}
try:
    print("CPU load before:", load(), "%")
    seen = {state: {name: [] for name in names} for state in ("playing", "stopped")}
    for run in range(runs):
        for state, got in seen.items():
            stop = ["--break-at", "/Game/Scripts/Gate:56"] if state == "stopped" else []
            done = subprocess.run([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", os.path.join(scratch, "cfg"), "--project", str(sample), "--scene", str(sample / "physics_shooter.scene"),
                                   "--open-script", "Scripts/Gate.lua:56", *stop, "--perf-run", seconds, "--perf-log", log], cwd=bin, capture_output=True, text=True, creationflags=0x08000000)
            assert done.returncode == 0, done.stderr
            lines = dict(line.split(" ", 1) for line in open(log, encoding="utf-8").read().splitlines() if " " in line)
            assert ("script_stopped_at" in lines) == (state == "stopped"), lines.get("script_stopped_at")
            for name, key in names.items(): got[name].append(float(lines.get(key, 0)))
            panel = f"; the debugger's panel {got['debugger'][-1]:.3f} ms a frame, longest {float(lines['panel_script_debugger_ms_max']):.3f}, {lines['panel_script_debugger_values']} values" if stop else ""
            print(f"run {run + 1}, {state}{' at ' + lines['script_stopped_at'] if stop else ''}: a frame {got['mean'][-1]:.2f} ms, 99th percentile {got['p99'][-1]:.2f}, longest {got['longest'][-1]:.2f} of {got['drawn'][-1]:.0f}; "
                  f"the Script Editor {got['editor'][-1]:.3f} ms{panel}", flush=True)
    for state, got in seen.items():
        print(f"{state}, medians: a frame {statistics.median(got['mean']):.2f} ms, 99th percentile {statistics.median(got['p99']):.2f}, longest {statistics.median(got['longest']):.2f} "
              f"(longest of all {max(got['longest']):.2f}); the debugger's panel {statistics.median(got['debugger']):.3f} ms, the Script Editor {statistics.median(got['editor']):.3f} ms")
    print("CPU load after:", load(), "%")
finally:
    shutil.rmtree(scratch, ignore_errors=True)
