"""Hard-limit probes for render-physics: one project per case, just under and just over a limit, each played for
5 headless ticks. Records exit code, stderr/stdout lines (not the state) and, where it tells, a count from the state.

    python -I hard_limits.py <bin> <scratch> <log>

Needs gen.py beside it (the base projects are made fresh here).
"""
import json
import pathlib
import subprocess
import sys

sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import measure  # noqa: E402

BIN, SCRATCH, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]) / "hard", pathlib.Path(sys.argv[3])
SCRATCH.mkdir(parents=True, exist_ok=True)


def base(kind, n, *opts):
    out = subprocess.run([sys.executable, "-I", str(HERE / "gen.py"), str(SCRATCH), kind, str(n), *opts], capture_output=True,
                         text=True, check=True)
    return pathlib.Path(out.stdout.strip())


def edit(project, fn):
    scene = project / "test.scene"
    scene.write_text(fn(scene.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")


def add_records(text, new_records, new_entities=()):
    head, rest = text.split("\n", 1)
    ents, comps = rest.split("\nCOMPONENTS ", 1)
    count, comp_lines = comps.split("\n", 1)
    parts = head.split()
    parts[2] = str(int(parts[2]) + len(new_entities))
    parts[3] = str(int(parts[3]) + len(new_entities))
    ents = ents + "".join("\n" + e for e in new_entities)
    return (" ".join(parts) + "\n" + ents + f"\nCOMPONENTS {int(count) + len(new_records)}\n" + comp_lines
            + "".join(r + "\n" for r in new_records))


rows = []


def play(name, project, ticks=5, probe=None):
    r = measure.run([str(BIN / "engine_player.exe"), "--headless", str(project), "--ticks", str(ticks), "--state",
                     str(project / "state.json"), "--user-dir", str(project / f"user_{name}")], cwd=str(BIN), timeout=600)
    lines = []
    for l in (r["stderr"] + r["stdout"]).splitlines():
        if l.strip() and l not in lines:
            lines.append(l)
    extra = ""
    if probe and (project / "state.json").exists() and r["exit"] == 0:
        extra = " | " + probe(json.loads((project / "state.json").read_text(encoding="utf-8")))
    row = f"{name} | exit {r['exit']} | {' / '.join(l[:220] for l in lines[:3]) or '(nothing printed)'}{extra}"
    rows.append(row)
    print(row, flush=True)


def effect_case(name, key, value):
    p = base("particles", 1, f"max={value if key == 'max_particles' else 500}", f"rate={value if key == 'rate' else 500}")
    fx = p / "Assets" / "effects" / "load.effect"
    if key == "burst":
        fx.write_text(fx.read_text(encoding="utf-8") + f"burst {value}\n", encoding="utf-8", newline="\n")
    play(name, p)


# Effects (Engine/Assets/src/importers.cpp:1163,1185): max_particles 1..20000, rate <= 100000, burst <= 20000.
effect_case("effect max_particles 20000", "max_particles", 20000)
effect_case("effect max_particles 20001", "max_particles", 20001)
effect_case("effect rate 100000", "rate", 100000)
effect_case("effect rate 100001", "rate", 100001)
effect_case("effect burst 20000", "burst", 20000)
effect_case("effect burst 20001", "burst", 20001)

# Emitter rate_scale within [0, 1000] (Engine/Scene/src/Scene.cpp:97).
for scale in ("1000", "1001"):
    p = base("particles", 1, "max=500", "rate=500")
    edit(p, lambda t, s=scale: t.replace('"effects/load.effect" 1 1 1', f'"effects/load.effect" 1 1 {s}'))
    play(f"emitter rate_scale {scale}", p)

# Animator speed within [-10, 10] (Scene.cpp:109).
for speed in ("10", "10.5"):
    p = base("skinned", 1)
    edit(p, lambda t, s=speed: t.replace('"Walk_Loop" 1 1', f'"Walk_Loop" {s} 1'))
    play(f"animator speed {speed}", p)

# RAGBONE records per entity: 256 (Scene.hpp:192, reader Serialization.cpp:645).
for bones in (256, 257):
    p = base("ragdolls", 1)
    doll = 5  # Environment 1, Sun 2, Camera 3, Ground 4, Doll 0 is 5
    edit(p, lambda t, b=bones: add_records(t, [f'RAGBONE {doll} "bone_{i}" 0 0 0 -1 -1' for i in range(b)]))
    play(f"ragbone records {bones}", p)

# A Mesh collider on a dynamic body (Scene.cpp:194).
p = base("boxes", 1)
text = (p / "test.scene").read_text(encoding="utf-8").splitlines()
text = [l + ' 6a2acfb8df4bd25e "models/WaterBottle.glb"' if l.startswith("COLLIDER 5 ") else l for l in text]
text = [l.replace("COLLIDER 5 box", "COLLIDER 5 mesh") for l in text]
(p / "test.scene").write_text("\n".join(text) + "\n", encoding="utf-8", newline="\n")
play("mesh collider on a dynamic body", p)

# Hull collider of a model whose 64-point hull has more than 256 half edges (Box3D hull.c:2171; the engine asks for 64
# points, Engine/Physics/src/physics_world.cpp:812): WaterBottle.glb.
p = base("hulls", 1)
play("hull of WaterBottle.glb (366 half edges)", p, ticks=120,
     probe=lambda s: "bottle y after 120 ticks " + str(round([e for e in s["entities"] if e["name"].startswith("Bottle")][0]["world"][1], 3))
     + " (started at 1)")
p = base("hulls", 1, "model=cylinder")
play("hull of a 34-point cylinder OBJ", p, ticks=120,
     probe=lambda s: "cylinder y after 120 ticks " + str(round([e for e in s["entities"] if e["name"].startswith("Bottle")][0]["world"][1], 3))
     + " (started at 1)")

# Ragdolls at once: 64 (Engine/Physics/include/engine/physics/scene_physics.h:104).
for n in (64, 65):
    p = base("ragdolls", n)
    play(f"ragdolls {n}", p, ticks=30)

# Several directional lights, all with shadows: Filament keeps one shadowed sun, up to 4 more unshadowed
# (EngineEnums.h:160). Drawn once to see that nothing is refused.
p = base("cubes", 50)
edit(p, lambda t: add_records(t, [f"LIGHT {100 + i} directional 1 1 1 20000 10 25 35 1" for i in range(7)],
                               [f'ENTITY {100 + i} 0 "Extra sun {i}" 0 10 0 -0.3826834323650898 0 0 0.9238795325155092 1 1 1' for i in range(7)]))
text = (p / "test.scene").read_text(encoding="utf-8")
head = text.split("\n", 1)[0].split()
head[2] = "107"
(p / "test.scene").write_text(" ".join(head) + "\n" + text.split("\n", 1)[1], encoding="utf-8", newline="\n")
play("8 directional lights with shadows", p)

with open(LOG, "w", encoding="utf-8", newline="\n") as f:
    f.write("case | exit | output (first distinct lines) | probe\n" + "\n".join(rows) + "\n")
