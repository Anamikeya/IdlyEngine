# Milestone 13, slice 1b: the unexplained rest on the Mover scene (script_stress.scene, 502 scripts), and what recording
# costs in the editor itself. No window is shown. Prints every run, then medians.
#   python -I report_bench.py <folder of the built programs> <the repository> [runs]
import os, re, shutil, statistics, subprocess, sys, tempfile

bin, repo = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
runs = int(sys.argv[3]) if len(sys.argv) > 3 else 5
sample = os.path.join(repo, "Samples", "PhysicsShooter")
scratch = tempfile.mkdtemp(prefix="m13-report-")

def load():
    out = subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).LoadPercentage"], capture_output=True, text=True).stdout
    return out.strip()
def perf(program, *more):
    log = os.path.join(scratch, "perf.txt")
    done = subprocess.run([os.path.join(bin, program), "--hidden", *more, "--perf-log", log], cwd=bin, capture_output=True, text=True)
    assert done.returncode == 0, done.stderr
    with open(log) as f: return f.read().splitlines()
def value(lines, key): return float(next(l for l in lines if l.startswith(key + " ")).split()[1])

try:
    print("CPU load before:", load(), "%")
    print(f"\neditor_remote_tests --run scripts_leave_under_a_tenth_of_their_time_unexplained, {runs} runs")
    rest = []
    for _ in range(runs):
        done = subprocess.run([os.path.join(bin, "editor_remote_tests.exe"), "--run", "scripts_leave_under_a_tenth_of_their_time_unexplained"], cwd=bin, capture_output=True, text=True)
        line = next(l for l in done.stdout.splitlines() if l.startswith("script_stress"))
        print("  " + line)
        rest.append(float(re.search(r"unexplained ([0-9.]+)", line)[1]))
        assert done.returncode == 0
    print(f"  unexplained rest: median {statistics.median(rest):.2f} %, {min(rest):.2f} to {max(rest):.2f} (limit 10)")

    print(f"\nengine_editor --hidden --scene script_stress.scene --perf-run 5 [--perf-scripts], {runs} runs each, in turn")
    times = {"off": [], "on": []}
    for _ in range(runs):
        for name, more in (("off", []), ("on", ["--perf-scripts"])):
            lines = perf("engine_editor.exe", "--config-dir", os.path.join(scratch, "cfg"), "--scene", os.path.join(sample, "script_stress.scene"), "--perf-run", "5", *more)
            times[name].append(value(lines, "script_tick_ms_mean"))
            print(f"  recording {name}: script_tick_ms_mean {times[name][-1]:.4f}" + (f", rest {value(lines, 'script_costs_rest_percent'):.2f} %" if more else ""))
    pairs = [(b - a) / 502 * 1e6 for a, b in zip(times["off"], times["on"])]
    off, on = statistics.median(times["off"]), statistics.median(times["on"])
    print(f"  medians: off {off:.4f}, on {on:.4f}, on less off {on - off:+.4f} ms a tick, {(on - off) / 502 * 1e6:+.0f} ns a scripted entity (one pair {min(pairs):.0f} to {max(pairs):.0f})")

    print("\nThe player's lines: engine_player --hidden --project Samples/PhysicsShooter --perf-run 20 --perf-ticks 300")
    for l in perf("engine_player.exe", "--project", sample, "--user-dir", os.path.join(scratch, "user"), "--perf-run", "20", "--perf-ticks", "300"):
        if l.startswith("script_"): print("  " + l)
    print("\nCPU load after:", load(), "%")
finally:
    shutil.rmtree(scratch, ignore_errors=True)
