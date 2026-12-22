<#
.SYNOPSIS
    fixes-1019 runtime item 10: ApplicationWindow.minimumWidth/Height and
    maximumWidth limit the real Windows window. Launches the probe app
    (app\, built with build.ps1 -Platform windows -Project ...\winlimits\app),
    reads its client size, asks for one too small and one too wide, and prints
    what Windows gave. dp here is 1/96 in times Theme.desktopScale (0.8).
#>
param(
    [string] $Exe = (Join-Path $PSScriptRoot '..\..\..\..\..\out\app-win64\blank.exe')
)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
}
'@
[void][W]::SetProcessDpiAwarenessContext([IntPtr]-4)   # PER_MONITOR_AWARE_V2

$p = Start-Process -FilePath $Exe -PassThru
try {
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 50 -and $h -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 200
        $p.Refresh()
        $h = $p.MainWindowHandle
    }
    if ($h -eq [IntPtr]::Zero) { throw 'no window' }
    Start-Sleep -Milliseconds 800
    $dpi = [W]::GetDpiForWindow($h)
    $dp  = $dpi / 96.0 * 0.8
    function client() { $r = New-Object W+RECT; [void][W]::GetClientRect($h, [ref]$r); '{0:N0} x {1:N0} dp' -f (($r.R - $r.L) / $dp), (($r.B - $r.T) / $dp) }
    "dpi $dpi; at start:      $(client)"
    [void][W]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 200, 200, 0x16)    # NOMOVE|NOZORDER|NOACTIVATE
    Start-Sleep -Milliseconds 300
    "asked 200 x 200 px:  $(client)"
    [void][W]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 4000, 900, 0x16)
    Start-Sleep -Milliseconds 300
    "asked 4000 x 900 px: $(client)"
} finally {
    Stop-Process -Id $p.Id -Force
}
