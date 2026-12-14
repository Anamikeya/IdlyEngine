@echo off
rem Runs one command in the environment of the Android cross build, from the repository root.
rem
rem   tools\android.cmd cmake --preset android-arm64-release -B build-m8-android-arm64
rem   tools\android.cmd cmake --build build-m8-android-arm64
rem
rem Each variable keeps its value when it is already set; otherwise:
rem   ANDROID_HOME                %LOCALAPPDATA%\Android\Sdk
rem   GAMEENGINE_RESOURCES_DIR    D:\AI\GameEngine\resources
rem   GAMEENGINE_HOST_BUILD_DIR   <repo>/build-m8-windows-msvc-release, the Windows build whose host tools
rem                               (protoc, matc, engine_editor for the packs) the cross build runs
rem The SDK's CMake (3.31.5, or else the newest under %ANDROID_HOME%\cmake) and its Ninja go first on PATH.
rem The exit code is the command's.
setlocal

rem Filament refuses to configure when MSYSTEM is set, and Git Bash sets it for every program it starts.
set "MSYSTEM="

cd /d "%~dp0.."
if errorlevel 1 exit /b 1
set "REPO=%CD%"

if not defined ANDROID_HOME set "ANDROID_HOME=%LOCALAPPDATA%\Android\Sdk"
if not defined GAMEENGINE_RESOURCES_DIR set "GAMEENGINE_RESOURCES_DIR=D:\AI\GameEngine\resources"
if not defined GAMEENGINE_HOST_BUILD_DIR set "GAMEENGINE_HOST_BUILD_DIR=%REPO:\=/%/build-m8-windows-msvc-release"

if exist "%ANDROID_HOME%\" goto have_sdk
echo android.cmd: no Android SDK at "%ANDROID_HOME%"; set ANDROID_HOME 1>&2
exit /b 1
:have_sdk

set "SDK_CMAKE=%ANDROID_HOME%\cmake\3.31.5\bin"
if exist "%SDK_CMAKE%\cmake.exe" goto have_cmake
set "SDK_CMAKE="
set "CMAKE_VERSION="
for /f "usebackq delims=" %%v in (`powershell -NoProfile -NonInteractive -Command "Get-ChildItem -Directory -ErrorAction SilentlyContinue (Join-Path $env:ANDROID_HOME 'cmake') | Where-Object { Test-Path (Join-Path $_.FullName 'bin\cmake.exe') } | Sort-Object { $v = $null; if ([version]::TryParse($_.Name, [ref]$v)) { $v } else { [version]'0.0' } } -Descending | Select-Object -First 1 -ExpandProperty Name"`) do set "CMAKE_VERSION=%%v"
if not defined CMAKE_VERSION goto no_cmake
set "SDK_CMAKE=%ANDROID_HOME%\cmake\%CMAKE_VERSION%\bin"
goto have_cmake

:no_cmake
echo android.cmd: no CMake under "%ANDROID_HOME%\cmake"; install one with the SDK Manager 1>&2
exit /b 1

:have_cmake
set "PATH=%SDK_CMAKE%;%PATH%"

%*
exit /b %ERRORLEVEL%
