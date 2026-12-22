<#
.SYNOPSIS
    Drives samples/taskbarprogress with POSTED clicks (the real mouse and
    keyboard are left alone) and captures the taskbar after each step, to see
    Dil.taskbarProgress on the app's button. 2026-11-22.

    Run with Windows PowerShell (powershell.exe), which has System.Drawing.

.PARAMETER Steps
    Separated by ';':
      click:<w>:x,y     a posted left click at client px of window <w>
                        ('main', or a window title's start)
      wait:ms
      bar:name          the taskbar (Shell_TrayWnd), as the screen shows it, to <Out>\name.png
      close:<w>
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Out,
    [Parameter(Mandatory)][string]$Steps
)
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Text; using System.Drawing; using System.Collections.Generic; using System.Runtime.InteropServices;
public class TB {
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
  public static List<IntPtr> Of(uint pid) {
    var list = new List<IntPtr>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h) && Class(h).StartsWith("Dil")) list.Add(h); return true; }, IntPtr.Zero);
    return list; }
  public static string Title(IntPtr h) { var s = new StringBuilder(256); GetWindowText(h, s, 256); return s.ToString(); }
  public static string Class(IntPtr h) { var s = new StringBuilder(256); GetClassName(h, s, 256); return s.ToString(); }
  public static IntPtr L(int x, int y) { return (IntPtr)((y << 16) | (x & 0xFFFF)); }
  public static void Bar(string path) {
    IntPtr t = FindWindow("Shell_TrayWnd", null);
    RECT r; GetWindowRect(t, out r);
    using (Bitmap b = new Bitmap(r.r - r.l, r.b - r.t)) {
      using (Graphics g = Graphics.FromImage(b)) g.CopyFromScreen(r.l, r.t, 0, 0, b.Size);
      b.Save(path, System.Drawing.Imaging.ImageFormat.Png); } }
}
"@
# Per-monitor aware, as the app is: client px and screen px are real pixels.
[TB]::SetThreadDpiAwarenessContext([IntPtr](-4)) | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null
$p = Start-Process -FilePath $Exe -PassThru
Start-Sleep -Milliseconds 1500

function Find-Win([string]$w) {
    $all = [TB]::Of([uint32]$p.Id)
    if ($w -eq 'main') { return ($all | Where-Object { [TB]::Class($_) -like 'DilApp*' } | Select-Object -First 1) }
    return ($all | Where-Object { [TB]::Title($_) -like "$w*" } | Select-Object -First 1)
}

try {
    foreach ($s in $Steps.Split(';')) {
        $parts = $s.Split(':')
        switch ($parts[0]) {
            'wait'  { Start-Sleep -Milliseconds ([int]$parts[1]) }
            'bar'   { [TB]::Bar((Join-Path (Resolve-Path $Out) ($parts[1] + '.png'))); "bar $($parts[1])" }
            'close' { $h = Find-Win $parts[1]; [TB]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
            'click' {
                $h = Find-Win $parts[1]
                if (-not $h) { "no window '$($parts[1])'"; continue }
                $xy = $parts[2].Split(',')
                $l = [TB]::L([int]$xy[0], [int]$xy[1])
                [TB]::PostMessage($h, 0x0200, [IntPtr]::Zero, $l) | Out-Null   # WM_MOUSEMOVE
                Start-Sleep -Milliseconds 60
                [TB]::PostMessage($h, 0x0201, [IntPtr]1, $l) | Out-Null        # WM_LBUTTONDOWN
                Start-Sleep -Milliseconds 60
                [TB]::PostMessage($h, 0x0202, [IntPtr]::Zero, $l) | Out-Null   # WM_LBUTTONUP
                Start-Sleep -Milliseconds 150
                "click $($parts[1]) $($parts[2])"
            }
        }
    }
}
finally {
    Start-Sleep -Milliseconds 300
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep -Milliseconds 800 }
    if (-not $p.HasExited) { $p.Kill() }
    "session ended"
}
