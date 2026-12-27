<#
.SYNOPSIS
  Milestone 13 with real mouse and keyboard input: the checker's list of findings, the script debugger and Script Performance.

.DESCRIPTION
  Makes a small project of its own with one script, and opens it with a double-click. Misspelled in the Script Editor, the
  script gets a finding in the list, whose click goes to its line. Then a debugging session as slice 3d's evidence did over MCP,
  by mouse and keys: a line typed above and not saved; a breakpoint by a click in the column beside the line numbers; Play
  stops at it, with the panel open; F10 steps in the Script Editor, F11 in the panel, there also into a function, and Shift+F11
  out of it again; F5 goes on; the panel's buttons;
  a condition by the right mouse button; F9 sets and removes; the breakpoint is there again after the editor was closed and
  started again; the unsaved text is kept all the while and the file is as it was. Last, Script Performance shows what the
  script costs. Each check reads the editor's --game-log, which reports true state, or a file on disk. Keep hands off the
  mouse. A stopped run exits with code 2 and proves nothing.
#>
param([string]$Editor = 'build-m8-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m13-scripts")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
$project = Join-Path $Work 'project'
$scripts = Join-Path $project 'Assets\Scripts'
New-Item -ItemType Directory -Force $scripts | Out-Null
$log = Join-Path $Work 'state.log'
$map = Join-Path $Work 'ui-map.txt'
$config = Join-Path $Work 'config'
$gate = Join-Path $scripts 'Gate.lua'
$results = New-Object System.Collections.ArrayList

# LF and no BOM, as the engine writes them.
function Write-Plain { param([string]$Path, [string[]]$Lines) [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n")) }
Write-Plain (Join-Path $project 'Game.project') @('ENGINE_PROJECT 1', 'name "Stops"', 'start_scene "main.scene"')
Write-Plain (Join-Path $project 'main.scene') @('ENGINE_SCENE 8 3 2', 'ENTITY 1 0 "Gate" 0 1 0 0 0 0 1 2 2 0.2', 'ENTITY 2 0 "Sun" 0 5 0 -0.5 0 0 0.8660254 1 1 1',
    'COMPONENTS 3', 'MESH 1 cube 0.8 0.3 0.2 0.6 0 - - - 1 1', 'SCRIPT 1 00000000000000aa "Scripts/Gate.lua" 0', 'LIGHT 2 directional 1 1 1 60000 10 20 30 0')
Write-Plain (Join-Path $scripts 'Gate.lua.meta') @('version = 1', 'id = 00000000000000aa')
Write-Plain $gate @('local Gate = { properties = { speed = 2.0 } }', 'function Gate:start() self.count = 0 end', 'function Gate:tick(dt)', "`tlocal before = self.count",
    "`tself.count = self.count + 1", "`tself.last = before", "`tself:note()", 'end', 'function Gate:note()', "`tself.noted = self.count", 'end', 'return Gate')
$original = [IO.File]::ReadAllText($gate)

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
            $lines = $text -split "`n" | Where-Object { $_ -like 'state=*' -and $_.EndsWith("`r") }
            if ($lines) {
                $state = @{}
                foreach ($pair in (@($lines)[-1].Trim() -split ' ')) { $k, $v = $pair -split '=', 2; $state[$k] = $v }
                return $state
            }
        } catch { }
        Start-Sleep -Milliseconds 50
    }
    throw 'No state in the log'
}
function Chord { param([string[]]$Modifiers, [string]$Key)
    foreach ($m in $Modifiers) { Key-Down $m }
    Start-Sleep -Milliseconds 40
    Press-Key $Key
    foreach ($m in $Modifiers) { Key-Up $m }
    Start-Sleep -Milliseconds 250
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
# The cursor to a line of the Script Editor's text, by keys.
function To-Line { param([int]$Line)
    Click-Widget 'Script.Text' 0.6 0.5; Start-Sleep -Milliseconds 150
    for ($i = 0; $i -lt 18; $i++) { Press-Key 'Up' 30 }
    Press-Key 'Home' 30
    for ($i = 1; $i -lt $Line; $i++) { Press-Key 'Down' 30 }
}
function Open-Editor { param([string]$Name)
    Remove-Item $log -ErrorAction SilentlyContinue
    Set-UiMap $map
    Start-Editor -Executable $Editor -Arguments @('--project', "`"$project`"", '--game-log', "`"$log`"", '--config-dir', "`"$config`"", '--ui-map', "`"$map`"") -WorkingDirectory $Work -Log (Join-Path $Output $Name) | Out-Null
    Start-Sleep -Seconds 3
}
function Open-Script {
    Double-Click-Widget 'Asset.Scripts/Gate.lua'
    $opened = Wait-State @{ script_open = '/Game/Scripts/Gate'; script_panel = '1' }
    Start-Sleep -Milliseconds 500
    return $opened
}

Wait-ForIdleDesktop
Open-Editor 'm13_scripts'
$code = 0
try {
    Check 'A double-click opens the script, and no breakpoint is set' ((Open-Script) -and (Wait-State @{ breakpoints = '0'; debug_panel = '0' })) (Said script_open, breakpoints, debug_panel)

    # ---- The list of findings ----
    To-Line 6
    Press-Key 'End'; Press-Key 'Enter'
    Type-Text 'self.last = beforr'
    $found = Wait-State @{ script_findings = '1'; script_unsaved = '1' }
    Start-Sleep -Milliseconds 400
    Save-Capture (Join-Path $Output 'm13_01_finding.jpg')
    Check 'A misspelled name is a finding in the list' ($found -and (Test-Widget 'Script.Finding.0')) (Said script_findings, script_problem_line)
    To-Line 2
    Click-Widget 'Script.Finding.0' 0.3 0.5
    Check 'A click on it goes to its line' (Wait-State @{ script_cursor = '7' }) (Said script_cursor)
    Click-Widget 'Script.Revert'; Start-Sleep -Milliseconds 400
    $back = Wait-State @{ script_unsaved = '0'; script_findings = '0' }
    Check 'Revert takes the change and its finding away' $back (Said script_unsaved, script_findings)

    # ---- A breakpoint by the column, with a line above it not saved ----
    To-Line 1
    Press-Key 'Enter'
    $typed = Wait-State @{ script_unsaved = '1'; script_lines = '14' } 3
    $state = Get-State
    # Line 5 of the saved text is line 6 of the typed one.
    Click-Widget 'Script.Break.6'
    $set = Wait-State @{ first_breakpoint = 'Gate:5'; breakpoints_mine = '1' }
    Save-Capture (Join-Path $Output 'm13_02_breakpoint.jpg')
    Check 'A click beside a line number sets a breakpoint at the line of the saved text' $set "$(Said first_breakpoint, breakpoints_mine, script_unsaved), $($state.script_lines) lines typed"

    # ---- Play stops there ----
    Click-Widget 'Play.Simulate'
    $stopped = Wait-State @{ debug_stop = 'Gate:5'; debug_panel = '1' }
    Start-Sleep -Milliseconds 600
    Save-Capture (Join-Path $Output 'm13_03_stopped.jpg')
    Check 'Simulate stops at it, and the Script Debugger opens' ($stopped -and [int](Get-State).debug_values -gt 1) (Said debug_stop, debug_panel, debug_frames, debug_values)

    # ---- Keys, in the Script Editor and in the panel ----
    Click-Widget 'Script.Text' 0.7 0.5
    Press-Key 'F10'
    Check 'F10 in the Script Editor steps to the next line' (Wait-State @{ debug_stop = 'Gate:6' }) (Said debug_stop)
    Click-Widget 'Debug.Text' 0.7 0.5
    Press-Key 'F11'
    Check 'F11 in the panel steps, and does not maximize the view' ((Wait-State @{ debug_stop = 'Gate:7' }) -and (Test-Widget 'Panel.Script Debugger')) (Said debug_stop)
    Press-Key 'F11'
    Check 'F11 at a call goes into the function' (Wait-State @{ debug_stop = 'Gate:10' }) (Said debug_stop, debug_frames)
    Chord @('Shift') 'F11'
    Check 'Shift+F11 steps out of it' (Wait-State @{ debug_stop = 'Gate:8'; debug_stops = '5' }) (Said debug_stop, debug_stops)
    Press-Key 'F5'
    Check 'F5 goes on to the next stop' (Wait-State @{ debug_stop = 'Gate:5'; debug_stops = '6' }) (Said debug_stop, debug_stops)
    $ticks = (Get-State).tick
    Start-Sleep -Milliseconds 700
    Check 'Nothing moves while it is stopped' ((Get-State).tick -eq $ticks) "tick $ticks to $((Get-State).tick)"

    # ---- The buttons, a value, a condition ----
    $before = [int](Get-State).debug_values
    Click-Widget 'Debug.Value.self' 0.1 0.5; Start-Sleep -Milliseconds 400
    $closed = [int](Get-State).debug_values
    Click-Widget 'Debug.Value.self' 0.1 0.5; Start-Sleep -Milliseconds 400
    Check 'A click closes the values of self, and another opens them' ($closed -lt $before -and [int](Get-State).debug_values -eq $before) "$before, $closed, $((Get-State).debug_values) rows"
    Click-Widget 'Debug.StepOver'
    Check 'Over in the panel steps' (Wait-State @{ debug_stop = 'Gate:6' }) (Said debug_stop)
    Click-Widget 'Debug.Breakpoint.0' 0.4 0.5 -Right; Start-Sleep -Milliseconds 400
    Type-Text 'self.count == 20'
    Save-Capture (Join-Path $Output 'm13_04_condition.jpg')
    Press-Key 'Enter'; Start-Sleep -Milliseconds 400
    Click-Widget 'Debug.Continue'
    $held = Wait-State @{ debug_stop = 'Gate:5'; debug_stops = '8' } 8
    Check 'With a condition it stops only when that holds: at the 21st tick' ($held -and (Get-State).breakpoints -eq '1') (Said debug_stop, debug_stops, tick)
    Check 'The text typed and not saved is still there, and the file is as it was' ((Get-State).script_unsaved -eq '1' -and [IO.File]::ReadAllText($gate) -ceq $original) (Said script_unsaved, script_lines)

    # ---- F9 ----
    To-Line 7
    Press-Key 'F9'
    $two = Wait-State @{ breakpoints_mine = '2' }
    Press-Key 'F9'
    Check 'F9 sets one at the cursor''s line, and removes it' ($two -and (Wait-State @{ breakpoints_mine = '1' })) (Said breakpoints_mine)

    # ---- The editor closed and started again ----
    Click-Widget 'Play.Stop'
    $ended = Wait-State @{ state = 'editing'; debug_stop = '-' }
    Click-Widget 'Script.Revert'; Start-Sleep -Milliseconds 400
    $exit = Stop-Editor
    Check 'Stop ends the stopped game, and the editor closes cleanly' ($ended -and $exit -eq 0) "exit code $exit"
    Open-Editor 'm13_scripts_again'
    $kept = Wait-State @{ breakpoints_mine = '1'; first_breakpoint = 'Gate:5' }
    Check 'Started again it has the breakpoint' $kept (Said breakpoints_mine, first_breakpoint)
    Click-Widget 'Tab.Asset Browser'; Start-Sleep -Milliseconds 400 # The layout is remembered too: the Script Editor's tab is in front.
    $null = Open-Script
    Click-Widget 'Script.Break.5'
    Check 'A click on it removes it' (Wait-State @{ breakpoints = '0' }) (Said breakpoints)

    # ---- Script Performance ----
    Click-Widget 'Menu.Window'; Start-Sleep -Milliseconds 300
    Click-Widget 'Item.Window.ScriptPerformance'; Start-Sleep -Milliseconds 400
    Click-Widget 'Play.Simulate'
    $costs = Wait-State @{ script_costs_panel = '1'; script_costs_first = '/Game/Scripts/Gate' } 8
    Start-Sleep -Seconds 1
    Click-Widget 'ScriptCosts.Recent'
    $recent = Wait-State @{ script_costs_recent = '1' }
    Save-Capture (Join-Path $Output 'm13_05_performance.jpg')
    Check 'Script Performance shows what the script costs, and its last 5 seconds' ($costs -and $recent) (Said script_costs_rows, script_costs_first, script_costs_recent)
    Click-Widget 'Play.Stop'
    $null = Wait-State @{ state = 'editing' }
    Check 'Its rows stay after Stop' ([int](Get-State).script_costs_rows -ge 1) (Said script_costs_rows)

    $exit = Stop-Editor
    Check 'The editor closes cleanly' ($exit -eq 0) "exit code $exit"
} catch {
    Write-Host "STOPPED: $_"
    [void]$results.Add("STOPPED  $_")
    $code = 2
} finally {
    Kill-Editor
    $results | Set-Content -Encoding utf8 (Join-Path $Output 'm13_scripts_results.txt')
}
if ($code -eq 0 -and ($results | Where-Object { $_ -like 'FAIL*' })) { $code = 1 }
exit $code
