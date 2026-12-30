#!/usr/bin/env python3
"""How far two pictures are apart (Milestone 14, slice 6b): the headless captures of two packs or two players, or two photographs of the phone.

    python -I compare_pictures.py <one.png> <other.png> [<one> <other>]...
    python -I compare_pictures.py --captures <engine_player.exe> <game> <engine_player.exe> <game> <scratch folder> [<scene>@<tick>]...

A line for each pair: the pixels that differ at all, the mean and the most a channel differs by, of 255, and the most a block of 8 x 8 pixels differs
by on average in a channel. The second way makes the pairs first, 1024 x 576, one of each player, and says whether the states at the end are the
same too; each player needs its `materials` folder beside it and <game> is a .pak or a project folder. Without a scene ("-@300") a game's own first
scene is taken. No window is shown and nothing outside the scratch folder is written.
"""
import pathlib
import struct
import subprocess
import sys
import zlib


def pixels(file):
    """Width, height and the RGB rows of an 8-bit RGB or RGBA PNG that is not interlaced, which our player and Android both write."""
    data = pathlib.Path(file).read_bytes()
    at, packed = 8, b""
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            width, height, depth, colour, _, _, interlaced = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            packed += body
        at += 12 + length
    if depth != 8 or colour not in (2, 6) or interlaced:
        raise SystemExit(f"{file}: not a PNG this tool reads")
    raw, step = zlib.decompress(packed), 3 if colour == 2 else 4
    stride, before, rows = width * step, bytearray(width * step), []
    for y in range(height):
        kind, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride if kind else 0):
            left, up, corner = row[i - step] if i >= step else 0, before[i], before[i - step] if i >= step else 0
            if kind == 1:
                guess = left
            elif kind == 2:
                guess = up
            elif kind == 3:
                guess = (left + up) // 2
            else:
                near = left + up - corner
                a, b, c = abs(near - left), abs(near - up), abs(near - corner)
                guess = left if a <= b and a <= c else up if b <= c else corner
            row[i] = (row[i] + guess) & 255
        before = row
        if step == 4:
            rgb = bytearray(width * 3)
            for c in range(3):
                rgb[c::3] = row[c::4]
            row = rgb
        rows.append(bytes(row))
    return width, height, rows


def compare(one, other):
    (width, height, a), (w, h, b) = pixels(one), pixels(other)
    if (width, height) != (w, h):
        raise SystemExit(f"{one} is {width} x {height} and {other} {w} x {h}")
    differ = total = most = 0
    blocks = {}
    for y in range(height):
        if a[y] == b[y]:
            continue
        off = [p - q for p, q in zip(a[y], b[y])]
        for x in range(width):
            if any(off[3 * x:3 * x + 3]):
                differ += 1
        total += sum(map(abs, off))
        most = max(most, max(map(abs, off)))
        for i, d in enumerate(off):
            if d:
                key = (y // 8, i // 24, i % 3)
                blocks[key] = blocks.get(key, 0) + d
    worst = max(map(abs, blocks.values()), default=0) / 64
    return f"{differ} of {width * height} pixels differ; mean {total / (width * height * 3):.2f} of 255, most {most}, worst 8x8 block {worst:.2f}"


def capture(player, game, scene, tick, file):
    command = [str(player), "--headless", str(game), "--ticks", tick, "--capture-tick", tick, "--capture", str(file), "--state", str(file.with_suffix(".json"))]
    ran = subprocess.run(command + (["--scene", scene] if scene != "-" else []), capture_output=True, text=True, errors="replace", creationflags=0x08000000)
    if ran.returncode:
        raise SystemExit(f"{command}: exit {ran.returncode}\n{ran.stderr}")


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--captures":
        one, first, other, second, scratch = map(pathlib.Path, sys.argv[2:7])
        scratch.mkdir(parents=True, exist_ok=True)
        for n, wanted in enumerate(sys.argv[7:]):
            scene, tick = wanted.rsplit("@", 1)
            files = [scratch / f"{n}_{side}.png" for side in ("one", "other")]
            capture(one, first, scene, tick, files[0])
            capture(other, second, scene, tick, files[1])
            states = [file.with_suffix(".json").read_bytes() for file in files]
            print(f"{first.stem}, {'first scene' if scene == '-' else scene}, tick {tick}: {compare(*files)}; states {'the same' if states[0] == states[1] else 'DIFFER'}", flush=True)
    elif len(sys.argv) > 2 and len(sys.argv) % 2:
        for one, other in zip(sys.argv[1::2], sys.argv[2::2]):
            print(f"{pathlib.Path(one).name}, {pathlib.Path(other).name}: {compare(one, other)}", flush=True)
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
