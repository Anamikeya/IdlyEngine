# Milestone 13, slice 3a: what the debugger costs a script's call, after m13-profile/record_series.py.
# First, unarmed: the script_benchmark of the commit before the slice against the slice's, neither with a debugger. Each
# round runs before, after and before again, each in a process of its own, in an order drawn for the round. Then, of
# the slice's program alone, what a debugger costs: attached without a breakpoint, armed with one that no line reaches, and with
# one on the same line numbers in another script, each less none; and, since slice 3b, with one on every line with a condition
# that never holds.
# Of the rounds' differences it gives the median, with a 95 % interval from 10,000 resamples of the rounds.
# The CPU's load comes from the system's own counters, over each round: this program's one thread is about 6 % of 16.
#   python -I debug_series.py <folder of the earlier script_benchmark.exe> <folder of the slice's> [rounds] [rounds armed]
import ctypes, os, random, re, statistics, subprocess, sys, time

before, after = (os.path.join(os.path.abspath(folder), "script_benchmark.exe") for folder in sys.argv[1:3])
rounds = int(sys.argv[3]) if len(sys.argv) > 3 else 100
rounds_armed = int(sys.argv[4]) if len(sys.argv) > 4 else 30
entities, ticks = 500, 600
draw = random.Random(13)

def system_times():
    idle, kernel, user = (ctypes.c_uint64() for _ in range(3))
    ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
    return idle.value, kernel.value + user.value

def load_since(start):
    now = system_times()
    return 100 * (1 - (now[0] - start[0]) / (now[1] - start[1]))

def run(name, exe, *more):
    out = subprocess.run([exe, "--entities", str(entities), "--ticks", str(ticks), "--only", name, *more], capture_output=True, text=True, check=True).stdout
    found = re.search(r"scripts before physics ([0-9.]+) ms.*after ([0-9.]+) ms", out)
    looked = re.search(r"([0-9.]+) lines looked at", out)
    return (float(found[1]) + float(found[2])) / entities * 1e6, looked and looked[1] # ns an instance and tick: one call.

def interval(values):
    medians = sorted(statistics.median(draw.choices(values, k=len(values))) for _ in range(10000))
    return medians[250], medians[9749]

def series(name, ways, count, compared):
    start = system_times(); time.sleep(3)
    quiet = load_since(start)
    times, loads, lines = {way: [] for way in ways}, [], {}
    for _ in range(count):
        start = system_times()
        order = list(ways)
        draw.shuffle(order)
        for way in order:
            took, lines[way] = run(name, *ways[way])
            times[way].append(took)
        loads.append(load_since(start))
    start = system_times(); time.sleep(3)
    print(f"\n{name}, {count} rounds: CPU load {quiet:.0f} % just before, {load_since(start):.0f} % just after; while running median {statistics.median(loads):.0f} %, most {max(loads):.0f} %")
    for way, values in times.items():
        print(f"  {way}: median {statistics.median(values):.0f} ns a call, least {min(values):.0f}, most {max(values):.0f}" + (f"; {lines[way]} lines looked at" if lines[way] else ""))
    for a, b in compared:
        pairs = [x - y for x, y in zip(times[a], times[b])]
        low, high = interval(pairs)
        print(f"  {a} less {b}: {statistics.median(pairs):.1f} ns, 95 % interval {low:.1f} to {high:.1f}")
    return times

print(f"script_benchmark --entities {entities} --ticks {ticks} --only <script>, each round in a drawn order, one run after another")
print("\nUNARMED: the program before the slice, and the slice's")
for name in ("empty", "mover"):
    times = series(name, {"before": (before,), "after": (after,), "before again": (before,)}, rounds, [("after", "before"), ("before again", "before")])
    both = [on - (a + b) / 2 for on, a, b in zip(times["after"], times["before"], times["before again"])]
    low, high = interval(both)
    print(f"  after less the mean of both before: {statistics.median(both):.1f} ns, 95 % interval {low:.1f} to {high:.1f}", flush=True)
print("\nARMED: the slice's program")
for name in ("empty", "mover"):
    series(name, {"none": (after,), "attached": (after, "--debug", "attached"), "armed": (after, "--debug", "armed"), "same line numbers": (after, "--debug", "same_line"),
        "condition": (after, "--debug", "condition")},
        rounds_armed, [("attached", "none"), ("armed", "none"), ("same line numbers", "none"), ("condition", "none")])
    sys.stdout.flush()
