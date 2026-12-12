<#
.SYNOPSIS
  Milestone 9 slice 0 with real mouse and keyboard input: scenes opened by double-click, and the Scenes list's menu.

.DESCRIPTION
  Opens a copy of the Physics Shooter in the Release editor with its scene, shows the Asset Browser's Scenes list, and:
  double-clicks another scene, which opens; changes the scene and double-clicks a third, which asks about the unsaved
  change first, and opens it after Discard; makes a scene the start scene from its right-click menu, and Game.project
  says so; duplicates one; renames one by typing its new name. Each check reads the editor's --game-log or the files.
  Delete is left to the unit tests, so nothing goes to the Recycle Bin. Keep hands off the mouse. A stopped run exits
  with code 2 and proves nothing.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone9_scenes.ps1 -Editor build-m8-windows-msvc-release\bin\engine_editor.exe -Output real-input-run
#>
param([string]$Editor = 'build-m8-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m9-scenes")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
$repo = Split-Path (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$project = Join-Path $Work 'project'
Copy-Item -Recurse (Join-Path $repo 'Samples\PhysicsShooter') $project
$scene = Join-Path $project 'physics_shooter.scene'
$editorLog = Join-Path $Work 'editor.log'
$map = Join-Path $Work 'ui-map.txt'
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
# A row's right-click menu item, by its name in the UI map.
function Scene-Menu { param([string]$Scene, [string]$Item)
    Click-Widget "Scene.$Scene" -Right
    Start-Sleep -Milliseconds 300
    Click-Widget "SceneMenu.$Item"
    Start-Sleep -Milliseconds 300
}

Set-UiMap $map
Wait-ForIdleDesktop
$process = Start-Editor -Executable $Editor -Arguments @('--project', "`"$project`"", '--scene', "`"$scene`"", '--game-log', "`"$editorLog`"", '--config-dir', "`"$(Join-Path $Work 'config')`"", '--ui-map', "`"$map`"") -WorkingDirectory $Work -Log (Join-Path $Output 'editor')
try {
    Start-Sleep -Seconds 3
    $state = Get-State
    Check 'The shooter opens, its scene named' ($state.scene -eq 'physics_shooter.scene' -and [int]$state.scene_count -ge 4) "scene $($state.scene), $($state.scene_count) scenes"

    # ---- The Scenes list, and a double-click ----
    Click-Widget 'Source.Scenes'
    Start-Sleep -Milliseconds 400
    $listed = (Test-Widget 'Scene.lighting_test.scene') -and (Test-Widget 'Scene.stress_test.scene') -and (Test-Widget 'Scene.physics_shooter.scene')
    Save-Capture (Join-Path $Output 'm9_s0_01_scenes.jpg')
    Check 'The Scenes list shows every scene in the project' $listed "lighting_test, stress_test and physics_shooter listed: $listed"
    Double-Click-Widget 'Scene.lighting_test.scene'
    $opened = Wait-For { (Get-State).scene -eq 'lighting_test.scene' } 8
    Start-Sleep -Milliseconds 400
    $state = Get-State
    Save-Capture (Join-Path $Output 'm9_s0_02_opened.jpg')
    Check 'A double-click opens the scene' ($opened -and $state.dirty -eq '0') "scene $($state.scene), dirty $($state.dirty)"

    # ---- With an unsaved change, it asks first ----
    Click-Widget 'Create.Cube'
    $dirty = Wait-For { (Get-State).dirty -eq '1' } 4
    Double-Click-Widget 'Scene.stress_test.scene'
    $asked = Wait-For { (Get-State).unsaved_prompt -eq '1' } 4
    Start-Sleep -Milliseconds 300
    $state = Get-State
    $stayed = $state.scene -eq 'lighting_test.scene' -and $state.scene_field -eq 'lighting_test.scene'
    Save-Capture (Join-Path $Output 'm9_s0_03_unsaved.jpg')
    Check 'With an unsaved change, it asks before opening, naming the open scene' ($dirty -and $asked -and $stayed) "dirty $dirty, asked $asked, scene $($state.scene), field $($state.scene_field)"
    Click-Widget 'Unsaved.Discard'
    $opened = Wait-For { (Get-State).scene -eq 'stress_test.scene' } 10
    $state = Get-State
    Check 'Discard opens the other scene' ($opened -and $state.unsaved_prompt -eq '0' -and $state.dirty -eq '0') "scene $($state.scene), dirty $($state.dirty)"

    # ---- Save in the prompt writes the open scene, not the one being opened ----
    $edited = Join-Path $project 'stress_test.scene'
    $other = Join-Path $project 'physics_shooter.scene'
    $editedBefore = (Get-FileHash -LiteralPath $edited).Hash
    $otherBefore = (Get-FileHash -LiteralPath $other).Hash
    Click-Widget 'Create.Cube'
    [void](Wait-For { (Get-State).dirty -eq '1' } 4)
    Double-Click-Widget 'Scene.physics_shooter.scene'
    $asked = Wait-For { (Get-State).unsaved_prompt -eq '1' } 4
    Start-Sleep -Milliseconds 300
    Click-Widget 'Unsaved.Save'
    $opened = Wait-For { (Get-State).scene -eq 'physics_shooter.scene' } 10
    Start-Sleep -Milliseconds 300
    $savedOwn = (Get-FileHash -LiteralPath $edited).Hash -ne $editedBefore
    $otherKept = (Get-FileHash -LiteralPath $other).Hash -eq $otherBefore
    Check 'Save in the prompt writes the open scene, then opens the other' ($asked -and $opened -and $savedOwn -and $otherKept) "asked $asked, opened $opened, stress_test saved $savedOwn, physics_shooter untouched $otherKept"

    # ---- Its right-click menu ----
    Scene-Menu 'lighting_test.scene' 'Start'
    $started = Wait-For { (Get-State).start_scene -eq 'lighting_test.scene' } 4
    $file = Select-String -LiteralPath (Join-Path $project 'Game.project') -Pattern '^start_scene "lighting_test.scene"' -Quiet
    Check 'Set as start scene writes Game.project' ($started -and $file) "start_scene $((Get-State).start_scene), in the file $file"

    $before = [int](Get-State).scene_count
    Scene-Menu 'physics_shooter.scene' 'Duplicate'
    $copied = Wait-For { [int](Get-State).scene_count -eq $before + 1 } 4
    Check 'Duplicate makes a copy beside it' ($copied -and (Test-Path (Join-Path $project 'physics_shooter copy.scene'))) "scenes $before -> $((Get-State).scene_count)"

    Scene-Menu 'physics_shooter copy.scene' 'Rename'
    Start-Sleep -Milliseconds 300
    Type-Text 'Arena Two' # The field opens with its text selected, so typing replaces it.
    Press-Key 'Enter'
    $renamed = Wait-For { Test-Path (Join-Path $project 'Arena Two.scene') } 4
    Start-Sleep -Milliseconds 400
    Save-Capture (Join-Path $Output 'm9_s0_04_renamed.jpg')
    Check 'Rename takes a typed name' ($renamed -and -not (Test-Path (Join-Path $project 'physics_shooter copy.scene')) -and (Test-Widget 'Scene.Arena Two.scene')) "Arena Two.scene there: $renamed"

    # ---- File > Scenes ----
    Click-Widget 'Menu.File'
    Start-Sleep -Milliseconds 300
    Move-ToWidget 'Menu.File.Scenes'
    Start-Sleep -Milliseconds 600
    Save-Capture (Join-Path $Output 'm9_s0_05_file_scenes.jpg')
    Press-Key 'Esc'
    Press-Key 'Esc'
} catch {
    Write-Host "STOPPED: $_"
    try { Save-Capture (Join-Path $Output 'm9_s0_stopped.jpg') } catch { }
    $code = 2
} finally {
    Kill-Editor
    Copy-Item $editorLog (Join-Path $Output 'editor_game.log') -ErrorAction SilentlyContinue
}
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$summary = "$($results.Count - $failed) of $($results.Count) passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
$results | Set-Content (Join-Path $Output 'real_input_results.txt')
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
