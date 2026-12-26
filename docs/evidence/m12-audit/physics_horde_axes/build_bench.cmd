@echo off
set S=%~dp0
call D:\AI\GameEngine-Integration\tools\msvc.cmd cl /nologo /O2 /MD /EHsc /std:c++20 /I D:\AI\GameEngine\resources\box3d\include "%S%box3d_bench.cpp" /Fo"%S%box3d_bench.obj" /Fe"%S%box3d_bench.exe" /link "%S%box3d.lib" psapi.lib
