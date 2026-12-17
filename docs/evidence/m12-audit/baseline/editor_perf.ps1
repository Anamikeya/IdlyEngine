param([string]$S, [string]$Bin, [int[]]$Sizes = @(1000, 5000, 10000, 20000), [int]$Seconds = 20)
foreach ($n in $Sizes) {
  $log = Join-Path $S "editor_perf_$n.txt"
  $cfg = Join-Path $S "cfg_$n"
  New-Item -ItemType Directory -Force $cfg | Out-Null
  $psi = New-Object Diagnostics.ProcessStartInfo
  $psi.FileName = Join-Path $Bin "engine_editor.exe"
  $psi.WorkingDirectory = $Bin
  $psi.Arguments = "--hidden --config-dir `"$cfg`" --scene `"$S\district_$n\district.scene`" --perf-log `"$log`" --perf-run $Seconds"
  $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.RedirectStandardError = $true; $psi.RedirectStandardOutput = $true
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $p = [Diagnostics.Process]::Start($psi)
  $out = $p.StandardOutput.ReadToEndAsync(); $err = $p.StandardError.ReadToEnd()
  $p.WaitForExit()
  $sw.Stop()
  "== $n pieces: exit $($p.ExitCode), wall $([int]$sw.Elapsed.TotalMilliseconds) ms"
  "stdout: $($out.Result)"
  "stderr: $err"
}
