# Milestone 13, slice 1c: what the Script Performance panel costs a frame. The hidden editor (no window, no settings) plays
# the scene of make_script_profile_scene.py (50 scripts, 10 instances each) under %TEMP% with the panel open, in timed
# runs in turn, of its whole-run view and of its last-5-seconds view. Everything it made is deleted again.
#   python -I panel_bench.py <folder of engine_editor.exe> [runs of each, 5] [seconds, 15]
import os, pathlib, shutil, statistics, subprocess, sys, tempfile

bin = os.path.abspath(sys.argv[1])
runs, seconds = int(sys.argv[2]) if len(sys.argv) > 2 else 5, sys.argv[3] if len(sys.argv) > 3 else "15"
maker = pathlib.Path(__file__).resolve().parents[3] / "Tests" / "Performance" / "make_script_profile_scene.py"
scratch = tempfile.mkdtemp(prefix="m13-panel-")
project, log = os.path.join(scratch, "project"), os.path.join(scratch, "perf.txt")
load = lambda: subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).LoadPercentage"], capture_output=True, text=True).stdout.strip()
names = {"mean": "panel_script_performance_ms_mean", "refresh": "panel_script_performance_refresh_ms_mean", "longest": "panel_script_performance_ms_max", "over": "panel_script_performance_frames_over_half_ms",
         "refreshes": "panel_script_performance_refreshes", "frames": "frames_drawn", "scripts": "script_tick_ms_mean"}
try:
    subprocess.run([sys.executable, "-I", str(maker), project], check=True)
    print("CPU load before:", load(), "%")
    seen = {view: {name: [] for name in names} for view in ("whole_run", "last_seconds")}
    for run in range(runs):
        for view, got in seen.items():
            commands = ["--run", "Window.ScriptPerformance"] + (["--run", "Window.ScriptPerformanceRecent"] if view == "last_seconds" else [])
            done = subprocess.run([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", os.path.join(scratch, "cfg"), "--scene", os.path.join(project, "main.scene"), "--perf-run", seconds,
                                   "--perf-scripts", *commands, "--perf-log", log], cwd=bin, capture_output=True, text=True, creationflags=0x08000000)
            assert done.returncode == 0, done.stderr
            lines = dict(line.split(" ", 1) for line in open(log, encoding="utf-8").read().splitlines() if " " in line)
            assert lines["panel_script_performance_view"] == view
            for name, key in names.items(): got[name].append(float(lines[key]))
            print(f"run {run + 1}, {view}: the panel {got['mean'][-1]:.4f} ms a frame over {got['frames'][-1]:.0f} frames; {got['refresh'][-1]:.4f} ms in the {got['refreshes'][-1]:.0f} "
                  f"that made its rows again; longest frame {got['longest'][-1]:.4f} ms, {got['over'][-1]:.0f} over 0.5 ms; scripts {got['scripts'][-1]:.3f} ms a tick", flush=True)
    for view, got in seen.items():
        median = {name: statistics.median(values) for name, values in got.items()}
        print(f"{view}, medians: {median['mean']:.4f} ms a frame, {median['refresh']:.4f} ms a frame that makes the rows again, longest {median['longest']:.4f} "
              f"({min(got['longest']):.4f} to {max(got['longest']):.4f}); over 0.5 ms: {sum(got['over']):.0f} of {sum(got['frames']):.0f} frames")
    print("CPU load after:", load(), "%")
finally:
    shutil.rmtree(scratch, ignore_errors=True)
