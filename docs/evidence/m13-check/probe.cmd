@rem tools\msvc.cmd docs\evidence\m13-check\probe.cmd <scratch folder>
@set HERE=%~dp0
@set REPO=%~dp0..\..\..
@cd /d %1
@set FLAGS=/nologo /std:c++20 /EHsc /permissive- /utf-8 /I"%REPO%\Engine\Scripting\include"
@cl %FLAGS% /O2 /Ob2 /DNDEBUG /MD "%HERE%parse_times.cpp" "%REPO%\Engine\Scripting\src\lua_syntax.cpp" /Fe:times.exe > nul || exit /b 1
@cl %FLAGS% /O2 /Ob2 /DNDEBUG /MD "%HERE%stack_use.cpp" "%REPO%\Engine\Scripting\src\lua_syntax.cpp" /Fe:stack_release.exe > nul || exit /b 1
@cl %FLAGS% /Od /RTC1 /MDd "%HERE%stack_use.cpp" "%REPO%\Engine\Scripting\src\lua_syntax.cpp" /Fe:stack_debug.exe > nul || exit /b 1
@echo CPU load in percent, every program, just before the times:
@typeperf "\Processor(_Total)\%% Processor Time" -sc 5 | findstr /r "^.[0-9]"
@.\times.exe "%REPO%"
@echo and just after:
@typeperf "\Processor(_Total)\%% Processor Time" -sc 5 | findstr /r "^.[0-9]"
@echo Release:
@.\stack_release.exe
@echo Debug:
@.\stack_debug.exe
