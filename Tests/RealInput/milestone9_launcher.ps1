<#
.SYNOPSIS
  Milestone 9 slice 2 with real mouse and keyboard input: the Project Browser, a project made from a template, and the
  same project found again among the recent ones.

.DESCRIPTION
  Starts the Release editor with no project, as a person does, with a settings folder and a projects folder of its own
  in the temp folder. The Project Browser shows. It picks the Physics Shooter template, types a name, and creates the
  project, which opens on its start scene in a folder of its own; it plays it and stops; it closes the editor, which
  keeps a picture of the project. Started again, the Browser lists the project with that picture, and a double-click
  opens it. The engine's sample, which the template copies, is unchanged throughout. Each check reads the editor's
  --game-log or the files. Keep hands off the mouse. A stopped run exits with code 2 and proves nothing.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone9_launcher.ps1 -Editor build-m8-windows-msvc-release\bin\engine_editor.exe -Output real-input-run
#>
param([string]$Editor = 'build-m8-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m9-launcher")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
$repo = Split-Path (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$config = Join-Path $Work 'config'
$projects = Join-Path $Work 'GameEngine Projects'
$editorLog = Join-Path $Work 'editor.log'
$map = Join-Path $Work 'ui-map.txt'
$sample = Join-Path $repo 'Samples\PhysicsShooter'
$results = New-Object System.Collections.ArrayList
$code = 0

function Check { param([string]$Name, [bool]$Pass, [string]$Evidence)
    $line = '{0,-5}  {1}  [{2}]' -f $(if ($Pass) { 'PASS' } else { 'FAIL' }), $Name, $Evidence
    [void]$results.Add($line); Write-Host $line
}
function Get-State {
    for ($i = 0; $i -lt 60; $i++) {
        try {
            $stream = [IO.File]::Open($editorLog, 'Open', 'Read', 'ReadWrite,Delete')
            $reader = New-Object IO.StreamReader $stream
            if ($stream.Length -gt 16000) { [void]$stream.Seek(-16000, 'End') }
            $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
            $lines = $text -split "`n" | Where-Object { $_ -like 'state=*' -and $_.EndsWith("`r") }
            if ($lines) {
                $state = @{}
                foreach ($pair in (@($lines)[-1].Trim() -split ' ')) { $k, $v = $pair -split '=', 2; $state[$k] = $v }
                return $state
            }
        } catch { }
        Start-Sleep -Milliseconds 50
    }
    throw "No state in $editorLog"
}
function Wait-For { param([scriptblock]$Done, [int]$Seconds = 10)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) { if (& $Done) { return $true }; Start-Sleep -Milliseconds 50 }
    return $false
}
# Every file under the sample, with its SHA-256: the template must never change.
function Get-Hashes { param([string]$Folder)
    $out = @{}
    Get-ChildItem -LiteralPath $Folder -Recurse -File | ForEach-Object { $out[$_.FullName.Substring($Folder.Length)] = (Get-FileHash -LiteralPath $_.FullName).Hash }
    return $out
}
function Start-Browser {
    Remove-Item $editorLog -ErrorAction SilentlyContinue
    return Start-Editor -Executable $Editor -Arguments @('--config-dir', "`"$config`"", '--projects-dir', "`"$projects`"", '--game-log', "`"$editorLog`"", '--ui-map', "`"$map`"") -WorkingDirectory $Work -Log (Join-Path $Output 'editor')
}

$sampleBefore = Get-Hashes $sample
Set-UiMap $map
Wait-ForIdleDesktop
$process = Start-Browser
try {
    Start-Sleep -Seconds 3
    $state = Get-State
    Save-Capture (Join-Path $Output 'm9_s2_01_browser.jpg')
    Check 'Started with no project, the editor shows the Project Browser' ($state.launcher -eq '1' -and $state.project -eq '-' -and $state.recent -eq '0') "launcher $($state.launcher), project $($state.project), recent $($state.recent)"

    # ---- A new project from the Physics Shooter template ----
    Click-Widget 'Launcher.Template.PhysicsShooter'
    Click-Widget 'Launcher.Name'
    Start-Sleep -Milliseconds 200
    Key-Down 'Ctrl'; Press-Key 'A'; Key-Up 'Ctrl'
    Type-Text 'Zombie Arena'
    Start-Sleep -Milliseconds 300
    Save-Capture (Join-Path $Output 'm9_s2_02_named.jpg')
    Click-Widget 'Launcher.Create'
    $opened = Wait-For { $s = Get-State; $s.launcher -eq '0' -and $s.project -eq 'Zombie|Arena' } 20
    Start-Sleep -Seconds 2
    $state = Get-State
    $folder = Join-Path $projects 'Zombie Arena'
    $gameProject = Join-Path $folder 'Game.project'
    $settings = if (Test-Path $gameProject) { Get-Content -Raw $gameProject } else { '' }
    Save-Capture (Join-Path $Output 'm9_s2_03_created.jpg')
    Check 'Create makes the project in a folder of its own and opens its start scene' ($opened -and $state.scene -eq 'physics_shooter.scene' -and [int]$state.entities -gt 80 -and $settings -match 'name "Zombie Arena"' -and $settings -match 'template "PhysicsShooter"' -and $settings -match "engine 9") "project $($state.project), scene $($state.scene), $($state.entities) entities, in $folder"

    # ---- It plays ----
    Click-Widget 'Play.Play'
    $playing = Wait-For { $s = Get-State; $s.state -eq 'playing' -and [int]$s.tick -gt 30 } 10
    Start-Sleep -Milliseconds 500
    Save-Capture (Join-Path $Output 'm9_s2_04_playing.jpg')
    Press-Key 'Esc'
    Start-Sleep -Milliseconds 300
    $stopped = Wait-For { (Get-State).state -eq 'editing' } 6
    if (-not $stopped) { Click-Widget 'Play.Stop'; $stopped = Wait-For { (Get-State).state -eq 'editing' } 6 }
    Check 'The new project plays, and stops' ($playing -and $stopped) "playing $playing, back to editing $stopped"

    # ---- Closed, it keeps a picture and is remembered ----
    Start-Sleep -Seconds 1
    $exit = Stop-Editor
    $thumbnail = Join-Path $folder 'Saved\thumbnail.ppm'
    $recentFile = Join-Path $config 'projects.txt'
    $recentText = if (Test-Path $recentFile) { Get-Content -Raw $recentFile } else { '' }
    Check 'Closing keeps a picture of the project, and lists it as recent' ($exit -eq 0 -and (Test-Path $thumbnail) -and $recentText -match '"Zombie Arena"') "exit $exit, picture $(Test-Path $thumbnail), recent file lists it $($recentText -match '"Zombie Arena"')"

    # ---- Started again: found among the recent projects, and opened with a double-click ----
    $process = Start-Browser
    Start-Sleep -Seconds 3
    $state = Get-State
    $listed = Test-Widget 'Launcher.Recent.Zombie Arena'
    Save-Capture (Join-Path $Output 'm9_s2_05_recent.jpg')
    Check 'Started again, the Browser lists it among the recent projects' ($state.launcher -eq '1' -and $state.recent -eq '1' -and $listed) "launcher $($state.launcher), recent $($state.recent), row shown $listed"
    Double-Click-Widget 'Launcher.Recent.Zombie Arena'
    $reopened = Wait-For { $s = Get-State; $s.launcher -eq '0' -and $s.project -eq 'Zombie|Arena' -and $s.scene -eq 'physics_shooter.scene' } 15
    Start-Sleep -Seconds 1
    Save-Capture (Join-Path $Output 'm9_s2_06_reopened.jpg')
    Check 'A double-click opens it again' $reopened "project $((Get-State).project), scene $((Get-State).scene)"
} catch {
    Write-Host "STOPPED: $_"
    try { Save-Capture (Join-Path $Output 'm9_s2_stopped.jpg') } catch { }
    $code = 2
} finally {
    Kill-Editor
    Copy-Item $editorLog (Join-Path $Output 'editor_game.log') -ErrorAction SilentlyContinue
}
$sampleAfter = Get-Hashes $sample
$same = $sampleBefore.Count -eq $sampleAfter.Count -and @($sampleBefore.Keys | Where-Object { $sampleBefore[$_] -ne $sampleAfter[$_] }).Count -eq 0
Check 'The engine''s sample, which the template copies, is unchanged' $same "$($sampleAfter.Count) files compared"
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$summary = "$($results.Count - $failed) of $($results.Count) passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
$results | Set-Content (Join-Path $Output 'real_input_results.txt')
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
