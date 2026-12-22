<#
.SYNOPSIS
    W5's touch check, with no touch screen: Windows' own touch injection
    (InitializeTouchInjection / InjectTouchInput) sends real WM_POINTER touch
    messages to the app, which is what a finger does.

    Starts `blank`, taps its button with one contact (the button's label must
    change), then puts two contacts down at once and moves them apart, and checks
    the app's log (--log-input) saw each as a contact of its own.

.EXAMPLE
    tools\windows\touch-test.ps1
#>
param([string] $App = 'blank')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe  = Get-ChildItem (Join-Path $root "out\$App-win64") -Filter '*.exe' | Select-Object -First 1
if (-not $exe) { throw "build $App for Windows first" }
$id = [IO.Path]::GetFileNameWithoutExtension($exe.Name)

Add-Type -ReferencedAssemblies System.Drawing @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
public static class Touch {
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct POINTER_INFO {
        public uint pointerType, pointerId, frameId, pointerFlags; public IntPtr sourceDevice, hwndTarget;
        public POINT ptPixelLocation, ptHimetricLocation, ptPixelLocationRaw, ptHimetricLocationRaw;
        public uint dwTime, historyCount; public int InputData; public uint dwKeyStates; public ulong PerformanceCount; public int ButtonChangeType; }
    [StructLayout(LayoutKind.Sequential)] public struct POINTER_TOUCH_INFO {
        public POINTER_INFO pointerInfo; public uint touchFlags, touchMask; public RECT rcContact, rcContactRaw; public uint orientation, pressure; }
    [DllImport("user32.dll", SetLastError = true)] public static extern bool InitializeTouchInjection(uint max, uint mode);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool InjectTouchInput(uint count, [In] POINTER_TOUCH_INFO[] contacts);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    const uint NEW = 1, INRANGE = 2, INCONTACT = 4, DOWN = 0x10000, UPDATE = 0x20000, UP = 0x40000;
    public static POINTER_TOUCH_INFO Make(uint id, int x, int y, uint flags) {
        POINTER_TOUCH_INFO t = new POINTER_TOUCH_INFO();
        t.pointerInfo.pointerType = 2; t.pointerInfo.pointerId = id; t.pointerInfo.pointerFlags = flags;
        t.pointerInfo.ptPixelLocation.X = x; t.pointerInfo.ptPixelLocation.Y = y;
        t.touchFlags = 0; t.touchMask = 1 | 2 | 4; t.orientation = 90; t.pressure = 512;
        t.rcContact.L = x - 2; t.rcContact.R = x + 2; t.rcContact.T = y - 2; t.rcContact.B = y + 2;
        return t; }
    public static bool Down(uint id, int x, int y)   { return InjectTouchInput(1, new[] { Make(id, x, y, INRANGE | INCONTACT | DOWN) }); }
    public static bool Move(uint id, int x, int y)   { return InjectTouchInput(1, new[] { Make(id, x, y, INRANGE | INCONTACT | UPDATE) }); }
    public static bool Up(uint id, int x, int y)     { return InjectTouchInput(1, new[] { Make(id, x, y, UP) }); }
    public static bool Down2(int x1, int y1, int x2, int y2) {
        return InjectTouchInput(2, new[] { Make(1, x1, y1, INRANGE | INCONTACT | DOWN), Make(2, x2, y2, INRANGE | INCONTACT | DOWN) }); }
    public static bool Move2(int x1, int y1, int x2, int y2) {
        return InjectTouchInput(2, new[] { Make(1, x1, y1, INRANGE | INCONTACT | UPDATE), Make(2, x2, y2, INRANGE | INCONTACT | UPDATE) }); }
    public static bool Up2(int x1, int y1, int x2, int y2) {
        return InjectTouchInput(2, new[] { Make(1, x1, y1, UP), Make(2, x2, y2, UP) }); }
    public static Bitmap Grab(int x, int y, int w, int h) {
        Bitmap b = new Bitmap(w, h); using (Graphics g = Graphics.FromImage(b)) g.CopyFromScreen(x, y, 0, 0, new Size(w, h)); return b; }
}
'@

if (-not [Touch]::InitializeTouchInjection(4, 1)) { throw "touch injection is not available here (error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))" }

$logDir = Join-Path $env:LOCALAPPDATA "$id\logs"
Remove-Item (Join-Path $logDir "$id.log") -ErrorAction SilentlyContinue
Remove-Item (Join-Path $env:LOCALAPPDATA "$id\files\dil.settings") -ErrorAction SilentlyContinue

$p = Start-Process $exe.FullName -ArgumentList '--log-input' -PassThru
for ($i = 0; $i -lt 100 -and $p.MainWindowHandle -eq 0; ++$i) { Start-Sleep -Milliseconds 100; $p.Refresh() }
$h = $p.MainWindowHandle
[void][Touch]::SetWindowPos($h, [IntPtr]::Zero, 100, 100, 900, 700, 0x14)
[void][Touch]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 900

$dpi = [Touch]::GetDpiForWindow($h)
$s = $dpi / 96.0
$r = New-Object Touch+RECT
[void][Touch]::GetClientRect($h, [ref]$r)
$origin = New-Object Touch+POINT
[void][Touch]::ClientToScreen($h, [ref]$origin)
$cw = $r.R; $ch = $r.B

# blank: the button is centred in the content area, (56 dp header) below the greeting.
$bx = $origin.X + [int]($cw / 2)
$by = $origin.Y + [int](($ch + 56 * $s) / 2 + 55.2 * $s)
$w = [int](260 * $s); $hh = [int](60 * $s)
$before = [Touch]::Grab($bx - $w / 2, $by - $hh / 2, $w, $hh)

$d = [Touch]::Down(1, $bx, $by); $e1 = [Runtime.InteropServices.Marshal]::GetLastWin32Error(); Start-Sleep -Milliseconds 60
$u = [Touch]::Up(1, $bx, $by);   Start-Sleep -Milliseconds 700
"inject: down=$d up=$u (last error $e1) at $bx,$by; client $cw x $ch dpi $dpi"
$after = [Touch]::Grab($bx - $w / 2, $by - $hh / 2, $w, $hh)

# The label went from "Tap me" to "Tapped 1 times": the button grew.
function Width($bmp) {
    $mid = [int]($bmp.Height / 2); $n = 0
    $ref = $bmp.GetPixel(2, $mid)
    for ($x = 0; $x -lt $bmp.Width; ++$x) {
        $c = $bmp.GetPixel($x, $mid)
        if ([Math]::Abs($c.R - $ref.R) + [Math]::Abs($c.G - $ref.G) + [Math]::Abs($c.B - $ref.B) -gt 60) { ++$n }
    }
    return $n
}
$wb = Width $before; $wa = Width $after
"button width before $wb px, after $wa px"

# Two contacts at once, moved apart.
$cx = $origin.X + [int]($cw / 2); $cy = $origin.Y + [int]($ch / 3)
[void][Touch]::Down2($cx - 40, $cy, $cx + 40, $cy); Start-Sleep -Milliseconds 60
[void][Touch]::Move2($cx - 90, $cy, $cx + 90, $cy);  Start-Sleep -Milliseconds 60
[void][Touch]::Up2($cx - 90, $cy, $cx + 90, $cy);    Start-Sleep -Milliseconds 400

[void]$p.CloseMainWindow(); [void]$p.WaitForExit(5000); if (-not $p.HasExited) { $p.Kill() }
$log = Get-Content (Join-Path $logDir "$id.log") -ErrorAction SilentlyContinue
$downs = @($log | Select-String 'touch down id')
$ups   = @($log | Select-String 'touch up id')
"log: $($downs.Count) touch downs, $($ups.Count) touch ups"
$downs | ForEach-Object { "  " + $_.Line }

$ok = $true
if ($wa -le $wb) { 'FAIL  the tap did not change the button'; $ok = $false }
if ($downs.Count -lt 3) { 'FAIL  expected three contacts (one tap, two together)'; $ok = $false }
if ($ok) { 'PASS  touch: a tap pressed the button, and two contacts were two pointers' } else { exit 1 }
