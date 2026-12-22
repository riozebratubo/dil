<#
.SYNOPSIS
    Clicks a point in dil-preview's own side panel, with a real mouse.

.DESCRIPTION
    The panel's controls are DIL controls, so nothing in the preview's own
    --tap/--swipe scripting reaches them: those are in *device* pixels and are
    fed to the device's input session. This drives the Windows cursor instead,
    which is the only way to exercise the panel the way a user does.

    Launches the preview for a sample, waits for its window, clicks the client
    point given, and prints the window title before and after -- the title
    carries the component, the preset and the zoom, so a panel button that did
    something shows up there.

.EXAMPLE
    .\tests\net-core\panel-click.ps1 -Sample blank -X 613 -Y 271   # zoom "+"
#>
[CmdletBinding()]
param(
    [string] $Sample = 'blank',
    [string] $Abi    = 'arm64-v8a',
    [int]    $X      = 613,
    [int]    $Y      = 271,
    [double] $Settle = 2.0,
    [string] $Shot   = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$app  = if ($Sample) { $Sample } else { 'demo' }
$exe  = Join-Path $root "build\$Abi-$app\dil-preview\bin\dil-preview.exe"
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
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int t, uint f);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(PT p);
    public static readonly IntPtr TOPMOST = new IntPtr(-1);
    public const uint NOMOVE = 0x0002, NOSIZE = 0x0001, SHOW = 0x0040;
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte sc, uint f, IntPtr e);
    public const uint DOWN = 0x0002, UP = 0x0004;
    // The preview is per-monitor DPI aware, so its client rect is in physical
    // pixels -- the same pixels its framebuffer and a --shot-window use. This
    // process has to say the same, or every coordinate below is virtualised.
    public static readonly IntPtr PER_MONITOR_V2 = new IntPtr(-4);
}
'@

[void][W]::SetProcessDpiAwarenessContext([W]::PER_MONITOR_V2)

$argsList = @('--no-watch')
$p = Start-Process -FilePath $exe -ArgumentList $argsList -PassThru -WorkingDirectory $root
Start-Sleep -Seconds $Settle

$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { $p.Kill(); throw 'no window' }

$sb = New-Object System.Text.StringBuilder 512
[void][W]::GetWindowTextW($h, $sb, 512)
$before = $sb.ToString()

$rc = New-Object RC
[void][W]::GetClientRect($h, [ref]$rc)
Write-Host "client: $($rc.R) x $($rc.B)"

# A negative X is an offset from the right edge, which is where the panel is:
# the same panel control is at the same negative X whatever the sample's window
# width turns out to be.
$cx = if ($X -lt 0) { $rc.R + $X } else { $X }

$pt = New-Object PT
$pt.X = $cx; $pt.Y = $Y
[void][W]::ClientToScreen($h, [ref]$pt)

# SetForegroundWindow is refused unless the caller is already foreground, so on
# its own the click lands on whatever window happens to be covering the preview
# -- which looks exactly like a panel that ignores clicks. Topmost is not
# refused; WindowFromPoint below then proves what was actually under the cursor.
[void][W]::SetWindowPos($h, [W]::TOPMOST, 0, 0, 0, 0, [W]::NOMOVE -bor [W]::NOSIZE -bor [W]::SHOW)
[void][W]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 400
[void][W]::SetCursorPos($pt.X, $pt.Y)
Start-Sleep -Milliseconds 300

$under = [W]::WindowFromPoint($pt)
if ($under -ne $h) { Write-Host "WARNING: another window is under the cursor ($under, wanted $h)" -ForegroundColor Red }
[W]::mouse_event([W]::DOWN, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 120
[W]::mouse_event([W]::UP, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 800

$sb2 = New-Object System.Text.StringBuilder 512
[void][W]::GetWindowTextW($h, $sb2, 512)
$after = $sb2.ToString()

Write-Host "clicked client ($cx,$Y) -> screen ($($pt.X),$($pt.Y))"
Write-Host "before: $before"
Write-Host "after : $after"
Write-Host $(if ($before -eq $after) { 'NO CHANGE' } else { 'CHANGED' })

# The whole window off the screen, panel included -- the preview's own F12/--shot
# saves the device only, which is the half this script is not testing.
if ($Shot) {
    Add-Type -AssemblyName System.Drawing
    $o = New-Object PT
    [void][W]::ClientToScreen($h, [ref]$o)
    $bmp = New-Object System.Drawing.Bitmap $rc.R, $rc.B
    $gfx = [System.Drawing.Graphics]::FromImage($bmp)
    $gfx.CopyFromScreen($o.X, $o.Y, 0, 0, (New-Object System.Drawing.Size $rc.R, $rc.B))
    $gfx.Dispose()
    $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Host "shot: $Shot"
}

Start-Sleep -Milliseconds 300
$p.Kill()
