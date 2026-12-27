"""Every way a script has to get Lua code run by the garbage collector, a closing variable or an error, each in a player of its own.

    python -I docs/evidence/m13-gc/probe.py <bin folder or engine_player.exe> [case...]

Each case is a Blank project in a scratch folder (deleted at the end) whose only script does the case in `start`; its
loop is a plain `while true do end`. `engine_player.exe --headless --ticks 5` plays it, with no window, and is killed
LIMIT seconds after it starts, so nothing here can hang. The control does the same without a finalizer: what it takes is
what starting a player and playing 5 ticks costs.
"""
import pathlib, re, shutil, subprocess, sys, tempfile, time

LIMIT = 5.0
REPO = pathlib.Path(__file__).resolve().parents[3]
LOOP = "function() while true do end end"
CHURN = "for i = 1, 100 do Asset('/Game/A' .. i) end collectgarbage() collectgarbage()"

CASES = {  # name: the body of start(); `later` runs in the third tick
    "control": "setmetatable({}, {__index = {}}) collectgarbage()",
    "plain_loop": "while true do end",
    # A __gc of the script's own.
    "setmetatable": f"setmetatable({{}}, {{__gc = {LOOP}}}) collectgarbage()",
    "setmetatable_at_stop": f"KEEP = setmetatable({{}}, {{__gc = {LOOP}}})",
    "placeholder_then_function": f"local m = {{__gc = true}} setmetatable({{}}, m) m.__gc = {LOOP} collectgarbage()",
    "rawset_then_setmetatable": f"local m = {{}} rawset(m, '__gc', {LOOP}) setmetatable({{}}, m) collectgarbage()",
    "added_after_setmetatable": f"local m = {{}} setmetatable({{}}, m) m.__gc = {LOOP} collectgarbage()",
    "with___metatable": f"setmetatable({{}}, {{__gc = {LOOP}, __metatable = 'locked'}}) collectgarbage()",
    "in_a_coroutine": f"coroutine.wrap(function() setmetatable({{}}, {{__gc = {LOOP}}}) collectgarbage() end)()",
    "in_loaded_text": f"load([[setmetatable({{}}, {{__gc = {LOOP}}})]], 'x', 't', {{setmetatable = setmetatable}})() collectgarbage()",
    "under_pcall": f"pcall(setmetatable, {{}}, {{__gc = {LOOP}}}) collectgarbage()",
    "library_function_as___gc": "setmetatable({1, 2}, {__gc = table.concat, __index = function() while true do end end, __len = function() while true do end end}) collectgarbage()",
    "coroutine_as___gc": f"setmetatable({{}}, {{__gc = coroutine.wrap({LOOP})}}) collectgarbage()",
    # The engine's metatables.
    "asset_metatable": f"getmetatable(Asset('/Game/A')).__gc = {LOOP} {CHURN}",
    "asset_metatable_rawset": f"rawset(getmetatable(Asset('/Game/A')), '__gc', {LOOP}) {CHURN}",
    "vec3_metatable": f"getmetatable(Vec3()).__gc = {LOOP} Vec3(1, 2, 3) collectgarbage()",
    "entity_metatable": f"getmetatable(self.entity).__gc = {LOOP} for i = 1, 9 do Entity() end collectgarbage()",
    "string_metatable": f"getmetatable('').__gc = {LOOP} local s = 'a' .. 1 s = nil collectgarbage()",
    "string_metatable_on_a_table": f"getmetatable('').__gc = {LOOP} setmetatable({{}}, getmetatable('')) collectgarbage()",
    "asset_type": f"Asset.__gc = {LOOP} {CHURN}",
    "vec3_type": f"Vec3.__gc = {LOOP} Vec3(1, 2, 3) collectgarbage()",
    "asset_type_by_its___newindex": f"getmetatable(Asset).__newindex(Asset, '__gc', {LOOP}) {CHURN}",
    "asset_value": f"Asset('/Game/A').__gc = {LOOP} {CHURN}",
    "type_storage_at_stop": f"for k, v in pairs(_G) do if type(v) == 'userdata' and getmetatable(v) then getmetatable(v).__gc = {LOOP} end end",
    "own_instances_metatable": ("getmetatable(self).__gc = " + LOOP
        + " engine.spawn(self.entity, Vec3(0, 5, 0))"),
    # A closing variable's __close.
    "close_plain": "local x <close> = setmetatable({}, {__close = function() while true do end end})",
    "close_after_the_budget": "local x <close> = setmetatable({}, {__close = function() while true do end end}) while true do end",
    "close_in_a_wrapped_coroutine_after_the_budget":
        "coroutine.wrap(function() local x <close> = setmetatable({}, {__close = function() while true do end end}) while true do end end)()",
    "close_of_a_coroutine_after_the_budget":
        "local co = coroutine.create(function() local x <close> = setmetatable({}, {__close = function() while true do end end}) while true do end end) "
        "KEEP = co coroutine.resume(co)",
    "close_of_a_suspended_coroutine":
        "local co = coroutine.create(function() local x <close> = setmetatable({}, {__close = function() while true do end end}) coroutine.yield() end) "
        "coroutine.resume(co) coroutine.close(co)",
    # A message handler given to xpcall.
    "handler_after_the_budget": f"xpcall({LOOP}, {LOOP})",
    "handler_in_a_coroutine_after_the_budget": f"coroutine.wrap(function() xpcall({LOOP}, {LOOP}) end)()",
    "handler_after_library_work": f"xpcall(function() string.rep('', 1 << 62) end, {LOOP})",
    "handler_of_an_ordinary_error": f"xpcall(function() error('x') end, {LOOP})",
}
LATER = {"close_of_a_coroutine_after_the_budget": "if KEEP then coroutine.close(KEEP) end"}


def main():
    player = pathlib.Path(sys.argv[1]).resolve()
    if player.is_dir():
        player = player / "engine_player.exe"
    chosen = sys.argv[2:] or list(CASES)
    scratch = pathlib.Path(tempfile.mkdtemp(prefix="m13gc_"))
    print(f"{player.name}, killed after {LIMIT:.0f} s")
    try:
        for name in chosen:
            body, later = CASES[name] if isinstance(CASES[name], tuple) else (CASES[name], LATER.get(name, ""))
            project = scratch / name
            shutil.copytree(REPO / "Templates/Blank/Project", project)
            scripts = project / "Assets" / "Scripts"
            scripts.mkdir(parents=True)
            (scripts / "Probe.lua").write_text(
                f"local S = {{}}\nfunction S:start() {body}\nend\nfunction S:tick() self.n = (self.n or 0) + 1 if self.n == 3 then {later} end end\nreturn S\n",
                encoding="utf-8", newline="\n")
            scene = project / "Scenes/main.scene"
            text = scene.read_text(encoding="utf-8")
            text = text.replace("ENGINE_SCENE 8 5 4", "ENGINE_SCENE 8 7 6").replace("COMPONENTS 5", "COMPONENTS 7")
            # Two instances, so a metatable the engine shares between them is used again.
            text = text.replace("COMPONENTS 7", 'ENTITY 5 0 "Probe" 0 1 0 0 0 0 1 1 1 1\nENTITY 6 0 "Probe 2" 0 1 0 0 0 0 1 1 1 1\nCOMPONENTS 7')
            ref = '0123456789abcdef "Scripts/Probe.lua"'
            text = text.rstrip("\n") + f"\nSCRIPT 5 {ref} 0\nSCRIPT 6 {ref} 0\n"
            scene.write_text(text, encoding="utf-8", newline="\n")
            (scripts / "Probe.lua.meta").write_text("version = 1\nid = 0123456789abcdef\n", encoding="utf-8", newline="\n")
            start = time.perf_counter()
            process = subprocess.Popen([str(player), "--headless", str(project), "--ticks", "5", "--state", str(project / "state.json"),
                "--user-dir", str(project / "user")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            try:
                out, _ = process.communicate(timeout=LIMIT)
                verdict = f"ended   {time.perf_counter() - start:5.2f} s  exit {process.returncode}"
            except subprocess.TimeoutExpired:
                process.kill()
                out, _ = process.communicate()
                verdict = f"HUNG, killed at {LIMIT:.0f} s     "
            why = []
            state = project / "state.json"
            if state.exists():
                for message in re.findall(r'"(?:message|text)"\s*:\s*"((?:[^"\\]|\\.)*)"', state.read_text(encoding="utf-8", errors="replace")):
                    if message not in why:
                        why.append(message)
            output = out.decode("utf-8", "replace").strip()
            if output:
                why.append(output.splitlines()[-1])
            print(f"{name:48} {verdict}  {' | '.join(why)[:230]}", flush=True)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


main()
