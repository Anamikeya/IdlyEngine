"""Milestone 12, slice 1d: breaks the reader, the writer and the whole-scene check in one place at a time, in copies in a
scratch folder, and runs engine_core_tests on each: at least one case must fail.

    python -I break_on_purpose.py <scratch folder> <log>
"""
import os
import pathlib
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[5]
SCRATCH, LOG = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
RESOURCES = pathlib.Path(os.environ.get("GAMEENGINE_RESOURCES_DIR", r"D:\AI\GameEngine\resources"))
TEXT, SCENE = "Engine/Scene/src/Serialization.cpp", "Engine/Scene/src/Scene.cpp"
BREAKS = [
    ("nothing broken", TEXT, "", ""),
    ("-0 written as a whole number", TEXT, " && (whole != 0 || !std::signbit(value))", ""),
    ("whole numbers written whole up to 2^63", TEXT, "std::abs(value) < 9007199254740992.0", "std::abs(value) < 9223372036854775808.0"),
    ("16 digits, not 17", TEXT, "int(std::numeric_limits<double>::max_digits10)", "16"),
    ("quotes not escaped", TEXT, "if (c == '\"' || c == '\\\\')\n                *this", "if (c == '\\\\')\n                *this"),
    ("a short decimal past 2^53", TEXT, "digits > (std::uint64_t(1) << 53)", "digits > (std::uint64_t(1) << 58)"),
    ("a minus sign lost", TEXT, "negative ? -magnitude : magnitude", "magnitude"),
    ("a point without a digit before it", TEXT, "c == '.' && !point && count", "c == '.' && count"),
    ("a token at the seam loses its start", TEXT, "std::copy_n(window_.data() + keep, kept, window_.data());", ""),
    ("a broken stream taken for a whole one", TEXT, "return !in_.bad() && !exhausted_;", "return !exhausted_;"),
    ("the limit not told", TEXT, "exhausted_ = at_ - start < limit;", ""),
    ("what trails past the limit not seen", TEXT, " && (read_ < byte_limit || in_.peek() == none)", ""),
    ("one byte over the limit", TEXT, "byte_limit = max_scene_file_bytes", "byte_limit = max_scene_file_bytes + 1"),
    ("a second mesh not noticed", TEXT, "duplicate = mesh_seen[entity];", ""),
    ("every record given to the entity before", TEXT, "last_ = i;\n                return entries_[i].second;", "return entries_[last_].second;"),
    ("a cycle not noticed", SCENE, "cycle = cycle || !rooted;", ""),
    ("a world made from the root", SCENE, "parent == root ? nullptr : &out[parent]", "nullptr"),
    ("a missing parent not noticed", SCENE, "it == s.entities.end() || it->id != parent", "it == s.entities.end()"),
]
lines, survived = [], 0


def say(text):
    lines.append(text)
    print(text, flush=True)


def run(command):
    return subprocess.run(command, cwd=REPO, capture_output=True, text=True, errors="replace", creationflags=0x08000000)


FLAGS = ["/nologo", "-Dflecs_STATIC", *(f"-I{REPO / 'Engine' / part / 'include'}" for part in ("Core", "ECS", "Scene", "Commands")),
         *(f"-external:I{RESOURCES / part}" for part in ("glm", "spdlog/include", "flecs/distr")), "-external:W0", "/DWIN32", "/D_WINDOWS", "/EHsc", "/O2", "/DNDEBUG",
         "-std:c++20", "-MD", "/permissive-", "/utf-8", "/Zc:__cplusplus", "/MP"]


def compile_all(name, files, out):
    response = SCRATCH / f"{name}.rsp"
    response.write_text("\n".join([*FLAGS, *out, *map(str, files)]), encoding="utf-8")
    built = run(["cmd", "/c", rf"tools\msvc.cmd cl @{response}"])
    if built.returncode:
        sys.exit(built.stdout + built.stderr)


SCRATCH.mkdir(parents=True, exist_ok=True)
others = [REPO / "Engine" / file for file in ("Core/src/Application.cpp", "Core/src/Diagnostics.cpp", "ECS/src/World.cpp", "Commands/src/CommandBus.cpp", "Core/tests/CoreTests.cpp")]
compile_all("others", others, ["/c", f"/DENGINE_CORE_REPOSITORY=\\\"{REPO.as_posix()}\\\"", f"/Fo{SCRATCH}\\"])
objects = [SCRATCH / (file.stem + ".obj") for file in others]
for what, file, old, new in BREAKS:
    sources = []
    for name in (TEXT, SCENE):
        text = (REPO / name).read_text(encoding="utf-8-sig")
        if name == file and old:
            if text.count(old) != 1:
                sys.exit(f"{what}: found {text.count(old)} times")
            text = text.replace(old, new)
        sources.append(SCRATCH / pathlib.Path(name).name)
        sources[-1].write_text(text, encoding="utf-8")
    program = SCRATCH / "broken.exe"
    compile_all("broken", [*sources, *objects, REPO / "build-m8-windows-msvc-release/lib/engine_flecs.lib", "ws2_32.lib", "dbghelp.lib"], [f"/Fo{SCRATCH}\\", f"/Fe{program}"])
    failed = []
    for arguments in ([], ["scene_file_size_limit"]):
        result = run([str(program), *arguments])
        named = [line.split()[1].rstrip(":") for line in result.stderr.splitlines() if line.startswith("FAIL ")]
        failed += named or ([f"exit code {result.returncode}"] if result.returncode else [])
    say(f"{what}: {', '.join(failed) if failed else 'every case passes'}")
    survived += bool(old) and not failed
say(f"{len(BREAKS) - 1} breakages, {survived} not noticed")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
