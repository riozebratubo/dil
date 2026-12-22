# Launch a Windows DIL app, drive it with REAL mouse input and capture the window from the screen.
# usage: live-shot.ps1 -Exe <exe> -Out <dir> -Steps "1260,30;wait:1500;shot:menu;click:1200,120;wait:1500;shot:settings"
# Coordinates are client px. Steps: click:x,y  wait:ms  shot:name  key:{ESC}
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Out,
    [string]$Steps = "shot:initial",
    [int]$Width = 1328, [int]$Height = 824
)
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public class W32 {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[void][W32]::SetProcessDPIAware()
New-Item -ItemType Directory -Force $Out | Out-Null
$p = Start-Process $Exe -PassThru -WorkingDirectory (Split-Path $Exe)
Start-Sleep 4
$h = $p.MainWindowHandle
[void][W32]::SetWindowPos($h, [IntPtr](-1), 20, 20, 0, 0, 0x0001)   # topmost, keep size
[void][W32]::SetForegroundWindow($h)
Start-Sleep 1
function Origin { $pt = New-Object W32+POINT; [void][W32]::ClientToScreen($h, [ref]$pt); $pt }
function Rect { $r = New-Object W32+RECT; [void][W32]::GetClientRect($h, [ref]$r); $r }
foreach ($s in $Steps.Split(';')) {
    $k, $v = $s.Split(':', 2)
    switch ($k) {
        'wait'  { Start-Sleep -Milliseconds ([int]$v) }
        'key'   { [System.Windows.Forms.SendKeys]::SendWait($v) }
        'click' {
            $o = Origin; $xy = $v.Split(',')
            [void][W32]::SetCursorPos($o.x + [int]$xy[0], $o.y + [int]$xy[1]); Start-Sleep -Milliseconds 150
            [W32]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 80
            [W32]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
        }
        'shot'  {
            $o = Origin; $r = Rect
            $bmp = New-Object System.Drawing.Bitmap $r.r, $r.b
            $g = [System.Drawing.Graphics]::FromImage($bmp)
            $g.CopyFromScreen($o.x, $o.y, 0, 0, $bmp.Size)
            $bmp.Save((Join-Path $Out "$v.png"), [System.Drawing.Imaging.ImageFormat]::Png)
            $g.Dispose(); $bmp.Dispose()
        }
    }
}
Stop-Process -Id $p.Id -Force
