<#
.SYNOPSIS
  Milestone 14 with real mouse and keyboard input: a chair is made interactive and fitted, without typing a number.

.DESCRIPTION
  Works on a copy of the interaction proof's project, whose chair is a plain model there: no INTERACT record, and pulled away
  from the table. The chair is selected, the Interactions panel makes it something to sit on, its action is previewed, its point
  'seat' is dragged in a view from above and turned to the panel's text; each is one undo step, and the comments in the new
  object file stay. Undo puts the point back to the letter. Then Create > Place Object places a lamp, Play runs and stops, and the scene is saved.
  Each check reads the editor's --game-log, which reports true state, or a file on disk. Keep hands off the mouse. A stopped run
  exits with code 2 and proves nothing.

  The same steps are given to ImGui in a hidden editor by the test
  editor_interaction_tests.a_chair_is_made_and_fitted_by_clicks_in_the_hidden_editor, which needs no idle desktop.
#>
param([string]$Editor = 'build-m8-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m14-interactions")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
$proof = Join-Path (Split-Path $Editor) 'interaction-proof'
if (-not (Test-Path (Join-Path $proof 'Game.project'))) { throw "No $proof : build the target interaction_proof_project first." }
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$project = Join-Path $Work 'project'
Copy-Item -Recurse $proof $project
$log = Join-Path $Work 'state.log'
$map = Join-Path $Work 'ui-map.txt'
$config = Join-Path $Work 'config'
$made = Join-Path $project 'Assets\objects\chair_1.object'
$results = New-Object System.Collections.ArrayList

# The chair without its record, 0.9 m from where it is tucked in. LF and no BOM, as the engine writes them.
$scene = Join-Path $project 'Scenes\plain.scene'
$chair = $null
$lines = foreach ($line in [IO.File]::ReadAllText((Join-Path $project 'Scenes\third_person.scene')).Split("`n")) {
    if ($line -match '^ENTITY (\d+) 0 "Chair" ') {
        $chair = $Matches[1]
        $line -replace '"Chair" (\S+) (\S+) \S+ ', '"Chair" $1 $2 0.9 '
    } elseif ($chair -and $line -match "^INTERACT $chair ") { continue }
    elseif ($line -match '^COMPONENTS (\d+)$') { "COMPONENTS $([int]$Matches[1] - 1)" }
    else { $line }
}
if (-not $chair) { throw 'The proof has no entity "Chair" any more.' }
[IO.File]::WriteAllText($scene, ($lines -join "`n"))

function Check { param([string]$Name, [bool]$Pass, [string]$Evidence)
    $line = '{0,-5}  {1}  [{2}]' -f $(if ($Pass) { 'PASS' } else { 'FAIL' }), $Name, $Evidence
    [void]$results.Add($line); Write-Host $line
}
function Get-State {
    for ($i = 0; $i -lt 40; $i++) {
        try {
            $stream = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite,Delete')
            $reader = New-Object IO.StreamReader $stream
            if ($stream.Length -gt 16000) { [void]$stream.Seek(-16000, 'End') }
            $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
            # Lines end in CRLF; one without its end is half written.
            $found = $text -split "`n" | Where-Object { $_ -like 'state=*' -and $_.EndsWith("`r") }
            if ($found) {
                $state = @{}
                foreach ($pair in (@($found)[-1].Trim() -split ' ')) { $k, $v = $pair -split '=', 2; $state[$k] = $v }
                return $state
            }
        } catch { }
        Start-Sleep -Milliseconds 50
    }
    throw 'No state in the log'
}
# Waits until the log says all of these, and returns whether it did.
function Wait-State { param([hashtable]$Wanted, [int]$Seconds = 6)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        $state = Get-State
        if (-not ($Wanted.Keys | Where-Object { $state[$_] -ne $Wanted[$_] })) { return $true }
        Start-Sleep -Milliseconds 100
    } while ($clock.Elapsed.TotalSeconds -lt $Seconds)
    return $false
}
function Said { param([string[]]$Fields) $state = Get-State; return ($Fields | ForEach-Object { "$_ $($state[$_])" }) -join ', ' }
function Use-Menu { param([string]$Menu, [string]$Command)
    Click-Widget "Menu.$Menu"; Start-Sleep -Milliseconds 300
    Click-Widget "Item.$Command"; Start-Sleep -Milliseconds 700
}
function Read-Object { return [IO.File]::ReadAllText($made) }
function Get-PointLine { param([string]$Name) return (Read-Object).Split("`n") | Where-Object { $_ -like "point $Name at *" } }

Wait-ForIdleDesktop
Set-UiMap $map
Start-Editor -Executable $Editor -Arguments @('--project', "`"$project`"", '--scene', "`"$scene`"", '--game-log', "`"$log`"", '--config-dir', "`"$config`"", '--ui-map', "`"$map`"") -WorkingDirectory $Work -Log (Join-Path $Output 'm14_interactions') | Out-Null
Start-Sleep -Seconds 4
$code = 0
try {
    # ---- Made ----
    Use-Menu 'Window' 'Window.Interactions'
    Click-Widget 'Row.Chair'
    $plain = Wait-State @{ interactions_panel = '1'; object = '-'; primary_name = 'Chair' }
    Use-Menu 'View' 'Viewport.FocusSelected'
    Save-Capture (Join-Path $Output 'm14_01_plain.jpg')
    Check 'The chair is a plain model, and the panel offers what it can become' ($plain -and (Test-Widget 'Interactions.Make.Seat')) (Said interactions_panel, object, primary_name)
    Click-Widget 'Interactions.Make.Seat'
    $seat = Wait-State @{ object = 'Chair'; undo_step = 'Make|Interactive'; object_problems = '0' } 10
    Check 'Something to Sit On makes it one, in one step, with nothing to mend' ($seat -and (Test-Path $made)) (Said object, object_points, object_problems, undo_step)

    # ---- Seen ----
    Click-Widget 'Interactions.Preview.sit'
    $sits = Wait-State @{ preview = 'sit'; preview_phase = 'stays' }
    Start-Sleep -Milliseconds 400
    Save-Capture (Join-Path $Output 'm14_02_preview.jpg')
    Check 'The preview shows the character seated, without Play' ($sits -and (Get-State).state -eq 'editing') (Said preview, preview_phase, state)

    # ---- Fitted ----
    Use-Menu 'View' 'Viewport.Top'
    Click-Widget 'Interactions.Point.seat'
    $null = Wait-State @{ object_point = 'seat' }
    $first = Read-Object
    $line = Get-PointLine 'seat'
    $from = Get-WidgetPoint 'Gizmo.Center'
    Drag-Between $from @($from[0], ($from[1] - 0.02)) (Join-Path $Output 'm14_03_drag.jpg')
    $moved = Wait-State @{ undo_step = 'Move|Point|seat|of|chair_1' }
    $after = Get-PointLine 'seat'
    $others = { param($text) ($text.Split("`n") | Where-Object { $_ -notlike 'point seat at *' }) -join "`n" }
    Check 'A drag of the point changes its line alone, in one step' ($moved -and $after -cne $line -and (& $others (Read-Object)) -ceq (& $others $first)) $after
    Check 'Its comment is still there, and it is on the floor' ($after -like '*# where the feet are of who sits on it' -and $after -match '^point seat at \S+ (0|-?0\.00\d) ') $after
    Check 'The preview goes on where it was, with the point elsewhere' (Wait-State @{ preview = 'sit'; preview_phase = 'stays' }) (Said preview, preview_phase)
    Use-Menu 'Edit' 'Edit.Undo'
    Check 'Undo puts the file back to the letter' ((Wait-State @{ undo_step = 'Make|Interactive' }) -and (Read-Object) -ceq $first) (Said undo_step)
    Use-Menu 'Edit' 'Edit.Redo'
    Check 'Redo moves it again' ((Wait-State @{ undo_step = 'Move|Point|seat|of|chair_1' }) -and (Get-PointLine 'seat') -ceq $after) (Said undo_step)
    Click-Widget 'Interactions.Close'
    Check 'Close Preview shows the scene as it is' (Wait-State @{ preview = '-' }) (Said preview)
    Use-Menu 'View' 'Viewport.Perspective'

    # ---- Placed ----
    Use-Menu 'Create' 'Create.PlaceObject'
    Click-Widget 'PlaceObject.objects/lamp.object'
    $placed = Wait-State @{ object = 'Lamp'; undo_step = 'Place|Lamp' }
    Save-Capture (Join-Path $Output 'm14_04_placed.jpg')
    Check 'Place Object puts a thing in the scene, selected, in one step' $placed (Said object, undo_step)
    Use-Menu 'Edit' 'Edit.Undo'

    # ---- Played ----
    Click-Widget 'Play.Simulate'
    $runs = Wait-State @{ state = 'playing' } 10
    Start-Sleep -Seconds 1
    Click-Widget 'Play.Stop'
    Check 'The game starts and stops with it' ($runs -and (Wait-State @{ state = 'editing' })) (Said state)

    # ---- Saved ---- (an unsaved scene makes the editor ask before it closes)
    Use-Menu 'File' 'File.Save'
    $saved = Wait-State @{ dirty = '0' }
    Check 'Save writes the scene, with the chair as an object' ($saved -and [IO.File]::ReadAllText($scene) -match "(?m)^INTERACT $chair \S+ `"objects/chair_1\.object`"") (Said dirty)

    $exit = Stop-Editor
    Check 'The editor closes cleanly' ($exit -eq 0) "exit code $exit"
} catch {
    Write-Host "STOPPED: $_"
    [void]$results.Add("STOPPED  $_")
    $code = 2
} finally {
    Kill-Editor
    $results | Set-Content -Encoding utf8 (Join-Path $Output 'm14_interactions_results.txt')
}
if ($code -eq 0 -and ($results | Where-Object { $_ -like 'FAIL*' })) { $code = 1 }
exit $code
