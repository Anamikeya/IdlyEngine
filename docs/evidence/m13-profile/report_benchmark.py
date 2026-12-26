# Milestone 13, slice 1b: what recording costs a call in script_benchmark, off and on in turn, with the PC's CPU load
# before each round. Prints every run, the medians, and the least and most of the rounds' own differences.
#   python -I report_benchmark.py <folder of script_benchmark.exe> [rounds]
import collections, os, re, statistics, subprocess, sys

exe = os.path.join(os.path.abspath(sys.argv[1]), "script_benchmark.exe")
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 5
entities = 500

def load():
    out = subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_Processor).LoadPercentage"], capture_output=True, text=True).stdout
    return out.strip()

times = collections.defaultdict(lambda: ([], []))
loads = []
for _ in range(rounds):
    loads.append(load())
    for record in (0, 1):
        out = subprocess.run([exe, "--entities", str(entities), "--ticks", "600"] + ["--record"] * record, capture_output=True, text=True, check=True).stdout
        for line in out.splitlines():
            found = re.match(r"(\w+)\s+instances.*scripts before physics ([0-9.]+) ms.*after ([0-9.]+) ms", line)
            if found: times[found[1]][record].append(float(found[2]) + float(found[3]))
loads.append(load())
print(f"script_benchmark --entities {entities} --ticks 600 [--record], {rounds} runs each, in turn; ms a tick before and after physics")
print("ns: on less off, an instance: of the medians, and in brackets the least and most of one round")
print("CPU load before each round and after the last, %:", " ".join(loads))
for name, (off, on) in times.items():
    pairs = [(b - a) / entities * 1e6 for a, b in zip(off, on)]
    print(f"{name}: {(statistics.median(on) - statistics.median(off)) / entities * 1e6:.0f} ns [{min(pairs):.0f} to {max(pairs):.0f}]")
    print("  off", " ".join(f"{t:.4f}" for t in off))
    print("  on ", " ".join(f"{t:.4f}" for t in on))
