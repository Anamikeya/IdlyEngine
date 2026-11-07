<#
.SYNOPSIS
  Measures the shipped Physics Shooter (Milestone 7, slice 6): its size, how soon it starts, and its frame rate.

.DESCRIPTION
  Packages the sample with the Release editor (engine_editor --package) into a folder outside the repository, then runs
  the packaged game with --perf-run: it opens, starts Play two seconds in with nobody at the controls, plays for the
  given time and quits, writing its --perf-log. No input is sent, and the game takes neither the mouse nor the keyboard's
  focus. Each run waits for an idle desktop first, because someone using the machine changes the numbers.

    startup_N     five short runs: the time from the program's start to its first frame, from the perf log
    vsync_on      the game's own settings (1600x900, windowed, vsync on) for -Seconds
    vsync_off     the same with vsync off in its settings.ini, for -Seconds

  Settings and logs go to folders of the run's own (--user-dir). Output: one perf log a run, the package's files and
  sizes, the machine, and summary.txt.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/Performance/milestone7_performance.ps1 -Output perf-run
#>
param([string]$Editor = 'build-ux-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'perf-run', [int]$Seconds = 60,
      [int]$Startups = 5, [string]$Work = "$env:TEMP\engine-m7-performance")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot '..\RealInput\InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
$repo = Split-Path (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$folder = Join-Path $Work 'Physics Shooter'
$game = Join-Path $folder 'Physics Shooter.exe'

# The package, and what it holds.
& $Editor --package (Join-Path $repo 'Samples\PhysicsShooter') $folder | Set-Content (Join-Path $Output 'package_output.txt')
if ($LASTEXITCODE -ne 0) { throw "engine_editor --package exited with $LASTEXITCODE" }
$files = Get-ChildItem -LiteralPath $folder -Recurse -File
$files | ForEach-Object { '{0,12}  {1}' -f $_.Length, $_.FullName.Substring($folder.Length + 1) } | Set-Content (Join-Path $Output 'package_files.txt')
Compress-Archive -Path $folder -DestinationPath (Join-Path $Work 'Physics Shooter.zip')
$sizes = [ordered]@{
    files = $files.Count
    folder_bytes = ($files | Measure-Object Length -Sum).Sum
    pack_bytes = (Get-Item -LiteralPath (Join-Path $folder 'Physics Shooter.pak')).Length
    program_bytes = (Get-Item -LiteralPath $game).Length
    zip_bytes = (Get-Item -LiteralPath (Join-Path $Work 'Physics Shooter.zip')).Length
}

# The machine, as Windows reports it.
$cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name.Trim()
$gpus = Get-CimInstance Win32_VideoController | ForEach-Object { "$($_.Name) at $($_.CurrentRefreshRate) Hz, $($_.CurrentHorizontalResolution)x$($_.CurrentVerticalResolution)" }
$memory = [Math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB, 1)
@("cpu $cpu", "memory_gb $memory") + ($gpus | ForEach-Object { "gpu $_" }) + @("os $((Get-CimInstance Win32_OperatingSystem).Caption)") |
    Set-Content -Encoding ascii (Join-Path $Output 'machine.txt')

function Run-Game { param([string]$Name, [double]$For, [string]$Settings = '')
    Wait-ForIdleDesktop
    $user = Join-Path $Work "user-$Name"
    New-Item -ItemType Directory -Force $user | Out-Null
    if ($Settings) { [IO.File]::WriteAllText((Join-Path $user 'settings.ini'), $Settings) }
    $perf = Join-Path $Output "perf_$Name.txt"
    $idleBefore = [Win32Input]::IdleMilliseconds()
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $process = Start-Process -FilePath $game -ArgumentList @('--user-dir', "`"$user`"", '--perf-log', "`"$perf`"", '--perf-run', "$For", '--no-dialogs') -PassThru -WorkingDirectory $Work
    $null = $process.Handle # Without a handle taken while it runs, .NET cannot read its exit code afterwards.
    if (-not $process.WaitForExit([int](($For + 60) * 1000))) { $process.Kill(); throw "$Name did not end" }
    # Idle throughout: nobody touched the machine for longer than the run took.
    $idle = [Win32Input]::IdleMilliseconds() -ge $clock.ElapsedMilliseconds
    $values = @{}
    foreach ($line in Get-Content $perf) { $k, $v = $line -split ' ', 2; $values[$k] = $v }
    $values['exit'] = $process.ExitCode
    $values['idle'] = $idle
    return $values
}

$summary = New-Object System.Collections.ArrayList
[void]$summary.Add(('package: {0} files, {1:n1} MB; the pack {2:n1} MB, the program {3:n1} MB, zipped {4:n1} MB' -f $sizes.files, ($sizes.folder_bytes / 1MB),
    ($sizes.pack_bytes / 1MB), ($sizes.program_bytes / 1MB), ($sizes.zip_bytes / 1MB)))
for ($i = 1; $i -le $Startups; ++$i) {
    $v = Run-Game "startup_$i" 1
    [void]$summary.Add(('startup_{0}: first frame {1:n0} ms, exit {2}, idle {3}' -f $i, [double]$v.startup_ms, $v.exit, $v.idle))
}
foreach ($run in @(@('vsync_on', ''), @('vsync_off', "[display]`nvsync = 0`n"))) {
    $v = Run-Game $run[0] $Seconds $run[1]
    [void]$summary.Add(('{0}: {1} frames in {2:n1} s, {3:n1} fps mean, frame p50 {4:n2} ms p99 {5:n2} ms max {6:n2} ms; cpu a frame {7:n2} ms mean {8:n2} p99; gpu {9:n2} ms; frames over 100 ms {10}; exit {11}, idle {12}' -f
        $run[0], $v.frames_drawn, [double]$v.perf_run_s, [double]$v.fps_mean, [double]$v.frame_ms_p50, [double]$v.frame_ms_p99, [double]$v.frame_ms_max,
        [double]$v.cpu_frame_ms_mean, [double]$v.cpu_frame_ms_p99, [double]$v.gpu_frame_ms_mean, $v.frames_over_100ms, $v.exit, $v.idle))
}
$summary | Set-Content (Join-Path $Output 'summary.txt')
$summary | ForEach-Object { Write-Host $_ }
