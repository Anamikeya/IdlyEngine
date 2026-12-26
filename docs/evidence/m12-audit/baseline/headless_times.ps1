param([string]$S, [string]$Bin, [string]$Out, [int[]]$Sizes = @(1000, 5000, 10000, 20000), [int[]]$TickCounts = @(1, 60, 600), [int]$Reps = 3)
$rows = @()
foreach ($n in $Sizes) {
  foreach ($ticks in $TickCounts) {
    foreach ($rep in 1..$Reps) {
      $state = Join-Path $S "state_${n}_${ticks}.json"
      $input = Join-Path $S "walk_${ticks}.txt"
      if ($ticks -gt 1) { "tick 1-${ticks}: hold MoveForward Sprint" | Out-File -Encoding ascii $input; $inarg = " --input `"$input`"" } else { $inarg = "" }
      $psi = New-Object Diagnostics.ProcessStartInfo
      $psi.FileName = Join-Path $Bin "engine_player.exe"
      $psi.Arguments = "--headless `"$S\district_$n`" --ticks $ticks$inarg --state `"$state`""
      $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardError = $true; $psi.RedirectStandardOutput = $true
      $sw = [Diagnostics.Stopwatch]::StartNew()
      $p = [Diagnostics.Process]::Start($psi)
      $errText = $p.StandardError.ReadToEnd(); $null = $p.StandardOutput.ReadToEnd()
      $p.WaitForExit()
      $sw.Stop()
      $size = if (Test-Path $state) { (Get-Item $state).Length } else { 0 }
      $rows += "{0} pieces, {1} ticks, run {2}: {3:F0} ms, exit {4}, state {5} bytes, stderr lines {6}" -f $n, $ticks, $rep, $sw.Elapsed.TotalMilliseconds, $p.ExitCode, $size, ($errText -split "`n" | Where-Object { $_.Trim() }).Count
      if ($p.ExitCode -ne 0) { $rows += "  stderr: $errText" }
    }
  }
}
$rows | Set-Content -Encoding ascii $Out
$rows
