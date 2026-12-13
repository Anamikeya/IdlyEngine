<#
.SYNOPSIS
  Milestone 10 with real mouse and keyboard input: Edit > Allow MCP Control, engine_mcp attached ("MCP connected" at
  the right of the menu bar), and the Third Person template's camera orbited with the mouse in Play.

.DESCRIPTION
  Copies the Third Person template's project into a folder of its own in the temp folder and opens the Release editor
  on it, with a settings folder of its own and its MCP discovery file (--mcp-dir) in that folder too, so nothing of the
  user's is read or changed. It chooses Edit > Allow MCP Control from the menu, starts engine_mcp.exe against the
  project (--discovery-dir the same folder) and sends initialize and editor_status, as Claude Code would; "MCP
  connected" then shows at the right of the menu bar. It presses Play, turns the third-person camera around the
  character with the mouse, stops, lets the relay go, and closes the editor without saving. Each check reads the
  editor's --game-log, the relay's answers or the files. Keep hands off the mouse. A stopped run exits with code 2 and
  proves nothing.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone10.ps1 -Editor build-m8-windows-msvc-release\bin\engine_editor.exe -Output real-input-run
#>
param([string]$Editor = 'build-m8-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m10-realinput")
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
function Send-Rpc { param([string]$Line, [switch]$Notification, [int]$Seconds = 25)
    Add-Content -LiteralPath $relayLog -Value ("--> " + $Line)
    # Bytes on the pipe itself, UTF-8 without a byte order mark.
    $bytes = (New-Object Text.UTF8Encoding $false).GetBytes($Line + "`n")
    $relay.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
    $relay.StandardInput.BaseStream.Flush()
    if ($Notification) { return $null }
    $read = $relay.StandardOutput.ReadLineAsync()
    if (-not $read.Wait($Seconds * 1000)) { throw "engine_mcp gave no answer in $Seconds s to: $Line" }
    $answer = $read.Result
    if ($null -eq $answer) { throw 'engine_mcp closed its output' }
    Add-Content -LiteralPath $relayLog -Value ("<-- " + $answer)
    return ($answer | ConvertFrom-Json)
}
$script:rpcId = 1
function Call-Tool { param([string]$Name, [string]$Arguments = '{}')
    $script:rpcId++
    $answer = Send-Rpc ('{"jsonrpc":"2.0","id":' + $script:rpcId + ',"method":"tools/call","params":{"name":"' + $Name + '","arguments":' + $Arguments + '}}')
    if ($answer.error) { throw "$Name answered an error: $($answer.error.message)" }
    return $answer.result
}
# Where an entity is in the world, by its name, as entity_get gives it.
function Get-WorldPosition { param([string]$Name)
    $result = Call-Tool 'entity_get' ('{"name":"' + $Name + '"}')
    if ($result.isError) { throw "entity_get $Name failed: $($result.content[0].text)" }
    $p = ($result.content[0].text | ConvertFrom-Json).world.position
    return @([double]$p[0], [double]$p[1], [double]$p[2])
}
# The camera's direction around the character, in degrees about +Y.
function Get-OrbitAngle { param([double[]]$Camera, [double[]]$Player)
    return [Math]::Atan2($Camera[0] - $Player[0], $Camera[2] - $Player[2]) * 180 / [Math]::PI
}
# How much two captures differ inside a control's rectangle (client pixels): the mean difference of a grid of pixels, 0 to 255.
function Get-ImageDifference { param([string]$A, [string]$B, $Rect)
    $first = New-Object System.Drawing.Bitmap $A; $second = New-Object System.Drawing.Bitmap $B
    try {
        $sum = 0.0; $n = 0
        $x0 = [Math]::Max(0, [int]$Rect.X0); $y0 = [Math]::Max(0, [int]$Rect.Y0)
        $w = [Math]::Min([Math]::Min($first.Width, $second.Width), [int]$Rect.X1) - $x0; $h = [Math]::Min([Math]::Min($first.Height, $second.Height), [int]$Rect.Y1) - $y0
        for ($y = 0; $y -lt 48; $y++) {
            for ($x = 0; $x -lt 64; $x++) {
                $px = $x0 + [int](($x + 0.5) * $w / 64); $py = $y0 + [int](($y + 0.5) * $h / 48)
                $c1 = $first.GetPixel($px, $py); $c2 = $second.GetPixel($px, $py)
                $sum += ([Math]::Abs($c1.R - $c2.R) + [Math]::Abs($c1.G - $c2.G) + [Math]::Abs($c1.B - $c2.B)) / 3.0; $n++
            }
        }
        return $sum / $n
    } finally { $first.Dispose(); $second.Dispose() }
}

$templateBefore = Get-Hashes $template
Copy-Item -Recurse -LiteralPath $template -Destination $project
$scene = Join-Path $project 'Scenes\level.scene'
$sceneBefore = (Get-FileHash -LiteralPath $scene).Hash
$defaultBefore = Get-DiscoveryFiles $defaultDiscovery
Set-Content -LiteralPath $relayLog -Value '' -Encoding ascii
Set-UiMap $map
Wait-ForIdleDesktop
$process = Start-Editor -Executable $Editor -Arguments @('--project', "`"$project`"", '--scene', "`"$scene`"", '--game-log', "`"$editorLog`"", '--config-dir', "`"$config`"", '--ui-map', "`"$map`"", '--mcp-dir', "`"$discovery`"") -WorkingDirectory $Work -Log (Join-Path $Output 'editor')
$ownFile = "$($process.Id).json"
try {
    Start-Sleep -Seconds 3
    $state = Get-State
    $before = Get-DiscoveryFiles $discovery
    Check 'The Third Person project opens on its level, with MCP control off' ($state.state -eq 'editing' -and [int]$state.entities -gt 20 -and $state.dirty -eq '0' -and $before.Count -eq 0 -and -not (Test-Widget 'Menu.McpConnected')) "$($state.entities) entities, dirty $($state.dirty), discovery files $($before.Count)"

    # ---- Edit > Allow MCP Control, from the menu ----
    Click-Widget 'Menu.Edit'
    Start-Sleep -Milliseconds 400
    Move-ToWidget 'Item.Edit.AllowMcp'
    Start-Sleep -Milliseconds 300
    Save-Capture (Join-Path $Output 'm10_01_edit_menu.png')
    Click-Widget 'Item.Edit.AllowMcp'
    $on = Wait-For { (Get-DiscoveryFiles $discovery) -contains $ownFile } 6
    $endpoint = if ($on) { Get-Content -Raw -LiteralPath (Join-Path $discovery $ownFile) } else { '' }
    Check 'Edit > Allow MCP Control opens the pipe and writes the discovery file' ($on -and $endpoint -match ('GameEngine\.Editor\.' + $process.Id) -and $endpoint -match 'level\.scene') ($endpoint.Trim())

    # ---- engine_mcp attaches: initialize, then editor_status ----
    $relay = Start-Relay
    $init = Send-Rpc '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"milestone10-real-input","version":"1"}}}'
    $null = Send-Rpc '{"jsonrpc":"2.0","method":"notifications/initialized"}' -Notification
    Check 'engine_mcp answers initialize' ($null -ne $init.result -and $null -ne $init.result.serverInfo) "server $($init.result.serverInfo.name) $($init.result.serverInfo.version), protocol $($init.result.protocolVersion)"
    $status = Call-Tool 'editor_status'
    $statusText = $status.content[0].text
    $statusJson = $statusText | ConvertFrom-Json
    Check 'editor_status, through the pipe, names the open project and scene' (-not $status.isError -and $statusText -match 'level\.scene' -and $statusText -match 'Third Person' -and $statusJson.play_state -eq 'editing') ("play_state $($statusJson.play_state), " + $(if ($statusText.Length -gt 160) { $statusText.Substring(0, 160) + '...' } else { $statusText }))
    $shown = Wait-For { Test-Widget 'Menu.McpConnected' } 6
    Start-Sleep -Milliseconds 300
    $badge = if ($shown) { Get-Widget 'Menu.McpConnected' } else { $null }
    $size = Get-WindowSize
    Save-Capture (Join-Path $Output 'm10_02_mcp_connected.png')
    Check '"MCP connected" shows at the right of the menu bar' ($shown -and $badge.X1 -gt 0.9 * $size[0] -and $badge.Y1 -lt 60) $(if ($badge) { 'at x {0:n0}-{1:n0}, y {2:n0}-{3:n0} of a {4} x {5} window' -f $badge.X0, $badge.X1, $badge.Y0, $badge.Y1, $size[0], $size[1] } else { 'not shown' })

    # ---- Play, and the camera orbits with the mouse ----
    $clicks = 0
    do { Click-Widget 'Play.Play'; $clicks++; Start-Sleep -Seconds 2; $state = Get-State } while ($state.state -ne 'playing' -and $clicks -lt 3)
    if ($state.captured -ne '1') { Click-Widget 'Panel.3D Viewport' 0.92 0.85; Start-Sleep -Milliseconds 500; $state = Get-State }
    Check 'Play starts the game, and the game takes the mouse' ($state.state -eq 'playing' -and $state.captured -eq '1' -and [int]$state.tick -gt 30) "state $($state.state), captured $($state.captured), tick $($state.tick), view_camera $($state.view_camera)"
    Start-Sleep -Milliseconds 800
    $playerBefore = Get-WorldPosition 'Player'
    $cameraBefore = Get-WorldPosition 'Camera'
    $angleBefore = Get-OrbitAngle $cameraBefore $playerBefore
    $beforeCapture = Join-Path $Output 'm10_03_orbit_before.png'
    Save-Capture $beforeCapture
    # A second picture with no input between: how much the view changes by itself (animation, sky), to compare with.
    Wait-Untouched 0.5
    $stillCapture = Join-Path $Output 'm10_03b_orbit_before_still.png'
    Save-Capture $stillCapture
    # About four seconds of mouse: a long turn right, a little up and down, a turn back left part of the way.
    Move-Relative 700 0 1600
    Move-Relative 0 -120 500
    Move-Relative 0 200 600
    Move-Relative -250 -80 900
    Wait-Untouched 0.6
    $playerAfter = Get-WorldPosition 'Player'
    $cameraAfter = Get-WorldPosition 'Camera'
    $angleAfter = Get-OrbitAngle $cameraAfter $playerAfter
    $afterCapture = Join-Path $Output 'm10_04_orbit_after.png'
    Save-Capture $afterCapture
    $turn = $angleAfter - $angleBefore
    while ($turn -gt 180) { $turn -= 360 }; while ($turn -lt -180) { $turn += 360 }
    $distanceBefore = [Math]::Sqrt([Math]::Pow($cameraBefore[0] - $playerBefore[0], 2) + [Math]::Pow($cameraBefore[2] - $playerBefore[2], 2))
    $distanceAfter = [Math]::Sqrt([Math]::Pow($cameraAfter[0] - $playerAfter[0], 2) + [Math]::Pow($cameraAfter[2] - $playerAfter[2], 2))
    $moved = [Math]::Sqrt([Math]::Pow($playerAfter[0] - $playerBefore[0], 2) + [Math]::Pow($playerAfter[2] - $playerBefore[2], 2))
    Check 'The mouse orbits the camera around the character, which stays put' ([Math]::Abs($turn) -gt 20 -and $moved -lt 0.25 -and [Math]::Abs($distanceAfter - $distanceBefore) -lt 1.5) ('turned {0:n1} deg around it (from {1:n1} to {2:n1}); horizontal distance {3:n2} then {4:n2} m; character moved {5:n3} m' -f $turn, $angleBefore, $angleAfter, $distanceBefore, $distanceAfter, $moved)
    $view = Get-Widget 'Panel.3D Viewport'
    $difference = Get-ImageDifference $beforeCapture $afterCapture $view
    $noise = Get-ImageDifference $beforeCapture $stillCapture $view
    Check 'The viewport on screen changed with the orbit, far more than it does by itself' ($difference -gt 1 -and $difference -gt 4 * $noise) ('mean pixel difference {0:n2} of 255 inside the 3D Viewport panel; {1:n2} between two pictures with no input' -f $difference, $noise)

    # ---- Stop ----
    Press-Key 'Esc'
    Start-Sleep -Milliseconds 400
    $stopped = Wait-For { (Get-State).state -eq 'editing' } 3
    if (-not $stopped) { Press-Key 'Esc'; $stopped = Wait-For { (Get-State).state -eq 'editing' } 6 }
    if (-not $stopped) { Click-Widget 'Play.Stop'; $stopped = Wait-For { (Get-State).state -eq 'editing' } 6 }
    Start-Sleep -Milliseconds 500
    $state = Get-State
    Save-Capture (Join-Path $Output 'm10_05_stopped.png')
    Check 'Stop goes back to the unchanged scene, the client still attached' ($stopped -and $state.dirty -eq '0' -and (Test-Widget 'Menu.McpConnected')) "back to editing $stopped, dirty $($state.dirty)"

    # ---- The relay lets go; the editor closes without saving ----
    $relay.StandardInput.BaseStream.Close()
    $relayExited = $relay.WaitForExit(10000)
    $gone = Wait-For { -not (Test-Widget 'Menu.McpConnected') } 6
    Check 'When engine_mcp ends, "MCP connected" goes' ($relayExited -and $gone) "relay exited $relayExited (code $(if ($relayExited) { $relay.ExitCode } else { '-' })), badge gone $gone"
    $exit = Stop-Editor
    $left = Get-DiscoveryFiles $discovery
    $sceneAfter = (Get-FileHash -LiteralPath $scene).Hash
    Check 'The editor closes with no prompt, removes its discovery file, and the scene file is as it was' ($exit -eq 0 -and $left.Count -eq 0 -and $sceneAfter -eq $sceneBefore) "exit $exit, discovery files left $($left.Count), scene unchanged $($sceneAfter -eq $sceneBefore)"
} catch {
    Write-Host "STOPPED: $_"
    try { Save-Capture (Join-Path $Output 'm10_stopped.png') } catch { }
    $code = 2
} finally {
    if ($relay -and -not $relay.HasExited) { try { $relay.StandardInput.BaseStream.Close() } catch { }; if (-not $relay.WaitForExit(5000)) { $relay.Kill() } }
    if ($relay -and $script:relayErrors -and $script:relayErrors.Wait(3000)) { Set-Content -LiteralPath (Join-Path $Output 'relay.err.txt') -Value $script:relayErrors.Result -Encoding ascii }
    Kill-Editor
    Copy-Item $editorLog (Join-Path $Output 'editor_game.log') -ErrorAction SilentlyContinue
}
# An editor that was killed leaves its file behind: none of this run's may stay, here or in the user's own folder.
if (Test-Path (Join-Path $discovery $ownFile)) { Remove-Item -LiteralPath (Join-Path $discovery $ownFile) }
$defaultAfter = Get-DiscoveryFiles $defaultDiscovery
$templateAfter = Get-Hashes $template
$same = $templateBefore.Count -eq $templateAfter.Count -and @($templateBefore.Keys | Where-Object { $templateBefore[$_] -ne $templateAfter[$_] }).Count -eq 0
Check 'The template is unchanged, and the user''s own MCP discovery folder got no file' ($same -and -not ($defaultAfter -contains $ownFile) -and $defaultAfter.Count -le $defaultBefore.Count) "$($templateAfter.Count) template files compared; default folder $($defaultBefore.Count) files before, $($defaultAfter.Count) after"
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$summary = "$($results.Count - $failed) of $($results.Count) passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
$results | Set-Content (Join-Path $Output 'real_input_results.txt')
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
