"""tools/district/generate_district.py with finer models: each triangle cut into n x n, n so that a model has about so many.

    python -I dense_district.py <triangles a model> <the generator's arguments>...
"""
import math
import pathlib
import sys

wanted = int(sys.argv.pop(1))
generator = pathlib.Path(__file__).resolve().parents[4] / "tools/district/generate_district.py"
space = {"__file__": str(generator), "__name__": "generator"}
exec(compile(generator.read_text(encoding="utf-8"), str(generator), "exec"), space)
write_glb = space["glb"]


def cut(part, n):
    rows = (part.positions, part.normals, part.uvs)
    old, part.indices, seen = part.indices, [], {}

    def corner(abc, weights):
        key = tuple(sorted((v, w) for v, w in zip(abc, weights) if w))
        if key not in seen:
            seen[key] = len(part.positions)
            for row in rows:
                row.append([sum(row[v][a] * w for v, w in key) / n for a in range(len(row[abc[0]]))])
        return seen[key]

    for t in range(0, len(old), 3):
        abc = old[t:t + 3]
        at = lambda i, j: corner(abc, (n - i - j, i, j))
        for i in range(n):
            for j in range(n - i):
                part.indices += [at(i, j), at(i + 1, j), at(i, j + 1)]
                if i + j < n - 1:
                    part.indices += [at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)]


def glb(name, parts):
    n = max(1, round(math.sqrt(3 * wanted / sum(len(p[0].indices) for p in parts))))
    for part, *_ in parts:
        cut(part, n)
    return write_glb(name, parts)


space["glb"] = glb
space["main"]()
