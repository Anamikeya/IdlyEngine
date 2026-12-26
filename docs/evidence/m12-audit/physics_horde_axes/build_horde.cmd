@echo off
set S=%~dp0
call D:\AI\GameEngine-Integration\tools\msvc.cmd cl /nologo /O2 /MD /EHsc /std:c++20 /DNOMINMAX /I D:\AI\GameEngine-Integration\Engine\Horde\include "%S%horde_bench.cpp" /Fo"%S%horde_bench.obj" /Fe"%S%horde_bench.exe" /link "%S%engine_horde.lib"
