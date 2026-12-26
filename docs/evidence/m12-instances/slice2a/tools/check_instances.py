"""Milestone 12, slice 2a: generated districts of instance sets read, written and compared, what edits of a full set cost, and
an older engine that refuses such a scene by the record's name.

    python -I check_instances.py <scratch folder> <log> <an older engine_player.exe>
"""
import os
import pathlib
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[5]
SCRATCH, LOG, OLD = (pathlib.Path(a).resolve() for a in sys.argv[1:4])
RESOURCES = pathlib.Path(os.environ.get("GAMEENGINE_RESOURCES_DIR", r"D:\AI\GameEngine\resources"))
BUILD = REPO / "build-m8-windows-msvc-release"
lines = []


def say(text):
    lines.append(text.rstrip())
    print(lines[-1], flush=True)


def run(command, **more):
    return subprocess.run([str(part) for part in command], cwd=REPO, capture_output=True, text=True, errors="replace", creationflags=0x08000000, **more)


SCRATCH.mkdir(parents=True, exist_ok=True)
scenes = []
for pieces in (20000, 200000):
    out = SCRATCH / f"district_{pieces}"
    made = run([sys.executable, "-I", REPO / "tools/district/generate_district.py", "--pieces", pieces, "--mode", "instances", "--out", out])
    if made.returncode:
        sys.exit(made.stdout + made.stderr)
    scenes += sorted(out.rglob("*.scene"))
flags = ["/nologo", "-Dflecs_STATIC", *(f"-I{REPO / 'Engine' / part / 'include'}" for part in ("Core", "ECS", "Scene", "Commands")),
         *(f"-external:I{RESOURCES / part}" for part in ("glm", "spdlog/include", "flecs/distr")), "-external:W0", "/DWIN32", "/D_WINDOWS", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN",
         "/EHsc", "/O2", "/Ob2", "/DNDEBUG", "-std:c++20", "-MD", "/permissive-", "/utf-8", "/Zc:__cplusplus", f"/Fo{SCRATCH}\\", f"/Fe{SCRATCH / 'instance_costs.exe'}",
         pathlib.Path(__file__).resolve().parent / "instance_costs.cpp", BUILD / "lib/engine_core.lib", BUILD / "lib/engine_flecs.lib", "psapi.lib", "ws2_32.lib", "dbghelp.lib"]
(SCRATCH / "costs.rsp").write_text("\n".join(map(str, flags)), encoding="utf-8")
built = run(["cmd", "/c", rf"tools\msvc.cmd cl @{SCRATCH / 'costs.rsp'}"])
if built.returncode:
    sys.exit(built.stdout + built.stderr)
costs = run([SCRATCH / "instance_costs.exe", *scenes])
say(costs.stdout)
if costs.returncode:
    sys.exit(costs.returncode)
for name, player in (("this engine", BUILD / "bin/engine_player.exe"), ("the older engine", OLD)):
    result = run([player, "--headless", scenes[0].parent if (scenes[0].parent / "Game.project").exists() else SCRATCH / "district_20000", "--ticks", "10",
                  "--state", SCRATCH / "state.json"], timeout=120)
    say(f"{name}, headless on the 20,000 pieces: exit code {result.returncode}. {' '.join(result.stderr.split())[-400:]}")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
