# Clicks the Files window's path box once (window-relative x,y in physical px),
# captures the window in edit mode, then presses Escape.
param([int]$X = 500, [int]$Y = 62, [string]$Out = "$PSScriptRoot\edit.png")
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Clk {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
}
'@
[void][Clk]::SetProcessDpiAwarenessContext([IntPtr](-4))
$p = Get-Process -Name files | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
$h = $p.MainWindowHandle
$r = New-Object Clk+RECT
[void][Clk]::GetWindowRect($h, [ref]$r)
[void][Clk]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 300
[void][Clk]::SetCursorPos($r.L + $X, $r.T + $Y)
Start-Sleep -Milliseconds 100
[Clk]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); [Clk]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 600
& "$PSScriptRoot\..\window-shot.ps1" -Process files -Out $Out
[Clk]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero); [Clk]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
