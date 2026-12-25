"""Breaks slice 1c's code in one place at a time and logs which tests fail. Nothing of the repository is changed.

    python -I break_on_purpose.py <scratch folder> <log>

Each broken copy of a source is compiled into the scratch folder with the build's own flags, and the test programs are
linked again with that object in front of the libraries. The build folder has to be up to date. All of engine_core_tests
runs, and the cases below of the two others; none of them opens a window or a file.
"""
import concurrent.futures
import ctypes
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parents[5]
BUILD = REPO / "build-m8-windows-msvc-release"
SCRATCH, LOG = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
NO_WINDOW = 0x08000000
ctypes.windll.kernel32.SetErrorMode(0x8003)  # A program that crashes shows no dialog; its children inherit this.
SCENE, BUS, SESSION = "Engine/Scene/src/Scene.cpp", "Engine/Commands/src/CommandBus.cpp", "Engine/Editor/src/EditorSession.cpp"
CASES = {
    "engine_core_tests": [None],
    "physics_scene_tests": ["bodies_follow_a_moved_scaled_or_changed_parent", "following_random_edits_gives_what_a_fresh_bridge_builds",
                            "following_random_edits_while_simulating_gives_what_a_fresh_bridge_builds"],
    "editor_ux_tests": ["a_cancelled_drag_leaves_no_trace", "a_frame_from_kept_lists_equals_a_fresh_one", "dirty_agrees_with_comparing_whole_scenes",
                        "deleting_more_than_a_batch_holds_is_one_step", "multi_duplicate_and_delete_are_one_step"],
}
BROKEN = [
    ("nothing (the code as it is)", BUS, "", ""),
    ("what is left under a removed entity is not looked for", SCENE, "if (!change_of(child))\n                        return missing();", "(void)child;"),
    ("a world that comes out where it was is not told", SCENE,
     "note_world(id); // Also when it comes out where it was, as in place: a change of scale above may matter to a reader.\n        auto e = w.entity(entities_.at(id));",
     "auto e = w.entity(entities_.at(id));\n        if (!e.has<WorldTransform>() || e.get<WorldTransform>().matrix != world.matrix) note_world(id);"),
    ("no world transform is told", SCENE, "note_world(id); // Also when", "// Also when"),
    ("children that come are not put in order", SCENE, "if (middle && !touched.came.empty()", "if (false && !touched.came.empty()"),
    ("a cycle is refused before an overflow", SCENE, "    std::vector<std::pair<EntityId, WorldTransform>> worlds;",
     "    if (cycle) return fail(ErrorCode::Cycle, \"Transform hierarchy contains a cycle\");\n    std::vector<std::pair<EntityId, WorldTransform>> worlds;"),
    ("a removed entity's transform is not told", SCENE, "note_local(id, e.get<Transform>());\n        e.destruct();", "e.destruct();"),
    ("the structure revision stays", SCENE, "next_id_ = next_id;\n    if (structural)", "next_id_ = next_id;\n    if (false)"),
    ("a subtree does not follow a new parent", SCENE, "if (now && (!stays || ", "if (now && (!there || "),
    ("a copy made is copied again", BUS, "if (child < first_copy)", "if (true)"),
    ("the open transaction's index outlives it", BUS, "    open_at_.clear();\n", ""),
    ("a transaction's first state is not kept", BUS, "open_->deltas[at->second].after = std::move(delta.after);", "open_->deltas[at->second] = std::move(delta);"),
    ("the listener is not told of what is taken back", BUS, "    tell(history.deltas, true);\n", ""),
    ("undo does not look at what is there", BUS, "if (required ? !scene_.holds(*required) : scene_.contains(d.id))", "if (false)"),
    ("a transaction's changes are not sorted", BUS, "    std::ranges::sort(changes, {}, &Scene::Change::id);", "    "),
    ("a replaced scene may take the next ID back", BUS, "next = std::max(next, cmd.snapshot.next_id);", "next = cmd.snapshot.next_id;"),
    ("a replaced scene keeps what was there", BUS, "records_ = records(s);", "records_.merge(records(s));"),
    ("every batch of deletes is the first one", SESSION, "(deletes).subspan(at, count)", "(deletes).subspan(0, count)"),
    ("one is left out between batches of deletes", SESSION, "at < deletes.size(); at += commands::CommandBus::max_transaction)",
     "at < deletes.size(); at += commands::CommandBus::max_transaction + 1)"),
]


def msvc(command, where):
    """Runs one command line of the build, from the build folder."""
    script = where.with_suffix(".cmd")
    script.write_text(f"@cd /d {BUILD}\n@{command}\n", encoding="utf-8")
    ran = subprocess.run(["cmd", "/c", rf"tools\msvc.cmd {script}"], cwd=REPO, capture_output=True, text=True, errors="replace", creationflags=NO_WINDOW)
    if ran.returncode:
        raise SystemExit(f"{command}\n{ran.stdout}{ran.stderr}")


listed = subprocess.run(["cmd", "/c", rf"tools\msvc.cmd ninja -C {BUILD.name} -t commands {' '.join(CASES)}"], cwd=REPO, capture_output=True, text=True).stdout.splitlines()


def compile_line(source):
    return next(line for line in listed if line.rstrip().endswith("-c " + str(REPO / source)))


def link_line(program):
    line = next(line for line in listed if f"/out:bin\\{program}.exe" in line)
    return re.search(r"\S+link\.exe .*?(?= && )", line).group(0)


def failures(number):
    name, source, old, new = BROKEN[number]
    folder = SCRATCH / f"{number:02}"
    folder.mkdir(parents=True, exist_ok=True)
    text = (REPO / source).read_bytes().decode("utf-8")
    if old and text.count(old) != 1:
        raise SystemExit(f"{name}: found {text.count(old)} times")
    broken, made = folder / pathlib.Path(source).name, folder / "broken.obj"
    broken.write_bytes((text.replace(old, new) if old else text).encode("utf-8"))
    command = compile_line(source).replace(str(REPO / source), str(broken)).replace("/WX", "").replace("/W4", "/w").replace("/showIncludes", "")
    msvc(re.sub(r"/Fd\S+", "", re.sub(r"/Fo\S+", lambda _: f"/Fo{made}", command)), folder / "compile")
    found = []
    for program, cases in CASES.items():
        if source == SESSION and program != "editor_ux_tests":
            continue
        exe = folder / f"{program}.exe"
        command = re.sub(r"/(implib|pdb):\S+", "", link_line(program)).replace(f"/out:bin\\{program}.exe", f"{made} /out:{exe}")
        msvc(command, folder / program)
        for case in cases:
            try:
                ran = subprocess.run([str(exe), *(["--run", case] if case else [])], cwd=folder, capture_output=True, text=True, errors="replace", timeout=120, creationflags=NO_WINDOW)
            except subprocess.TimeoutExpired:
                found.append(f"{case or program} (did not end)")
                continue
            if case:
                found += [case + (f" (ended with {ran.returncode & 0xffffffff:#x})" if ran.returncode not in (0, 1) else "")] if ran.returncode else []
            else:
                found += re.findall(r"^FAIL (\w+)", ran.stderr, re.M) or ([f"{program} (ended with {ran.returncode & 0xffffffff:#x})"] if ran.returncode else [])
    return found


with concurrent.futures.ThreadPoolExecutor(6) as pool:
    results = list(pool.map(failures, range(len(BROKEN))))
lines = [f"{name}\n    " + ("\n    ".join(f"FAIL {test}" for test in found) if found else "all pass") for (name, *_), found in zip(BROKEN, results)]
caught = sum(bool(found) for found in results[1:])
lines.append(f"{caught} of {len(BROKEN) - 1} caught; unbroken: {'fails' if results[0] else 'passes'}")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
print("\n".join(lines))
