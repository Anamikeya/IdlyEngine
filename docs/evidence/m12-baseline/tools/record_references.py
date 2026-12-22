"""Records the headless JSON of the three games (Milestone 12, slice 0): the reference every later slice is compared with.

    python -I record_references.py <engine_player.exe> <folder to write>

Each case is `engine_player --headless <project> --scene <scene> --ticks T --state-every E [--input <file>]`, as
cases.txt beside the references lists them; the folder gets <case>.json and SHA256SUMS. script_stress and Dead Signal
are run too, for their hashes only (hash_only below): they are not among the three games of the rule.
"""
import hashlib
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[4]
PLAYER, OUT = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
NO_WINDOW = 0x08000000

# case, project, scene, ticks, state every, input file ("-": none)
CASES = [line.split() for line in (pathlib.Path(__file__).resolve().parent.parent / "reference_json" / "cases.txt")
         .read_text(encoding="utf-8").splitlines() if line and not line.startswith("#")]


def record(project, scene, ticks, every, given, state):
    command = [str(PLAYER), "--headless", str(REPO / project), "--scene", scene, "--ticks", ticks, "--state-every", every, "--state", str(state)]
    if given != "-":
        command += ["--input", str(REPO / given)]
    ran = subprocess.run(command, capture_output=True, text=True, creationflags=NO_WINDOW)
    if ran.returncode != 0:
        sys.exit(f"{' '.join(command)}: exit {ran.returncode}\n{ran.stderr}")
    if ran.stderr.strip():
        print(f"  {scene}, {ticks} ticks, said: {ran.stderr.strip()}")
    data = state.read_bytes()
    return hashlib.sha256(data).hexdigest(), len(data)


OUT.mkdir(parents=True, exist_ok=True)
sums = []
for case, project, scene, ticks, every, given in CASES:
    digest, size = record(project, scene, ticks, every, given, OUT / f"{case}.json")
    sums.append(f"{digest}  {case}.json")
    print(f"{digest}  {size:8d}  {case}")
(OUT / "SHA256SUMS").write_text("\n".join(sums) + "\n", encoding="utf-8", newline="\n")
with tempfile.TemporaryDirectory() as folder:
    for case, project, scene in (("script_stress_idle", "Samples/PhysicsShooter", "script_stress.scene"), ("dead_signal_idle", "Games/DeadSignal/project", "arena.scene")):
        digest, size = record(project, scene, "600", "30", "-", pathlib.Path(folder) / "state.json")
        print(f"{digest}  {size:8d}  {case} (hash only)")
