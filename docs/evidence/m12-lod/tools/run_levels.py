"""Milestone 12, slice 3: the tour of 20,000 models with levels of detail and without, on one build.

    python -I run_levels.py <build>/bin <scratch folder> [tour|pictures|models]...

tour      hidden 1920x1080 player runs of the whole tour, 3,600 ticks, as the baseline's (docs/evidence/m12-baseline/tools/
          run_baseline.py, whose `timed` this uses): instance sets three times each way in turn, entities once. Into
          player_1080p/; what Filament said of its arenas into arena_messages.txt. Nothing else may run meanwhile.
pictures  the headless player's capture of three ticks each way, compared: pictures/ and pictures.txt
models    asset_tests' what_levels_cost and instanced_drawing_tests' a_level_comes_in_without_a_pop on the district's 200
          models: levels_of_the_models.txt and switches.txt
"""
import os
import pathlib
import struct
import subprocess
import sys
import zlib

HERE = pathlib.Path(__file__).resolve().parents[1]
ROOT = HERE.parents[2]
os.environ["M12_EVIDENCE"] = str(HERE)
parts = sys.argv[3:] or ["tour", "pictures", "models"]
sys.argv = sys.argv[:3]
baseline = ROOT / "docs/evidence/m12-baseline/tools/run_baseline.py"
space = {"__file__": str(baseline), "__name__": "baseline"}
exec(compile(baseline.read_text(encoding="utf-8"), str(baseline), "exec"), space)
bin_folder, scratch = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
scratch.mkdir(parents=True, exist_ok=True)


def district(form, levels):
    project = scratch / f"{form}_levels_{levels}"
    if not project.exists():
        subprocess.run([sys.executable, "-I", str(ROOT / "tools/district/generate_district.py"), "--pieces", "20000", "--models", "Models", "--tour",
                        "--mode", form, *([] if levels == "on" else ["--lod-count", "1"]), "--out", str(project)], check=True, capture_output=True)
    return project


def pixels(png):
    """An 8-bit RGB or RGBA PNG's rows, as (width, height, channels, bytes)."""
    data, at, body = png.read_bytes(), 8, b""
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        chunk = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            width, height, _, colour = struct.unpack(">IIBB", chunk[:10])
        if kind == b"IDAT":
            body += chunk
        at += length + 12
    channels = {2: 3, 6: 4}[colour]
    raw, stride, out, before = zlib.decompress(body), width * channels, bytearray(), bytearray(width * channels)
    for y in range(height):
        how, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if how:
            for i in range(stride):
                a, b = row[i - channels] if i >= channels else 0, before[i]
                c = before[i - channels] if i >= channels else 0
                if how == 1:
                    guess = a
                elif how == 2:
                    guess = b
                elif how == 3:
                    guess = (a + b) // 2
                else:
                    p = a + b - c
                    guess = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
                row[i] = (row[i] + guess) & 255
        out += row
        before = row
    return width, height, channels, bytes(out)


if "tour" in parts:
    (HERE / "player_1080p").mkdir(exist_ok=True)
    runs = [("instances", levels, again) for again in (1, 2, 3) for levels in ("off", "on")] + [("entities", "off", 1), ("entities", "on", 1)]
    for form, levels, again in runs:
        space["timed"]("engine_player.exe", ["--project", district(form, levels), "--hidden", "--perf-run", 300, "--perf-ticks", 3600],
                       f"{form}_levels_{levels}_run{again}", "player_1080p")
    space["arena"]()
if "pictures" in parts:
    (HERE / "pictures").mkdir(exist_ok=True)
    lines = []
    for tick in (600, 1800, 3000):
        made = []
        for levels in ("off", "on"):
            file = HERE / "pictures" / f"tour_{tick}_levels_{levels}.png"
            subprocess.run([str(bin_folder / "engine_player.exe"), "--headless", str(district("instances", levels)), "--ticks", str(tick), "--capture", str(file),
                            "--capture-tick", str(tick), "--state", str(scratch / f"state_{levels}_{tick}.json")], check=True, capture_output=True)
            made.append(pixels(file))
        (width, height, channels, a), (_, _, _, b) = made
        off = [max(abs(a[p + c] - b[p + c]) for c in range(3)) for p in range(0, len(a), channels)]
        total = sum(abs(a[p + c] - b[p + c]) for p in range(0, len(a), channels) for c in range(3))
        same = (scratch / f"state_off_{tick}.json").read_bytes() == (scratch / f"state_on_{tick}.json").read_bytes()
        lines.append(f"tick {tick}, {width}x{height}, levels against full detail: mean {total / len(off) / 3:.3f} of 255, "
                     f"{100 * sum(d > 16 for d in off) / len(off):.3f} % of pixels over 16; headless JSON {'identical' if same else 'DIFFERENT'}")
        print(lines[-1], flush=True)
    (HERE / "pictures.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
if "models" in parts:
    environment = os.environ | {"GAMEENGINE_TEST_MODELS": str(district("instances", "on") / "Assets/Models")}
    for program, case, name in (("asset_tests", "what_levels_cost", "levels_of_the_models"), ("instanced_drawing_tests", "a_level_comes_in_without_a_pop", "switches")):
        said = subprocess.run([str(bin_folder / f"{program}.exe"), "--run", case], cwd=scratch, env=environment, capture_output=True, text=True, errors="replace")
        (HERE / f"{name}.txt").write_text(said.stdout, encoding="utf-8", newline="\n")
        print(name, "exit", said.returncode, said.stdout.splitlines()[-1], flush=True)
