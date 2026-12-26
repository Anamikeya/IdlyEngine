"""What recording scripts costs (Milestone 13, slice 1a):

    python -I bench.py <script_benchmark.exe> <script_benchmark.exe of slice 0's commit> [<runs>] > runs.txt

Three ways in turn, five runs each unless told: `old` is slice 0's program, `off` this one without recording, `on` with it.
on - off is what recording costs; off - old is what the slice costs a game that records nothing. Nothing else should be running;
the PC's CPU load just before, during and just after is printed (this program's own thread is 6 % of 16 threads).
"""
import ctypes
import pathlib
import re
import statistics
import subprocess
import sys
import time

ENTITIES, TICKS = 500, 600
RUNS = int(sys.argv[3]) if len(sys.argv) > 3 else 5
new, old = (str(pathlib.Path(p).resolve()) for p in sys.argv[1:3])
base = ["--entities", str(ENTITIES), "--ticks", str(TICKS)]
commands = {"old": [old, *base], "off": [new, *base], "on": [new, *base, "--record"]}


def cpu_times():
    idle, kernel, user = (ctypes.c_ulonglong() for _ in range(3))
    ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
    return idle.value, kernel.value + user.value  # The kernel's time includes the idle time.


def load_since(before):
    now = cpu_times()
    return 100 * (1 - (now[0] - before[0]) / (now[1] - before[1]))


def load_now():
    before = cpu_times()
    time.sleep(3)
    return load_since(before)


values, recorded = {}, ""
before = load_now()
start = cpu_times()
for run in range(RUNS):
    order = list(commands)
    for which in order[run % 3:] + order[:run % 3]:
        out = subprocess.run(commands[which], capture_output=True, text=True, creationflags=0x08000000, check=True).stdout
        recorded = out if which == "on" else recorded
        for name, errors, pre, after in re.findall(r"^(\w+)\s+instances \d+ errors (\d+) .*?physics ([\d.]+) ms mean .*?after ([\d.]+) ms", out, re.M):
            if errors != "0":
                sys.exit(f"{name}: {errors} script errors")
            for part, value in (("before physics", pre), ("after physics", after)):
                values.setdefault(f"{name}: {part}", {w: [] for w in commands})[which].append(float(value))
during = load_since(start)

print("commands: script_benchmark", *base, "[--record]")
print(f"CPU load of the whole PC: {before:.0f} % before, {during:.0f} % during, {load_now():.0f} % after")
print(f"\nms a tick (mean of a run's 600 ticks): the median of {RUNS} runs, and their spread (max - min)\n")
print(f"{'':24} {'old':>17} {'off':>17} {'on':>17} | {'off-old':>8} {'ns a call':>9} | {'on-off':>8} {'ns a call':>9}")
for name, ways in values.items():
    m = {w: statistics.median(v) for w, v in ways.items()}
    cells = " ".join(f"{m[w]:8.4f} ({max(v) - min(v):.4f})" for w, v in ways.items())
    per_call = [f"{d * 1e6 / ENTITIES:9.0f}" if "before" in name and not name.startswith("none") else " " * 9 for d in (m["off"] - m["old"], m["on"] - m["off"])]
    print(f"{name:24} {cells} | {m['off'] - m['old']:+8.4f} {per_call[0]} | {m['on'] - m['off']:+8.4f} {per_call[1]}")
print("\nevery run\n")
for name, ways in values.items():
    for which, runs in ways.items():
        print(f"{name:24} {which:4} " + " ".join(f"{value:.4f}" for value in runs))
print("\nthe last recorded run's own output\n")
print(recorded, end="")
