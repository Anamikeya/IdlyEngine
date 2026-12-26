<#
.SYNOPSIS
  Milestone 7 slice 4 with real mouse and keyboard input: File > Package Project, and the packaged game run from its folder.

.DESCRIPTION
  Opens a copy of the Physics Shooter in the Release editor and packages it from the File menu into a folder outside the
  repository and the build: the folder typed into the Package Project dialog, Package clicked, the package's progress
  in the task toasts. It checks the folder holds what a game needs and nothing else (the player as Physics Shooter.exe,
  the pack, the materials, the runtime DLLs and the notices, as its manifest lists them), packages again over it from the
  dialog, which remembers the folder, and sees the dialog refuse a folder with someone's file in it. Then it runs the
  packaged game from its folder, with no switch telling it where anything is: it opens its start screen, plays, and
  loads Visual Studio's runtime from beside itself. Each check reads the editor's or the game's --game-log, the files
  or the running process. Keep hands off the mouse. A stopped run exits with code 2 and proves nothing.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone7_package.ps1 -Editor build-ux-windows-msvc-release\bin\engine_editor.exe -Output real-input-run
#>
param([string]$Editor = 'build-ux-windows-msvc-release\bin\engine_editor.exe', [string]$Output = 'real-input-run', [string]$Work = "$env:TEMP\engine-m7-package")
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
$shipped = Join-Path $Work 'Shipped\Physics Shooter'
$theirs = Join-Path $Work 'theirs'
New-Item -ItemType Directory -Force $theirs | Out-Null
Set-Content -Path (Join-Path $theirs 'keep.txt') -Value 'someone else''s'
$editorLog = Join-Path $Work 'editor.log'
$gameLog = Join-Path $Work 'game.log'
$map = Join-Path $Work 'ui-map.txt'
$user = Join-Path $Work 'user'
$results = New-Object System.Collections.ArrayList
$code = 0

function Check { param([string]$Name, [bool]$Pass, [string]$Evidence)
    $line = '{0,-5}  {1}  [{2}]' -f $(if ($Pass) { 'PASS' } else { 'FAIL' }), $Name, $Evidence
    [void]$results.Add($line); Write-Host $line
}
# The latest whole line of state in a log, as a table: the editor's lines start with state=, the player's with screen=.
function Get-State { param([string]$Log = $editorLog, [string]$Start = 'state=')
    for ($i = 0; $i -lt 60; $i++) {
        try {
            $stream = [IO.File]::Open($Log, 'Open', 'Read', 'ReadWrite,Delete')
            $reader = New-Object IO.StreamReader $stream
            if ($stream.Length -gt 16000) { [void]$stream.Seek(-16000, 'End') }
            $text = $reader.ReadToEnd(); $reader.Close(); $stream.Close()
            # Both are written as text, so each line ends in CR LF, and the newest may be half written.
            $lines = $text -split "`n" | Where-Object { $_ -like "$Start*" -and $_.EndsWith("`r") }
            if ($lines) {
                $state = @{}
                foreach ($pair in (@($lines)[-1].Trim() -split ' ')) { $k, $v = $pair -split '=', 2; $state[$k] = $v }
                return $state
            }
        } catch { }
        Start-Sleep -Milliseconds 50
    }
    throw "No state in $Log"
}
function Get-GameState { return Get-State $gameLog 'screen=' }
function Wait-For { param([scriptblock]$Done, [int]$Seconds = 10)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) { if (& $Done) { return $true }; Start-Sleep -Milliseconds 50 }
    return $false
}
# Every file under a folder, by its path there, with its SHA-256.
function Get-Files { param([string]$Folder)
    $files = @{}
    Get-ChildItem -LiteralPath $Folder -Recurse -File -Force | ForEach-Object {
        $files[$_.FullName.Substring($Folder.Length + 1).Replace('\', '/')] = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower()
    }
    return $files
}
function Open-PackageDialog {
    Click-Widget 'Menu.File'
    Start-Sleep -Milliseconds 300
    Click-Widget 'Item.File.PackageProject'
    if (-not (Wait-For { (Get-State).package_dialog -eq '1' } 4)) { throw 'The Package Project dialog did not open' }
    Start-Sleep -Milliseconds 300
}

Set-UiMap $map
Wait-ForIdleDesktop
$process = Start-Editor -Executable $Editor -Arguments @('--project', "`"$project`"", '--scene', "`"$scene`"", '--game-log', "`"$editorLog`"", '--config-dir', "`"$(Join-Path $Work 'config')`"", '--ui-map', "`"$map`"") -WorkingDirectory $Work -Log (Join-Path $Output 'editor')
try {
    Start-Sleep -Seconds 3
    $state = Get-State
    Check 'The shooter opens in the editor' ([int]$state.entities -gt 80 -and $state.package -eq 'none' -and $state.packaging -eq '0') "$($state.entities) entities, package $($state.package)"

    # ---- File > Package Project, into a folder outside the repository and the build ----
    Open-PackageDialog
    Click-Widget 'Package.Folder'
    Type-Text $shipped
    $missing = Wait-For { (Get-State).package_folder -eq 'missing' } 4
    Start-Sleep -Milliseconds 300
    Save-Capture (Join-Path $Output 'm7_s4_01_dialog.jpg')
    Check 'The dialog takes the folder, and says it will be made' $missing "folder state $((Get-State).package_folder)"
    $clock = [Diagnostics.Stopwatch]::StartNew()
    Click-Widget 'Package.Package'
    $started = Wait-For { (Get-State).package -ne 'none' } 4
    $done = Wait-For { $s = Get-State; $s.packaging -eq '0' -and $s.package -ne 'packaging' } 120
    $took = $clock.Elapsed.TotalSeconds
    Start-Sleep -Milliseconds 400
    $state = Get-State
    Save-Capture (Join-Path $Output 'm7_s4_02_packaged.jpg')
    Check 'Package packages it, and says so' ($started -and $done -and $state.package -eq 'ok' -and $state.toast_errors -eq '0' -and $state.package_dialog -eq '0') ('package {0}, in {1:n1} s, toast errors {2}' -f $state.package, $took, $state.toast_errors)

    # ---- What is in the folder ----
    $files = Get-Files $shipped
    $expected = @('PACKAGE_MANIFEST.txt', 'Physics Shooter.exe', 'Physics Shooter.pak', 'THIRD_PARTY_NOTICES.txt', 'msvcp140.dll', 'msvcp140_2.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') +
        @('crowd', 'grid', 'particle_add', 'particle_transparent', 'pbr_instanced_masked', 'pbr_instanced_opaque', 'pbr_instanced_transparent', 'pbr_masked', 'pbr_opaque', 'pbr_transparent', 'selection_mask', 'selection_mask_instanced', 'selection_outline', 'ui' | ForEach-Object { "materials/$_.filamat" })
    $names = @($files.Keys | Sort-Object)
    $missingFiles = @($expected | Where-Object { -not $files.ContainsKey($_) })
    Check 'The folder holds the game and what it needs, and nothing else' ($names.Count -eq $expected.Count -and $missingFiles.Count -eq 0) "$($names.Count) files; missing: $($missingFiles -join ', ')"
    $player = (Get-FileHash -LiteralPath (Join-Path (Split-Path $Editor) 'engine_player.exe') -Algorithm SHA256).Hash.ToLower()
    $manifest = Get-Content -LiteralPath (Join-Path $shipped 'PACKAGE_MANIFEST.txt')
    $listed = @($manifest | Where-Object { $_ -like 'file *' })
    $agree = $true
    foreach ($line in $listed) {
        if ($line -notmatch '^file "(.+)" (\d+) ([0-9a-f]{64})$') { $agree = $false; continue }
        if ($files[$Matches[1]] -ne $Matches[3] -or (Get-Item -LiteralPath (Join-Path $shipped $Matches[1])).Length -ne [long]$Matches[2]) { $agree = $false }
    }
    Check 'Physics Shooter.exe is the Release player, and each file is as the manifest says' ($files['Physics Shooter.exe'] -eq $player -and $listed.Count -eq $expected.Count - 1 -and $agree -and $manifest[0] -eq 'ENGINE_PACKAGE 1' -and ($manifest -contains 'complete 1')) "$($listed.Count) files listed, all agree: $agree"
    $notices = Get-Content -Raw -LiteralPath (Join-Path $shipped 'THIRD_PARTY_NOTICES.txt')
    Check 'The notices carry the libraries in the player and the sample''s credits' ($notices -match "`nFilament: " -and $notices -match "`nLua: " -and $notices -match "`nGLFW: " -and $notices -match 'Physics Shooter 1\.0: the game''s credits, from ASSET_LICENSES\.md' -and $notices -match 'CC0 1\.0') "$($notices.Length) characters"

    # ---- Again, over the first: the dialog remembers the folder ----
    $first = $files
    $before = (Get-Item -LiteralPath (Join-Path $shipped 'PACKAGE_MANIFEST.txt')).LastWriteTimeUtc
    Open-PackageDialog
    $earlier = Wait-For { (Get-State).package_folder -eq 'earlier' } 4
    Save-Capture (Join-Path $Output 'm7_s4_03_again.jpg')
    Check 'Opened again, the dialog has the folder, and knows the package there' $earlier "folder state $((Get-State).package_folder)"
    Click-Widget 'Package.Package'
    $done = Wait-For { $s = Get-State; $s.packaging -eq '0' -and $s.package -eq 'ok' -and (Get-Item -LiteralPath (Join-Path $shipped 'PACKAGE_MANIFEST.txt')).LastWriteTimeUtc -ne $before } 120
    $second = Get-Files $shipped
    $same = $second.Count -eq $first.Count -and @($first.Keys | Where-Object { $second[$_] -ne $first[$_] }).Count -eq 0
    Check 'The second package goes over the first, with the same bytes' ($done -and $same) "done $done, same files $same"

    # ---- Someone's folder ----
    Open-PackageDialog
    Click-Widget 'Package.Folder'
    Key-Down 'Ctrl'; Press-Key 'A'; Key-Up 'Ctrl'
    Type-Text $theirs
    $refused = Wait-For { (Get-State).package_folder -eq 'refused' } 4
    Start-Sleep -Milliseconds 300
    Save-Capture (Join-Path $Output 'm7_s4_04_refused.jpg')
    Click-Widget 'Package.Package' # Disabled: nothing happens.
    Start-Sleep -Milliseconds 800
    $state = Get-State
    $left = @(Get-ChildItem -LiteralPath $theirs -Force)
    Check 'A folder with someone''s file in it is refused, and left alone' ($refused -and $state.packaging -eq '0' -and $state.package_dialog -eq '1' -and $left.Count -eq 1 -and $left[0].Name -eq 'keep.txt') "folder state $($state.package_folder), $($left.Count) file there"
    Click-Widget 'Package.Cancel'
    $closed = Wait-For { (Get-State).package_dialog -eq '0' } 3
    $exit = Stop-Editor
    Check 'The editor closes cleanly' ($closed -and $exit -eq 0) "exit code $exit"

    # ---- The packaged game, run from its folder ----
    Wait-ForIdleDesktop 10
    Set-UiMap $map
    $game = Join-Path $shipped 'Physics Shooter.exe'
    $script:gameProcess = Start-Editor -Executable $game -Arguments @('--user-dir', "`"$user`"", '--game-log', "`"$gameLog`"", '--ui-map', "`"$map`"", '--no-dialogs') -WorkingDirectory $Work -Log (Join-Path $Output 'game')
    [void](Wait-For { (Get-GameState).screen -eq 'start' } 15)
    Start-Sleep -Seconds 1
    $state = Get-GameState
    Save-Capture (Join-Path $Output 'm7_s4_05_packaged_game.jpg')
    Check 'The packaged game opens its start screen from its folder' ($state.screen -eq 'start' -and $state.tick -eq '0' -and $state.phase -eq 'ready' -and $state.window -eq '1600x900') "screen $($state.screen), phase $($state.phase), window $($state.window)"
    $modules = @($script:gameProcess.Modules | Where-Object { $_.ModuleName -match '^(vcruntime140|vcruntime140_1|msvcp140|msvcp140_2)\.dll$' })
    $beside = @($modules | Where-Object { (Split-Path $_.FileName) -eq $shipped })
    Check 'It runs on the runtime DLLs beside it' ($modules.Count -eq 4 -and $beside.Count -eq 4) (($modules | ForEach-Object { $_.FileName }) -join '; ')
    Click-Widget 'Start.Play'
    $playing = Wait-For { $s = Get-GameState; $s.screen -eq 'playing' -and [int]$s.tick -gt 30 } 6
    Save-Capture (Join-Path $Output 'm7_s4_06_packaged_playing.jpg')
    Press-Key 'Esc'
    $paused = Wait-For { (Get-GameState).screen -eq 'paused' } 4
    Check 'It plays, and pauses' ($playing -and $paused) "playing $playing, paused $paused"
    Click-Widget 'Paused.Quit'
    $quit = $script:gameProcess.WaitForExit(15000)
    $text = (Get-ChildItem (Join-Path $user 'Logs') -Filter '*.log' | ForEach-Object { Get-Content -Raw $_.FullName }) -join "`n"
    $from = [regex]::Escape("Physics Shooter 1.0, from $shipped")
    Check 'It quits cleanly, and its log says it played the pack beside it' ($quit -and $script:gameProcess.ExitCode -eq 0 -and $text -match $from -and $text -match 'Physics Shooter\.pak' -and $text -match 'The game ended normally' -and $text -notmatch ' error ') "exit $($script:gameProcess.ExitCode)"
} catch {
    Write-Host "STOPPED: $_"
    $code = 2
} finally {
    Kill-Editor
    Copy-Item $editorLog (Join-Path $Output 'editor_game.log') -ErrorAction SilentlyContinue
    Copy-Item $gameLog (Join-Path $Output 'packaged_game.log') -ErrorAction SilentlyContinue
}
$failed = @($results | Where-Object { $_ -like 'FAIL*' }).Count
$summary = "$($results.Count - $failed) of $($results.Count) passed" + $(if ($code -eq 2) { '; the run stopped early' } else { '' })
[void]$results.Add($summary)
$results | Set-Content (Join-Path $Output 'real_input_results.txt')
Write-Host $summary
if ($code -eq 0 -and $failed -gt 0) { $code = 1 }
exit $code
