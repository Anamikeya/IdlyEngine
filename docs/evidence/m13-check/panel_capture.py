# Milestone 13, slice 2c: where the script checker's findings are shown. A hidden editor (no window, no settings) opens a
# project made under %TEMP% whose one script has a few slips, and captures its whole window: the Script Editor's list
# (at line 11, where the markers are), the same after the run has stopped the script, and the Message Log when Play starts. Then what --package
# prints. Everything it made but the pictures is deleted again.
#   python -I panel_capture.py <folder of engine_editor.exe> <folder for the pictures>
import os, shutil, struct, subprocess, sys, tempfile, zlib

bin, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
scratch = tempfile.mkdtemp(prefix="m13-check-")
project = os.path.join(scratch, "project")
os.makedirs(os.path.join(project, "Assets", "Scripts"))

def write(name, text):
    with open(os.path.join(project, name), "w", encoding="utf-8", newline="\n") as f: f.write(text)

write("Game.project", 'ENGINE_PROJECT 1\nname "Slips"\nstart_scene "main.scene"\ninput_action "Open" key:E\n')
write("main.scene", """ENGINE_SCENE 8 4 3
ENTITY 1 0 "Gate" 0 1 0 0 0 0 1 2 2 0.2
ENTITY 2 0 "Floor" 0 0 0 0 0 0 1 10 1 10
ENTITY 3 0 "Sun" 0 5 0 -0.5 0 0 0.8660254 1 1 1
COMPONENTS 4
MESH 1 cube 0.8 0.3 0.2 0.6 0 - - - 1 1
SCRIPT 1 00000000000000aa "Scripts/Gate.lua" 0
MESH 2 plane 0.5 0.5 0.5 0.9 0 - - - 1 1
LIGHT 3 directional 1 1 1 60000 10 20 30 0
""")
write("Assets/Scripts/Gate.lua.meta", "version = 1\nid = 00000000000000aa\n")
write("Assets/Scripts/Gate.lua", """-- Opens while its key is held.
local Gate = { properties = { height = 3.0, speed = 2.0 } }

function Gate:start()
	self.closed = self.entity.position
end

function Gate:tick(dt)
	if engine.input.held("Opne") then self.height = self.height + dt end
	if self.score > 3 then
		engine.gmae.win()
	end
	print("höher ##", heigth)
end

function Gate:on_triger_enter(other)
	engine.game.anounce("opened")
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
    print(to, w, h)

def run(*arguments):
    return subprocess.run([os.path.join(bin, "engine_editor.exe"), *arguments], cwd=bin, stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding="utf-8",
                          creationflags=0x08000000, timeout=120)
try:
    at = ["--open-script", "Scripts/Gate.lua:11"]
    log = ["--panel", "Message Log"]
    for name, more in {"editor_findings": at, "editor_findings_played": [*at, "--run", "Play.Simulate"], "message_log": ["--run", "Play.Simulate", *log]}.items():
        ppm = os.path.join(scratch, name + ".ppm")
        made = run("--hidden", "--config-dir", os.path.join(scratch, "cfg_" + name), "--scene", os.path.join(project, "main.scene"), *more, "--screenshot", ppm, "--screenshot-frame", "300")
        assert made.returncode == 0, made.stderr
        png(ppm, os.path.join(out, name + ".png"))
    packaged = run("--package", project, os.path.join(scratch, "out"))
    print("--package exits with", packaged.returncode)
    print(packaged.stdout.replace(scratch, "<scratch>"), packaged.stderr.replace(scratch, "<scratch>"))
finally:
    shutil.rmtree(scratch, ignore_errors=True)
