# Milestone 13, slice 3b: what the place of the code in memory does to a call's time, with nothing else changed. Links the
# build's own script_benchmark again with some bytes that nothing uses in front of all code, and times the empty script unarmed, the
# programs in an order drawn for each round, each less the one with nothing in front.
#   python -I docs/evidence/m13-debug/placement.py <scratch folder> [rounds]       from the repository's root, after a build
import os, random, re, statistics, subprocess, sys

scratch, rounds = os.path.abspath(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 40
build = os.path.abspath("build-m8-windows-msvc-release")
os.makedirs(scratch, exist_ok=True)

def msvc(command):
	batch = os.path.join(scratch, "run.cmd")
	with open(batch, "w", newline="\r\n") as file: file.write("@echo off\n" + command + "\n")
	return subprocess.run(f'cmd /c "tools\\msvc.cmd {batch}"', check=True, capture_output=True, text=True, errors="replace").stdout

line = [l for l in msvc(f"ninja -C {build} -t commands script_benchmark").splitlines() if "/out:bin\\script_benchmark.exe" in l][-1]
link = re.search(r"-- (\S+link\.exe .*?) && cd", line)[1]
sizes, programs = (0, 16, 32, 48, 64, 1040, 4096, 20016), {}
for size in sizes:
	program = os.path.join(scratch, f"front{size}.exe")
	here = re.sub(r"/(implib|pdb):\S+", "", link).replace("/out:bin\\script_benchmark.exe", f"/out:{program}")
	if size:
		source = os.path.join(scratch, f"front{size}.c")
		with open(source, "w") as file: file.write(f'#pragma section(".text$a", read, execute)\n__declspec(allocate(".text$a")) const unsigned char front[{size}] = {{1}};\n')
		msvc(f"cl /nologo /c /Fo{program}.obj {source}")
		here += f" {program}.obj /INCLUDE:front"
	msvc(f"cd /d {build}\n{here}")
	programs[size] = program

draw, times = random.Random(13), {size: [] for size in sizes}
for _ in range(rounds):
	for size in draw.sample(sizes, len(sizes)):
		out = subprocess.run([programs[size], "--entities", "500", "--ticks", "600", "--only", "empty"], check=True, capture_output=True, text=True).stdout
		times[size].append(float(re.search(r"scripts before physics ([0-9.]+) ms mean", out)[1]) * 1e6 / 500)
print(f"script_benchmark --entities 500 --ticks 600 --only empty, {rounds} rounds, unarmed; the same objects, only moved")
for size in sizes:
	less = [a - b for a, b in zip(times[size], times[0])]
	middle = sorted(statistics.median(draw.choices(less, k=len(less))) for _ in range(10000))
	print(f"  {size:6} bytes in front: median {statistics.median(times[size]):.0f} ns a call; less none {statistics.median(less):.1f} ns, 95 % interval {middle[250]:.1f} to {middle[9750]:.1f}")
