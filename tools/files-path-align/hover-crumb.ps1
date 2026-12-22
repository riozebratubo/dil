# Moves the mouse over the Files window's first crumb (window-relative physical
# px), captures the window so the crumb's hover chip shows, then moves away.
param([int]$X = 196, [int]$Y = 62, [string]$Out = "$PSScriptRoot\hover.png")
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Hov {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
}
'@
[void][Hov]::SetProcessDpiAwarenessContext([IntPtr](-4))
$p = Get-Process -Name files | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
$r = New-Object Hov+RECT
[void][Hov]::GetWindowRect($p.MainWindowHandle, [ref]$r)
[void][Hov]::SetCursorPos($r.L + $X + 3, $r.T + $Y)
Start-Sleep -Milliseconds 150
[void][Hov]::SetCursorPos($r.L + $X, $r.T + $Y)
Start-Sleep -Milliseconds 500
& "$PSScriptRoot\..\window-shot.ps1" -Process files -Out $Out
[void][Hov]::SetCursorPos($r.L + 700, $r.T + 400)
