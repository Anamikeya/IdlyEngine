# Milestone 13, slice 2c: criterion 6 again, whether recording a call costs at most 100 ns. Earlier series of 5 to 20
# rounds gave 68 to 135 ns for the sample's Mover, whose runs differ from one another by more than that cost.
# Here each round runs the script three times, each in a process of its own: not recorded, recorded, and not recorded
# again, in an order drawn for the round. Of the rounds' differences it gives the median, with a 95 % interval from
# 10,000 resamples of the rounds. The second run without recording shows what the method says of no change: about 0.
# The CPU's load comes from the system's own counters, over each round: this program's one thread is about 6 % of 16.
#   python -I record_series.py <folder of script_benchmark.exe> [rounds] [script]...
import ctypes, os, random, re, statistics, subprocess, sys, time

exe = os.path.join(os.path.abspath(sys.argv[1]), "script_benchmark.exe")
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 100
names = sys.argv[3:] or ["mover", "empty"]
entities, ticks = 500, 600
draw = random.Random(13)

def system_times():
    idle, kernel, user = (ctypes.c_uint64() for _ in range(3))
    ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
    return idle.value, kernel.value + user.value

def load_since(start):
    now = system_times()
    return 100 * (1 - (now[0] - start[0]) / (now[1] - start[1]))

def run(name, record):
    out = subprocess.run([exe, "--entities", str(entities), "--ticks", str(ticks), "--only", name] + ["--record"] * record, capture_output=True, text=True, check=True).stdout
    found = re.search(r"scripts before physics ([0-9.]+) ms.*after ([0-9.]+) ms", out)
    return (float(found[1]) + float(found[2])) / entities * 1e6 # ns an instance and tick: one call.

def interval(values):
    medians = sorted(statistics.median(draw.choices(values, k=len(values))) for _ in range(10000))
    return medians[250], medians[9749]

print(f"script_benchmark --entities {entities} --ticks {ticks} --only <script>, {rounds} rounds of three runs in a drawn order, one after another")
for name in names:
    start = system_times(); time.sleep(3)
    before = load_since(start)
    times, loads = {"off": [], "on": [], "off again": []}, []
    for _ in range(rounds):
        start = system_times()
        order = list(times)
        draw.shuffle(order)
        for way in order: times[way].append(run(name, way == "on"))
        loads.append(load_since(start))
    start = system_times(); time.sleep(3)
    print(f"\n{name}: CPU load {before:.0f} % just before, {load_since(start):.0f} % just after; while running median {statistics.median(loads):.0f} %, most {max(loads):.0f} %")
    for way, values in times.items(): print(f"  {way}: median {statistics.median(values):.0f} ns a call, least {min(values):.0f}, most {max(values):.0f}")
    for what, less in (("recording (on less off)", ("on", "off")), ("no change (off again less off)", ("off again", "off"))):
        pairs = [a - b for a, b in zip(times[less[0]], times[less[1]])]
        low, high = interval(pairs)
        print(f"  {what}: {statistics.median(pairs):.1f} ns, 95 % interval {low:.1f} to {high:.1f}")
    both = [on - (a + b) / 2 for on, a, b in zip(times["on"], times["off"], times["off again"])]
    low, high = interval(both)
    print(f"  recording (on less the mean of both off): {statistics.median(both):.1f} ns, 95 % interval {low:.1f} to {high:.1f}")
    print("  rounds, on less off:", " ".join(f"{a - b:.0f}" for a, b in zip(times["on"], times["off"])))
