<#
.SYNOPSIS
  Milestone 7 slice 3 with real mouse and keyboard input: the standalone player, its menus and its settings.

.DESCRIPTION
  Runs the Release player on a copy of the Physics Shooter's folder, with its settings and logs in a folder of the run's
  own. From the start screen it plays: walks, shoots a target, pauses with Esc, resumes. In Settings, from the pause
  menu, it sets the resolution, invert Y and the mouse's sensitivity, turns vsync off and on, and fullscreen on and off,
  then checks that the mouse turns the view as the new settings say. In fullscreen it checks the frame the GPU drew (F12
  with --capture-dir), as a screen capture cannot see a fullscreen window that bypasses the desktop's compositor. Restart gives a fresh run; the start screen another;
  Quit ends the program. Started again, the player opens with the settings it was left with. Each check reads the
  player's --game-log, which reports its screen, its settings and the game's true state. Keep hands off the mouse. A
  stopped run exits with code 2 and proves nothing.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone7_player.ps1 -Player build-ux-windows-msvc-release\bin\engine_player.exe -Output real-input-run
#>
param([string]$Player = 'build-ux-windows-msvc-release\bin\engine_player.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m7-player")
$ErrorActionPreference = 'Stop'
$WarningPreference = 'SilentlyContinue'
Import-Module (Join-Path $PSScriptRoot 'InputDriver.psm1') -Force

$Player = (Resolve-Path $Player).Path
$repo = Split-Path (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force $Output | Out-Null
$Output = (Resolve-Path $Output).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force $Work | Out-Null
$project = Join-Path $Work 'project'
Copy-Item -Recurse (Join-Path $repo 'Samples\PhysicsShooter') $project
$user = Join-Path $Work 'user'
$log = Join-Path $Work 'game.log'
$map = Join-Path $Work 'ui-map.txt'
$captures = Join-Path $Work 'captures'
# A frame the player read back from the GPU (binary PPM): its size, how much of it is drawn, and a JPEG of it.
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
public static class Ppm {
    public static int[] Read(string path, out byte[] pixels) {
        var bytes = File.ReadAllBytes(path);
        int at = 0, field = 0; var values = new int[4];
        while (field < 4) {
            while (char.IsWhiteSpace((char)bytes[at])) at++;
            int start = at; while (!char.IsWhiteSpace((char)bytes[at])) at++;
            var token = System.Text.Encoding.ASCII.GetString(bytes, start, at - start);
            if (field == 0) { if (token != "P6") throw new Exception("not a PPM"); } else values[field] = int.Parse(token);
            field++;
        }
        at++;
        pixels = new byte[bytes.Length - at];
        Array.Copy(bytes, at, pixels, 0, pixels.Length);
        return new[] { values[1], values[2] };
    }
    // The share of pixels with any channel above 4, and of those outside a corner box (x < boxW, y >= height - boxH).
    public static double[] Drawn(string path, int boxW, int boxH) {
        byte[] p; var size = Read(path, out p);
        long all = 0, lit = 0, outside = 0, outsideLit = 0;
        for (int y = 0; y < size[1]; y += 4) for (int x = 0; x < size[0]; x += 4) {
            int i = (y * size[0] + x) * 3;
            bool on = p[i] > 4 || p[i + 1] > 4 || p[i + 2] > 4;
            all++; if (on) lit++;
            if (!(x < boxW && y >= size[1] - boxH)) { outside++; if (on) outsideLit++; }
        }
        return new[] { size[0], size[1], (double)lit / all, outside > 0 ? (double)outsideLit / outside : 0 };
    }
    public static void ToJpeg(string path, string jpeg, int width) {
        byte[] p; var size = Read(path, out p);
        using (var full = new Bitmap(size[0], size[1], PixelFormat.Format24bppRgb)) {
            var data = full.LockBits(new Rectangle(0, 0, size[0], size[1]), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb);
            var row = new byte[size[0] * 3];
            for (int y = 0; y < size[1]; y++) {
                for (int x = 0; x < size[0]; x++) { int i = (y * size[0] + x) * 3; row[x * 3] = p[i + 2]; row[x * 3 + 1] = p[i + 1]; row[x * 3 + 2] = p[i]; }
                System.Runtime.InteropServices.Marshal.Copy(row, 0, data.Scan0 + y * data.Stride, row.Length);
            }
            full.UnlockBits(data);
            int height = size[1] * width / size[0];
            using (var small = new Bitmap(full, width, height)) {
                var codec = Array.Find(ImageCodecInfo.GetImageEncoders(), c => c.MimeType == "image/jpeg");
                var parameters = new EncoderParameters(1);
                parameters.Param[0] = new EncoderParameter(System.Drawing.Imaging.Encoder.Quality, 82L);
                small.Save(jpeg, codec, parameters);
            }
        }
    }
}
'@
$results = New-Object System.Collections.ArrayList
$code = 0

function Check { param([string]$Name, [bool]$Pass, [string]$Evidence)
    $line = '{0,-5}  {1}  [{2}]' -f $(if ($Pass) { 'PASS' } else { 'FAIL' }), $Name, $Evidence
    [void]$results.Add($line); Write-Host $line
}
# The latest line of the player's state, as a table.
function Get-State {
    for ($i = 0; $i -lt 60; $i++) {
        try {
            $stream = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite,Delete')
            $reader = New-Object IO.StreamReader $stream
            if ($stream.Length -gt 16000) { [void]$stream.Seek(-16000, 'End') }
            $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
            # Whole lines only: the log is written as text, so each ends in CR LF, and the newest may be half written.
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
# The view's yaw and pitch, in radians, from the direction the camera looks.
function Get-Look {
    $f = To-Vector (Get-State).look
    return @([Math]::Atan2(-$f[0], -$f[2]), [Math]::Atan2($f[1], [Math]::Sqrt($f[0]*$f[0] + $f[2]*$f[2])))
}
function Turn-Difference { param([double]$A, [double]$B)
    $d = $A - $B
    while ($d -gt [Math]::PI) { $d -= 2 * [Math]::PI }; while ($d -lt -[Math]::PI) { $d += 2 * [Math]::PI }
    return $d
}

# ---- Aiming, as the shooter's runs do: the game turns by look_sensitivity radians a count, times the player's own. ----
$script:counts = 0.0022
function Aim-At { param([double[]]$Point, [int]$Milliseconds = 120)
    $state = Get-State
    $eye = To-Vector $state.eye
    $look = Get-Look
    $dx = $Point[0] - $eye[0]; $dy = $Point[1] - $eye[1]; $dz = $Point[2] - $eye[2]
    $wantYaw = [Math]::Atan2(-$dx, -$dz); $wantPitch = [Math]::Atan2($dy, [Math]::Sqrt($dx*$dx + $dz*$dz))
    $countsX = [int][Math]::Round((Turn-Difference $look[0] $wantYaw) / $script:counts)
    $countsY = [int][Math]::Round(($look[1] - $wantPitch) / $script:counts)
    Move-Relative $countsX $countsY $Milliseconds
    Start-Sleep -Milliseconds 60
}
function Shoot { param([int]$Shots = 1)
    Mouse-Button $true; Start-Sleep -Milliseconds (40 + 125 * ($Shots - 1) + 30); Mouse-Button $false; Start-Sleep -Milliseconds 80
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
function Destroy-Target { param([string]$Name, [int]$Tries = 12)
    for ($i = 0; $i -lt $Tries; $i++) {
        $state = Get-State
        if (-not $state.ContainsKey("t:$Name")) { return $true }
        if ([int]$state.ammo -lt 6) { Press-Key 'R'; Start-Sleep -Milliseconds 1500 }
        Aim-At (To-Vector $state["t:$Name"]) 100
        Shoot 2
        Start-Sleep -Milliseconds 150
    }
    return -not (Get-State).ContainsKey("t:$Name")
}
function Start-Player {
    Set-UiMap $map
    Remove-Item $log -ErrorAction SilentlyContinue
    $arguments = @('--project', "`"$project`"", '--user-dir', "`"$user`"", '--game-log', "`"$log`"", '--ui-map', "`"$map`"", '--capture-dir', "`"$captures`"", '--no-dialogs')
    return Start-Editor -Executable $Player -Arguments $arguments -WorkingDirectory $Work -Log (Join-Path $Output 'player')
}
function Wait-Exit { param([int]$Seconds = 15)
    if (-not $script:process.WaitForExit($Seconds * 1000)) { return $null }
    return $script:process.ExitCode
}

Wait-ForIdleDesktop
$script:process = Start-Player
try {
    # ---- The start screen ----
    [void](Wait-Screen 'start' 10)
    Start-Sleep -Seconds 1
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s3_01_start_screen.jpg')
    Check 'The player opens on its start screen, the game waiting behind it' ($state.screen -eq 'start' -and $state.tick -eq '0' -and $state.phase -eq 'ready' -and $state.window -eq '1600x900' -and $state.captured -eq '0') "screen $($state.screen), tick $($state.tick), phase $($state.phase), window $($state.window)"

    # ---- Play: walk, shoot a target ----
    Click-Widget 'Start.Play'
    $playing = Wait-Screen 'playing'
    Start-Sleep -Milliseconds 400
    $state = Get-State
    Check 'Play starts the game and takes the mouse' ($playing -and $state.phase -eq 'playing' -and $state.captured -eq '1' -and $state.scripts -eq '2') "screen $($state.screen), phase $($state.phase), captured $($state.captured), scripts $($state.scripts)"
    $start = To-Vector $state.eye
    Hold-Key @('W') 900
    $walked = Distance (To-Vector (Get-State).eye) $start
    Check 'W walks the player forward' ($walked -gt 1) ('{0:n2} m' -f $walked)
    # Through the glass barrier, as the shooter's runs go, to the first static target.
    Walk-To 0 8
    Aim-At @(0, 1.6, 3)
    Shoot 3
    Start-Sleep -Milliseconds 300
    Walk-To 0 0.5
    $destroyed = Destroy-Target 'Static_Target_1'
    Start-Sleep -Milliseconds 300
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s3_02_playing.jpg')
    Check 'A shot target falls and scores' ($destroyed -and [int]$state.score -gt 0 -and $state.targets -eq '11') "destroyed $destroyed, score $($state.score), targets $($state.targets)"

    # ---- Esc pauses; Resume ----
    Press-Key 'Esc'
    $paused = Wait-Screen 'paused'
    $a = Get-State; Start-Sleep -Seconds 1; $b = Get-State
    Save-Capture (Join-Path $Output 'm7_s3_03_paused.jpg')
    Check 'Esc pauses: the menu shows, the mouse is free, the world stops' ($paused -and $b.captured -eq '0' -and $b.state -eq 'paused' -and $a.tick -eq $b.tick -and $b.phase -eq 'paused') "screen $($b.screen), captured $($b.captured), tick $($a.tick) then $($b.tick)"
    Click-Widget 'Paused.Resume'
    $resumed = Wait-Screen 'playing'
    Start-Sleep -Milliseconds 300
    $a = Get-State; Start-Sleep -Milliseconds 500; $b = Get-State
    Check 'Resume plays on, with the mouse taken again' ($resumed -and $b.captured -eq '1' -and [int]$b.tick -gt [int]$a.tick -and $b.score -eq $state.score) "captured $($b.captured), tick $($a.tick) to $($b.tick), score $($b.score)"

    # ---- Settings, from the pause menu ----
    Press-Key 'Esc'
    [void](Wait-Screen 'paused')
    Click-Widget 'Paused.Settings'
    $shown = Wait-Screen 'settings'
    Start-Sleep -Milliseconds 300
    Save-Capture (Join-Path $Output 'm7_s3_04_settings.jpg')
    Click-Widget 'Settings.Resolution'
    Start-Sleep -Milliseconds 300
    Click-Widget 'Settings.Resolution.1280x720'
    $resized = Wait-For { (Get-State).window -eq '1280x720' } 5
    Start-Sleep -Milliseconds 400
    Click-Widget 'Settings.InvertY'
    Start-Sleep -Milliseconds 300
    Key-Down 'Ctrl'
    try { Click-Widget 'Settings.Sensitivity' } finally { Key-Up 'Ctrl' }
    Start-Sleep -Milliseconds 200
    Type-Text '0.5'
    Press-Key 'Enter'
    Start-Sleep -Milliseconds 300
    $state = Get-State
    Check 'Settings: 1280x720, invert Y, and sensitivity 0.5 take effect at once' ($shown -and $resized -and $state.window -eq '1280x720' -and $state.invert_y -eq '1' -and [Math]::Abs([double]$state.sensitivity - 0.5) -lt 1e-6) "window $($state.window), invert_y $($state.invert_y), sensitivity $($state.sensitivity)"
    Click-Widget 'Settings.VSync'
    $off = Wait-For { (Get-State).vsync -eq '0' } 3
    Click-Widget 'Settings.VSync'
    $on = Wait-For { (Get-State).vsync -eq '1' } 3
    Check 'Vsync turns off and on' ($off -and $on) "off $off, on $on"
    Click-Widget 'Settings.Fullscreen'
    $full = Wait-For { $s = Get-State; $s.fullscreen -eq '1' -and $s.window -ne '1280x720' } 5
    Start-Sleep -Milliseconds 600
    $fullState = Get-State
    # F12 again should the first press be lost while the window settles in fullscreen; the first capture is the one checked.
    $frameFile = Join-Path $captures 'capture-1.ppm'
    for ($press = 0; $press -lt 3 -and -not (Test-Path $frameFile); $press++) {
        Press-Key 'F12'
        [void](Wait-For { Test-Path $frameFile } 3)
    }
    $captured = Wait-For { (Test-Path $frameFile) -and ((Get-Item $frameFile).Length -gt 1000000) } 6
    Start-Sleep -Milliseconds 500
    $drawn = if ($captured) { [Ppm]::Drawn($frameFile, 1280, 720) } else { @(0, 0, 0, 0) }
    if ($captured) { [Ppm]::ToJpeg($frameFile, (Join-Path $Output 'm7_s3_05_fullscreen.jpg'), 1920) }
    $screen = "$($drawn[0])x$($drawn[1])"
    Check 'Fullscreen draws the whole screen, as the GPU shows' ($captured -and $screen -eq $fullState.window -and $drawn[3] -gt 0.9) ('{0} frame, {1:p0} of it drawn, {2:p0} outside the old window''s corner' -f $screen, $drawn[2], $drawn[3])
    Click-Widget 'Settings.Fullscreen'
    $windowed = Wait-For { $s = Get-State; $s.fullscreen -eq '0' -and $s.window -eq '1280x720' } 5
    Start-Sleep -Milliseconds 600
    Check 'Fullscreen fills the screen at its own resolution, and back to the window' ($full -and $windowed) "fullscreen $($fullState.window), then $((Get-State).window)"
    $ini = Get-Content -Raw (Join-Path $user 'settings.ini')
    Check 'settings.ini holds the choices' ($ini -match 'width = 1280' -and $ini -match 'height = 720' -and $ini -match 'fullscreen = 0' -and $ini -match 'vsync = 1' -and $ini -match 'mouse_sensitivity = 0.5' -and $ini -match 'invert_y = 1') (($ini -split "`n" | Where-Object { $_ -match '=' }) -join '; ').Trim()
    Click-Widget 'Settings.Back'
    $back = Wait-Screen 'paused'
    Check 'Back returns to the pause menu' $back "screen $((Get-State).screen)"

    # ---- The mouse, as the settings say: half as fast, up and down swapped ----
    Click-Widget 'Paused.Resume'
    [void](Wait-Screen 'playing')
    Start-Sleep -Milliseconds 400
    $before = Get-Look
    Move-Relative 200 0 400
    Start-Sleep -Milliseconds 200
    $across = Get-Look
    Move-Relative 0 100 300
    Start-Sleep -Milliseconds 200
    $down = Get-Look
    $yaw = Turn-Difference $across[0] $before[0]
    $pitch = $down[1] - $across[1]
    Check 'The mouse turns half as far, and moving it down looks up' ([Math]::Abs($yaw - (-0.22)) -lt 0.03 -and [Math]::Abs($pitch - 0.11) -lt 0.02) ('200 counts across turn {0:n3} rad (0.22 expected); 100 counts down tilt {1:n3} rad (+0.11 expected)' -f $yaw, $pitch)

    # ---- Restart, the start screen, Quit ----
    Press-Key 'Esc'
    [void](Wait-Screen 'paused')
    Click-Widget 'Paused.Restart'
    $restarted = Wait-For { $s = Get-State; $s.screen -eq 'playing' -and $s.runs -eq '2' } 5
    Start-Sleep -Milliseconds 300
    $state = Get-State
    Check 'Restart starts a fresh game' ($restarted -and $state.score -eq '0' -and $state.targets -eq '12' -and $state.phase -eq 'playing' -and $state.captured -eq '1') "runs $($state.runs), score $($state.score), targets $($state.targets)"
    Press-Key 'Esc'
    [void](Wait-Screen 'paused')
    Click-Widget 'Paused.StartScreen'
    $backAtStart = Wait-For { $s = Get-State; $s.screen -eq 'start' -and $s.runs -eq '3' } 5
    $state = Get-State
    Check 'Start screen goes back, with a fresh game waiting' ($backAtStart -and $state.tick -eq '0' -and $state.phase -eq 'ready' -and $state.captured -eq '0') "screen $($state.screen), runs $($state.runs), tick $($state.tick)"
    Click-Widget 'Start.Quit'
    $exit = Wait-Exit
    Check 'Quit ends the program cleanly' ($exit -eq 0) "exit code $exit"

    # ---- Started again: the settings were kept ----
    Wait-ForIdleDesktop 10
    $script:process = Start-Player
    [void](Wait-Screen 'start' 10)
    Start-Sleep -Milliseconds 800
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s3_06_started_again.jpg')
    Check 'Started again, it opens with the settings it was left with' ($state.window -eq '1280x720' -and $state.invert_y -eq '1' -and [Math]::Abs([double]$state.sensitivity - 0.5) -lt 1e-6 -and $state.vsync -eq '1' -and $state.fullscreen -eq '0') "window $($state.window), invert_y $($state.invert_y), sensitivity $($state.sensitivity), vsync $($state.vsync)"
    Click-Widget 'Start.Quit'
    $exit = Wait-Exit
    $logs = Get-ChildItem (Join-Path $user 'Logs') -Filter '*.log'
    $text = ($logs | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
    $runs = ([regex]::Matches($text, 'start  Physics Shooter 1\.0')).Count
    $ended = ([regex]::Matches($text, 'The game ended normally')).Count
    Check 'The log has both runs, the settings changes, and no error' ($exit -eq 0 -and $logs.Count -eq 1 -and $runs -eq 2 -and $ended -eq 2 -and $text -match 'Settings changed: 1280x720' -and $text -notmatch ' error ') "exit $exit, $($logs.Count) log file, $runs runs, $ended ended normally"
} catch {
    Write-Host "STOPPED: $_"
    $code = 2
} finally {
    Kill-Editor
}
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$summary = "$($results.Count - $failed) of $($results.Count) passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
$results | Set-Content (Join-Path $Output 'real_input_results.txt')
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
