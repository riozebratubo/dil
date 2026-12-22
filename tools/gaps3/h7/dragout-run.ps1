<#
.SYNOPSIS
    Drives tools\gaps3\h7\dragout-app with the real mouse:
    an Automatic drag back onto the app's own keyed DropArea, onto the Window
    element's window, and out to Notepad. Prints what the app logged and saves
    screenshots next to this script (dragout-*.png).

.EXAMPLE
    .\build.ps1 -Project tools\gaps3\h7\dragout-app -Platform windows
    .\tools\gaps3\h7\dragout-run.ps1
    .\tools\gaps3\h7\dragout-run.ps1 -NoNotepad

    Needs the desktop unlocked and the mouse left alone while it runs: on a
    locked session the screenshots show the lock screen and nothing arrives.
#>
[CmdletBinding()]
param(
    [switch] $NoNotepad,
    [double] $Settle = 2.5
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$exe  = Join-Path $root 'out\dragout-app-win64\dragout.exe'
if (-not (Test-Path $exe)) { throw "not built: $exe" }

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public struct PT { public int X; public int Y; }
public struct RC { public int L, T, R, B; }
public static class W {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref PT p);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RC r);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int t, uint f);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(PT p);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
    public static readonly IntPtr TOPMOST = new IntPtr(-1);
    public static readonly IntPtr PER_MONITOR_V2 = new IntPtr(-4);
    public const uint SHOW = 0x0040;
    public const uint MOVE = 0x0001, DOWN = 0x0002, UP = 0x0004, ABSOLUTE = 0x8000;
    public static List<IntPtr> Of(uint pid) {
        var l = new List<IntPtr>();
        EnumWindows((h, x) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h)) l.Add(h); return true; }, IntPtr.Zero);
        return l;
    }
}
'@
[void][W]::SetProcessDpiAwarenessContext([W]::PER_MONITOR_V2)

function Title($h) { $sb = New-Object System.Text.StringBuilder 256; [void][W]::GetWindowTextW($h, $sb, 256); $sb.ToString() }
function Pt($h, [int]$x, [int]$y) { $p = New-Object PT; $p.X = $x; $p.Y = $y; [void][W]::ClientToScreen($h, [ref]$p); $p }
$sw = [W]::GetSystemMetrics(0); $sh = [W]::GetSystemMetrics(1)
function MoveTo($p) {
    [W]::mouse_event([W]::MOVE -bor [W]::ABSOLUTE, [int]($p.X * 65535 / ($sw - 1)), [int]($p.Y * 65535 / ($sh - 1)), 0, [IntPtr]::Zero)
}
# Press at `from`, move past the drag threshold inside the app, wait for the
# platform's drag to start, then glide to `to` and let go there.
function Drag($from, $to) {
    MoveTo $from; Start-Sleep -Milliseconds 200
    [W]::mouse_event([W]::DOWN, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 80
    for ($s = 1; $s -le 6; $s++) {
        $q = New-Object PT; $q.X = $from.X + 6 * $s; $q.Y = $from.Y + 3 * $s
        MoveTo $q; Start-Sleep -Milliseconds 30
    }
    Start-Sleep -Milliseconds 300   # the next frame hands it to OLE
    $at = New-Object PT; $at.X = $from.X + 36; $at.Y = $from.Y + 18
    for ($s = 1; $s -le 25; $s++) {
        $q = New-Object PT
        $q.X = [int]($at.X + ($to.X - $at.X) * $s / 25); $q.Y = [int]($at.Y + ($to.Y - $at.Y) * $s / 25)
        MoveTo $q; Start-Sleep -Milliseconds 30
    }
    Start-Sleep -Milliseconds 250
    [W]::mouse_event([W]::UP, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 700
}
function Shot($name) {
    $path = Join-Path $PSScriptRoot "dragout-$name.png"
    $bmp = New-Object System.Drawing.Bitmap 1500, 1000
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen(0, 0, 0, 0, (New-Object System.Drawing.Size 1500, 1000))
    $g.Dispose(); $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Host "shot: $path"
}

# --log: the app's log goes to %LOCALAPPDATA%\dragout\logs\dragout.log.
$log = Join-Path $env:LOCALAPPDATA 'dragout\logs\dragout.log'
if (Test-Path $log) { Remove-Item $log }
$p = Start-Process -FilePath $exe -ArgumentList '--log' -PassThru
Start-Sleep -Seconds $Settle
$p.Refresh()
Write-Host "app pid $($p.Id), exited $($p.HasExited), main window '$($p.MainWindowTitle)'"
$wins = @([W]::Of([uint32]$p.Id))
Write-Host "windows: $($wins.Count): $(($wins | ForEach-Object { "'" + (Title $_) + "'" }) -join ', ')"
$main = $wins | Where-Object { (Title $_) -eq 'DragOut' } | Select-Object -First 1
$second = $wins | Where-Object { (Title $_) -eq 'DragOut second' } | Select-Object -First 1
if (-not $main -or -not $second) { $p.Kill(); throw "windows not found: $(($wins | ForEach-Object { Title $_ }) -join ', ')" }
[void][W]::SetWindowPos($main, [W]::TOPMOST, 40, 40, 640, 480, [W]::SHOW)
[void][W]::SetWindowPos($second, [W]::TOPMOST, 760, 40, 440, 300, [W]::SHOW)
[void][W]::SetForegroundWindow($main)
Start-Sleep -Milliseconds 600

$rc = New-Object RC; [void][W]::GetClientRect($main, [ref]$rc)
Write-Host "main client $($rc.R)x$($rc.B)"
# The window's px are DIL's screen px; the layout is in dp (at this scale).
$dpiScale = $rc.R / 640.0
$s = [double](Get-ItemProperty 'HKCU:\Control Panel\Desktop\WindowMetrics' -ErrorAction SilentlyContinue).AppliedDPI
if (-not $s) { $s = 96 }
$k = $s / 96.0
$chip = Pt $main ([int](80 * $k)) ([int](44 * $k))
$area = Pt $main ([int](240 * $k)) ([int](150 * $k))
$rc2 = New-Object RC; [void][W]::GetClientRect($second, [ref]$rc2)
$area2 = Pt $second ([int]($rc2.R / 2)) ([int]($rc2.B / 2))

Write-Host "1: text chip -> the main window's keyed area"
Drag $chip $area
Shot 'main'
Write-Host "2: text chip -> the second window"
Drag $chip $area2
Shot 'second'

if (-not $NoNotepad) {
    $np = Start-Process notepad -PassThru
    Start-Sleep -Seconds 2.5
    $nh = $null
    foreach ($n in Get-Process -Name Notepad -ErrorAction SilentlyContinue) {
        foreach ($h in [W]::Of([uint32]$n.Id)) { if ((Title $h) -match 'Notepad') { $nh = $h } }
    }
    if ($nh) {
        [void][W]::SetWindowPos($nh, [W]::TOPMOST, 40, 560, 700, 360, [W]::SHOW)
        [void][W]::SetWindowPos($main, [W]::TOPMOST, 40, 40, 640, 480, [W]::SHOW)
        Start-Sleep -Milliseconds 600
        $nrc = New-Object RC; [void][W]::GetClientRect($nh, [ref]$nrc)
        $into = Pt $nh ([int]($nrc.R / 2)) ([int]($nrc.B / 2))
        Write-Host "3: text chip -> Notepad"
        Drag $chip $into
        Shot 'notepad'
    } else { Write-Host 'no Notepad window found' }
}

Start-Sleep -Milliseconds 300
$p.Kill()
Start-Sleep -Milliseconds 400
Write-Host '--- the app logged ---'
if (Test-Path $log) { Get-Content $log | Where-Object { $_ -match 'dragout' } } else { Write-Host "(no log at $log)" }
if (-not $NoNotepad) {
    Write-Host 'Notepad was opened for the third drag; it is left open (it may be a tab of a Notepad already running).'
}
