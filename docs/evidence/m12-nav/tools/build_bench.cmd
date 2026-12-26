@echo off
rem build_bench.cmd <folder for the program>: nav_bench.exe on the working build's engine_horde.lib, with the build's own settings.
set R=%~dp0..\..\..\..
call "%R%\tools\msvc.cmd" cl /nologo /O2 /MD /EHsc /std:c++20 /DNOMINMAX /DNDEBUG /I Engine\Horde\include "%~dp0nav_bench.cpp" /Fo"%~1\nav_bench.obj" /Fe"%~1\nav_bench.exe" /link build-m8-windows-msvc-release\lib\engine_horde.lib
