param([string]$Exe, [string]$WorkDir, [string]$OutFile, [string[]]$TestArgs)
# Starts $Exe (no window) and, until it exits, samples the UDP endpoints it owns from the IPv4 and IPv6 tables
# (GetExtendedUdpTable, about a millisecond per sample). Prints each distinct local address:port.
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Net;
using System.Runtime.InteropServices;
public static class UdpWatch {
    [DllImport("iphlpapi.dll")]
    static extern uint GetExtendedUdpTable(IntPtr table, ref int size, bool order, int af, int tableClass, uint reserved);
    public static List<string> Sample(int pid) {
        var result = new List<string>();
        foreach (int af in new[] { 2, 23 }) {
            int size = 0;
            GetExtendedUdpTable(IntPtr.Zero, ref size, false, af, 1, 0);
            IntPtr buf = Marshal.AllocHGlobal(size);
            try {
                if (GetExtendedUdpTable(buf, ref size, false, af, 1, 0) != 0) continue;
                int n = Marshal.ReadInt32(buf);
                int rowSize = af == 2 ? 12 : 28;
                for (int i = 0; i < n; ++i) {
                    IntPtr row = buf + 4 + i * rowSize;
                    if (af == 2) {
                        int owner = Marshal.ReadInt32(row + 8);
                        if (owner != pid) continue;
                        var ip = new IPAddress((long)(uint)Marshal.ReadInt32(row));
                        int port = (Marshal.ReadByte(row + 4) << 8) | Marshal.ReadByte(row + 5);
                        result.Add(ip + ":" + port);
                    } else {
                        int owner = Marshal.ReadInt32(row + 24);
                        if (owner != pid) continue;
                        byte[] a = new byte[16];
                        Marshal.Copy(row, a, 0, 16);
                        int port = (Marshal.ReadByte(row + 20) << 8) | Marshal.ReadByte(row + 21);
                        result.Add("[" + new IPAddress(a) + "]:" + port);
                    }
                }
            } finally { Marshal.FreeHGlobal(buf); }
        }
        return result;
    }
}
'@
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Exe
$psi.WorkingDirectory = $WorkDir
$psi.Arguments = ($TestArgs -join ' ')
$psi.UseShellExecute = $false
$psi.CreateNoWindow = $true
$psi.RedirectStandardOutput = $true
$p = [System.Diagnostics.Process]::Start($psi)
$seen = New-Object 'System.Collections.Generic.HashSet[string]'
$samples = 0
while (-not $p.HasExited) {
    foreach ($e in [UdpWatch]::Sample($p.Id)) { [void]$seen.Add($e) }
    $samples++
}
$out = $p.StandardOutput.ReadToEnd()
$p.WaitForExit()
$lines = @("program: $Exe $($TestArgs -join ' ')", "exit code: $($p.ExitCode)", "samples: $samples", "UDP endpoints owned by the process:")
$lines += ($seen | Sort-Object | ForEach-Object { "  $_" })
$lines += "output:"
$lines += $out.TrimEnd()
$lines -join "`n" | Out-File -FilePath $OutFile -Encoding utf8
$lines -join "`n"
