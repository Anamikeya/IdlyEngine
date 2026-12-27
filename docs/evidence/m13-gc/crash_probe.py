"""What a script can do to the engine's own finalizers and to sol2's internals, each case in a player of its own.

    python -I docs/evidence/m13-gc/crash_probe.py <bin folder or engine_player.exe> [case... | sweep]

Each case is a Blank project in a scratch folder (deleted at the end) whose only script does the case in `start`, played
by `engine_player.exe --headless --ticks 5` with no window. Windows' crash dialogs are off for this process, and so for
the players it starts; a player still running after LIMIT seconds is killed. A case says "CRASH" when the player ended
by an exception of Windows (0xc0000005 is an access violation, 0xc0000374 a broken heap).

`sweep` finds every C function a script can reach from its globals and from one value of each of the engine's types, and
calls each, in a player of its own, with many kinds of arguments. It leaves out what ends or slows a game by design.
"""
import concurrent.futures, ctypes, json, os, pathlib, re, shutil, subprocess, sys, tempfile

LIMIT = 30.0
REPO = pathlib.Path(__file__).resolve().parents[3]
LONG = '("/Game/A name too long to be kept inside the string itself "):rep(3)'
CHURN = "for i = 1, 2000 do local a = Asset('/Game/Another long name that needs the heap ' .. i) end collectgarbage() collectgarbage()"
REUSE = "collectgarbage() collectgarbage() KEEPT = {} for i = 1, 20000 do KEEPT[i] = ('\\255'):rep(60 + i % 260) .. i end"
STATIC = "'__sol.static_new_index'"
STORAGE = "local function storage(of) for k, v in pairs(_G) do if type(v) == 'userdata' and getmetatable(v) and k:find(of) then return v, k end end end"

CASES = {  # name: the body of start(). What a case prints, or the error that stopped it, is shown beside its end.
    "heap": "print(collectgarbage('count') * 1024) collectgarbage() print(collectgarbage('count') * 1024)",
    "control": "local a = Asset('/Game/A') collectgarbage() print(a.name)",
    # Asset's own finalizer, called by hand.
    "asset_gc_once": f"local a = Asset({LONG}) getmetatable(a).__gc(a) {CHURN} print(#a.name)",
    "asset_gc_twice": f"local a = Asset({LONG}) local gc = getmetatable(a).__gc gc(a) gc(a) {CHURN}",
    "asset_gc_as_a_field": f"local a = Asset({LONG}) a.__gc(a) a:__gc() {CHURN}",
    "asset_gc_of_nothing": "getmetatable(Asset('a')).__gc()",
    "asset_gc_of_a_table": "getmetatable(Asset('a')).__gc({})",
    "asset_gc_of_a_vec3": f"local gc = getmetatable(Asset('a')).__gc for i = 1, 100 do gc(Vec3(i, 2, 3)) end {CHURN}",
    "asset_gc_of_an_entity": f"local gc = getmetatable(Asset('a')).__gc for i = 1, 100 do gc(self.entity) end {CHURN}",
    "asset_gc_of_a_light_userdata": "getmetatable(Asset('a')).__gc(getmetatable(Vec3()).class_check)",
    "asset_gc_as___index": "print(setmetatable({}, {__index = getmetatable(Asset('a')).__gc}).x)",
    "asset_gc_as___close": "do local x <close> = setmetatable({}, {__close = getmetatable(Asset('a')).__gc}) end",
    "asset_gc_in_a_coroutine": f"local a = Asset({LONG}) local gc = getmetatable(a).__gc coroutine.wrap(gc)(a) coroutine.wrap(gc)(a) {CHURN}",
    # The finalizer of the storage sol2 keeps behind each type.
    "storage_gc": f"{STORAGE} local s = storage('Asset') getmetatable(s).__gc(s) {CHURN} print(tostring(Asset('b')))",
    "storage_gc_twice": f"{STORAGE} local s = storage('Vector3') local gc = getmetatable(s).__gc gc(s) gc(s) print(tostring(Vec3(1, 2, 3)))",
    "storage_gc_of_another": f"{STORAGE} getmetatable(storage('Vector3')).__gc(storage('Asset')) {CHURN}",
    "storage_gc_of_nothing": f"{STORAGE} getmetatable(storage('Vector3')).__gc()",
    # sol2's names among the globals.
    "storages_to_nil": f"for k, v in pairs(_G) do if type(v) == 'userdata' then _G[k] = nil end end {CHURN} for i = 1, 9 do print(Vec3(1, 2, 3).x, Asset('b').name, self.entity.name) end Vec3.y2 = 1",
    "storages_to_nil_by_rawset": f"for k, v in pairs(_G) do if type(v) == 'userdata' then rawset(_G, k, nil) end end {CHURN} print(Vec3(1, 2, 3):length(), Asset('b').name)",
    "storages_to_nil_by_next": f"local k, v = next(_G) while k do if type(v) == 'userdata' then _G[k] = false end k, v = next(_G, k) end {CHURN} print(Vec3(1, 2, 3):length(), Asset('b').name)",
    "storages_swapped": f"{STORAGE} local a, ka = storage('Asset') local v, kv = storage('Vector3') _G[ka], _G[kv] = v, a {CHURN} print(Vec3(1, 2, 3):length(), Asset('b').name)",
    "globals_made_weak": f"local vec3, asset, print, collectgarbage, Asset = Vec3, Asset, print, collectgarbage, Asset setmetatable(_G, {{__mode = 'v'}}) {CHURN} print(vec3(1, 2, 3):length(), asset('b').name)",
    "exception_handler": "_G['sol.\\u{2622}\\u{2622}'] = getmetatable(Vec3()).class_check print(pcall(require, 'Nowhere'))",
    "exception_handler_a_storage": "_G['sol.\\u{2622}\\u{2622}'] = getmetatable(Vec3)['__sol.storage'] print(pcall(require, 'Nowhere'))",
    "all_globals_to_nil": f"local G, collect, asset, vec3, print, tostring, pcall, require = _G, collectgarbage, Asset, Vec3, print, tostring, pcall, require for k in pairs(G) do G[k] = nil end for i = 1, 5 do collect() end print(tostring(asset('b')), tostring(vec3(1, 2, 3)), pcall(require, 'Nowhere'))",
    # A value whose finalizer has run, seen once more through a weak table's key.
    "finalized_key": f"local w = setmetatable({{}}, {{__mode = 'k'}}) for i = 1, 200 do w[Asset({LONG} .. i)] = i end collectgarbage() local n, bytes = 0, 0 for a in pairs(w) do n = n + 1 bytes = bytes + #a.name KEEP = a end {CHURN} print(n, bytes, KEEP and KEEP.name)",
    "finalized_value_kept": f"local w = setmetatable({{}}, {{__mode = 'k'}}) for i = 1, 200 do w[Asset({LONG} .. i)] = {{Asset({LONG} .. i)}} end collectgarbage() KEEP = {{}} for a, t in pairs(w) do KEEP[#KEEP + 1] = t[1] end {CHURN} local bytes = 0 for _, a in ipairs(KEEP) do bytes = bytes + #a.name .. '' end print(#KEEP, bytes)",
    "finalized_function": f"local w = setmetatable({{}}, {{__mode = 'k'}}) w[Asset({LONG})] = engine.log or engine.ticks engine.ticks = nil collectgarbage() for _, f in pairs(w) do KEEP = f end collectgarbage() {CHURN} print(KEEP and KEEP())",
    # An engine method kept, then replaced on its type: sol2 frees what the kept one uses.
    "method_replaced": f"local children = self.entity.children local e = self.entity Entity.children = function() end {CHURN} for i = 1, 20 do children(e) end print(#children(e))",
    "method_replaced_while_held_by_the_metatable": f"local mt = getmetatable(self.entity) local children = mt.children for i = 1, 50 do Entity.children = function() return i end end {CHURN} print(#children(self.entity))",
    "property_replaced": f"local get = rawget(getmetatable(self.entity), 'name') Entity.name = 5 {CHURN} print(get and get(self.entity), self.entity.name)",
    "method_replaces_itself": f"Vec3.sum = function(v) Vec3.sum = nil {CHURN} return v.x end print(Vec3(1, 2, 3):sum())",
    "index_replaces_itself": f"Vec3.__index = function(v, k) Vec3.__index = nil {CHURN} return k end print(Vec3(1, 2, 3).nothing)",
    "newindex_replaces_itself": f"Vec3.__newindex = function(v, k) Vec3.__newindex = nil {CHURN} end Vec3(1, 2, 3).nothing = 5",
    "userdata_as_a_types_keys": "Color[Color()] = 1 Color[Vec3()] = 2 print(Color[1])",
    "table_as_a_types_keys": "local m = {__eq = function() error('x') end} for i = 1, 40 do Color[setmetatable({}, m)] = i end print(Color[1])",
    "call_replaced": f"local mt = getmetatable(Vec3) local call = mt.__call Vec3.__call = 5 {CHURN} print(tostring(call(Vec3, 1, 2, 3)))",
    # A type written to in a coroutine that then dies: sol2 keeps the coroutine's state with what was written.
    "type_written_in_a_coroutine": f"for i = 1, 50 do coroutine.wrap(function() Vec3['f' .. i] = function(v) return v.x end end)() end {CHURN} collectgarbage() print(Vec3(1, 2, 3):f7())",
    "type_written_in_a_coroutine_and_again": f"for i = 1, 50 do coroutine.wrap(function() Vec3.f = function(v) return v.x end end)() {CHURN[:-34]} collectgarbage() end print(Vec3(1, 2, 3):f())",
    "type_numbered_in_a_coroutine": f"for i = 1, 50 do coroutine.wrap(function() Vec3[i % 5] = function(v) return v.x end end)() end {CHURN} collectgarbage() Vec3[3] = 1 print(Vec3[3], Vec3[4])",
    # The same through a value, which sol2 does in another place, and which only a nil makes remember the coroutine.
    "nil_through_a_value_in_a_coroutine": f"Entity.target = false local e = self.entity for i = 1, 100 do coroutine.wrap(function() e.target = nil end)() end {REUSE} print(e.target)",
    "nil_through_a_value_then_written": f"for i = 1, 200 do Vec3['f' .. i] = i end for i = 1, 200 do coroutine.wrap(function() Vec3()['f' .. i] = nil end)() end {REUSE} for i = 1, 200 do Vec3()['f' .. i] = {{i}} end print(Vec3().f7[1])",
    "nil_through_a_value_then_replaced": f"for i = 1, 200 do Vec3['f' .. i] = i end for i = 1, 200 do coroutine.wrap(function() Vec3()['f' .. i] = nil end)() end {REUSE} for i = 1, 200 do Vec3['f' .. i] = {{i}} end print(Vec3().f7[1])",
    "nil_through_a_values___newindex": f"Vec3.__newindex = function() end for i = 1, 100 do coroutine.wrap(function() Vec3().nothing = nil end)() end {REUSE} print(pcall(function() Vec3().nothing = 5 end)) Vec3.__newindex = nil",
    "nil_through_a_types_own_newindex": f"Vec3[{STATIC}] = function() end for i = 1, 100 do coroutine.wrap(function() Vec3.nothing = nil end)() end {REUSE} print(pcall(function() Vec3.nothing = 5 end))",
    # sol2 looks a global up inside a C++ catch block.
    "exception_inside_an_exception": "local e = Entity() setmetatable(_G, {__index = function() return e.name end}) _G['sol.\\u{2622}\\u{2622}'] = nil print(pcall(function() return e.name end))",
    "exception_inside_an_exception_by_require": "local require = require setmetatable(_G, {__index = function() return require('Nowhere') end}) _G['sol.\\u{2622}\\u{2622}'] = nil print(pcall(require, 'Nowhere'))",
    "exceptions_by_an_index_of_a_type": "local e = Entity() Entity.__index = function() return e.name end print(pcall(function() return e.nothing end))",
    "handler_of_calls_replaced": "for k in pairs(_G) do if type(k) == 'string' and k:find('^sol%.') then _G[k] = nil end end _G['sol.\\u{1F529}'] = function() error('x') end print(pcall(require, 'Nowhere')) error('the end')",
    # Modules: a script's own code run by C++, on the main thread even when a coroutine asked for it.
    "module_fails": "for i = 1, 300 do pcall(require, '/Game/Scripts/Bad') end print(pcall(require, '/Game/Scripts/Bad'))",
    "module_fails_in_a_coroutine": f"for i = 1, 300 do coroutine.wrap(function() pcall(require, '/Game/Scripts/Bad') end)() end {CHURN} print(coroutine.resume(coroutine.create(function() require('/Game/Scripts/Bad') end)))",
    "module_fails_in_a_coroutine_with_much_on_the_stack": f"local function f(n, ...) if n > 0 then return f(n - 1, n, ...) end local a, b, c = 'a', {{7}}, 3 for i = 1, 200 do coroutine.wrap(function() pcall(require, '/Game/Scripts/Bad') end)() collectgarbage() end {CHURN} return a, b[1], c, select('#', ...) end print(f(100))",
    "module_yields": f"local co = coroutine.create(function() return require('/Game/Scripts/Yields') end) print(coroutine.resume(co)) print(coroutine.resume(co)) {CHURN}",
    # sol2's other fields.
    "class_check_swapped": f"local v, a = getmetatable(Vec3()), getmetatable(Asset('a')) v.class_check, v.class_cast = a.class_check, a.class_cast print((Vec3(1, 2, 3) + Vec3(1, 2, 3)).x, Vec3.is and Vec3.is(Asset('a')))",
    "class_cast_garbage": "local v = getmetatable(Vec3()) v.class_check, v.class_cast, v.__name, v.__type = v.class_cast, 5, nil, nil print(Vec3(1, 2, 3):dot(Vec3(1, 2, 3)))",
    "storage_field_swapped": "local t, u = getmetatable(Vec3), getmetatable(Asset) t['__sol.storage'] = u['__sol.storage'] Vec3.more = 1 print(Vec3().more)",
    "metatable_emptied": f"for _, v in ipairs({{Vec3(), Color(), Quat(), Entity()}}) do local mt = getmetatable(v) for k in pairs(mt) do mt[k] = nil end end {CHURN} print(pcall(function() return Vec3(1, 2, 3).x end))",
    "asset_metatable_put_on_a_table": f"for i = 1, 100 do pcall(setmetatable, {{}}, getmetatable(Asset('a'))) end {CHURN}",
    "a_type_of_nothing": "print(pcall(getmetatable(Vec3).__newindex)) print(pcall(getmetatable(Vec3).__index)) print(pcall(getmetatable(Vec3()).__index)) print(pcall(getmetatable(Vec3()).__newindex))",
    "main_thread": "for k, v in pairs(_G) do if type(v) == 'thread' then print(k, pcall(coroutine.close, v)) print(pcall(coroutine.resume, v)) print(pcall(coroutine.wrap(function() return coroutine.close(v) end))) end end",
    "load_without_globals": "print(load('return _ENV')())",
}

# Lists what a script reaches, in an order that repeats, then calls one C function with everything.
SWEEP = r"""
if self.entity.id ~= 5 then return end -- A copy engine.spawn made.
local seen, found = {}, {}
local names = {}
local function name_of(k) return type(k) == "string" and (k:gsub("[^%w_%.]", "?")) or type(k) .. tostring(type(k) == "number" and k or "") end
local function walk(value, path, depth)
	local kind = type(value)
	if kind ~= "table" and kind ~= "userdata" and kind ~= "function" or seen[value] or depth > 9 then return end
	seen[value] = true
	if kind == "function" then found[#found + 1] = {path, value} return end
	names[#names + 1] = path .. ":" .. kind
	if kind == "table" then
		local keys = {}
		for k in next, value do keys[#keys + 1] = k end
		table.sort(keys, function(a, b) return type(a) == type(b) and type(a) ~= "table" and type(a) ~= "userdata" and a < b or type(a) < type(b) end)
		for _, k in ipairs(keys) do walk(rawget(value, k), path .. "." .. name_of(k), depth + 1) end
	end
	local meta = getmetatable(value)
	if meta then walk(meta, path .. "<meta>", depth + 1) end
end
walk(_G, "_G", 0)
for i, v in ipairs({Vec3(1, 2, 3), Color(1, 1, 1), Quat(), Entity(), Asset("/Game/A"), self.entity, ""}) do walk(v, "value" .. i, 0) end
walk(self, "self", 0)
-- What a script reads by name through sol2, not in a table a walk sees.
for _, type_name in ipairs({"Vec3", "Color", "Quat", "Entity", "Asset"}) do
	for _, field in ipairs({"__gc", "__sol.storage", "__type", "__index", "__newindex", "__call", "__name", "is", "new", "x"}) do
		local ok, v = pcall(function() return _G[type_name][field] end)
		if ok then walk(v, type_name .. "." .. field, 0) end
	end
end
if WHICH == 0 then
	for i, f in ipairs(found) do print("FUNCTION", f[1]) end
	for _, n in ipairs(names) do print("VALUE", n) end
	return
end
local path, f = found[WHICH][1], found[WHICH][2]
local light = getmetatable(Vec3()).class_check
local storage
for k, v in pairs(_G) do if type(v) == "userdata" and getmetatable(v) then storage = v break end end
local long = ("x"):rep(300)
local values = {nil, true, 0, -1, 1.5, math.mininteger, 0/0, "", "__gc", "x", long, {}, function() end, coroutine.create(function() end),
	Vec3(1, 2, 3), Color(1, 1, 1), Quat(), Entity(), self.entity, Asset(long), light, storage, Vec3, Asset, _G}
local count = 25
local pick = values
local function try(...) pcall(f, ...) end
try()
for i = 1, count do try(pick[i]) end
for i = 1, count do for j = 1, count do try(pick[i], pick[j]) end end
for i = 1, count do for j = 1, count do try(pick[i], pick[j], pick[(i * 7 + j * 3) % count + 1]) end end
for i = 1, count do coroutine.wrap(try)(pick[i]) end
print("DONE", path)
"""
# Left out: they end the scene, or write or run what they are given.
SKIP = re.compile(r"\.(load_scene|win|lose|print|info|warn|collectgarbage)$")


def code_of(process):
    return process.returncode & 0xFFFFFFFF


def run(player, scratch, name, body, prefix=""):
    project = scratch / name
    shutil.copytree(REPO / "Templates/Blank/Project", project)
    scripts = project / "Assets" / "Scripts"
    scripts.mkdir(parents=True)
    (scripts / "Probe.lua").write_text(f"{prefix}local S = {{}}\nfunction S:start() {body}\nend\nfunction S:tick() self.n = (self.n or 0) + 1 end\nreturn S\n",
        encoding="utf-8", newline="\n")
    (scripts / "Bad.lua").write_text("local t = {1, 2, 3} error('a bad module')\n", encoding="utf-8", newline="\n")
    (scripts / "Yields.lua").write_text("coroutine.yield(1) return {}\n", encoding="utf-8", newline="\n")
    (scripts / "Probe.lua.meta").write_text("version = 1\nid = 0123456789abcdef\n", encoding="utf-8", newline="\n")
    scene = project / "Scenes/main.scene"
    text = scene.read_text(encoding="utf-8").replace("ENGINE_SCENE 8 5 4", "ENGINE_SCENE 8 6 5")
    text = text.replace("COMPONENTS 5", 'ENTITY 5 0 "Probe" 0 1 0 0 0 0 1 1 1 1\nCOMPONENTS 6')
    scene.write_text(text.rstrip("\n") + '\nSCRIPT 5 0123456789abcdef "Scripts/Probe.lua" 0\n', encoding="utf-8", newline="\n")
    process = subprocess.Popen([str(player), "--headless", str(project), "--ticks", "5", "--state", str(project / "state.json"),
        "--user-dir", str(project / "user")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    try:
        out, _ = process.communicate(timeout=LIMIT)
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate()
        return f"HUNG, killed at {LIMIT:.0f} s", []
    # What the script printed, then the errors of the run.
    said = [line.split(": ", 2)[2] for line in out.decode("utf-8", "replace").splitlines() if line.startswith("Script: /Game/Scripts/Probe:")]
    state = project / "state.json"
    if state.exists() and state.stat().st_size:  # Empty when the player crashed.
        for error in json.loads(state.read_text(encoding="utf-8", errors="replace"))["script_errors"]:
            said.append(error["message"])
    code = code_of(process)
    return (f"CRASH 0x{code:08x}" if code >= 0x80000000 else f"ended, exit {code}"), said


def main():
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)  # SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX; children get it too.
    player = pathlib.Path(sys.argv[1]).resolve()
    if player.is_dir():
        player = player / "engine_player.exe"
    chosen = sys.argv[2:] or list(CASES)
    scratch = pathlib.Path(tempfile.mkdtemp(prefix="m13crash_"))
    crashes = 0
    try:
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            if chosen == ["sweep"]:
                verdict, said = run(player, scratch, "list", SWEEP, "local WHICH = 0\n")
                functions = [line.split("\t", 1)[1] for line in said if line.startswith("FUNCTION")]
                print(f"{verdict}: {len(functions)} functions, {sum(line.startswith('VALUE') for line in said)} tables and userdata reached")
                jobs = [(path, pool.submit(run, player, scratch, f"sweep{i}", SWEEP, f"local WHICH = {i}\n")) for i, path in enumerate(functions, 1) if not SKIP.search(path)]
                print("not called: " + ", ".join(path for path in functions if SKIP.search(path)))
                fine = 0
                for path, job in jobs:
                    verdict, said = job.result()
                    if verdict == "ended, exit 0" and any(line == f"DONE\t{path}" for line in said):
                        fine += 1
                        continue
                    crashes += verdict.startswith("CRASH")
                    print(f"{path:60} {verdict}  {' | '.join(said)[:160]}", flush=True)
                print(f"{fine} of {len(jobs)} came back from every call, {crashes} crashed")
                return
            jobs = [(name, pool.submit(run, player, scratch, name, CASES[name])) for name in chosen]
            for name, job in jobs:
                verdict, said = job.result()
                crashes += verdict.startswith("CRASH")
                print(f"{name:46} {verdict:18} {' | '.join(said)[:230]}".replace("\t", " "), flush=True)
            print(f"{crashes} of {len(jobs)} crashed")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


main()
