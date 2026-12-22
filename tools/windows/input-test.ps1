<#
.SYNOPSIS
    W2/W5's input checks that need no real pointer and work on a locked desktop:
    messages posted straight to the window, and the window read back with
    PrintWindow. A click turns the button, F11 toggles borderless full screen,
    Esc / Back / the mouse's X1 button do not close the window (decision 15).

    Touch and pen need a real digitiser or the touch-injection API on an unlocked
    session: tools\windows\touch-test.ps1.

.EXAMPLE
    tools\windows\input-test.ps1
#>
param([string] $App = 'blank', [string] $ExePath = '')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe  = if ($ExePath) { Get-Item $ExePath } else { Get-ChildItem (Join-Path $root "out\$App-win64") -Filter '*.exe' | Select-Object -First 1 }
if (-not $exe) { throw "build $App for Windows first" }
$id = [IO.Path]::GetFileNameWithoutExtension($exe.Name)

Add-Type -ReferencedAssemblies System.Drawing, System.Windows.Forms @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
public static class In {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern uint GetWindowLong(IntPtr h, int i);
    public static IntPtr L(int x, int y) { return (IntPtr)((y << 16) | (x & 0xFFFF)); }
    public static Bitmap Print(IntPtr h, int w, int hh) {
        Bitmap b = new Bitmap(w, hh);
        using (Graphics g = Graphics.FromImage(b)) { IntPtr dc = g.GetHdc(); PrintWindow(h, dc, 2); g.ReleaseHdc(dc); }
        return b; }
    public static long Diff(Bitmap a, Bitmap b, Rectangle r) {
        long n = 0;
        for (int y = r.Top; y < r.Bottom; y += 2) for (int x = r.Left; x < r.Right; x += 2) {
            Color p = a.GetPixel(x, y), q = b.GetPixel(x, y);
            if (Math.Abs(p.R - q.R) + Math.Abs(p.G - q.G) + Math.Abs(p.B - q.B) > 40) ++n; }
        return n; }
}
'@

$logFile = Join-Path $env:LOCALAPPDATA "$id\logs\$id.log"
Remove-Item $logFile -ErrorAction SilentlyContinue
Remove-Item (Join-Path $env:LOCALAPPDATA "$id\files\dil.settings") -ErrorAction SilentlyContinue

$p = Start-Process $exe.FullName -ArgumentList '--log-input' -PassThru
for ($i = 0; $i -lt 100 -and $p.MainWindowHandle -eq 0; ++$i) { Start-Sleep -Milliseconds 100; $p.Refresh() }
$h = $p.MainWindowHandle
[void][In]::SetWindowPos($h, [IntPtr]::Zero, 100, 100, 900, 700, 0x14)
Start-Sleep -Milliseconds 900

$ok = $true
function Check($cond, $pass, $fail) { if ($cond) { "PASS  $pass" } else { "FAIL  $fail"; $script:ok = $false } }

$s = [In]::GetDpiForWindow($h) / 96.0
$wr = New-Object In+RECT; [void][In]::GetWindowRect($h, [ref]$wr)

# A click, sent the way the window's own mouse messages are (--click feeds the
# same queue): the button's label changes, so the picture does. The window is
# read with --shot, which is the app's own frame, not a screen capture.
function Shoot($extra, $path) {
    Remove-Item $path -ErrorAction SilentlyContinue
    $q = Start-Process $exe.FullName -ArgumentList (@('--shot', $path, '--shot-frames', '14') + $extra) -PassThru
    if (-not $q.WaitForExit(30000)) { $q.Kill() }
}
$tmp = Join-Path $root 'build\input-test'
New-Item -ItemType Directory -Force $tmp | Out-Null
Shoot @() (Join-Path $tmp 'before.bmp')
$img = [Drawing.Bitmap]::FromFile((Join-Path $tmp 'before.bmp'))
$cw = $img.Width; $ch = $img.Height; $img.Dispose()
$bx = [int]($cw / 2); $by = [int](($ch + 56 * $s) / 2 + 55.2 * $s)
Shoot @('--click', "$bx,$by") (Join-Path $tmp 'after.bmp')
$a = [Drawing.Bitmap]::FromFile((Join-Path $tmp 'before.bmp'))
$b = [Drawing.Bitmap]::FromFile((Join-Path $tmp 'after.bmp'))
$region = New-Object Drawing.Rectangle(($bx - [int](110 * $s)), ($by - [int](30 * $s)), [int](220 * $s), [int](60 * $s))
$d = [In]::Diff($a, $b, $region)
$a.Dispose(); $b.Dispose()
Check ($d -gt 50) "a click changed the button ($d sampled pixels)" "a click left the button as it was ($d)"

# F11: borderless full screen and back.
$screen = [Windows.Forms.Screen]::FromHandle($h).Bounds
[void][In]::PostMessage($h, 0x100, [IntPtr]0x7A, [IntPtr]0x00570001); Start-Sleep -Milliseconds 30
[void][In]::PostMessage($h, 0x101, [IntPtr]0x7A, [IntPtr]([Int64]0xC0570001 -band 0xFFFFFFFF)); Start-Sleep -Milliseconds 700
[void][In]::GetWindowRect($h, [ref]$wr)
Check ((($wr.R - $wr.L) -eq $screen.Width) -and (($wr.B - $wr.T) -eq $screen.Height)) "F11 filled the monitor ($($wr.R - $wr.L) x $($wr.B - $wr.T))" "F11 did not fill the monitor ($($wr.R - $wr.L) x $($wr.B - $wr.T) vs $($screen.Width) x $($screen.Height))"
[void][In]::PostMessage($h, 0x100, [IntPtr]0x7A, [IntPtr]0x00570001); Start-Sleep -Milliseconds 30
[void][In]::PostMessage($h, 0x101, [IntPtr]0x7A, [IntPtr]([Int64]0xC0570001 -band 0xFFFFFFFF)); Start-Sleep -Milliseconds 700
[void][In]::GetWindowRect($h, [ref]$wr)
Check ((($wr.R - $wr.L) -eq 900) -and (($wr.B - $wr.T) -eq 700)) "F11 again restored the window" "F11 again left it at $($wr.R - $wr.L) x $($wr.B - $wr.T)"

# Back never closes the window: Escape, and the mouse's X1 button.
[void][In]::PostMessage($h, 0x100, [IntPtr]0x1B, [IntPtr]0x00010001); Start-Sleep -Milliseconds 30
[void][In]::PostMessage($h, 0x101, [IntPtr]0x1B, [IntPtr]([Int64]0xC0010001 -band 0xFFFFFFFF)); Start-Sleep -Milliseconds 300
[void][In]::PostMessage($h, 0x20B, [IntPtr](1 -shl 16), [In]::L(200, 200)); Start-Sleep -Milliseconds 30
[void][In]::PostMessage($h, 0x20C, [IntPtr](1 -shl 16), [In]::L(200, 200)); Start-Sleep -Milliseconds 500
$p.Refresh()
Check (-not $p.HasExited) "Escape and X1 (Back) left the window open" "the window closed on Back"

[void]$p.CloseMainWindow(); [void]$p.WaitForExit(5000); if (-not $p.HasExited) { $p.Kill() }
$log = Get-Content $logFile -ErrorAction SilentlyContinue
Check (@($log | Select-String 'key down vk 0x1b').Count -ge 1) "the log saw Escape as a key" "the log did not see Escape"
Check (@($log | Select-String 'mouse X1 down -> Key_Back').Count -ge 1) "X1 became Key_Back" "X1 was not seen"
if (-not $ok) { exit 1 }
