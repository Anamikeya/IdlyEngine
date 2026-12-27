#!/usr/bin/env python3
"""Writes the project of the district APK (Milestone 12, slice 9): one game with a district of each size as a scene.

    python -I phone_district.py --out <project folder> [--pieces 2000 6000 10000 20000] [--start 6000] [--horde 150] [--seed 1]

Each scene, district_<pieces>.scene, is generate_district.py's: pieces of 200 models with levels of detail, as instance
sets that collide by box, a horde that finds its way in tiles, and the fixed 60 s camera tour. The models are the same for
every size, so the scenes share one Assets folder. --start names the scene the game opens with; on the phone the intent's
extra `scene` chooses another (docs/PLAYER.md). The horde is the one of the plan's provisional phone budget, not the 500
agents of the PC's target. The game's phone_graphics line holds the rest of the budget the user accepted for the Adreno 611 on
2026-12-26: half resolution, no shadows, 16 agents skinned (docs/MILESTONE_12_REPORT.md, question 8).

The same arguments give the same files, byte for byte. Nothing outside --out is written.
"""
import argparse
import hashlib
import pathlib
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--out", type=pathlib.Path, required=True, help="the project folder to write")
    parser.add_argument("--pieces", type=int, nargs="+", default=[2000, 6000, 10000, 20000], help="placed pieces, a scene each")
    parser.add_argument("--start", type=int, default=6000, help="the size the game opens with")
    parser.add_argument("--horde", type=int, default=150, help="walking agents in every scene, 0 for none")
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    sizes = sorted(set(args.pieces))
    if args.start not in sizes:
        parser.error("--start must be one of --pieces")
    generator = pathlib.Path(__file__).resolve().with_name("generate_district.py")
    models = None
    for size in sizes:
        command = [sys.executable, "-I", str(generator), "--pieces", str(size), "--seed", str(args.seed), "--mode", "instances",
                   "--models", "Models", "--tour", "--out", str(args.out)]
        if args.horde:
            command += ["--horde", str(args.horde), "--navigation"]
        if subprocess.run(command).returncode != 0:
            raise SystemExit(f"generate_district.py failed for {size} pieces")
        for name in ("district.scene", "district.json"):
            (args.out / name).replace(args.out / name.replace("district", f"district_{size}"))
        digest = hashlib.sha256()
        for file in sorted((args.out / "Assets" / "Models").iterdir()):
            digest.update(file.name.encode() + file.read_bytes())
        if models not in (None, digest.digest()):
            raise SystemExit("two sizes gave different models, so their scenes cannot share them: a bug in generate_district.py")
        models = digest.digest()
    lines = ["ENGINE_PROJECT 1", 'name "District"', 'version "1.0"', f'start_scene "district_{args.start}.scene"']
    lines += [f'package_scene "district_{size}.scene"' for size in sizes if size != args.start]
    lines.append("phone_graphics scale 0.5 shadows 0 skinned 16")
    (args.out / "Game.project").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
