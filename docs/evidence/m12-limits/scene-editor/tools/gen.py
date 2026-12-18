"""Writes the scenes and projects for the scene-editor limit tests (Milestone 12). Run with python -I.

    python -I gen.py district <pieces> <project folder> [--name-pad N] [--matref-pad N]
    python -I gen.py limits <project folder>          reader-limit cases, one scene file per case, beside a base project
    python -I gen.py chain <depth> <project folder>   a parent chain <depth> deep under the district's 7 entities
    python -I gen.py assets <count> <project folder>  a district of 1,000 pieces plus <count> .material assets

The district comes from tools/district/generate_district.py (its district() function), called past its own 99,000-piece
check so that the engine's 100,000-entity limit itself can be tested. Nothing outside the given folder is written.
"""
import pathlib
import sys

REPO = pathlib.Path(__file__).resolve().parents[5]
sys.dont_write_bytecode = True  # leave no __pycache__ in the repo's tools/district
sys.path.insert(0, str(REPO / "tools" / "district"))
import generate_district as gd  # noqa: E402

ALL = gd.ALL_BITS


def project(out, name, scene="district.scene"):
    (out / "Assets").mkdir(parents=True, exist_ok=True)
    lines = ["ENGINE_PROJECT 1", f'name "{name}"', 'version "1.0"', f'start_scene "{scene}"', "window 1920 1080",
             "fullscreen 0", "vsync 0"]
    (out / "Game.project").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def write(path, text):
    path.write_text(text, encoding="utf-8", newline="\n")
    return path.stat().st_size


def district_scene(pieces, name_pad=0, matref_pad=0):
    s = gd.district(pieces, 1, 200)
    if name_pad or matref_pad:
        ents = []
        for line in s.entities:
            head, rest = line.split('"', 1)
            name, tail = rest.split('"', 1)
            if name_pad:
                name = (name + "_" + "n" * 256)[:name_pad]
            ents.append(f'{head}"{name}"{tail}')
        s.entities = ents
        if matref_pad:
            ref = '0123456789abcdef "' + ("m" * (matref_pad - 9)) + '.material"'
            s.components = [c.replace(" - - - 1 1", f" - - {ref} 1 1") if c.startswith("MESH ") else c for c in s.components]
    return s


def cmd_district(args):
    pieces, out = int(args[0]), pathlib.Path(args[1])
    name_pad = int(args[args.index("--name-pad") + 1]) if "--name-pad" in args else 0
    matref_pad = int(args[args.index("--matref-pad") + 1]) if "--matref-pad" in args else 0
    project(out, f"District {pieces}")
    s = district_scene(pieces, name_pad, matref_pad)
    size = write(out / "district.scene", s.text())
    print(f"{out / 'district.scene'}: {len(s.entities)} entities, {len(s.components)} records, {size} bytes")


def base():
    """The district with no pieces: 7 entities (ids 1-7), the player's camera is 6 under the player 5."""
    return gd.district(0, 1, 200)


def text_of(entities, components, next_id):
    return "\n".join([f"ENGINE_SCENE 8 {next_id} {len(entities)}"] + entities + [f"COMPONENTS {len(components)}"] + components) + "\n"


def with_extra(extra_entities=(), extra_components=(), next_id=None, components_count=None, header_count=None):
    s = base()
    ents = s.entities + list(extra_entities)
    comps = s.components + list(extra_components)
    nid = next_id if next_id is not None else 8 + len(extra_entities)
    text = text_of(ents, comps, nid)
    if components_count is not None:
        text = text.replace(f"COMPONENTS {len(comps)}\n", f"COMPONENTS {components_count}\n")
    if header_count is not None:
        text = text.replace(f"ENGINE_SCENE 8 {nid} {len(ents)}\n", f"ENGINE_SCENE 8 {nid} {header_count}\n", 1)
    return text


def ent(id, name, parent=0, x=0):
    return f'ENTITY {id} {parent} "{name}" {x} 1 0 0 0 0 1 1 1 1'


def box(id, n=1):
    return [f"COLLIDER {id} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.8 0 0 0 {ALL} {ALL}"] * n


def cmd_limits(args):
    out = pathlib.Path(args[0])
    project(out, "Limits")
    write(out / "district.scene", base().text())
    cases = {}
    # Entity names: 256 bytes are taken, 257 refused.
    cases["name_256"] = with_extra([ent(8, "a" * 256)])
    cases["name_257"] = with_extra([ent(8, "a" * 257)])
    # Asset paths: 1,024 bytes taken, 1,025 refused (a MESH's material ref; the file does not exist).
    p1024 = "m" * (1024 - 9) + ".material"
    cases["path_1024"] = with_extra([ent(8, "P")], [f'MESH 8 cube 1 1 1 0.8 0 - - 0123456789abcdef "{p1024}" 1 1'])
    cases["path_1025"] = with_extra([ent(8, "P")], [f'MESH 8 cube 1 1 1 0.8 0 - - 0123456789abcdef "m{p1024}" 1 1'])
    # A token (number) of 64 characters is read, 65 refused.
    n64 = "1." + "0" * 62
    cases["token_64"] = with_extra([f'ENTITY 8 0 "T" {n64} 1 0 0 0 0 1 1 1 1'])
    cases["token_65"] = with_extra([f'ENTITY 8 0 "T" {n64}0 1 0 0 0 0 1 1 1 1'])
    # Colliders on one entity: 64 / 65.
    cases["colliders_64"] = with_extra([ent(8, "C")], box(8, 64))
    cases["colliders_65"] = with_extra([ent(8, "C")], box(8, 65))
    # Material slots: 64 / 65.
    slots = lambda n: [f'MATSLOT 8 {i} 0123456789abcdef "s.material"' for i in range(n)]
    cases["matslots_64"] = with_extra([ent(8, "M")], ["MESH 8 cube 1 1 1 0.8 0 - - - 1 1"] + slots(64))
    cases["matslots_65"] = with_extra([ent(8, "M")], ["MESH 8 cube 1 1 1 0.8 0 - - - 1 1"] + slots(65))
    # Behaviors on one entity 16 / 17 (pickup, a rule with no required keys), values on one behavior 32 / 33.
    beh = lambda n: [f"BEHAVIOR 8 b{i} 0" for i in range(n)]
    cases["behaviors_16"] = with_extra([ent(8, "B")], beh(16))
    cases["behaviors_17"] = with_extra([ent(8, "B")], beh(17))
    vals = lambda n: [f"BEHAVIOR 8 bx {n} " + " ".join(f"k{i} 1" for i in range(n))]
    cases["behavior_values_32"] = with_extra([ent(8, "V")], vals(32))
    cases["behavior_values_33"] = with_extra([ent(8, "V")], vals(33))
    # Script properties 64 / 65, script text 4,096 / 4,097 bytes (the script file does not exist).
    props = lambda n: [f'SCRIPT 8 0123456789abcdef "Scripts/x.lua" {n} ' + " ".join(f"p{i} n 1" for i in range(n))]
    cases["script_props_64"] = with_extra([ent(8, "S")], props(64))
    cases["script_props_65"] = with_extra([ent(8, "S")], props(65))
    stext = lambda n: [f'SCRIPT 8 0123456789abcdef "Scripts/x.lua" 1 t t "{"x" * n}"']
    cases["script_text_4096"] = with_extra([ent(8, "S")], stext(4096))
    cases["script_text_4097"] = with_extra([ent(8, "S")], stext(4097))
    # Ragdoll bones 256 / 257 (no model: the reader's count check only).
    # Component count in the header far over what the entities may hold: refused before anything is read.
    cases["components_count_huge"] = with_extra(components_count=10 ** 15)
    # Entity count in the header: 100,001 refused at once; a header of 100,000 over a file of 7 fails on the 8th.
    cases["header_count_100001"] = with_extra(header_count=100001)
    cases["header_count_100000_short"] = with_extra(header_count=100000)
    cases["header_count_2pow64"] = with_extra(header_count=2 ** 64)
    # next_id at the top of the id space: the last id, 2^64 - 2, is taken; ids must stay below next_id.
    cases["next_id_max"] = with_extra([ent(2 ** 64 - 2, "Last")], next_id=2 ** 64 - 1)
    # A valid scene followed by 65 MiB of spaces: over the reader's 64 MiB input limit.
    cases["bytes_over_64mib"] = base().text() + " " * (65 << 20)
    cases["bytes_under_64mib"] = base().text() + " " * (63 << 20)
    for name, text in cases.items():
        size = write(out / f"{name}.scene", text)
        print(f"{name}.scene {size}")


def cmd_chain(args):
    depth, out = int(args[0]), pathlib.Path(args[1])
    project(out, f"Chain {depth}")
    s = base()
    ents, comps = list(s.entities), list(s.components)
    parent = 0
    for i in range(depth):
        id = 8 + i
        ents.append(f'ENTITY {id} {parent} "link_{i}" 0 0.01 0 0 0 0 1 1 1 1')
        comps.append(f"MESH {id} cube 0.5 0.5 0.5 0.8 0 - - - 1 1")
        parent = id
    size = write(out / "district.scene", text_of(ents, comps, 8 + depth))
    print(f"chain {depth}: {len(ents)} entities, {size} bytes")


def cmd_assets(args):
    """<count> materials, each with a .meta, and a district of <count> pieces, piece i drawn with material i: every
    asset is used, so the package cooks all of them."""
    count, out = int(args[0]), pathlib.Path(args[1])
    project(out, f"Assets {count}")
    folder = out / "Assets" / "materials"
    folder.mkdir(parents=True, exist_ok=True)
    refs = []
    for i in range(count):
        path = f"materials/m{i:06d}.material"
        id = f"{0x5000000000000000 + i:016x}"
        (out / "Assets" / path).write_text(
            f"ENGINE_MATERIAL 1\nbase_color {(i % 97) / 97:.3f} 0.5 0.5 1\nmetallic 0\nroughness 0.7\n", encoding="utf-8", newline="\n")
        (out / "Assets" / (path + ".meta")).write_text(f"version = 1\nid = {id}\n", encoding="utf-8", newline="\n")
        refs.append(f'{id} "{path}"')
    s = gd.district(count, 1, 200)
    piece = 0
    comps = []
    for c in s.components:
        if c.startswith("MESH ") and int(c.split()[1]) > 7:
            c = c.replace(" - - - 1 1", f" - - {refs[piece]} 1 1")
            piece += 1
        comps.append(c)
    s.components = comps
    size = write(out / "district.scene", s.text())
    print(f"{count} materials in {folder}, {piece} pieces using them, scene {size} bytes")


if __name__ == "__main__":
    {"district": cmd_district, "limits": cmd_limits, "chain": cmd_chain, "assets": cmd_assets}[sys.argv[1]](sys.argv[2:])
