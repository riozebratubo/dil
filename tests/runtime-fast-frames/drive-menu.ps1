<#
.SYNOPSIS
    2026-10-20: an app on Windows, "a menu left open", with REAL mouse
    input. Starts the app (DIL_FRAMES=-Frames, --log), clicks once at -At
    (client px; the toolbar's hamburger by default), then samples the
    process's CPU for -Seconds with the menu open, saves a screen capture,
    presses Escape and closes the app. Clicks only when the app is in front.

.EXAMPLE
    powershell -File tests\runtime-fast-frames\drive-menu.ps1 -Exe an app's files
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    # From the client area's top-RIGHT corner: the toolbar's hamburger sits
    # 79 px in from the right edge (the page arrow, at 25 px, switches pages).
    [int[]]$At = @(79, 24),
    [int]$Seconds = 15,
    # First a click here (client px from the top-left), e.g. a profile row to
    # open it in the editor; empty for none.
    [int[]]$PreAt = @(),
    # Click the menu button this many times, -Gap ms apart, and measure the CPU
    # over those clicks instead of over -Seconds with the menu left open.
    [int]$Repeat = 0,
    [int]$Gap = 200,
    # Seconds after launch before any click: time for a person to set the
    # screen up (open a profile).
    [int]$StartWait = 6,
    [string]$Frames = '1',
    [string]$Shot = '',
    [switch]$NoClick,
    [string]$Label = ''
)
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public class DM {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    public struct POINT { public int x, y; }
    public struct RECT { public int l, t, r, b; }
}
"@
[void][DM]::SetThreadDpiAwarenessContext([IntPtr](-4))
$exePath = (Resolve-Path $Exe).Path
$env:DIL_FRAMES = $Frames
$p = Start-Process $exePath -ArgumentList '--log' -PassThru -WorkingDirectory (Split-Path $exePath)
Remove-Item Env:DIL_FRAMES -ErrorAction SilentlyContinue
try {
    Start-Sleep $StartWait
    $p.Refresh()
    $h = $p.MainWindowHandle
    for ($t = 0; $t -lt 10 -and [DM]::GetForegroundWindow() -ne $h; $t++) {
        [DM]::keybd_event(0x12, 0, 0, [IntPtr]::Zero); [DM]::keybd_event(0x12, 0, 2, [IntPtr]::Zero)
        [void][DM]::SetForegroundWindow($h); Start-Sleep -Milliseconds 300
    }
    if ([DM]::GetForegroundWindow() -ne $h) { throw 'the app would not come to the front; no click sent' }
    $o = New-Object DM+POINT; [void][DM]::ClientToScreen($h, [ref]$o)
    if ($PreAt.Count -eq 2) {
        [void][DM]::SetCursorPos($o.x + $PreAt[0], $o.y + $PreAt[1]); Start-Sleep -Milliseconds 200
        [DM]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
        [DM]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
        Start-Sleep 2
    }
    if ($Repeat -gt 0) {
        $cr = New-Object DM+RECT; [void][DM]::GetClientRect($h, [ref]$cr)
        $p.Refresh(); $t0 = $p.TotalProcessorTime; $sw = [Diagnostics.Stopwatch]::StartNew()
        for ($i = 0; $i -lt $Repeat; $i++) {
            if ([DM]::GetForegroundWindow() -ne $h -and $i -eq 0) { throw 'the app is not in front; no click sent' }
            [void][DM]::SetCursorPos($o.x + $cr.r - $At[0], $o.y + $At[1])
            [DM]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 40
            [DM]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
            Start-Sleep -Milliseconds ($Gap - 40)
            if ($Shot -and $i -eq 5) {
                $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
                $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
                $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
                $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
            }
        }
        $p.Refresh(); $sec = ($p.TotalProcessorTime - $t0).TotalSeconds; $el = $sw.Elapsed.TotalSeconds
        $cores = (Get-CimInstance Win32_Processor | Measure-Object NumberOfLogicalProcessors -Sum).Sum
        $name = if ($Label) { $Label } else { $Exe }
        "{0}: {1} clicks over {2:N1} s: {3:N1}% of a core ({4:N2}% of {5})" -f $name, $Repeat, $el, ($sec / $el * 100), ($sec / $el * 100 / $cores), $cores
        [DM]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero); [DM]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
        return
    }
    if (-not $NoClick) {
        $cr = New-Object DM+RECT; [void][DM]::GetClientRect($h, [ref]$cr)
        [void][DM]::SetCursorPos($o.x + $cr.r - $At[0], $o.y + $At[1]); Start-Sleep -Milliseconds 200
        [DM]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
        [DM]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
        # Off the menu, so nothing is hovered while it is measured.
        Start-Sleep -Milliseconds 300
        [void][DM]::SetCursorPos($o.x + 700, $o.y + 600)
    }
    Start-Sleep 2
    if ($Shot) {
        $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
        $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
        $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
    }
    $p.Refresh(); $t0 = $p.TotalProcessorTime
    Start-Sleep $Seconds
    $p.Refresh(); $sec = ($p.TotalProcessorTime - $t0).TotalSeconds
    $cores = (Get-CimInstance Win32_Processor | Measure-Object NumberOfLogicalProcessors -Sum).Sum
    $name = if ($Label) { $Label } else { $Exe }
    "{0}: {1:N1}% of a core ({2:N2}% of {3})" -f $name, ($sec / $Seconds * 100), ($sec / $Seconds * 100 / $cores), $cores
    [DM]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero); [DM]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
}
finally {
    Start-Sleep -Milliseconds 400
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep 2 }
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
}
