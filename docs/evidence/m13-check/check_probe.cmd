@rem tools\msvc.cmd docs\evidence\m13-check\check_probe.cmd <scratch folder>
@set HERE=%~dp0
@set REPO=%~dp0..\..\..
@cd /d %1
@set FLAGS=/nologo /std:c++20 /EHsc /permissive- /utf-8 /I"%REPO%\Engine\Scripting\include"
@set SOURCES="%HERE%check_probe.cpp" "%REPO%\Engine\Scripting\src\lua_syntax.cpp" "%REPO%\Engine\Scripting\src\api_model.cpp" "%REPO%\Engine\Scripting\src\script_check.cpp" "%REPO%\build-m8-windows-msvc-release\Engine\Scripting\engine_stub.cpp"
@cl %FLAGS% /O2 /Ob2 /DNDEBUG /MD %SOURCES% /Fe:check_release.exe > build.txt || exit /b 1
@cl %FLAGS% /Od /RTC1 /MDd %SOURCES% /Fe:check_debug.exe > build.txt || exit /b 1
@echo CPU load in percent, every program, just before the times:
@typeperf "\Processor(_Total)\%% Processor Time" -sc 5 | findstr /r "^.[0-9]"
@.\check_release.exe times "%REPO%"
@echo and just after:
@typeperf "\Processor(_Total)\%% Processor Time" -sc 5 | findstr /r "^.[0-9]"
@echo An unoptimised build:
@.\check_debug.exe times "%REPO%"
@echo Stack, Release:
@.\check_release.exe stack
@echo Stack, unoptimised:
@.\check_debug.exe stack
