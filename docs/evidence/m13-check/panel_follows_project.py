# Milestone 13, slice 2c: the Script Editor's findings follow the project, not only the text. A hidden editor (no window, no
# settings) opens a script that names an action, a script and a scene the project lacks. While it runs, this program writes the
# action into Game.project and makes the scene; the text is not touched. The capture must show one finding, the script's.
#   python -I panel_follows_project.py <folder of engine_editor.exe> <the picture, .png>
import os, shutil, struct, subprocess, sys, tempfile, time, zlib

bin, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
scratch = tempfile.mkdtemp(prefix="m13-follow-")
project = os.path.join(scratch, "project")
os.makedirs(os.path.join(project, "Assets", "Scripts"))

def write(name, text):
    with open(os.path.join(project, name), "w", encoding="utf-8", newline="\n") as f: f.write(text)

settings = 'ENGINE_PROJECT 1\nname "Follows"\nstart_scene "main.scene"\ninput_action "Jump" key:Space\n'
scene = "ENGINE_SCENE 8 1 0\nCOMPONENTS 0\n"
write("Game.project", settings)
write("main.scene", scene)
write("Assets/Scripts/Gate.lua.meta", "version = 1\nid = 00000000000000aa\n")
write("Assets/Scripts/Gate.lua", """local Gate = {}
function Gate:tick(dt)
	if engine.input.held("Open") then print("open") end
	engine.game.load_scene("two.scene")
	require("/Game/Scripts/Util")
end
return Gate
""")

def png(ppm, to):
    head, size, _, pixels = open(ppm, "rb").read().split(b"\n", 3)
    w, h = map(int, size.split())
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    rows = b"".join(b"\0" + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))
    with open(to, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))

try:
    for name, change in (("before", False), ("after", True)):
        ppm = os.path.join(scratch, name + ".ppm")
        started = time.monotonic()
        editor = subprocess.Popen([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", os.path.join(scratch, "cfg_" + name), "--scene", os.path.join(project, "main.scene"),
                                   "--open-script", "Scripts/Gate.lua", "--screenshot", ppm, "--screenshot-frame", "2400"], cwd=bin, stdin=subprocess.DEVNULL, creationflags=0x08000000)
        if change:
            time.sleep(5)
            assert editor.poll() is None, "the editor had ended before the change: raise --screenshot-frame"
            write("Game.project", settings + 'input_action "Open" key:E\n')
            write("two.scene", scene)
            changed = time.monotonic()
        assert editor.wait(120) == 0
        print(name, "ran for %.1f s" % (time.monotonic() - started), ", the change %.1f s before the end" % (time.monotonic() - changed) if change else "")
        png(ppm, out[:-4] + "_" + name + ".png")
finally:
    shutil.rmtree(scratch, ignore_errors=True)
