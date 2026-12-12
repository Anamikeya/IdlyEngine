@echo off
rem Runs one command in the MSVC x64 environment, from the repository root.
rem
rem   tools\msvc.cmd cmake --build build-m8-windows-msvc-release --target editor_ux_tests
rem   cmd /c "tools\msvc.cmd cmake --build build-m8-windows-msvc-release > build.log 2>&1"
rem
rem Finds Visual Studio with vswhere (the newest with the C++ x64 tools), falling back to VS 2022 Community. Unlike
rem cmake/scripts/dev-shell.ps1 it survives output redirection. Keeps GAMEENGINE_RESOURCES_DIR when it is set; otherwise
rem uses D:\AI\GameEngine\resources when that folder exists. The exit code is the command's.
setlocal

rem Filament refuses to configure when MSYSTEM is set, and Git Bash sets it for every program it starts.
set "MSYSTEM="

set "VS_INSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
rem vcvars64.bat looks for vswhere.exe on PATH.
set "PATH=%VS_INSTALLER%;%PATH%"

if defined VCToolsInstallDir goto have_env

set "VS_ROOT="
if not exist "%VS_INSTALLER%\vswhere.exe" goto fallback
for /f "usebackq delims=" %%i in (`vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_ROOT=%%i"
if not defined VS_ROOT goto fallback
if exist "%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat" goto load_env

:fallback
set "VS_ROOT=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
if exist "%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat" goto load_env
echo msvc.cmd: no Visual Studio with the C++ x64 tools found 1>&2
exit /b 1

:load_env
call "%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 goto env_failed
if not defined VCToolsInstallDir goto env_failed
goto have_env

:env_failed
echo msvc.cmd: vcvars64 failed 1>&2
exit /b 1

:have_env
if defined GAMEENGINE_RESOURCES_DIR goto resources_done
if exist "D:\AI\GameEngine\resources\" set "GAMEENGINE_RESOURCES_DIR=D:\AI\GameEngine\resources"
:resources_done

cd /d "%~dp0.."
if errorlevel 1 exit /b 1
%*
exit /b %ERRORLEVEL%
