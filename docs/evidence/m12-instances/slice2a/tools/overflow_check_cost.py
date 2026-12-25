"""Milestone 12, slice 2a: what refusing placements that would overflow in the world costs. Builds instance_costs.cpp twice with the
engine's sources, as they are and with that check taken out, and runs the two in turn, three times each.

    python -I overflow_check_cost.py <scratch folder> <a folder with .scene files, as check_instances.py leaves>
"""
import os
import pathlib
import subprocess
import sys

R = pathlib.Path(__file__).resolve().parents[5]
SP, SCENES = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
RES = pathlib.Path(os.environ.get("GAMEENGINE_RESOURCES_DIR", r"D:\AI\GameEngine\resources"))
names=["Engine/Scene/src/Serialization.cpp","Engine/Scene/src/Scene.cpp","Engine/Scene/src/InstanceList.cpp","Engine/Commands/src/CommandBus.cpp"]
for v in ("with","without"):
    d=SP/("ab_"+v); d.mkdir(parents=True, exist_ok=True); fs=[]
    for n in names:
        t=(R/n).read_text(encoding="utf-8-sig")
        if v=="without":
            if n.endswith("InstanceList.cpp"):
                o="block->reach = std::max(block->reach, std::abs(v));"; assert o in t; t=t.replace(o,"(void)v;")
            if n.endswith("Scene.cpp"):
                for o in ("    if (instances_)\n        if (auto placed","    if (instances) {\n        std::vector<Change>","    if (instances)\n        if (auto placed","    if (instances)\n        for (std::size_t i"):
                    assert t.count(o)==1,o; t=t.replace(o,o.replace("(instances_)","(false)").replace("(instances)","(false)"))
        f=d/pathlib.Path(n).name; f.write_text(t,encoding="utf-8"); fs.append(f)
    fs+=[R/"Engine/ECS/src/World.cpp",R/"Engine/Core/src/Diagnostics.cpp",R/"docs/evidence/m12-instances/slice2a/tools/instance_costs.cpp"]
    fl=["/nologo","-Dflecs_STATIC",*(f"-I{R/'Engine'/p/'include'}" for p in ("Core","ECS","Scene","Commands")),*(f"-external:I{RES/p}" for p in ("glm","spdlog/include","flecs/distr")),"-external:W0","/DWIN32","/D_WINDOWS","/DNOMINMAX","/DWIN32_LEAN_AND_MEAN","/EHsc","/O2","/Ob2","/DNDEBUG",f"-I{R/'Engine/Scene/src'}","-std:c++20","-MD","/permissive-","/utf-8","/Zc:__cplusplus",f"/Fo{d}\\",f"/Fe{d/'c.exe'}",*map(str,fs),str(R/"build-m8-windows-msvc-release/lib/engine_flecs.lib"),"psapi.lib","ws2_32.lib","dbghelp.lib"]
    (d/"r.rsp").write_text("\n".join(map(str,fl)),encoding="utf-8")
    b=subprocess.run(["cmd","/c",rf"tools\msvc.cmd cl @{d/'r.rsp'}"],cwd=R,capture_output=True,text=True)
    if b.returncode: sys.exit(b.stdout+b.stderr)
sc=[str(p) for p in sorted(SCENES.rglob("*.scene"))]
for i in range(3):
    for v in ("with","without"):
        print("==",v,flush=True); print(subprocess.run([str(SP/("ab_"+v)/"c.exe"),*sc],capture_output=True,text=True,creationflags=0x08000000).stdout,flush=True)
