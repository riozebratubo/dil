<#
.SYNOPSIS
    2026-10-20: an app on Windows, the "open 20 logs in a row" check, with
    REAL mouse input (the user asked for it). Starts the app with DIL_FRAMES=1
    and --log, clicks the rows of the logs list in turn every -Gap ms, samples
    the process's CPU every 250 ms, and prints the average and the busiest
    second, as a share of one core and of the machine. Leaves the app closed.

    Run with Windows PowerShell (powershell.exe), as tools\multiwindow\drive.ps1.

.EXAMPLE
    powershell -File tests\runtime-fast-frames\drive-logs.ps1 -Exe an app's files
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    [int]$Clicks = 20,
    [int]$Gap = 600,
    [int[]]$RowsY = @(75, 135, 210, 315, 420, 505, 565, 625),
    [int]$RowX = 140,
    [string]$Shot = '',
    [switch]$NoFast,
    [string]$Frames = '1',   # DIL_FRAMES: 2 also names what asks for frames
    [string]$Label = ''
)
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public class DL {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    public struct POINT { public int x, y; }
    public struct RECT { public int l, t, r, b; }
}
"@
[void][DL]::SetThreadDpiAwarenessContext([IntPtr](-4))

$exePath = (Resolve-Path $Exe).Path
$env:DIL_FRAMES = $Frames
if ($NoFast) { $env:DIL_NO_FAST = '1' }
$p = Start-Process $exePath -ArgumentList '--log' -PassThru -WorkingDirectory (Split-Path $exePath)
Remove-Item Env:DIL_FRAMES, Env:DIL_NO_FAST -ErrorAction SilentlyContinue
try {
    Start-Sleep 6
    $p.Refresh()
    $h = $p.MainWindowHandle
    # Windows refuses a background process the foreground unless it just had
    # input: an Alt press first is the usual way round. Never click unless the
    # app is in front -- the clicks would land on whatever is.
    function Front {
        for ($t = 0; $t -lt 10; $t++) {
            if ([DL]::GetForegroundWindow() -eq $h) { return $true }
            [DL]::keybd_event(0x12, 0, 0, [IntPtr]::Zero); [DL]::keybd_event(0x12, 0, 2, [IntPtr]::Zero)
            [void][DL]::SetForegroundWindow($h)
            Start-Sleep -Milliseconds 300
        }
        return ([DL]::GetForegroundWindow() -eq $h)
    }
    if (-not (Front)) { throw 'the app would not come to the front; no clicks sent' }
    Start-Sleep -Milliseconds 500
    $o = New-Object DL+POINT
    [void][DL]::ClientToScreen($h, [ref]$o)

    $cores = (Get-CimInstance Win32_Processor | Measure-Object NumberOfLogicalProcessors -Sum).Sum
    $samples = New-Object System.Collections.Generic.List[object]
    $sw = [Diagnostics.Stopwatch]::StartNew()
    function Sample { $p.Refresh(); $samples.Add(@($sw.Elapsed.TotalSeconds, $p.TotalProcessorTime.TotalSeconds)) }
    function Pause([int]$ms) { $end = $sw.ElapsedMilliseconds + $ms; while ($sw.ElapsedMilliseconds -lt $end) { Start-Sleep -Milliseconds 250; Sample } }

    Sample
    Pause 2000   # idle before
    $idleEnd = $samples.Count - 1
    for ($i = 0; $i -lt $Clicks; $i++) {
        if ([DL]::GetForegroundWindow() -ne $h) { throw "the app lost the front after $i clicks; stopped" }
        $y = $RowsY[$i % $RowsY.Count]
        [void][DL]::SetCursorPos($o.x + $RowX, $o.y + $y)
        [DL]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
        [DL]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
        Pause $Gap
        if ($Shot -and $i -eq 3) {
            $r = New-Object DL+RECT; [void][DL]::GetClientRect($h, [ref]$r)
            $bmp = New-Object System.Drawing.Bitmap $r.r, $r.b
            $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($o.x, $o.y, 0, 0, $bmp.Size)
            $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose()
        }
    }
    $clicksEnd = $samples.Count - 1
    Pause 3000   # after

    function Share($a, $b) { $s = $samples[$a]; $e = $samples[$b]; ($e[1] - $s[1]) / ($e[0] - $s[0]) }
    $peak = 0.0
    for ($i = 0; $i -lt $samples.Count; $i++) {
        for ($j = $i + 1; $j -lt $samples.Count; $j++) {
            if ($samples[$j][0] - $samples[$i][0] -ge 1.0) { $v = Share $i $j; if ($v -gt $peak) { $peak = $v }; break }
        }
    }
    $during = Share $idleEnd $clicksEnd
    $name = if ($Label) { $Label } else { $Exe }
    "{0}: while opening logs {1:N1}% of a core ({2:N2}% of {3}); busiest second {4:N1}% of a core ({5:N2}%)" -f `
        $name, ($during * 100), ($during * 100 / $cores), $cores, ($peak * 100), ($peak * 100 / $cores)
}
finally {
    Start-Sleep -Milliseconds 300
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep 2 }
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
}
