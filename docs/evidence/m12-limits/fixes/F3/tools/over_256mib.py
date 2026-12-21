"""Scene files around the new 256 MiB limit (fix F3, issue 7), written into a `gen.py limits` project beside its
district.scene: one 1 MiB under the limit (trailing spaces), one 1 MiB over it (trailing spaces), and one over it whose
limit falls inside a COLLIDER record (spaces between its fields), the case that used to name the record.

    python -I over_256mib.py <limits project folder>
"""
import pathlib
import sys

project = pathlib.Path(sys.argv[1])
base = (project / "district.scene").read_bytes()
limit = 256 * 1024 * 1024
cases = {
    "bytes_under_256mib": base + b" " * (limit - (1 << 20) - len(base)),
    "bytes_over_256mib": base + b" " * (limit + (1 << 20) - len(base)),
}
# The last COLLIDER record split after its shape by more spaces than the limit leaves.
at = base.rindex(b"\nCOLLIDER ") + 1
shape_end = base.index(b" ", base.index(b" ", at + 9) + 1)
cases["collider_over_256mib"] = base[:shape_end] + b" " * (limit + (1 << 20)) + base[shape_end:]
for name, data in cases.items():
    (project / f"{name}.scene").write_bytes(data)
    print(f"{name}.scene {len(data)}")
