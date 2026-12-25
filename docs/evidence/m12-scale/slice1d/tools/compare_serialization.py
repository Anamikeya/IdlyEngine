"""Builds serialization_trace.cpp twice, with the engine's sources of a commit and with those of the working tree, and compares the texts.

    python -I compare_serialization.py <scratch folder> <log> [<commit>, else 8037806]

The flags are those engine_core is built with. Of the build folder only lib/engine_flecs.lib is used; everything made goes
into the scratch folder.
"""
import collections
import hashlib
import os
import pathlib
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[5]
SCRATCH, LOG = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
COMMIT = sys.argv[3] if len(sys.argv) > 3 else "8037806"
RESOURCES = pathlib.Path(os.environ.get("GAMEENGINE_RESOURCES_DIR", r"D:\AI\GameEngine\resources"))
PARTS = ("Core/include", "ECS", "Scene", "Commands")
SOURCES = ("ECS/src/World.cpp", "Scene/src/Scene.cpp", "Scene/src/Serialization.cpp", "Commands/src/CommandBus.cpp")
lines = []


def say(text):
    lines.append(text)
    print(text, flush=True)


def git(*arguments):
    return subprocess.run(["git", "-C", str(REPO), *arguments], capture_output=True, check=True).stdout


SCENES = [str(REPO / name) for name in git("ls-files", "*.scene", "docs/evidence/m12-baseline/reference_scenes/*.scene.txt").decode().split()]
texts = {}
for side in ("before", "with"):
    engine, out = SCRATCH / side / "Engine", SCRATCH / side
    names = git("ls-tree", "-r", "--name-only", COMMIT, "--", *(f"Engine/{part}" for part in PARTS)).decode().split()
    for name in names:
        file = SCRATCH / side / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(git("show", f"{COMMIT}:{name}") if side == "before" else (REPO / name).read_bytes())
    command = ["cl", "/nologo", "-Dflecs_STATIC", *(f"-I{engine / part / 'include'}" for part in ("Core", "ECS", "Scene", "Commands")),
               *(f"-external:I{RESOURCES / part}" for part in ("glm", "spdlog/include", "flecs/distr")), "-external:W0", "/DWIN32", "/D_WINDOWS", "/EHsc", "/O2",
               "/Ob2", "/DNDEBUG", "-std:c++20", "-MD", "/W4", "/WX", "/permissive-", "/utf-8", "/Zc:__cplusplus", "/MP", f"/Fo{out}\\", f"/Fe{out / 'trace.exe'}",
               str(pathlib.Path(__file__).resolve().parent / "serialization_trace.cpp"), *(str(engine / source) for source in SOURCES),
               str(REPO / "build-m8-windows-msvc-release/lib/engine_flecs.lib"), "ws2_32.lib", "dbghelp.lib"]
    (out / "build.rsp").write_text("\n".join(f'"{part}"' if " " in part else part for part in command[1:]), encoding="utf-8")
    built = subprocess.run(["cmd", "/c", rf"tools\msvc.cmd cl @{out / 'build.rsp'}"], cwd=REPO, capture_output=True, text=True, errors="replace")
    if built.returncode:
        sys.exit(built.stdout + built.stderr)
    texts[side] = subprocess.run([str(out / "trace.exe"), *SCENES], capture_output=True, check=True, creationflags=0x08000000).stdout.replace(b"\r\n", b"\n")
    (out / "trace.txt").write_bytes(texts[side])
    say(f"{side + (' (' + COMMIT + ')' if side == 'before' else ' (working tree)'):24} {len(texts[side].splitlines())} lines, SHA-256 {hashlib.sha256(texts[side]).hexdigest()}")
kinds = collections.Counter((words := line.split(b" ", 2))[0].decode() + " " + words[1].decode() for line in texts["with"].splitlines())
say("; ".join(f"{kind} {count}" for kind, count in sorted(kinds.items())))
say(f"different refusals: {len({line.split(b' ', 1)[1] for line in texts['with'].splitlines() if b' refused ' in line})}")
same = texts["before"] == texts["with"]
say("IDENTICAL" if same else "DIFFERENT")
if not same:
    for number, (a, b) in enumerate(zip(texts["before"].splitlines(), texts["with"].splitlines()), 1):
        if a != b:
            say(f"first at line {number}:\n  {a.decode()}\n  {b.decode()}")
            break
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
sys.exit(not same)
