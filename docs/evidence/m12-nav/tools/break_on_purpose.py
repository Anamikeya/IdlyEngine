"""Milestone 12, slice 6: parts of the slice broken one at a time, and the tests that then fail.

    python -I break_on_purpose.py <build folder> <file to write> [<words of one change>]

Each change is made, horde_tests, physics_scene_tests and gameplay_tests are built, their cases for the slice are run,
and the file is put back. The timed cases are left out but for the navigation step's.
"""
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[4]
BUILD, OUT = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
TILES, HORDE, ORCA = "Engine/Horde/src/flow_tiles.cpp", "Engine/Horde/src/horde.cpp", "Engine/Horde/src/orca.cpp"
PHYSICS, GAME = "Engine/Physics/src/scene_physics.cpp", "Engine/Gameplay/src/game.cpp"
CHANGES = [
    ("corners of blocked cells are cut", TILES, "(right && up && above[c + 1] ? 16 : 0)", "(up && c + 1 < columns_ && above[c + 1] ? 16 : 0)"),
    ("only the first piece of a portal", TILES, "for (int p = 0; p < pieces; ++p) {", "for (int p = 0; p < 1; ++p) {"),
    ("ways inside a tile as if it were open", TILES, "measure_tile(t, open);", "measure_tile(t, true);"),
    ("the search does not cross an edge", TILES, "reach(n.twin, distance + straight, true);", ""),
    ("a goal's cost is ignored", TILES, "if (tile_of(g.cell) == tile) seeds.push_back({g.cost, in_window(g.cell, tile)});\n		make_window", "if (tile_of(g.cell) == tile) seeds.push_back({g.cost + 600, in_window(g.cell, tile)});\n		make_window"),
    ("fields are kept whatever changed", TILES, "if (node_base_[n] != (d == none ? none : d - least)) return false;", "(void)d;"),
    ("no limit to a step's fields", TILES, "if (made >= budget.fields) {", "if (made >= 100000u + budget.fields) {"),
    ("a search ends in one step", TILES, "if (looked >= edges) return false;", ""),
    ("no search for a goal that moved", TILES, "goals_changed_ = goals_ != heading;", "goals_changed_ = false;"),
    ("a goal's own tile is not made anew", TILES, "fields_[std::size_t(field_of_[tile])].goals != goal_number_)) make(tile);", "false)) make(tile);"),
    ("a turned wall takes the box round it", HORDE, "if (along.x == 0 || along.z == 0) continue;", "if (along.x == along.x) continue;"),
    ("walls are not grown", HORDE, "std::max(wall_margin * length(along), half_cell * (std::abs(along.x) + std::abs(along.z)))", "0.0f"),
    ("agents no longer crowd in on a target", HORDE, "crowding_[i] = gap < crowd_metres;", "crowding_[i] = 0;"),
    ("no avoidance", HORDE, "chosen_[i] = steer_clear(k, chosen_[i]);", "(void)k;"),
    ("the neighbours in an agent's own cell only", HORDE, "const int c0 = std::max(0, hc - 1), c1 = std::min(hash_columns_ - 1, hc + 1);", "const int c0 = hc, c1 = hc;"),
    ("a target in a wall is no goal", HORDE, "ring < std::max(columns_, rows_) && !found", "ring < 0 && !found"),
    ("only 16 cells round a target in a wall are looked at", HORDE, "ring < std::max(columns_, rows_) && !found", "ring < 17 && !found"),
    ("a wall blocks by the cells' middles only", HORDE, "half_cell = 0.5f * cell + touching_margin", "half_cell = 0.0f * cell"),
    ("closed pockets stay open", HORDE, "if (!kept[root(i)]) std::fill", "if (false) std::fill"),
    ("an area round a rock keeps the rock's inside", HORDE, "most != no_agent && covered[widest] == 0", "most != no_agent"),
    ("nothing that starts in a pocket keeps it", HORDE, "if (runs[i].from <= c && c < runs[i].to) kept[root(i)] = 1;", "(void)c;"),
    ("a tile the target has left again keeps its field", TILES, "&& !search_owed;", "&& false;"),
    ("a player on a roof keeps what is below open", GAME, "if (w && w->matrix[13] < double(horde_wall_high))", "if (w)"),
    ("a neighbour's share is ignored", ORCA, "change * n.share", "change * 0.1f"),
    ("nothing when no velocity is allowed", ORCA, "if (kept < count) least_bad(", "if (kept > count) least_bad("),
    ("a model's own place in its collider is ignored", PHYSICS, "at.first(s.local_pose);", ""),
    ("a mesh is not cut to the band", PHYSICS, "if (over >= 0.0f) next[kept++] = p;", "next[kept++] = p;"),
    ("sensors stand in the way", PHYSICS, "if (pose && !collider.is_sensor &&", "if (pose &&"),
    ("walkers stand in the way", PHYSICS, "&& !(round && e.body.type != BodyType::Static)", ""),
    ("crates stand in the way", PHYSICS, "if (e.body.type == BodyType::Dynamic || !impl.world.is_valid(e.handle)) {", "if (!impl.world.is_valid(e.handle)) {"),
    ("tiles without the behavior", GAME, "		settings.seed = 0x5eed;\n", "		settings.seed = 0x5eed;\n		settings.tiles = 16;\n"),
    ("the area is ignored", GAME, "horde::Box bounds = area ? *area : joined_extent(boxes, around);", "horde::Box bounds = joined_extent(boxes, around);"),
    ("a second horde_navigation says nothing", GAME, "				if (navigation) {\n					issues.push_back(", "				if (navigation) {\n					if (false) issues.push_back("),
]
PROGRAMS = {"horde_tests": lambda n: n not in ("an_agent_costs_the_same_among_four_thousand", "a_level_of_twenty_thousand_pieces_is_built_in_time", "a_thousand_agents_step_quickly"),
            "physics_scene_tests": lambda n: "ground_plan_has" in n, "gameplay_tests": lambda n: "horde_navigation" in n or "placed_pieces" in n}


def build():
    ran = subprocess.run(["cmd", "/c", f"tools\\msvc.cmd cmake --build {BUILD} --target {' '.join(PROGRAMS)}"], cwd=ROOT, capture_output=True, text=True)
    return ran.returncode == 0, ran.stdout[-1500:]


def failing():
    failed = []
    for program, wanted in PROGRAMS.items():
        exe = BUILD / "bin" / f"{program}.exe"
        for name in subprocess.run([str(exe), "--list"], cwd=exe.parent, capture_output=True, text=True).stdout.split():
            if not wanted(name):
                continue
            try:
                if subprocess.run([str(exe), "--run", name], cwd=exe.parent, capture_output=True, timeout=60).returncode:
                    failed.append(name)
            except subprocess.TimeoutExpired:
                failed.append(name + " (over 60 s)")
    return failed


lines = []
for what, path, old, new in CHANGES:
    if len(sys.argv) > 3 and sys.argv[3] not in what:
        continue
    file = ROOT / path
    before = file.read_bytes()
    text = before.decode("utf-8")
    if text.count(old) != 1:
        lines.append(f"{what}: NOT APPLIED, found {text.count(old)} times")
        print(lines[-1], flush=True)
        continue
    try:
        file.write_bytes(text.replace(old, new).encode("utf-8"))
        ok, said = build()
        lines.append(f"{what}: " + (", ".join(failing()) or "NOTHING FAILED") if ok else f"{what}: does not build\n{said}")
    finally:
        file.write_bytes(before)
    print(lines[-1], flush=True)
build()
lines.append("nothing broken: " + (", ".join(failing()) or "nothing failed"))
print(lines[-1])
OUT.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
