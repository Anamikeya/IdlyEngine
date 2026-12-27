"""What scripts cost, with the spread (Milestone 13, slice 0):

    python -I bench.py <script_benchmark.exe> [<another script_benchmark.exe>] > runs.txt

Ten runs, in turn for A and B. With one program both are the same, so their difference is noise: what a comparison of two
medians of 5 can show by chance. With two (a later slice's) it is the comparison itself. Nothing else should be running;
the PC's CPU load just before, during and just after is printed (this program's own thread is 6 % of 16 threads).
"""
import ctypes
import pathlib
import re
import statistics
import subprocess
import sys
import time

RUNS, ENTITIES = 5, 500
COMMAND = ["--entities", str(ENTITIES), "--ticks", "600"]
programs = {"A": str(pathlib.Path(sys.argv[1]).resolve()), "B": str(pathlib.Path(sys.argv[-1]).resolve())}
units = {"clock_read_ns": "ns", "clock_two_reads_and_a_row_ns": "ns", "clock_step_ns": "ns", "snapshot_ms": "ms", "bus_moves_ms": "ms"}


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


values = {}  # name -> {"A": [...], "B": [...]}
before = load_now()
start = cpu_times()
first = ""
for run in range(2 * RUNS):
    which = "AB"[(run + run // 2) % 2]  # A B B A A B B A A B: neither is always the later one.
    out = subprocess.run([programs[which], *COMMAND], capture_output=True, text=True, creationflags=0x08000000, check=True).stdout
    first = first or out
    found = {name: float(value) for name, value in re.findall(r"^(\w+_(?:ns|ms)) ([\d.]+)$", out, re.M)}
    for name, errors, pre, after in re.findall(r"^(\w+)\s+instances \d+ errors (\d+) .*?physics ([\d.]+) ms mean .*?after ([\d.]+) ms", out, re.M):
        if errors != "0":
            sys.exit(f"{name}: {errors} script errors")
        found[f"{name}: before physics"], found[f"{name}: after physics"] = float(pre), float(after)
    for name, value in found.items():
        values.setdefault(name, {"A": [], "B": []})[which].append(value)
during = load_since(start)

print("command: script_benchmark", *COMMAND)
print(f"CPU load of the whole PC: {before:.0f} % before, {during:.0f} % during, {load_now():.0f} % after")
print("programs: " + ("one, run as both A and B" if programs["A"] == programs["B"] else "two, A and B"))
print("\nms a tick (mean of a run's 600 ticks); all 10 runs, then the medians of A's 5 and B's 5\n")
print(f"{'':30} {'median':>8} {'min':>8} {'max':>8} {'max-min':>8} | {'A':>8} {'B':>8} {'B-A':>8}  {'B-A as ns a call':>16}")
for name, runs in values.items():
    every = sorted(runs["A"] + runs["B"])
    a, b = statistics.median(runs["A"]), statistics.median(runs["B"])
    a_call = f"{(b - a) * 1e6 / ENTITIES:16.0f}" if "before physics" in name else ""
    print(f"{name:30} {statistics.median(every):8.4f} {every[0]:8.4f} {every[-1]:8.4f} {every[-1] - every[0]:8.4f} | "
          f"{a:8.4f} {b:8.4f} {b - a:+8.4f}  {a_call}")
print("\nevery run, in the order run")
for name, runs in values.items():
    for which in "AB":
        print(f"{name:30} {which} " + " ".join(f"{value:.4f}" for value in runs[which]))
print("\nthe first run's own output\n")
print(first, end="")
