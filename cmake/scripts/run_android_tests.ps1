# Runs a cross build's test programs on an Android device over adb, one program at a time, and reports each case.
# The programs are stripped into a scratch folder first (the build keeps its debug info), pushed to
# /data/local/tmp/gameengine-tests and run there with no arguments, which runs every case.
#
#   powershell -File cmake/scripts/run_android_tests.ps1 -BuildDir build-m8-android-arm64 [-Serial <device>]
#       [-Only networking_tests,networking_gns_tests] [-OutFile results.txt]
#
# Exit code 0 when every program passed.
param(
	[Parameter(Mandatory = $true)][string]$BuildDir,
	[string]$Serial = "",
	[string[]]$Only = @(),
	[string]$OutFile = "",
	# Folders the tests read by the absolute host paths compiled into them (GAMEENGINE_SAMPLES_DIR and the like). On the
	# device "D:/AI/..." is a relative path, so each is mirrored at that relative path under the test folder.
	[string[]]$Mirror = @("Samples", "Templates", "Games", "Tests", "docs", "tools", "Engine/Renderer/materials")
)
# Continue: Windows PowerShell turns any line a native program writes to stderr (adb's progress) into an error.
$ErrorActionPreference = "Continue"
# `powershell -File` hands a comma list over as one string.
$Mirror = @($Mirror | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$env:LOCALAPPDATA\Android\Sdk" }
$adb = Join-Path $sdk "platform-tools\adb.exe"
$strip = Get-ChildItem (Join-Path $sdk "ndk") -Directory | Sort-Object Name -Descending |
	ForEach-Object { Join-Path $_.FullName "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe" } |
	Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $strip) { throw "llvm-strip not found under $sdk\ndk" }
$deviceArgs = @()
if ($Serial) { $deviceArgs = @("-s", $Serial) }

$bin = Join-Path (Resolve-Path $BuildDir) "bin"
$programs = Get-ChildItem $bin -File | Where-Object { $_.Name -match '_tests$' }
if ($Only.Count -gt 0) { $programs = $programs | Where-Object { $Only -contains $_.Name } }
if (-not $programs) { throw "no test programs in $bin" }

$stage = Join-Path ([IO.Path]::GetTempPath()) "gameengine-android-tests"
New-Item -ItemType Directory -Force $stage | Out-Null
$remote = "/data/local/tmp/gameengine-tests"
& $adb @deviceArgs shell "mkdir -p $remote" | Out-Null
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
foreach ($m in $Mirror) {
	$hostPath = (Resolve-Path (Join-Path $root $m)).Path -replace '\\', '/'
	$parent = "$remote/" + (Split-Path $hostPath -Parent).Replace('\', '/')
	& $adb @deviceArgs shell "rm -rf '$remote/$hostPath' && mkdir -p '$parent'" | Out-Null
	& $adb @deviceArgs push (Join-Path $root $m) "$parent/" 2>&1 | Out-Null
}

$lines = New-Object System.Collections.Generic.List[string]
$model = (& $adb @deviceArgs shell getprop ro.product.model).Trim()
$release = (& $adb @deviceArgs shell getprop ro.build.version.release).Trim()
$lines.Add("Device: $model, Android $release; build: $BuildDir")
$failedPrograms = 0
$totalPass = 0
$totalFail = 0
foreach ($p in $programs) {
	$staged = Join-Path $stage $p.Name
	& $strip --strip-all -o $staged $p.FullName
	& $adb @deviceArgs push $staged "$remote/$($p.Name)" 2>&1 | Out-Null
	$watch = [Diagnostics.Stopwatch]::StartNew()
	$output = & $adb @deviceArgs shell "cd $remote && chmod 755 ./$($p.Name) && ./$($p.Name) 2>&1; echo EXIT=`$?" | ForEach-Object { "$_" }
	$watch.Stop()
	$exit = ($output | Where-Object { $_ -match '^EXIT=' } | Select-Object -Last 1) -replace '^EXIT=', ''
	$pass = @($output | Where-Object { $_ -match '^\[PASS\]' }).Count
	$fail = @($output | Where-Object { $_ -match '^\[FAIL\]' }).Count
	$totalPass += $pass
	$totalFail += $fail
	$status = if ($exit -eq "0") { "ok" } else { $failedPrograms++; "FAILED (exit $exit)" }
	$lines.Add(("{0}: {1} passed, {2} failed, {3:N1} s, {4}" -f $p.Name, $pass, $fail, $watch.Elapsed.TotalSeconds, $status))
	foreach ($l in $output) {
		if ($l -match '^\[FAIL\]' -or $l -match 'failure:') { $lines.Add("    $l") }
	}
}
$lines.Add("Total: $totalPass passed, $totalFail failed; $failedPrograms of $(@($programs).Count) programs failed")
$lines | ForEach-Object { Write-Output $_ }
if ($OutFile) { [IO.File]::WriteAllText($OutFile, (($lines -join "`n") + "`n")) }
exit $(if ($failedPrograms -eq 0) { 0 } else { 1 })
