"""The headless player's and the content pack's limits (Milestone 12 limits, network-player-android).

    python -I player_limits.py <repo> <scratch folder> <out folder> <experiment> [...]

Experiments (each writes <out folder>/<name>.txt):
  args      --ticks / --state-every / --capture-tick values just inside and outside their limits
  ticks     the Blank template for 1, 10^4, 10^5, 10^6, 10^7 ticks: time per tick, peak working set
  state     --state-every 1: bytes per state line and per tick (Blank and the shooter sample)
  input     an input file of N 'press' statements on tick 1, played for 1 and 601 ticks: parse cost, per-tick cost
  bigfile   an input file of comment lines only, 1 GiB
  project   Game.project values at and past each limit (name, version, window, package scenes, actions, touch
            buttons, bindings, the 1 MiB file)
  scene     a start scene of exactly 256 MiB and of 256 MiB + 1 byte (padded with trailing newlines)
  pack      .pak files written here in the engine's format (content_pack.h): a valid one, one whose files lie past
            4 GiB, a damaged byte, a header claiming 1,000,001 files, an index claiming 512 MiB + 1, a truncated pack

Projects are copies of Templates/Blank/Project under the scratch folder. The player runs with --headless only, so no
window is made, and with no --user-dir, so it writes nothing outside the state file.
"""
import hashlib
import pathlib
import shutil
import struct
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import measure  # noqa: E402

REPO = pathlib.Path(sys.argv[1])
SCRATCH = pathlib.Path(sys.argv[2])
OUT = pathlib.Path(sys.argv[3])
PLAYER = REPO / "build-m8-windows-msvc-release" / "bin" / "engine_player.exe"
BIN = PLAYER.parent
HW = "5800X / RTX 3080 (headless: CPU only)"


def blank(name):
    folder = SCRATCH / name
    if folder.exists():
        shutil.rmtree(folder)
    shutil.copytree(REPO / "Templates" / "Blank" / "Project", folder)
    return folder


def play(args, timeout=600):
    return measure.run([str(PLAYER), "--headless"] + [str(a) for a in args], cwd=str(BIN), timeout=timeout)


def summary(r):
    err = " | ".join(l.strip() for l in r["stderr"].splitlines() if l.strip() and "Filament" not in l)[:400]
    return (f"exit {r['exit']}, {r['wall_ms']:.0f} ms, peak {measure.mib(r['peak_ws'])}"
            + (f", killed {r['killed']}" if r["killed"] else "") + (f", stderr: {err}" if err else ""))


def write(name, lines):
    (OUT / f"{name}.txt").write_text("\n".join([f"# {name}: {HW}"] + lines) + "\n", encoding="utf-8", newline="\n")
    print("\n".join(lines), flush=True)


def exp_args():
    game = blank("args")
    state = SCRATCH / "args_state.json"
    cases = [["--ticks", "0"], ["--ticks", "10000000", "--state-every", "10000001"], ["--ticks", "10000001"],
             ["--ticks", "-5"], ["--ticks", "1e3"], ["--ticks", "18446744073709551617"],
             ["--ticks", "10", "--state-every", "11"], ["--ticks", "10", "--capture", str(SCRATCH / "c.png"), "--capture-tick", "11"],
             ["--ticks", "10", "--state-every", "10"]]
    lines = []
    for c in cases:
        r = play([game] + c + ["--state", state], timeout=60)
        lines.append(f"{' '.join(c)}: {summary(r)}")
    write("args", lines)


def exp_ticks():
    game = blank("ticks")
    lines = []
    base = None
    for t in [1, 10_000, 100_000, 1_000_000, 10_000_000]:
        r = play([game, "--ticks", t, "--state", SCRATCH / "ticks_state.json"], timeout=600)
        if t == 1:
            base = r["wall_ms"]
        per = (r["wall_ms"] - base) / (t - 1) * 1000 if t > 1 else 0
        lines.append(f"Blank, --ticks {t}: {summary(r)}; {per:.2f} us per tick beyond the first")
    write("ticks", lines)


def exp_state():
    lines = []
    cases = [("Blank", blank("state"), [1000, 100_000]),
             ("PhysicsShooter sample", REPO / "Samples" / "PhysicsShooter", [600, 6000])]
    for label, game, counts in cases:
        for t in counts:
            out = SCRATCH / "state_every.json"
            r = play([game, "--ticks", t, "--state-every", 1, "--state", out], timeout=600)
            size = out.stat().st_size if out.exists() else 0
            nlines = sum(1 for _ in out.open("rb")) if out.exists() else 0
            lines.append(f"{label}, --ticks {t} --state-every 1: {summary(r)}; state file {size} bytes, {nlines} lines, "
                         f"{size / max(1, nlines):.0f} bytes a line")
    write("state", lines)


def exp_input():
    game = blank("input")
    lines = []
    base = {}
    for t in [1, 601]:
        base[t] = play([game, "--ticks", t, "--state", SCRATCH / "in_state.json"])["wall_ms"]
    lines.append(f"no input: 1 tick {base[1]:.0f} ms, 601 ticks {base[601]:.0f} ms")
    for n in [100, 1000, 10_000, 100_000, 1_000_000, 10_000_000]:
        f = SCRATCH / "presses.txt"
        f.write_bytes(b"tick 1: press Jump\n" * n)
        size = f.stat().st_size
        r1 = play([game, "--ticks", 1, "--input", f, "--state", SCRATCH / "in_state.json"])
        r601 = play([game, "--ticks", 601, "--input", f, "--state", SCRATCH / "in_state.json"], timeout=600)
        per = (r601["wall_ms"] - r1["wall_ms"] - (base[601] - base[1])) / 600
        lines.append(f"{n} presses ({size} bytes): 1 tick: {summary(r1)}")
        lines.append(f"    601 ticks: {summary(r601)}; extra per tick from the input {per:.3f} ms")
        if r601["killed"] or per > 50:
            lines.append("    stopped stepping: past the 16.7 ms tick")
            break
    write("input", lines)


def exp_bigfile():
    game = blank("bigfile")
    f = SCRATCH / "comments.txt"
    line = b"# " + b"x" * 125 + b"\n"
    with f.open("wb") as out:
        block = line * 8192
        for _ in range((1 << 30) // len(block)):
            out.write(block)
    r = play([game, "--ticks", 1, "--input", f, "--state", SCRATCH / "big_state.json"])
    write("bigfile", [f"input file of comment lines, {f.stat().st_size} bytes, 1 tick: {summary(r)}"])
    f.unlink()


def project_text(extra=None, name="Blank", version="0.1", window="1600 900"):
    lines = ["ENGINE_PROJECT 1", f'name "{name}"', f'version "{version}"', 'start_scene "Scenes/main.scene"',
             f"window {window}", "fullscreen 0", "vsync 1", "engine 9"]
    return "\n".join(lines + (extra or [])) + "\n"


def exp_project():
    game = blank("project")
    pf = game / "Game.project"
    keys = ["MoveForward", "MoveBack", "MoveLeft", "MoveRight", "Jump", "Sprint", "Fire", "Reload", "Interact", "Shoulder"]
    letters = [chr(c) for c in range(ord("A"), ord("Z") + 1)]

    def actions(n):
        return [f'input_action "A{i}" key:{letters[i % 26]}' for i in range(n)]

    def buttons(n):
        # One action per button: an action has at most one touch button.
        return (actions(n) +
                [f'touch_button "A{i}" at {60 + 40 * (i % 8)} {60 + 60 * (i // 8)} radius 16 label "B{i}"' for i in range(n)])

    def bindings(n):
        return ['input_action "Jump" ' + " ".join(f"key:{letters[i]}" for i in range(n))]

    def scenes(n):
        return [f'package_scene "Scenes/s{i}.scene"' for i in range(n)]

    cases = [("name 64 bytes", project_text(name="N" * 64)), ("name 65 bytes", project_text(name="N" * 65)),
             ("version 32", project_text(version="1" * 32)), ("version 33", project_text(version="1" * 33)),
             ("window 16384 16384", project_text(window="16384 16384")), ("window 16385 900", project_text(window="16385 900")),
             ("window 639 360", project_text(window="639 360")),
             ("256 package scenes", project_text(scenes(256))), ("257 package scenes", project_text(scenes(257))),
             ("64 input actions", project_text(actions(64))), ("65 input actions", project_text(actions(65))),
             ("16 touch buttons", project_text(buttons(16))), ("17 touch buttons", project_text(buttons(17))),
             ("16 bindings on one action", project_text(bindings(16))), ("17 bindings on one action", project_text(bindings(17)))]
    base = project_text()
    pad = (1 << 20) - len(base.encode())
    cases.append(("file of exactly 1 MiB (blank lines)", base + "\n" * pad))
    cases.append(("file of 1 MiB + 1 byte", base + "\n" * (pad + 1)))
    lines = []
    for label, text in cases:
        pf.write_bytes(text.encode())
        r = play([game, "--ticks", 1, "--state", SCRATCH / "proj_state.json"], timeout=60)
        lines.append(f"{label} ({len(text.encode())} bytes): {summary(r)}")
    del keys
    write("project", lines)


def exp_scene():
    game = blank("scene")
    scene = game / "Scenes" / "main.scene"
    text = scene.read_bytes()
    lines = []
    for label, size in [("exactly 256 MiB", 256 << 20), ("256 MiB + 1 byte", (256 << 20) + 1)]:
        scene.write_bytes(text + b"\n" * (size - len(text)))
        r = play([game, "--ticks", 1, "--state", SCRATCH / "scene_state.json"], timeout=600)
        lines.append(f"start scene {label} ({scene.stat().st_size} bytes, trailing newlines): {summary(r)}")
    scene.write_bytes(text)
    write("scene", lines)


def write_pack(path, files, filler=None):
    """files: list of (asset path, bytes), written sorted by path; filler: (path, size) of zero bytes, streamed."""
    entries = sorted(list(files) + ([(filler[0], None)] if filler else []), key=lambda e: e[0].encode())
    header_size = 8 + 4 + 4 + 8 + 8 + 32
    index = bytearray()
    with path.open("wb") as out:
        out.write(b"\0" * header_size)
        offset = header_size
        for name, data in entries:
            if data is None:
                h = hashlib.sha256()
                chunk = b"\0" * (1 << 24)
                left = filler[1]
                while left:
                    piece = chunk[:min(left, len(chunk))]
                    out.write(piece)
                    h.update(piece)
                    left -= len(piece)
                size, digest = filler[1], h.digest()
            else:
                out.write(data)
                size, digest = len(data), hashlib.sha256(data).digest()
            p = name.encode()
            index += struct.pack("<H", len(p)) + p + struct.pack("<QQ", offset, size) + digest
            offset += size
        out.write(index)
        out.seek(0)
        out.write(b"IDLYPAK1" + struct.pack("<IIQQ", 1, len(entries), offset, len(index)) + hashlib.sha256(index).digest())
    return offset


def exp_pack():
    game = blank("pack_src")
    files = [("Game.project", (game / "Game.project").read_bytes()), ("Scenes/main.scene", (game / "Scenes" / "main.scene").read_bytes())]
    pak = SCRATCH / "Blank.pak"
    lines = []

    def run(label, path):
        r = play([path, "--ticks", 60, "--state", SCRATCH / "pak_state.json"], timeout=600)
        lines.append(f"{label} ({path.stat().st_size} bytes): {summary(r)}")

    write_pack(pak, files)
    run("valid pack written here", pak)
    big = SCRATCH / "Big.pak"
    write_pack(big, files, filler=("Assets/aaa_filler.bin", (4 << 30) + (64 << 20)))
    run("pack with a 4.06 GiB file first, the project and scene at offsets past 4 GiB", big)
    big.unlink()
    raw = bytearray(pak.read_bytes())
    # The scene's bytes are the last file's: change one of them.
    damaged = SCRATCH / "Damaged.pak"
    index_offset = struct.unpack_from("<Q", raw, 16)[0]
    raw2 = bytearray(raw)
    raw2[index_offset - 5] ^= 0x01
    damaged.write_bytes(raw2)
    run("one data byte of the scene changed", damaged)
    count = SCRATCH / "Count.pak"
    raw3 = bytearray(raw)
    struct.pack_into("<I", raw3, 12, 1_000_001)
    count.write_bytes(raw3)
    run("header file count 1,000,001", count)
    struct.pack_into("<I", raw3, 12, 1_000_000)
    count.write_bytes(raw3)
    run("header file count 1,000,000 (index holds 2)", count)
    idx = SCRATCH / "Index.pak"
    raw4 = bytearray(raw)
    struct.pack_into("<Q", raw4, 24, (512 << 20) + 1)
    idx.write_bytes(raw4)
    run("header index size 512 MiB + 1", idx)
    trunc = SCRATCH / "Truncated.pak"
    trunc.write_bytes(raw[: len(raw) - 10])
    run("last 10 bytes cut off", trunc)
    short = SCRATCH / "Short.pak"
    short.write_bytes(raw[:40])
    run("40 bytes (shorter than the 64-byte header)", short)
    write("pack", lines)


if __name__ == "__main__":
    SCRATCH.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(parents=True, exist_ok=True)
    for name in sys.argv[4:]:
        globals()[f"exp_{name}"]()
