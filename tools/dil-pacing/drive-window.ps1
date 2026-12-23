# Helpers to drive a window of an app under test with real input and to take
# its picture: dot-source it, then
#   $w = Get-AppWindow $process            # its main window, brought to the front
#   Save-WindowShot $w out.png             # what is on screen there
#   Send-Click $w 120 300                  # a click at client px
#   Send-Wheel $w 400 400 -Notches -3 -Times 20 -EveryMs 15   # wheel notches there
#   Send-Drag  $w 400 500 400 200 -Steps 20 -EveryMs 8        # press, move, release
# Used with DIL_FRAMES=1 and --log to see how the host paced what the input set
# off (tools\dil-pacing\host-pacing-test.ps1 reads the same log).
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class DriveWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, int data, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
[DriveWin]::SetProcessDPIAware() | Out-Null

function Get-AppWindow($process) {
    for ($i = 0; $i -lt 50 -and $process.MainWindowHandle -eq 0; ++$i) { Start-Sleep -Milliseconds 100; $process.Refresh() }
    [DriveWin]::SetForegroundWindow($process.MainWindowHandle) | Out-Null
    $process.MainWindowHandle
}
function Get-ClientOrigin($hwnd) {
    $p = New-Object DriveWin+POINT
    [DriveWin]::ClientToScreen($hwnd, [ref]$p) | Out-Null
    $p
}
function Save-WindowShot($hwnd, [string] $path) {
    $r = New-Object DriveWin+RECT
    [DriveWin]::GetClientRect($hwnd, [ref]$r) | Out-Null
    $o = Get-ClientOrigin $hwnd
    $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($o.X, $o.Y, 0, 0, $bmp.Size)
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    "$($r.R - $r.L) x $($r.B - $r.T)"
}
function Move-To($hwnd, [int] $x, [int] $y) {
    $o = Get-ClientOrigin $hwnd
    [DriveWin]::SetCursorPos($o.X + $x, $o.Y + $y) | Out-Null
}
function Send-Click($hwnd, [int] $x, [int] $y) {
    Move-To $hwnd $x $y
    Start-Sleep -Milliseconds 60
    [DriveWin]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)   # left down
    Start-Sleep -Milliseconds 60
    [DriveWin]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)   # left up
}
function Send-Wheel($hwnd, [int] $x, [int] $y, [int] $Notches = -1, [int] $Times = 1, [int] $EveryMs = 20) {
    Move-To $hwnd $x $y
    Start-Sleep -Milliseconds 60
    for ($i = 0; $i -lt $Times; ++$i) {
        [DriveWin]::mouse_event(0x0800, 0, 0, 120 * $Notches, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds $EveryMs
    }
}
function Send-Drag($hwnd, [int] $x0, [int] $y0, [int] $x1, [int] $y1, [int] $Steps = 20, [int] $EveryMs = 8) {
    Move-To $hwnd $x0 $y0
    Start-Sleep -Milliseconds 60
    [DriveWin]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
    for ($i = 1; $i -le $Steps; ++$i) {
        Move-To $hwnd ([int]($x0 + ($x1 - $x0) * $i / $Steps)) ([int]($y0 + ($y1 - $y0) * $i / $Steps))
        Start-Sleep -Milliseconds $EveryMs
    }
    [DriveWin]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
}
