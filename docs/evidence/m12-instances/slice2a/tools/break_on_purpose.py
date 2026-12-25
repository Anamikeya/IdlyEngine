"""Milestone 12, slice 2a: breaks instance sets (format, checks, list, commands, revisions) in one place at a time, in copies in a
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
TEXT, SCENE, LIST, BUS = "Engine/Scene/src/Serialization.cpp", "Engine/Scene/src/Scene.cpp", "Engine/Scene/src/InstanceList.cpp", "Engine/Commands/src/CommandBus.cpp"
BREAKS = [
    ("nothing broken", TEXT, "", ""),
    ("INSTANCES not counted in COMPONENTS", TEXT, "e.components.instances.has_value() +", ""),
    ("the shadow flag not read", TEXT, "set.cast_shadows = shadows == 1;", ""),
    ("no limit a set in the reader", TEXT, "placements > max_instances_per_set", "false"),
    ("no limit a scene in the reader", TEXT, "instances > max_instances_per_scene", "false"),
    ("a second INSTANCES record taken", TEXT, 'return fail(ErrorCode::ParseError, "Duplicate INSTANCES record for one entity");', ";"),
    ("a set without a mesh", SCENE, "if (!c.mesh)\n            return fail(ErrorCode::InvalidArgument, \"An instance set needs", "if (false)\n            return fail(ErrorCode::InvalidArgument, \"An instance set needs"),
    ("placements not checked", SCENE, "s->placements.first_invalid()", "std::optional<std::size_t>{}"),
    ("mirrored placements with mesh collision", SCENE, "s->placements.first_mirrored()", "std::optional<std::size_t>{}"),
    ("the scene's count not lowered", SCENE, "count -= was->placements.size();", "(void)was;"),
    ("a revision kept when the set shrinks", SCENE, "now.size() >= before.size()", "true"),
    ("a scene put back keeps its lists' numbering", BUS, "set->placements = set->placements.renumbered();", ";"),
    ("an overflow not seen when transforms change", SCENE, "    if (instances_)\n", "    if (false)\n"),
    ("an overflow not seen in place", SCENE, "    if (instances) {\n", "    if (false) {\n"),
    ("an overflow not seen in a structural change", SCENE, "    if (instances)\n        if (auto placed", "    if (false)\n        if (auto placed"),
    ("an overflow not seen in a whole scene", SCENE, "    if (instances)\n        for (std::size_t i", "    if (false)\n        for (std::size_t i"),
    ("an overflow not seen where the set stays", SCENE, "if (std::ranges::any_of(changes, set_of))", "if (false)"),
    ("a revision never kept", SCENE, "if (!numbered)", "if (true)"),
    ("a change of a set not seen", SCENE, " && same(c.instances)", ""),
    ("a removal keeps the numbering", LIST, "    take(std::move(parts));\n    numbering_ = empty() ? 0 : new_numbering();", "    take(std::move(parts));"),
    ("small blocks never joined", LIST, "!parts.empty() && parts.back().block->items.size() + block->items.size() <= block_size", "false"),
    ("blocks compared by their cut", LIST, "a->block == b->block && in_a == in_b", "true"),
    ("a list from elsewhere keeps its numbering", BUS, "now->placements = now->placements.renumbered();", ";"),
    ("an index named twice", BUS, "if (twice != order.end())", "if (false)"),
    ("an index past the end", BUS, "last >= size", "false"),
    ("values given in index order", BUS, "values.push_back(cmd.transforms[place]);", "values.push_back(cmd.transforms[values.size()]);"),
]
lines, survived = [], 0


def say(text):
    lines.append(text)
    print(text, flush=True)


def run(command):
    return subprocess.run(command, cwd=REPO, capture_output=True, text=True, errors="replace", creationflags=0x08000000)


FLAGS = ["/nologo", "-Dflecs_STATIC", *(f"-I{REPO / 'Engine' / part / 'include'}" for part in ("Core", "ECS", "Scene", "Commands")),
         *(f"-external:I{RESOURCES / part}" for part in ("glm", "spdlog/include", "flecs/distr")), "-external:W0", "/DWIN32", "/D_WINDOWS", "/EHsc", "/O2", "/DNDEBUG", f"-I{REPO / 'Engine/Scene/src'}",
         "-std:c++20", "-MD", "/permissive-", "/utf-8", "/Zc:__cplusplus", "/MP"]


def compile_all(name, files, out):
    response = SCRATCH / f"{name}.rsp"
    response.write_text("\n".join([*FLAGS, *out, *map(str, files)]), encoding="utf-8")
    built = run(["cmd", "/c", rf"tools\msvc.cmd cl @{response}"])
    if built.returncode:
        sys.exit(built.stdout + built.stderr)


SCRATCH.mkdir(parents=True, exist_ok=True)
others = [REPO / "Engine" / file for file in ("Core/src/Application.cpp", "Core/src/Diagnostics.cpp", "ECS/src/World.cpp", "Core/tests/CoreTests.cpp")]
compile_all("others", others, ["/c", f"/DENGINE_CORE_REPOSITORY=\\\"{REPO.as_posix()}\\\"", f"/Fo{SCRATCH}\\"])
objects = [SCRATCH / (file.stem + ".obj") for file in others]
for what, file, old, new in BREAKS:
    sources = []
    for name in (TEXT, SCENE, LIST, BUS):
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
    for arguments in ([],):
        result = run([str(program), *arguments])
        named = [line.split()[1].rstrip(":") for line in result.stderr.splitlines() if line.startswith("FAIL ")]
        failed += named or ([f"exit code {result.returncode}"] if result.returncode else [])
    say(f"{what}: {', '.join(failed) if failed else 'every case passes'}")
    survived += bool(old) and not failed
say(f"{len(BREAKS) - 1} breakages, {survived} not noticed")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
