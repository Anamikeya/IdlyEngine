<#
.SYNOPSIS
  Milestone 11 with real mouse and keyboard input: the Third Person template opened with --project alone (its level,
  an empty Undo History), walked to its goal with real keys in Play, and the editor's MCP busy wait held against a real
  gizmo drag.

.DESCRIPTION
  Copies the Third Person template's project into a folder of its own in the temp folder and opens the Release editor
  with --project <copy> and no --scene, with a settings folder of its own, MCP control on (--mcp) and its discovery file
  in that folder too (--mcp-dir), so nothing of the user's is read or changed.

  1. Start-up (plan 2.8, slice 9): the editor opens the project's start_scene, Scenes/level.scene, with nothing in Undo
     History and no starter cube. Read from the --game-log state lines, from editor_status through engine_mcp, and from
     the Undo History panel (Window > Undo History) on screen.
  2. The walk (plan section 7): Play, then real keys only: W held the whole way, Space once over the first step, Shift
     on the flat after the slopes, C once in the yard, and short A or D taps when the character drifts sideways from the
     way (x = 0; the corridor leaves 0.6 m either side). It ends when the game log says "Goal reached" and the game is
     won. The mouse is not moved in Play. Esc stops; the scene is back as it was.
  3. The busy wait (Milestone 10 plan, "The user wins"; left over from Milestone 10's report): a change sent through
     engine_mcp while a real gizmo drag is held waits. (a) A drag let go after about 1.2 s: editor_status says busy
     during it; the entity_create sent during it is not answered while the button is down, and runs after the drag, its
     undo step after the drag's. (b) A drag held 3.5 s: the call is answered "busy" after about 2 s while the button is
     still down, and nothing was created. Both are undone through MCP, so the editor closes with no prompt.

  Each check reads the editor's --game-log, the relay's answers, the UI map or the files. Keep hands off the mouse and
  keyboard. A stopped run (the desktop was used, the editor lost focus, a window covered it) exits with code 2 and
  proves nothing; one with a failed check exits with code 1.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone11.ps1 -Editor build-m8-windows-msvc-release\bin\engine_editor.exe -Output docs\evidence\m11-realinput
#>
param(
    [string]$Editor = (Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'build-m8-windows-msvc-release\bin\engine_editor.exe'),
    [string]$Output = (Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'docs\evidence\m11-realinput'),
    [string]$Work = "$env:TEMP\engine-m11-realinput"
)
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
$relayProgram = Join-Path (Split-Path $Editor) 'engine_mcp.exe'
$repo = Split-Path (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$Work = (Resolve-Path $Work).Path
$config = Join-Path $Work 'config'
$discovery = Join-Path $Work 'mcp'
$project = Join-Path $Work 'Third Person'
$template = Join-Path $repo 'Templates\ThirdPerson\Project'
$editorLog = Join-Path $Work 'editor.log'
$map = Join-Path $Work 'ui-map.txt'
$relayLog = Join-Path $Output 'relay_transcript.txt'
$defaultDiscovery = Join-Path $env:LOCALAPPDATA 'GameEngine\mcp'
$results = New-Object System.Collections.ArrayList
$code = 0
$relay = $null
$utf8 = New-Object Text.UTF8Encoding $false
$culture = [Globalization.CultureInfo]::InvariantCulture

function Check { param([string]$Name, [bool]$Pass, [string]$Evidence)
    $line = '{0,-5}  {1}  [{2}]' -f $(if ($Pass) { 'PASS' } else { 'FAIL' }), $Name, $Evidence
    [void]$results.Add($line); Write-Host $line
}
# Evidence keeps no path of this machine's temp folder: the scratch folder is written <scratch>, as text and as JSON.
function Hide-Paths { param([string]$Text)
    if ($null -eq $Text) { return '' }
    # Also escaped twice: a tool's JSON answer is itself a JSON string in the relay's line.
    foreach ($form in @($Work.Replace('\', '\\\\'), $Work.Replace('\', '\\'), $Work, $Work.Replace('\', '/'))) { $Text = $Text.Replace($form, '<scratch>') }
    return $Text
}
function Copy-Sanitized { param([string]$From, [string]$To)
    if (-not (Test-Path -LiteralPath $From)) { return }
    $stream = [IO.File]::Open($From, 'Open', 'Read', 'ReadWrite,Delete')
    $reader = New-Object IO.StreamReader $stream
    $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
    [IO.File]::WriteAllText($To, (Hide-Paths $text).Replace("`r`n", "`n"), $utf8)
}
function ConvertTo-State { param([string]$Line)
    $state = @{}
    foreach ($pair in ($Line.Trim() -split ' ')) { $k, $v = $pair -split '=', 2; $state[$k] = $v }
    return $state
}
function Get-State {
    for ($i = 0; $i -lt 60; $i++) {
        try {
            $stream = [IO.File]::Open($editorLog, 'Open', 'Read', 'ReadWrite,Delete')
            $reader = New-Object IO.StreamReader $stream
            if ($stream.Length -gt 16000) { [void]$stream.Seek(-16000, 'End') }
            $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
            $lines = $text -split "`n" | Where-Object { $_ -like 'state=*' -and $_.EndsWith("`r") }
            if ($lines) { return (ConvertTo-State @($lines)[-1]) }
        } catch { }
        Start-Sleep -Milliseconds 50
    }
    throw "No state in the editor's game log"
}
# Every state line, not only the last: the editor writes one each 50 ms, and a run that polls slower (a capture takes
# up to a second) would miss the short stretches it checks, such as the time on top of the 2 m ledge. Set-LogMark starts
# at the log's end; Get-NewStates returns the complete lines written since the last call, oldest first.
$script:logOffset = 0L
function Set-LogMark { $script:logOffset = (Get-Item -LiteralPath $editorLog).Length }
function Get-NewStates {
    $out = New-Object System.Collections.ArrayList
    $bytes = $null; $count = 0
    try {
        $stream = [IO.File]::Open($editorLog, 'Open', 'Read', 'ReadWrite,Delete')
        try {
            if ($stream.Length -gt $script:logOffset) {
                [void]$stream.Seek($script:logOffset, 'Begin')
                $bytes = New-Object byte[] ([int]($stream.Length - $script:logOffset))
                while ($count -lt $bytes.Length) { $read = $stream.Read($bytes, $count, $bytes.Length - $count); if ($read -le 0) { break }; $count += $read }
            }
        } finally { $stream.Close() }
    } catch { }
    if ($count -eq 0) { return ,$out }
    # Up to the last line end only: a half-written line is read whole on the next call.
    $end = [Array]::LastIndexOf($bytes, [byte]10, $count - 1)
    if ($end -lt 0) { return ,$out }
    $script:logOffset += $end + 1
    foreach ($line in ($utf8.GetString($bytes, 0, $end + 1) -split "`n")) {
        if ($line -like 'state=*' -and $line.EndsWith("`r")) { [void]$out.Add((ConvertTo-State $line)) }
    }
    return ,$out
}
function Wait-For { param([scriptblock]$Done, [int]$Seconds = 10)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) { if (& $Done) { return $true }; Start-Sleep -Milliseconds 50 }
    return $false
}
# "x,y,z" from the game log as three numbers; $null when the field is missing.
function To-Vector { param([string]$Text)
    if (-not $Text) { return $null }
    $p = $Text -split ','
    if ($p.Count -ne 3) { return $null }
    return @([double]::Parse($p[0], $culture), [double]::Parse($p[1], $culture), [double]::Parse($p[2], $culture))
}
function Format-Vector { param($V) if ($null -eq $V) { return '-' }; return '{0:n2},{1:n2},{2:n2}' -f $V[0], $V[1], $V[2] }
# Every file under a folder, with its SHA-256: the template must never change.
function Get-Hashes { param([string]$Folder)
    $out = @{}
    Get-ChildItem -LiteralPath $Folder -Recurse -File | ForEach-Object { $out[$_.FullName.Substring($Folder.Length)] = (Get-FileHash -LiteralPath $_.FullName).Hash }
    return $out
}
function Get-DiscoveryFiles { param([string]$Folder)
    if (-not (Test-Path $Folder)) { return @() }
    return @(Get-ChildItem -LiteralPath $Folder -Filter '*.json' -File | ForEach-Object { $_.Name })
}

# ---- The relay, as an MCP client starts it: JSON-RPC on its stdin and stdout, one message a line ----
function Start-Relay {
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.FileName = $relayProgram
    $info.Arguments = "--project `"$project`" --discovery-dir `"$discovery`" --call-timeout 20"
    $info.WorkingDirectory = $Work
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    # Windows PowerShell's .NET writes the child's stdin in Console.InputEncoding, byte order mark first: MCP wants none.
    $encoding = [Console]::InputEncoding
    try { [Console]::InputEncoding = New-Object Text.UTF8Encoding $false } catch { }
    try { $process = [Diagnostics.Process]::Start($info) } finally { try { [Console]::InputEncoding = $encoding } catch { } }
    $script:relayErrors = $process.StandardError.ReadToEndAsync()
    return $process
}
function Write-Transcript { param([string]$Line) [IO.File]::AppendAllText($relayLog, (Hide-Paths $Line) + "`n", $utf8) }
# Sends a message and returns the read of its answer, not yet waited for: a call made during a drag is answered later.
function Send-RpcAsync { param([string]$Line, [switch]$Notification)
    Write-Transcript ("--> " + $Line)
    # Bytes on the pipe itself, UTF-8 without a byte order mark.
    $bytes = $utf8.GetBytes($Line + "`n")
    $relay.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
    $relay.StandardInput.BaseStream.Flush()
    if ($Notification) { return $null }
    return $relay.StandardOutput.ReadLineAsync()
}
function Receive-Rpc { param($Read, [int]$Seconds = 25)
    if (-not $Read.Wait($Seconds * 1000)) { throw "engine_mcp gave no answer in $Seconds s" }
    $answer = $Read.Result
    if ($null -eq $answer) { throw 'engine_mcp closed its output' }
    Write-Transcript ("<-- " + $answer)
    return ($answer | ConvertFrom-Json)
}
function Send-Rpc { param([string]$Line, [switch]$Notification, [int]$Seconds = 25)
    $read = Send-RpcAsync $Line -Notification:$Notification
    if ($Notification) { return $null }
    return Receive-Rpc $read $Seconds
}
$script:rpcId = 1
function Get-ToolCallLine { param([string]$Name, [string]$Arguments = '{}')
    $script:rpcId++
    return ('{"jsonrpc":"2.0","id":' + $script:rpcId + ',"method":"tools/call","params":{"name":"' + $Name + '","arguments":' + $Arguments + '}}')
}
function Call-Tool { param([string]$Name, [string]$Arguments = '{}')
    $answer = Send-Rpc (Get-ToolCallLine $Name $Arguments)
    if ($answer.error) { throw "$Name answered an error: $($answer.error.message)" }
    return $answer.result
}
function Get-Status { return ((Call-Tool 'editor_status').content[0].text | ConvertFrom-Json) }
function Get-Entity { param([string]$Arguments) return ((Call-Tool 'entity_get' $Arguments).content[0].text | ConvertFrom-Json) }

# ---- Real input helpers ----
function Assert-Untouched { param([double]$Seconds = 0.2) Wait-Untouched $Seconds }
# A short key press while other keys stay held (a tap of A or D to steer, Space, C).
function Tap-Key { param([string]$Key, [int]$Milliseconds = 70) Key-Down $Key; Start-Sleep -Milliseconds $Milliseconds; Key-Up $Key }
# The cursor put on a screen point during a drag, then checked there. The point is absolute, so a cursor found anywhere
# else means a person moved the mouse, and Assert-Cursor stops the run (also when a window covers the point); relative
# moves could not tell a hand's movement from their own. The 1-pixel nudge first lets the window see the mouse move,
# as Click-At does.
function Step-Cursor { param([int]$X, [int]$Y)
    Assert-EditorFocused
    [Win32Input]::Mouse(1, 0, 1)
    [void][Win32Input]::SetCursorPos($X, $Y); Start-Sleep -Milliseconds 30
    Assert-Cursor $X $Y
}
# A drag's movement by Dx, Dy screen pixels from where the cursor is, in steps over about $Milliseconds.
function Drag-By { param([int]$Dx, [int]$Dy, [int]$Milliseconds = 400)
    $from = Get-CursorPosition
    $steps = [Math]::Max(1, [int]($Milliseconds / 46))
    for ($i = 1; $i -le $steps; $i++) { Step-Cursor ($from[0] + [int]($Dx * $i / $steps)) ($from[1] + [int]($Dy * $i / $steps)); Start-Sleep -Milliseconds 16 }
}
# A held left button over a point, with the cursor wiggled a few pixels and back as a hand on a mouse does, for
# $Seconds; every step is checked as Step-Cursor does. $Probe runs between wiggles and may end the hold early by
# returning $true.
function Hold-Drag { param([double]$Seconds, [scriptblock]$Probe)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $base = Get-CursorPosition
    $out = $true
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) {
        if ($out) { Step-Cursor ($base[0] + 3) ($base[1] + 1) } else { Step-Cursor $base[0] $base[1] }
        $out = -not $out
        Start-Sleep -Milliseconds 60
        if ($Probe -and (& $Probe)) { return }
    }
}

$templateBefore = Get-Hashes $template
Copy-Item -Recurse -LiteralPath $template -Destination $project
$scene = Join-Path $project 'Scenes\level.scene'
$sceneBefore = (Get-FileHash -LiteralPath $scene).Hash
# The level's entity count, from its first line: ENGINE_SCENE <version> <next id> <entity count>.
$sceneEntities = [int](((Get-Content -LiteralPath $scene -TotalCount 1) -split ' ')[3])
$defaultBefore = Get-DiscoveryFiles $defaultDiscovery
[IO.File]::WriteAllText($relayLog, '', $utf8)
Set-UiMap $map
Wait-ForIdleDesktop
# --project alone: no --scene. The start scene must come from the project's Game.project (slice 9).
$process = Start-Editor -Executable $Editor -Arguments @('--project', "`"$project`"", '--game-log', "`"$editorLog`"", '--config-dir', "`"$config`"", '--ui-map', "`"$map`"", '--mcp', '--mcp-dir', "`"$discovery`"") -WorkingDirectory $Work -Log (Join-Path $Work 'editor')
$ownFile = "$($process.Id).json"
try {
    # ======== 1. Start-up: the template's level, an empty Undo History ========
    Start-Sleep -Seconds 3
    $state = Get-State
    $cube = Test-Widget 'Row.Cube'
    $player = Test-Widget 'Row.Player'
    Save-Capture (Join-Path $Output 'm11_01_opened.png')
    Check 'With --project alone, the editor opens the template''s level: its entities, no starter cube, nothing unsaved' ($state.state -eq 'editing' -and [int]$state.entities -eq $sceneEntities -and $state.dirty -eq '0' -and -not $cube -and $player) "entities $($state.entities) (level.scene has $sceneEntities), dirty $($state.dirty), Row.Player shown $player, Row.Cube shown $cube"
    Check 'Undo History is empty after start-up (game log)' ($state.history -eq '0/0') "history $($state.history)"

    $on = Wait-For { (Get-DiscoveryFiles $discovery) -contains $ownFile } 8
    $relay = Start-Relay
    $init = Send-Rpc '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"milestone11-real-input","version":"1"}}}'
    $null = Send-Rpc '{"jsonrpc":"2.0","method":"notifications/initialized"}' -Notification
    $status = Get-Status
    Check 'editor_status names Scenes/level.scene, with no undo steps' ($on -and $null -ne $init.result -and $status.scene -eq 'Scenes/level.scene' -and [int]$status.history.applied -eq 0 -and [int]$status.history.steps -eq 0 -and -not $status.dirty) "discovery file $on, scene $($status.scene), history $($status.history.applied)/$($status.history.steps), dirty $($status.dirty)"

    Click-Widget 'Menu.Window'; Start-Sleep -Milliseconds 250
    Click-Widget 'Item.Window.UndoHistory'; Start-Sleep -Milliseconds 600
    $start = Test-Widget 'History.0'
    $first = Test-Widget 'History.1'
    Save-Capture (Join-Path $Output 'm11_02_undo_history_empty.png')
    Check 'The Undo History panel shows (Start) and no step' ($start -and -not $first) "History.0 shown $start, History.1 shown $first"
    Click-Widget 'Menu.Window'; Start-Sleep -Milliseconds 250
    Click-Widget 'Item.Window.UndoHistory'; Start-Sleep -Milliseconds 400
    # With a fresh settings folder the panel opens over the viewport, where the gizmo press of step 3 goes.
    if (Test-Widget 'History.0') { throw 'The Undo History panel did not close' }

    # ======== 2. Play, and walk to the goal with real keys ========
    $clicks = 0
    do { Click-Widget 'Play.Play'; $clicks++; Start-Sleep -Seconds 2; $state = Get-State } while ($state.state -ne 'playing' -and $clicks -lt 3)
    if ($state.captured -ne '1') { Click-Widget 'Panel.3D Viewport' 0.92 0.85; Start-Sleep -Milliseconds 500; $state = Get-State }
    $at = To-Vector $state.'s:Player'
    Save-Capture (Join-Path $Output 'm11_03_play.png')
    Check 'Play runs level.scene, the game takes the mouse, the character at the start' ($state.state -eq 'playing' -and $state.captured -eq '1' -and $state.scene -eq 'Scenes/level.scene' -and $state.phase -eq 'playing' -and $null -ne $at -and [Math]::Abs($at[2]) -lt 0.5) "state $($state.state), captured $($state.captured), scene $($state.scene), phase $($state.phase), Player at $(Format-Vector $at)"
    # Keys sent to an editor that is not playing a captured game would run editor commands (Space cycles the gizmo).
    if ($state.state -ne 'playing' -or $state.captured -ne '1' -or $state.phase -ne 'playing') { throw 'Play did not start with the game holding the mouse: no keys sent' }

    $walk = [Diagnostics.Stopwatch]::StartNew()
    $jumped = $false; $sprinting = $false; $sprinted = $false; $rolled = $false; $rolledAt = 0.0
    $shots = @{}
    $reached = $false; $won = $false
    $best = 0.0; $bestAt = 0.0; $widest = 0.0; $stuck = $false
    $maxY = 0.0
    # What the game did with the keys, from the game log's ticks (60 a second): the rise after Space, the speed along -Z
    # while Shift is held.
    $last = $null; $lastTick = 0
    $jumpTick = $null; $jumpY = 0.0; $jumpRise = 0.0
    $sprintFrom = $null; $sprintTo = $null
    $held = New-Object System.Collections.ArrayList
    try {
        Set-LogMark
        Key-Down 'W'; [void]$held.Add('W')
        while ($walk.Elapsed.TotalSeconds -lt 45) {
            Assert-Untouched 0.1
            $now = $walk.Elapsed.TotalSeconds
            foreach ($s in (Get-NewStates)) {
                if ($s.event -eq 'Goal_reached') { $reached = $true }
                if ($s.phase -eq 'won') { $won = $true }
                $v = To-Vector $s.'s:Player'
                if ($null -eq $v) { continue }
                $last = $v; $lastTick = [int64]$s.tick
                if ([Math]::Abs($v[0]) -gt $widest) { $widest = [Math]::Abs($v[0]) }
                if ($v[1] -gt $maxY) { $maxY = $v[1] }
                if ($v[2] -lt $best - 0.3) { $best = $v[2]; $bestAt = $now }
                # The jump's apex comes about 0.5 s after the press (1.2 m high); the 0.2 m step is at least 0.7 s on.
                if ($null -ne $jumpTick -and $lastTick -gt $jumpTick -and $lastTick -le $jumpTick + 60) { $jumpRise = [Math]::Max($jumpRise, $v[1] - $jumpY) }
                if ($sprinting) { if ($null -eq $sprintFrom) { $sprintFrom = @($lastTick, $v[2]) } else { $sprintTo = @($lastTick, $v[2]) } }
            }
            if ($reached) { break }
            if ($now - $bestAt -gt 5) { $stuck = $true; break }
            if ($null -eq $last) { continue }
            $at = $last
            $x = $at[0]; $z = $at[2]
            # Space once, before the 0.2 m step (5 to 8 m along -Z): the recorded walk's jump.
            if (-not $jumped -and $z -lt -1.5) { Tap-Key 'Space'; $jumped = $true; $jumpTick = $lastTick; $jumpY = $at[1] }
            # Shift on the flat after the slope down, before the corridor (from z = -30); let go at -29.5.
            if (-not $sprinted -and -not $sprinting -and $z -lt -27) { Key-Down 'Shift'; [void]$held.Add('Shift'); $sprinting = $true }
            if ($sprinting -and $z -le -29.5) { Key-Up 'Shift'; $held.Remove('Shift'); $sprinting = $false; $sprinted = $true }
            # C once in the yard, after the corridor (which ends at z = -42): a 1.1 s roll.
            if (-not $rolled -and $z -lt -44) { Tap-Key 'C'; $rolled = $true; $rolledAt = $walk.Elapsed.TotalSeconds }
            # Steer back to x = 0: the corridor (z -30 to -42) leaves 0.6 m either side of the 0.3 m capsule.
            $rolling = $rolled -and ($walk.Elapsed.TotalSeconds - $rolledAt) -lt 1.2
            if (-not $rolling) {
                if ($x -gt 0.2) { Tap-Key 'A' ([int][Math]::Min(160, 60 + 100 * ($x - 0.2))) }
                elseif ($x -lt -0.2) { Tap-Key 'D' ([int][Math]::Min(160, 60 + 100 * (-0.2 - $x))) }
            }
            foreach ($mark in @(@{ Z = -21; Name = 'm11_04_walk_slopes.png' }, @{ Z = -36; Name = 'm11_05_walk_corridor.png' }, @{ Z = -45; Name = 'm11_06_walk_yard_roll.png' })) {
                if (-not $shots.ContainsKey($mark.Name) -and $z -lt $mark.Z) { Save-Capture (Join-Path $Output $mark.Name); $shots[$mark.Name] = Format-Vector $at }
            }
        }
    } finally {
        foreach ($k in @($held)) { Key-Up $k }
        Start-Sleep -Milliseconds 60
    }
    $walkSeconds = $walk.Elapsed.TotalSeconds
    $state = Get-State
    $at = To-Vector $state.'s:Player'
    Save-Capture (Join-Path $Output 'm11_07_goal_reached.png')
    Check 'Real keys walk the character to the goal: the game log says Goal reached' ($reached -and -not $stuck -and $null -ne $at -and [Math]::Sqrt($at[0] * $at[0] + ($at[2] + 54) * ($at[2] + 54)) -lt 2.5) ('in {0:n1} s; Player at {1}; widest |x| {2:n2} m; highest y {3:n2} m; event {4}; stuck {5}' -f $walkSeconds, (Format-Vector $at), $widest, $maxY, $state.event, $stuck)
    $sprintSpeed = if ($null -ne $sprintFrom -and $null -ne $sprintTo -and $sprintTo[0] -gt $sprintFrom[0]) { ($sprintFrom[1] - $sprintTo[1]) * 60 / ($sprintTo[0] - $sprintFrom[0]) } else { $null }
    # The jump is checked by what the game did (a rise of more than 0.5 m within a second of Space; the step under it is
    # 0.2 m); the sprint (Shift) and the roll (C) only as pressed: Shift is held for 2.5 m, too short a stretch for the
    # speed to say much, so that speed is reported, not checked.
    Check 'On the way: Space jumped, Shift and C were pressed, and the ledges climbed' ($jumped -and $jumpRise -gt 0.5 -and $sprinted -and $rolled -and $maxY -gt 1.8) ('jump pressed {0}, rose {1:n2} m; sprint pressed {2}, speed along -Z while held {3} m/s (walk 4.5, sprint 7); roll pressed {4}; highest y {5:n2} m (the 2 m ledge); shots at {6}' -f $jumped, $jumpRise, $sprinted, $(if ($null -ne $sprintSpeed) { '{0:n2}' -f $sprintSpeed } else { '-' }), $rolled, $maxY, (($shots.Keys | Sort-Object | ForEach-Object { "$_ $($shots[$_])" }) -join '; '))
    if ($reached) { $won = Wait-For { (Get-State).phase -eq 'won' } 5 }
    $state = Get-State
    Save-Capture (Join-Path $Output 'm11_08_won.png')
    Check 'The game is won after the message (Goal.lua)' ($won -and $state.phase -eq 'won' -and [int]$state.script_errors -eq 0) "phase $($state.phase), event $($state.event), script errors $($state.script_errors)"

    # ---- Stop ----
    Press-Key 'Esc'
    Start-Sleep -Milliseconds 400
    $stopped = Wait-For { (Get-State).state -eq 'editing' } 3
    if (-not $stopped) { Press-Key 'Esc'; $stopped = Wait-For { (Get-State).state -eq 'editing' } 6 }
    if (-not $stopped) { Click-Widget 'Play.Stop'; $stopped = Wait-For { (Get-State).state -eq 'editing' } 6 }
    Start-Sleep -Milliseconds 500
    $state = Get-State
    Save-Capture (Join-Path $Output 'm11_09_stopped.png')
    Check 'Stop goes back to the unchanged level, still with nothing in Undo History' ($stopped -and $state.dirty -eq '0' -and $state.history -eq '0/0' -and [int]$state.entities -eq $sceneEntities) "back to editing $stopped, dirty $($state.dirty), history $($state.history), entities $($state.entities)"

    # ======== 3. The busy wait against a real drag ========
    $row = $null
    foreach ($name in @('Step 0.2 m', 'Player')) { if (Test-Widget "Row.$name") { $row = $name; break } }
    if (-not $row) { throw 'Neither Row.Step 0.2 m nor Row.Player is shown in the Scene Hierarchy' }
    Assert-Untouched 0.5
    Click-Widget "Row.$row"; Start-Sleep -Milliseconds 300
    Move-ToWidget 'Panel.3D Viewport' 0.5 0.6; Start-Sleep -Milliseconds 150
    Press-Key 'F'; Start-Sleep -Milliseconds 900
    $view = Get-Widget 'Panel.3D Viewport'
    $gizmo = Get-Widget 'Gizmo.Center'
    $gx = 0.5 * ($gizmo.X0 + $gizmo.X1); $gy = 0.5 * ($gizmo.Y0 + $gizmo.Y1)
    $inside = $gx -gt $view.X0 + 40 -and $gx -lt $view.X1 - 120 -and $gy -gt $view.Y0 + 60 -and $gy -lt $view.Y1 - 60
    if (-not $inside) { throw "The gizmo of $row is not well inside the viewport (at $gx, $gy)" }
    $before = Get-Status
    $beforeState = Get-State
    $entitiesBefore = [int]$before.entities
    $stepsBefore = [int]$before.history.steps
    # The dragged entity itself, read by id after the drag: entity_create selects the marker it makes, so the game log's
    # primary is then the marker's, not the dragged entity's.
    $dragged = Get-Entity ('{"name":"' + $row + '"}')
    $draggedBefore = @($dragged.world.position)

    # (a) A change sent during a drag waits for the drag to end, then runs after it.
    $p = Get-WidgetPoint 'Gizmo.Center'
    Assert-Untouched 0.5
    Move-To $p[0] $p[1]; [Win32Input]::Mouse(1, 0, 1); Start-Sleep -Milliseconds 200
    Assert-CursorOn $p[0] $p[1]
    $read = $null
    $answeredDuring = $false
    $busyDuring = $null
    $heldFor = $null
    $sent = $null
    try {
        Mouse-Button $true; Start-Sleep -Milliseconds 80
        Drag-By 60 -20 400
        $busyDuring = (Get-Status).busy
        $duringState = Get-State
        $read = Send-RpcAsync (Get-ToolCallLine 'entity_create' '{"name":"Busy Wait Marker","position":[0,1,8]}')
        $sent = [Diagnostics.Stopwatch]::StartNew()
        # The capture is taken while the call waits, then the hold goes on to about 1 s; the editor answers "busy" 2 s
        # after the call arrived, so a slow capture must not push the release past that: the release time is checked.
        Hold-Drag 0.5 { $read.IsCompleted }
        Save-Capture (Join-Path $Output 'm11_10_drag_call_waiting.png')
        $rest = 1.0 - $sent.Elapsed.TotalSeconds
        if ($rest -gt 0 -and -not $read.IsCompleted) { Hold-Drag $rest { $read.IsCompleted } }
        $answeredDuring = $read.IsCompleted
        $heldFor = $sent.Elapsed.TotalSeconds
    } finally { Mouse-Button $false }
    $released = $sent.Elapsed.TotalSeconds
    $answer = Receive-Rpc $read 10
    $answeredAt = $sent.Elapsed.TotalSeconds
    Start-Sleep -Milliseconds 400
    $after = Get-Status
    $draggedAfter = @((Get-Entity ('{"id":' + $dragged.id + '}')).world.position)
    $moved = [Math]::Sqrt([Math]::Pow($draggedAfter[0] - $draggedBefore[0], 2) + [Math]::Pow($draggedAfter[1] - $draggedBefore[1], 2) + [Math]::Pow($draggedAfter[2] - $draggedBefore[2], 2))
    $latest = @($after.history.latest)
    Save-Capture (Join-Path $Output 'm11_11_drag_call_ran_after.png')
    Check 'During a real gizmo drag, editor_status says the editor is busy, and the drag moves the object' ($busyDuring -eq $true -and $duringState.primary_name -eq $beforeState.primary_name -and $duringState.primary -ne $beforeState.primary -and $moved -gt 0.05) ('busy {0}; {1} at {2}, during {3}, after {4} (moved {5:n2} m)' -f $busyDuring, $row, (Format-Vector $draggedBefore), $duringState.primary, (Format-Vector $draggedAfter), $moved)
    Check 'A change sent during the drag is not answered while the button is down' (-not $answeredDuring -and $null -ne $heldFor -and $released -lt 1.8) ('held {0:n2} s after the call was sent, released at {1:n2} s, answered while held {2}' -f $heldFor, $released, $answeredDuring)
    Check 'After the drag it runs: created, one step after the drag''s own step' ($null -ne $answer.result -and -not $answer.result.isError -and [int]$after.entities -eq $entitiesBefore + 1 -and [int]$after.history.steps -eq $stepsBefore + 2 -and $latest.Count -ge 2 -and $latest[-1] -eq 'MCP: Create Busy Wait Marker' -and -not ($latest[-2] -like 'MCP:*')) ('released at {0:n2} s, answered at {1:n2} s; entities {2} to {3}; steps {4} to {5}; last two "{6}", "{7}"' -f $released, $answeredAt, $entitiesBefore, $after.entities, $stepsBefore, $after.history.steps, $(if ($latest.Count -ge 2) { $latest[-2] } else { '-' }), $(if ($latest.Count -ge 1) { $latest[-1] } else { '-' }))

    # (b) A drag held past the wait: the call is answered "busy" while the button is still down, and nothing changes.
    Assert-Untouched 0.5
    Click-Widget "Row.$row"; Start-Sleep -Milliseconds 300
    $p = Get-WidgetPoint 'Gizmo.Center'
    $entitiesBefore = [int]$after.entities
    $stepsBefore = [int]$after.history.steps
    Assert-Untouched 0.5
    Move-To $p[0] $p[1]; [Win32Input]::Mouse(1, 0, 1); Start-Sleep -Milliseconds 200
    Assert-CursorOn $p[0] $p[1]
    $read = $null
    $answeredAt = $null
    $script:busyAnsweredAt = $null
    try {
        Mouse-Button $true; Start-Sleep -Milliseconds 80
        Drag-By -50 15 400
        $read = Send-RpcAsync (Get-ToolCallLine 'entity_create' '{"name":"Too Late Marker","position":[0,1,9]}')
        $sent = [Diagnostics.Stopwatch]::StartNew()
        Hold-Drag 3.5 { if ($null -eq $script:busyAnsweredAt -and $read.IsCompleted) { $script:busyAnsweredAt = $sent.Elapsed.TotalSeconds }; $false }
        $answeredAt = $script:busyAnsweredAt
        $stillHeld = $sent.Elapsed.TotalSeconds
        Save-Capture (Join-Path $Output 'm11_12_drag_busy_answer.png')
    } finally { Mouse-Button $false }
    $answer = Receive-Rpc $read 10
    Start-Sleep -Milliseconds 400
    $after = Get-Status
    $latest = @($after.history.latest)
    $text = if ($answer.result) { $answer.result.content[0].text } else { "$($answer.error.message)" }
    Check 'A drag held past 2 s: the call is answered "busy" after the wait, while the button is still down' ($null -ne $answeredAt -and $answeredAt -gt 1.7 -and $answeredAt -lt $stillHeld -and $null -ne $answer.result -and $answer.result.isError -and $text -match 'busy') ('answered at {0} s, button held {1:n2} s; "{2}"' -f $(if ($null -ne $answeredAt) { '{0:n2}' -f $answeredAt } else { 'never while held' }), $stillHeld, $(if ($text.Length -gt 90) { $text.Substring(0, 90) + '...' } else { $text }))
    Check 'Nothing was created by the refused call; the drag is its own step' ([int]$after.entities -eq $entitiesBefore -and [int]$after.history.steps -eq $stepsBefore + 1 -and $latest.Count -ge 1 -and -not ($latest[-1] -like 'MCP:*')) ('entities {0} to {1}; steps {2} to {3}; last "{4}"' -f $entitiesBefore, $after.entities, $stepsBefore, $after.history.steps, $(if ($latest.Count -ge 1) { $latest[-1] } else { '-' }))

    # Back to the level as it was: three undo steps (two drags and the marker), through MCP.
    $undone = 0
    while ([int](Get-Status).history.applied -gt 0 -and $undone -lt 5) { $null = Call-Tool 'undo'; $undone++ }
    Start-Sleep -Milliseconds 400
    $status = Get-Status
    $state = Get-State
    Save-Capture (Join-Path $Output 'm11_13_undone.png')
    Check 'Undone through MCP, the level is clean again' ($undone -eq 3 -and -not $status.dirty -and [int]$status.entities -eq $sceneEntities -and [int]$status.history.applied -eq 0) "undone $undone, dirty $($status.dirty), entities $($status.entities), history $($status.history.applied)/$($status.history.steps)"

    # ---- The relay lets go; the editor closes without a prompt and without saving ----
    $relay.StandardInput.BaseStream.Close()
    $relayExited = $relay.WaitForExit(10000)
    if ($status.dirty) { Kill-Editor; $exit = $null } else { $exit = Stop-Editor }
    $sceneAfter = (Get-FileHash -LiteralPath $scene).Hash
    Check 'The editor closes with no prompt and the scene file is as it was' ($relayExited -and $exit -eq 0 -and $sceneAfter -eq $sceneBefore) "relay exited $relayExited, editor exit $exit, scene unchanged $($sceneAfter -eq $sceneBefore)"
} catch {
    Write-Host "STOPPED: $_"
    [void]$results.Add("STOPPED  $(Hide-Paths "$_")")
    # After a stop the editor's area may show the user's windows or a prompt over it: that capture goes to the scratch
    # folder, never into the evidence.
    try { Save-Capture (Join-Path $Work 'm11_stopped.png') } catch { }
    $code = 2
} finally {
    # Keys are let go where they were pressed (the walk's own finally, Tap-Key, Press-Key): a key-up sent here would go
    # to whatever window has the focus now, perhaps the user's. The mouse button is let go by each drag's finally.
    if ($relay -and -not $relay.HasExited) { try { $relay.StandardInput.BaseStream.Close() } catch { }; if (-not $relay.WaitForExit(5000)) { $relay.Kill() } }
    if ($relay -and $script:relayErrors -and $script:relayErrors.Wait(3000)) { [IO.File]::WriteAllText((Join-Path $Output 'relay.err.txt'), (Hide-Paths $script:relayErrors.Result).Replace("`r`n", "`n"), $utf8) }
    Kill-Editor
    Copy-Sanitized $editorLog (Join-Path $Output 'editor_game.log')
    Copy-Sanitized (Join-Path $Work 'editor.out.txt') (Join-Path $Output 'editor.out.txt')
    Copy-Sanitized (Join-Path $Work 'editor.err.txt') (Join-Path $Output 'editor.err.txt')
}
# An editor that was killed leaves its file behind: none of this run's may stay, here or in the user's own folder.
if (Test-Path (Join-Path $discovery $ownFile)) { Remove-Item -LiteralPath (Join-Path $discovery $ownFile) }
$defaultAfter = Get-DiscoveryFiles $defaultDiscovery
$templateAfter = Get-Hashes $template
$same = $templateBefore.Count -eq $templateAfter.Count -and @($templateBefore.Keys | Where-Object { $templateBefore[$_] -ne $templateAfter[$_] }).Count -eq 0
Check 'The template is unchanged, and the user''s own MCP discovery folder got no file' ($same -and -not ($defaultAfter -contains $ownFile) -and $defaultAfter.Count -le $defaultBefore.Count) "$($templateAfter.Count) template files compared; default folder $($defaultBefore.Count) files before, $($defaultAfter.Count) after"
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$checks = @($results | Where-Object { $_ -like 'PASS*' -or $_ -like 'FAIL*' }).Count
$summary = "$($checks - $failed) of $checks passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
[IO.File]::WriteAllText((Join-Path $Output 'real_input_results.txt'), (($results | ForEach-Object { $_ }) -join "`n") + "`n", $utf8)
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
