@echo off
set S=%~dp0
call D:\AI\GameEngine-Integration\tools\msvc.cmd cl /nologo /O2 /MD /EHsc /std:c++20 /DNOMINMAX /I D:\AI\GameEngine-Integration\Engine\Physics\include "%S%physics_world_bench.cpp" /Fo"%S%physics_world_bench.obj" /Fe"%S%physics_world_bench.exe" /link "%S%engine_physics.lib" "%S%box3d.lib"
