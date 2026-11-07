<#
.SYNOPSIS
  Milestone 7 slice 6 with real mouse and keyboard input: the Physics Shooter shipped, and won and lost in its package.

.DESCRIPTION
  Packages the sample with the Release editor (engine_editor --package), zips the folder and unzips it elsewhere, outside
  the repository and the build, as someone it was sent to would. A copy with one byte of its pack changed is refused
  with a message, not a crash. Then the unzipped game is played from its folder with no switch saying where its content
  is: the start screen, the scripted vault (the shut gate holds the player in the arena until the west wing's two targets
  fall, then opens; E at the button inside pays 300 points and 20 seconds, once), the rest of the targets, and the win;
  Play again, and a loss when the clock runs out. The resolution is set from the start screen's Settings, and started
  again, the game opens with it. Checks read the game's --game-log, its log, the files and the running game's process:
  its runtime DLLs come from its folder, and nothing it loads from the build, the dependency tree or Visual Studio.
  Settings and logs go to a folder of the run's own (--user-dir), not the profile's. Keep hands off the mouse. A stopped
  run exits with code 2 and proves nothing.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone7_shipped.ps1 -Editor build-ux-windows-msvc-release\bin\engine_editor.exe -Output real-input-run
#>
param([string]$Editor = 'build-ux-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m7-shipped")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Editor = (Resolve-Path $Editor).Path
$repo = Split-Path (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$built = Join-Path $Work 'built\Physics Shooter'
$zip = Join-Path $Work 'Physics Shooter.zip'
$shipped = Join-Path $Work 'shipped\Physics Shooter'
$game = Join-Path $shipped 'Physics Shooter.exe'
$user = Join-Path $Work 'user'
$log = Join-Path $Work 'game.log'
$map = Join-Path $Work 'ui-map.txt'
$results = New-Object System.Collections.ArrayList
$code = 0

function Check { param([string]$Name, [bool]$Pass, [string]$Evidence)
    $line = '{0,-5}  {1}  [{2}]' -f $(if ($Pass) { 'PASS' } else { 'FAIL' }), $Name, $Evidence
    [void]$results.Add($line); Write-Host $line
}
# The latest whole line of the game's state, as a table. The log is text, so each line ends in CR LF, and the newest
# may be half written.
function Get-State {
    for ($i = 0; $i -lt 60; $i++) {
        try {
            $stream = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite,Delete')
            $reader = New-Object IO.StreamReader $stream
            if ($stream.Length -gt 16000) { [void]$stream.Seek(-16000, 'End') }
            $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
            $lines = $text -split "`n" | Where-Object { $_ -like 'screen=*' -and $_.EndsWith("`r") }
            if ($lines) {
                $state = @{}
                foreach ($pair in (@($lines)[-1].Trim() -split ' ')) { $k, $v = $pair -split '=', 2; $state[$k] = $v }
                return $state
            }
        } catch { }
        Start-Sleep -Milliseconds 50
    }
    throw 'No state in the game log'
}
function To-Vector { param([string]$Text) $p = $Text -split ','; return @([double]$p[0], [double]$p[1], [double]$p[2]) }
function Distance { param($A, $B) return [Math]::Sqrt(($A[0]-$B[0])*($A[0]-$B[0]) + ($A[1]-$B[1])*($A[1]-$B[1]) + ($A[2]-$B[2])*($A[2]-$B[2])) }
function Wait-For { param([scriptblock]$Done, [int]$Seconds = 10)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) { if (& $Done) { return $true }; Start-Sleep -Milliseconds 50 }
    return $false
}
function Wait-Screen { param([string]$Screen, [int]$Seconds = 6) return Wait-For { (Get-State).screen -eq $Screen } $Seconds }
function Gate-At { return To-Vector (Get-State)['s:Vault_Gate'] }
function Button-At { return To-Vector (Get-State)['s:Vault_Button'] }

# ---- Aiming and moving, as the shooter's runs do: the game turns by look_sensitivity radians a count. ----
function Get-Look {
    $f = To-Vector (Get-State).look
    return @([Math]::Atan2(-$f[0], -$f[2]), [Math]::Atan2($f[1], [Math]::Sqrt($f[0]*$f[0] + $f[2]*$f[2])))
}
function Turn-Difference { param([double]$A, [double]$B)
    $d = $A - $B
    while ($d -gt [Math]::PI) { $d -= 2 * [Math]::PI }; while ($d -lt -[Math]::PI) { $d += 2 * [Math]::PI }
    return $d
}
$script:counts = 0.0022
function Aim-At { param([double[]]$Point, [int]$Milliseconds = 120)
    $eye = To-Vector (Get-State).eye
    $look = Get-Look
    $dx = $Point[0] - $eye[0]; $dy = $Point[1] - $eye[1]; $dz = $Point[2] - $eye[2]
    $wantYaw = [Math]::Atan2(-$dx, -$dz); $wantPitch = [Math]::Atan2($dy, [Math]::Sqrt($dx*$dx + $dz*$dz))
    $countsX = [int][Math]::Round((Turn-Difference $look[0] $wantYaw) / $script:counts)
    $countsY = [int][Math]::Round(($look[1] - $wantPitch) / $script:counts)
    Move-Relative $countsX $countsY $Milliseconds
    Start-Sleep -Milliseconds 60
}
function Walk-To { param([double]$X, [double]$Z, [int]$TimeoutMilliseconds = 7000)
    $eye = To-Vector (Get-State).eye
    Aim-At @($X, $eye[1], $Z)
    Key-Down 'W'
    $clock = [Diagnostics.Stopwatch]::StartNew()
    try {
        while ($clock.ElapsedMilliseconds -lt $TimeoutMilliseconds) {
            $eye = To-Vector (Get-State).eye
            if ([Math]::Sqrt(($eye[0]-$X)*($eye[0]-$X) + ($eye[2]-$Z)*($eye[2]-$Z)) -lt 0.5) { break }
            Start-Sleep -Milliseconds 30
        }
    } finally { Key-Up 'W' }
    Start-Sleep -Milliseconds 250
}
function Shoot { param([int]$Shots = 1)
    Mouse-Button $true; Start-Sleep -Milliseconds (40 + 125 * ($Shots - 1) + 30); Mouse-Button $false; Start-Sleep -Milliseconds 80
}
function Reload-IfLow { if ([int](Get-State).ammo -lt 6) { Press-Key 'R'; Start-Sleep -Milliseconds 1500 } }
# Shoots until the named target is gone. Returns whether it went.
function Destroy-Target { param([string]$Name, [int]$Tries = 12)
    for ($i = 0; $i -lt $Tries; $i++) {
        $state = Get-State
        if (-not $state.ContainsKey("t:$Name")) { return $true }
        Reload-IfLow
        Aim-At (To-Vector $state["t:$Name"]) 100
        Shoot 2
        Start-Sleep -Milliseconds 150
    }
    return -not (Get-State).ContainsKey("t:$Name")
}
# A target on a path: aim at a point it crosses, and fire as it arrives.
function Ambush-Target { param([string]$Name, [double[]]$Point, [int]$Tries = 4)
    for ($i = 0; $i -lt $Tries; $i++) {
        $state = Get-State
        if (-not $state.ContainsKey("t:$Name")) { return $true }
        Reload-IfLow
        Aim-At $Point
        $clock = [Diagnostics.Stopwatch]::StartNew()
        while ($clock.ElapsedMilliseconds -lt 15000) {
            $state = Get-State
            if (-not $state.ContainsKey("t:$Name")) { return $true }
            if ((Distance (To-Vector $state["t:$Name"]) $Point) -lt 0.7) { Shoot 2; break }
            Start-Sleep -Milliseconds 15
        }
        Start-Sleep -Milliseconds 400
    }
    return -not (Get-State).ContainsKey("t:$Name")
}
function Standing { return @((Get-State).Keys | Where-Object { $_ -like 't:*' } | ForEach-Object { $_.Substring(2) }) }
function Start-Game {
    Set-UiMap $map
    Remove-Item $log -ErrorAction SilentlyContinue
    $arguments = @('--user-dir', "`"$user`"", '--game-log', "`"$log`"", '--ui-map', "`"$map`"", '--no-dialogs')
    return Start-Editor -Executable $game -Arguments $arguments -WorkingDirectory $Work -Log (Join-Path $Output 'game')
}
function Wait-Exit { param($Process, [int]$Seconds = 15)
    if (-not $Process.WaitForExit($Seconds * 1000)) { return $null }
    return $Process.ExitCode
}
# Every file under a folder by its path there, with its SHA-256.
function Get-Files { param([string]$Folder)
    $files = @{}
    Get-ChildItem -LiteralPath $Folder -Recurse -File -Force | ForEach-Object {
        $files[$_.FullName.Substring($Folder.Length + 1).Replace('\', '/')] = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower()
    }
    return $files
}

try {
    # ---- Shipped: packaged, zipped, unzipped elsewhere ----
    $packaged = & $Editor --package (Join-Path $repo 'Samples\PhysicsShooter') $built
    $packageExit = $LASTEXITCODE
    $packaged | Set-Content (Join-Path $Output 'package_output.txt')
    Compress-Archive -Path $built -DestinationPath $zip
    Expand-Archive -LiteralPath $zip -DestinationPath (Split-Path $shipped)
    $files = Get-Files $shipped
    $manifest = Get-Content -LiteralPath (Join-Path $shipped 'PACKAGE_MANIFEST.txt')
    $listed = @($manifest | Where-Object { $_ -like 'file *' })
    $intact = $listed.Count -gt 0
    foreach ($line in $listed) {
        if ($line -notmatch '^file "(.+)" (\d+) ([0-9a-f]{64})$' -or $files[$Matches[1]] -ne $Matches[3]) { $intact = $false }
    }
    $total = ($listed | ForEach-Object { if ($_ -match ' (\d+) [0-9a-f]{64}$') { [long]$Matches[1] } } | Measure-Object -Sum).Sum
    $pack = (Get-Item -LiteralPath (Join-Path $shipped 'Physics Shooter.pak')).Length
    Check 'Packaged, zipped and unzipped outside the repository, every file as the manifest says' ($packageExit -eq 0 -and $intact -and $files.Count -eq $listed.Count + 1) ('{0} files, {1:n1} MB, the pack {2:n1} MB, the zip {3:n1} MB' -f $files.Count, ($total / 1MB), ($pack / 1MB), ((Get-Item $zip).Length / 1MB))

    # ---- A pack with one byte changed: refused, with what to do, and no crash ----
    $damaged = Join-Path $Work 'damaged\Physics Shooter'
    Copy-Item -Recurse (Split-Path $shipped) (Split-Path $damaged)
    $bytes = [IO.File]::ReadAllBytes((Join-Path $damaged 'Physics Shooter.pak'))
    $bytes[$bytes.Length - 1] = $bytes[$bytes.Length - 1] -bxor 0x5A
    [IO.File]::WriteAllBytes((Join-Path $damaged 'Physics Shooter.pak'), $bytes)
    $broken = Start-Process -FilePath (Join-Path $damaged 'Physics Shooter.exe') -ArgumentList @('--user-dir', "`"$(Join-Path $Work 'damaged-user')`"", '--no-dialogs') -PassThru -RedirectStandardError (Join-Path $Output 'damaged.err.txt')
    $null = $broken.Handle # Without a handle taken while it runs, .NET cannot read its exit code afterwards.
    $brokenExit = Wait-Exit $broken 20
    $said = Get-Content -Raw (Join-Path $Output 'damaged.err.txt')
    Check 'A pack with one byte changed is refused with what to do, and the game ends without a crash' ($brokenExit -eq 1 -and $said -match 'is damaged and cannot be used' -and $said -match 'Copy the game''s folder again') "exit ${brokenExit}: $($said.Trim())"

    # ---- Played from the unzipped folder ----
    Wait-ForIdleDesktop
    $process = Start-Game
    [void](Wait-Screen 'start' 15)
    Start-Sleep -Seconds 1
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s6_01_start_screen.jpg')
    Check 'The shipped game opens its start screen' ($state.screen -eq 'start' -and $state.phase -eq 'ready' -and $state.window -eq '1600x900' -and $state.scene -eq 'physics_shooter.scene' -and [int]$state.entities -gt 80) "screen $($state.screen), $($state.entities) entities, window $($state.window)"
    # What it runs on: Windows' own DLLs, the driver's, and the runtime beside it. Nothing from the build, the dependency
    # tree or Visual Studio.
    $process.Refresh()
    $modules = @($process.Modules | ForEach-Object { $_.FileName })
    $mine = @($modules | Where-Object { $_.StartsWith($shipped, [StringComparison]::OrdinalIgnoreCase) })
    $forbidden = @($modules | Where-Object { $_ -match '\\AI\\GameEngine|Microsoft Visual Studio' })
    $elsewhere = @($modules | Where-Object { -not $_.StartsWith($shipped, [StringComparison]::OrdinalIgnoreCase) -and -not $_.StartsWith($env:windir, [StringComparison]::OrdinalIgnoreCase) })
    $modules | Set-Content (Join-Path $Output 'modules.txt')
    Check 'It runs on its own folder and Windows: nothing from the build, the dependency tree or Visual Studio' ($mine.Count -eq 5 -and $forbidden.Count -eq 0) ("{0} modules: {1} from its folder, {2} from the build, the tree or Visual Studio; outside Windows and its folder: {3}" -f $modules.Count, $mine.Count, $forbidden.Count, $(if ($elsewhere) { ($elsewhere | ForEach-Object { Split-Path $_ -Leaf }) -join ', ' } else { 'none' }))

    Click-Widget 'Start.Play'
    $playing = Wait-Screen 'playing'
    Start-Sleep -Milliseconds 500
    $state = Get-State
    $closed = Gate-At
    Check 'Play starts the game, with the vault''s two scripts' ($playing -and $state.phase -eq 'playing' -and $state.captured -eq '1' -and $state.scripts -eq '2' -and $state.script_errors -eq '0' -and [Math]::Abs($closed[2] - 12) -lt 1e-6) "phase $($state.phase), scripts $($state.scripts), gate at z $($closed[2])"

    # ---- The gate holds the player in the arena ----
    Walk-To -12.5 12
    Aim-At @(-16.5, 1.6, 12)
    Walk-To -20 12 2500
    $eye = To-Vector (Get-State).eye
    Save-Capture (Join-Path $Output 'm7_s6_02_gate_shut.jpg')
    Check 'The shut gate stops the player at the doorway' ($eye[0] -gt -16.4 -and $eye[0] -lt -15.5) ('stopped at x {0:n3}' -f $eye[0])

    # ---- Its room's targets, then the gate opens ----
    Walk-To -12 10
    $pillar = Destroy-Target 'Static_Target_3'
    $enemy = Destroy-Target 'Enemy_1' 16
    Aim-At @(-16.5, 1.6, 12) 80
    $opened = Wait-For { [Math]::Abs((Gate-At)[2] - 15) -lt 1e-6 } 8
    Start-Sleep -Milliseconds 300
    Save-Capture (Join-Path $Output 'm7_s6_03_gate_open.jpg')
    Check 'Once the west wing''s two targets fall, the gate slides open' ($pillar -and $enemy -and $opened) "pillar $pillar, enemy $enemy, gate at z $((Gate-At)[2])"

    # ---- E at the button inside: once ----
    Walk-To -15 12
    Walk-To -21.3 12
    Aim-At (Button-At)
    $before = Get-State
    Press-Key 'E'
    Start-Sleep -Milliseconds 300
    $after = Get-State
    $gain = [double]$after.time - [double]$before.time
    Start-Sleep -Milliseconds 600
    Press-Key 'E'
    Start-Sleep -Milliseconds 400
    $again = Get-State
    Save-Capture (Join-Path $Output 'm7_s6_04_prize.jpg')
    Check 'E at the button pays 300 points and 20 seconds, once' ([int]$after.score -eq [int]$before.score + 300 -and $gain -gt 19 -and $gain -lt 20.01 -and [int]$again.score -eq [int]$after.score) ('score {0} to {1}, then {2}; time {3:n2} to {4:n2}' -f $before.score, $after.score, $again.score, [double]$before.time, [double]$after.time)

    # ---- The rest of the targets, to win ----
    Walk-To -15 12
    Walk-To 0 8
    Aim-At @(0, 1.6, 3)
    Shoot 3 # The glass barrier.
    Start-Sleep -Milliseconds 300
    Walk-To 0 0.5
    foreach ($name in 'Static_Target_1', 'Static_Target_2', 'Water_Bottle_Target', 'Dynamic_Target_1') { [void](Destroy-Target $name) }
    [void](Destroy-Target 'Enemy_2' 16)
    Walk-To 6.2 8.4
    if ((Get-State).ContainsKey('t:Chain_Target')) {
        Reload-IfLow
        Aim-At @(6.2, 1.8, 2.6)
        Shoot 1
        [void](Wait-For { -not (Get-State).ContainsKey('t:Chain_Target') } 6)
    }
    Walk-To 3 -1
    foreach ($name in 'Chain_Target', 'Dynamic_Target_2', 'Enemy_3') { [void](Destroy-Target $name 16) }
    Walk-To 0 -3
    [void](Ambush-Target 'Moving_Target_1' @(0, 2.4, -7.8))
    Walk-To 9 4
    [void](Ambush-Target 'Moving_Target_2' @(14, 1.6, 4))
    for ($pass = 0; $pass -lt 2 -and (Get-State).phase -eq 'playing'; $pass++) {
        foreach ($name in Standing) {
            $p = To-Vector (Get-State)["t:$name"]
            if (-not $p) { continue }
            Walk-To ([Math]::Max(-14, [Math]::Min(14, $p[0]))) ([Math]::Max(-14, [Math]::Min(14, $p[2] + 3.2)))
            if ($name -like 'Moving_Target_*') { [void](Ambush-Target $name (To-Vector (Get-State)["t:$name"])) } else { [void](Destroy-Target $name 16) }
        }
    }
    $won = Wait-For { (Get-State).screen -eq 'ended' } 3
    Start-Sleep -Milliseconds 500
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s6_05_won.jpg')
    Check 'The game is won, and ends on its own screen' ($won -and $state.phase -eq 'won' -and $state.targets -eq '0' -and $state.captured -eq '0') "phase $($state.phase), score $($state.score), $([int][double]$state.time) s left"

    # ---- Play again, and lost when the clock runs out ----
    Press-Key 'R'
    $again = Wait-For { $s = Get-State; $s.screen -eq 'playing' -and $s.runs -eq '2' } 5
    Start-Sleep -Milliseconds 500
    $state = Get-State
    Check 'R plays again: a fresh game, the gate shut again' ($again -and $state.phase -eq 'playing' -and $state.targets -eq '12' -and $state.score -eq '0' -and [Math]::Abs((Gate-At)[2] - 12) -lt 1e-6) "runs $($state.runs), targets $($state.targets), score $($state.score)"
    # Nobody at the controls for the whole clock: anyone touching them stops the run, as the game would take their input.
    Wait-Untouched ([int][double]$state.time + 2)
    $lost = Wait-For { (Get-State).screen -eq 'ended' } 5
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s6_06_lost.jpg')
    Check 'The game is lost when the clock runs out' ($lost -and $state.phase -eq 'lost' -and [int]$state.targets -eq 12) "phase $($state.phase), targets $($state.targets)"
    Check 'No script failed in the whole run' ($state.script_errors -eq '0') "script errors $($state.script_errors)"

    # ---- A setting, then the game again: it keeps it ----
    Click-Widget 'Ended.StartScreen'
    [void](Wait-Screen 'start' 5)
    Click-Widget 'Start.Settings'
    [void](Wait-Screen 'settings' 5)
    Click-Widget 'Settings.Resolution'
    Start-Sleep -Milliseconds 300
    Click-Widget 'Settings.Resolution.1280x720'
    $resized = Wait-For { (Get-State).window -eq '1280x720' } 5
    Click-Widget 'Settings.Back'
    [void](Wait-Screen 'start' 5)
    Click-Widget 'Start.Quit'
    $exit = Wait-Exit $process
    Check 'The resolution changes at once, and Quit ends the game cleanly' ($resized -and $exit -eq 0) "window $((Get-State).window), exit code $exit"
    Wait-ForIdleDesktop 10
    $process = Start-Game
    [void](Wait-Screen 'start' 15)
    Start-Sleep -Milliseconds 800
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s6_07_started_again.jpg')
    Click-Widget 'Start.Quit'
    $exit = Wait-Exit $process
    $text = (Get-ChildItem (Join-Path $user 'Logs') -Filter '*.log' | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
    $ended = ([regex]::Matches($text, 'The game ended normally')).Count
    $from = [regex]::Escape("Physics Shooter 1.0, from $shipped\Physics Shooter.pak")
    Check 'Started again, it opens at the resolution it was left with; its log has both runs and no error' ($state.window -eq '1280x720' -and $exit -eq 0 -and $ended -eq 2 -and $text -match $from -and $text -notmatch ' error ') "window $($state.window), exit $exit, $ended runs ended normally"
} catch {
    Write-Host "STOPPED: $_"
    $code = 2
} finally {
    Kill-Editor
    Copy-Item $log (Join-Path $Output 'game.log') -ErrorAction SilentlyContinue
}
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$summary = "$($results.Count - $failed) of $($results.Count) passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
$results | Set-Content (Join-Path $Output 'real_input_results.txt')
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
