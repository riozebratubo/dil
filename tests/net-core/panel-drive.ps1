<#
.SYNOPSIS
    Clicks a sequence of points in dil-preview's own side panel, in one run,
    reporting the window title after each -- for faults that only appear after
    several clicks, which a one-click-per-process script cannot see.

.DESCRIPTION
    Same real-mouse driving as panel-click.ps1 (see its notes on DPI awareness
    and forcing the window topmost); this one keeps the preview alive and walks
    a list of client-pixel points.

    A point is "x,y" or "x,y,label" for a click, or "x0,y0>x1,y1" (optionally
    with ",label") for a drag: press at the first, move there in steps, release
    at the second. A negative x is an offset from the right edge of the client
    area, which is where the panel is.

.EXAMPLE
    .\tests\net-core\panel-drive.ps1 -Sample blank -Points '613,271,zoom+','613,271,zoom+','477,271,zoom-'
    .\tests\net-core\panel-drive.ps1 -Sample blank -Repeat 8 -Points '613,271,zoom+'
#>
[CmdletBinding()]
param(
    [string]   $Sample = 'blank',
    [string]   $Abi    = 'arm64-v8a',
    [string[]] $Points = @('613,271,zoom+'),
    [int]      $Repeat = 1,
    [double]   $Settle = 2.0,
    [int]      $Pause  = 500,
    # How long the button is held down. A real click is 30-80ms; the default
    # here is deliberately longer so a frame boundary always falls inside it.
    [int]      $Hold   = 120,
    [string]   $Shot   = '',
    # Run the preview with --log-input and print what it recorded afterwards.
    [switch]   $LogInput
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$exe  = Join-Path $root "build\$Abi-$Sample\dil-preview\bin\dil-preview.exe"
if (-not (Test-Path $exe)) { throw "not built: $exe" }

Add-Type @'
using System;
using System.Runtime.InteropServices;
public struct PT { public int X; public int Y; }
public struct RC { public int L, T, R, B; }
public static class W {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref PT p);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RC r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int t, uint f);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(PT p);
    // GetCursor() answers for the CALLING thread's queue, which is not the
    // preview's -- GetCursorInfo is the one that says what is on screen.
    [StructLayout(LayoutKind.Sequential)]
    public struct CI { public int cbSize; public int flags; public IntPtr hCursor; public PT pt; }
    [DllImport("user32.dll")] public static extern bool GetCursorInfo(ref CI ci);
    [DllImport("user32.dll")] public static extern IntPtr LoadCursorW(IntPtr i, int name);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
    public static readonly IntPtr TOPMOST = new IntPtr(-1);
    public static readonly IntPtr PER_MONITOR_V2 = new IntPtr(-4);
    public const uint NOMOVE = 0x0002, NOSIZE = 0x0001, SHOW = 0x0040;
    public const uint DOWN = 0x0002, UP = 0x0004;
}
'@

[void][W]::SetProcessDpiAwarenessContext([W]::PER_MONITOR_V2)

# The shapes the cursor can end up stuck as, so a run says which one it is.
$shapes = @{}
foreach ($n in @(32512, 32513, 32514, 32515, 32642, 32643, 32644, 32645, 32646, 32649, 32650)) {
    $shapes[[int64][W]::LoadCursorW([IntPtr]::Zero, $n)] =
        @{32512='arrow';32513='ibeam';32514='wait';32515='cross';32642='sizenwse';
          32643='sizenesw';32644='sizewe';32645='sizens';32646='sizeall';
          32649='hand';32650='appstarting'}[$n]
}
function CursorName {
    $ci = New-Object 'W+CI'
    $ci.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($ci)
    [void][W]::GetCursorInfo([ref]$ci)
    $c = [int64]$ci.hCursor
    if ($shapes.ContainsKey($c)) { $shapes[$c] } else { "other($c)" }
}

function Title($h) {
    $sb = New-Object System.Text.StringBuilder 512
    [void][W]::GetWindowTextW($h, $sb, 512)
    return $sb.ToString()
}

$pargs = @('--no-watch')
$logFile = ''
if ($LogInput) {
    $pargs += '--log-input'
    $logFile = Join-Path $env:TEMP "dil-preview-input-$PID.log"
}
$p = if ($logFile) {
    Start-Process -FilePath $exe -ArgumentList $pargs -PassThru -WorkingDirectory $root `
                  -RedirectStandardOutput $logFile
} else {
    Start-Process -FilePath $exe -ArgumentList $pargs -PassThru -WorkingDirectory $root
}
Start-Sleep -Seconds $Settle
$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { $p.Kill(); throw 'no window' }

[void][W]::SetWindowPos($h, [W]::TOPMOST, 0, 0, 0, 0, [W]::NOMOVE -bor [W]::NOSIZE -bor [W]::SHOW)
[void][W]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 400

$rc = New-Object RC
[void][W]::GetClientRect($h, [ref]$rc)
Write-Host "client: $($rc.R) x $($rc.B)"
Write-Host ("start : {0}" -f (Title $h))

$step = 0
for ($r = 0; $r -lt $Repeat; $r++) {
    foreach ($spec in $Points) {
        $body, $label = if ($spec -match '^([-\d,>]+)(?:,([^,]+))?$' -and $spec -match '>') {
            # "x0,y0>x1,y1[,label]"
            $parts = $spec -split '>'
            $tail  = $parts[1] -split ','
            @("$($parts[0])>$($tail[0]),$($tail[1])", $(if ($tail.Count -gt 2) { $tail[2] } else { 'drag' }))
        } else {
            $f = $spec -split ','
            @("$($f[0]),$($f[1])", $(if ($f.Count -gt 2) { $f[2] } else { $spec }))
        }

        function ToScreen([int]$x, [int]$y) {
            if ($x -lt 0) { $x = $rc.R + $x }
            $p = New-Object PT; $p.X = $x; $p.Y = $y
            [void][W]::ClientToScreen($h, [ref]$p)
            return $p
        }

        $was = Title $h
        if ($body -match '>') {
            $a = ($body -split '>')[0] -split ','
            $b = ($body -split '>')[1] -split ','
            $from = ToScreen ([int]$a[0]) ([int]$a[1])
            $to   = ToScreen ([int]$b[0]) ([int]$b[1])
            [void][W]::SetCursorPos($from.X, $from.Y)
            Start-Sleep -Milliseconds 150
            $under = [W]::WindowFromPoint($from)
            [W]::mouse_event([W]::DOWN, 0, 0, 0, [IntPtr]::Zero)
            for ($s = 1; $s -le 10; $s++) {
                [void][W]::SetCursorPos(
                    [int]($from.X + ($to.X - $from.X) * $s / 10),
                    [int]($from.Y + ($to.Y - $from.Y) * $s / 10))
                Start-Sleep -Milliseconds 25
            }
            [W]::mouse_event([W]::UP, 0, 0, 0, [IntPtr]::Zero)
        } else {
            $f2 = $body -split ','
            $pt = ToScreen ([int]$f2[0]) ([int]$f2[1])
            [void][W]::SetCursorPos($pt.X, $pt.Y)
            Start-Sleep -Milliseconds 150
            $under = [W]::WindowFromPoint($pt)
            [W]::mouse_event([W]::DOWN, 0, 0, 0, [IntPtr]::Zero)
            if ($Hold -gt 0) { Start-Sleep -Milliseconds $Hold }
            [W]::mouse_event([W]::UP, 0, 0, 0, [IntPtr]::Zero)
        }
        Start-Sleep -Milliseconds $Pause

        $now = Title $h
        $step++
        $mark = if ($now -eq $was) { 'dead ' } else { 'ok   ' }
        $warn = if ($under -ne $h) { '  [ANOTHER WINDOW WAS UNDER THE CURSOR]' } else { '' }
        Write-Host ("{0,3} {1} {2,-10} cursor={3,-11} {4}{5}" -f $step, $mark, $label, (CursorName), $now, $warn)
    }
}

if ($Shot) {
    Add-Type -AssemblyName System.Drawing
    $o = New-Object PT
    [void][W]::ClientToScreen($h, [ref]$o)
    $bmp = New-Object System.Drawing.Bitmap $rc.R, $rc.B
    $gfx = [System.Drawing.Graphics]::FromImage($bmp)
    $gfx.CopyFromScreen($o.X, $o.Y, 0, 0, (New-Object System.Drawing.Size $rc.R, $rc.B))
    $gfx.Dispose(); $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Host "shot: $Shot"
}

Start-Sleep -Milliseconds 300
$p.Kill()

if ($logFile) {
    Start-Sleep -Milliseconds 400
    Write-Host ''
    Write-Host '--- what the preview saw ---'
    Get-Content $logFile | Where-Object { $_ -like '`[input`]*' }
}
