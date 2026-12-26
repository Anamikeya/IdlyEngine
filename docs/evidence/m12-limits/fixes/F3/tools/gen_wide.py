"""Writes a project whose scene reads in under 256 MiB but saves over it: every entity has 16 behaviors of 32 values
of 0.1, which the writer puts down with 17 significant digits (0.10000000000000001). Fix F3, issue 7.

    python -I gen_wide.py <project folder> <entities>
"""
import pathlib
import sys

out, count = pathlib.Path(sys.argv[1]), int(sys.argv[2])
(out / "Assets").mkdir(parents=True, exist_ok=True)
(out / "Game.project").write_text('ENGINE_PROJECT 1\nname "Wide"\nstart_scene "wide.scene"\n', encoding="utf-8", newline="\n")
values = " 32" + "".join(f" k{v} 0.1" for v in range(32))
lines = [f"ENGINE_SCENE 8 {count + 1} {count}"]
lines += [f'ENTITY {i} 0 "Wide {i}" {i % 100} 0 {i // 100} 0 0 0 1 1 1 1' for i in range(1, count + 1)]
lines.append(f"COMPONENTS {count * 16}")
lines += [f"BEHAVIOR {i} b{b}{values}" for i in range(1, count + 1) for b in range(16)]
scene = out / "wide.scene"
scene.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
print(f"{scene}: {count} entities, {count * 16} behaviors, {scene.stat().st_size} bytes")
