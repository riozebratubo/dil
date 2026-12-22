<#
.SYNOPSIS
    Drives a Windows DIL app with REAL mouse and keyboard input and reports on
    every top-level window the process owns -- for the multi-window round
    (2026-09-29): Window elements and popups in windows of their own.

    Run with Windows PowerShell (powershell.exe), which has System.Drawing.

.PARAMETER Steps
    Separated by ';'. Coordinates are client px of the window named by title
    ('main' is the app's own window):
      click:<title>:x,y     left click          rclick:<title>:x,y  right click
      move:<title>:x,y      pointer there, no button
      wait:ms               type:text (SendKeys syntax)
      list:label            every window of the process: class, title, rect, owner, enabled, exstyle
      shot:name             the whole primary screen, as <Out>\name.png
      winshot:<title>:name  one window's client area
.EXAMPLE
    powershell -File tools\multiwindow\drive.ps1 -Exe out\multiwin-win64\multiwin.exe -Out tools\multiwindow\shots -Steps "list:start;shot:start"
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Out,
    [string]$Steps = "list:start;shot:start",
    [string]$Args = "--log"
)
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public class MW {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
  public static List<IntPtr> Of(uint pid) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h)) list.Add(h); return true; }, IntPtr.Zero);
    return list; }
  public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowText(h, s, 256); return s.ToString(); }
  public static string Class(IntPtr h) { var s = new StringBuilder(256); GetClassName(h, s, 256); return s.ToString(); }
}
"@
# Per-monitor v2, as the app is: real pixels everywhere.
[void][MW]::SetThreadDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force $Out | Out-Null

$exePath = (Resolve-Path $Exe).Path
$p = Start-Process $exePath -ArgumentList $Args -PassThru -WorkingDirectory (Split-Path $exePath)
Start-Sleep 3
$main = $p.MainWindowHandle
[void][MW]::SetWindowPos($main, [IntPtr]::Zero, 60, 60, 0, 0, 0x0001 -bor 0x0004)
[void][MW]::SetForegroundWindow($main)
Start-Sleep -Milliseconds 800

function Find([string]$title) {
    if ($title -eq 'main') { return $main }
    foreach ($h in [MW]::Of([uint32]$p.Id)) { if ([MW]::Title($h) -eq $title) { return $h } }
    throw "no window titled '$title'"
}
function Origin($h) { $pt = New-Object MW+POINT; [void][MW]::ClientToScreen($h, [ref]$pt); $pt }
function At($spec) {
    $t, $xy = $spec.Split(':', 2); $h = Find $t; $o = Origin $h; $c = $xy.Split(',')
    [void][MW]::SetCursorPos($o.x + [int]$c[0], $o.y + [int]$c[1]); Start-Sleep -Milliseconds 150
}
foreach ($s in $Steps.Split(';')) {
    $k, $v = $s.Split(':', 2)
    switch ($k) {
        'wait'   { Start-Sleep -Milliseconds ([int]$v) }
        'type'   { [System.Windows.Forms.SendKeys]::SendWait($v); Start-Sleep -Milliseconds 200 }
        'move'   { At $v }
        'click'  { At $v; [MW]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 80; [MW]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 300 }
        'rclick' { At $v; [MW]::mouse_event(8, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 80; [MW]::mouse_event(16, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 300 }
        'list'   {
            Write-Output "--- $v (foreground: $([MW]::Title([MW]::GetForegroundWindow())))"
            foreach ($h in [MW]::Of([uint32]$p.Id)) {
                $r = New-Object MW+RECT; [void][MW]::GetWindowRect($h, [ref]$r)
                $own = [MW]::GetWindow($h, 4)
                $ex = [MW]::GetWindowLong($h, -20)
                Write-Output ("  {0,-24} '{1}' rect {2},{3} {4}x{5} owner {6} enabled {7} ex 0x{8:x}" -f [MW]::Class($h), [MW]::Title($h), $r.l, $r.t, ($r.r - $r.l), ($r.b - $r.t), $(if ($own -eq $main) { 'main' } elseif ($own -eq [IntPtr]::Zero) { 'none' } else { [MW]::Title($own) }), [MW]::IsWindowEnabled($h), $ex)
            }
        }
        'shot'   {
            $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
            $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
            $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
            $bmp.Save((Join-Path $Out "$v.png"), [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
        }
        'winshot' {
            $t, $name = $v.Split(':', 2); $h = Find $t; $o = Origin $h
            $r = New-Object MW+RECT; [void][MW]::GetClientRect($h, [ref]$r)
            $bmp = New-Object System.Drawing.Bitmap $r.r, $r.b
            $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($o.x, $o.y, 0, 0, $bmp.Size)
            $bmp.Save((Join-Path $Out "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
        }
    }
}
Start-Sleep -Milliseconds 300
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
