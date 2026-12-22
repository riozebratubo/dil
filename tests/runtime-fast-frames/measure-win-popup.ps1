<#
.SYNOPSIS
    Fast frames (2026-10-20): idle CPU of a Windows DIL app with a popup menu
    open. Starts the exe, right-clicks at -At (window-relative px) to open a
    context menu, saves a screen capture (to check the menu is up), samples
    the CPU for -Seconds, then presses Escape and closes the app.

.EXAMPLE
    .\tests\runtime-fast-frames\measure-win-popup.ps1 -Exe an app's files
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Exe,
    [int[]] $At = @(150, 100),
    [int] $Settle = 8,
    [int] $Seconds = 20,
    [switch] $NoFast,
    [string] $Label = '',
    [string] $Shot = ''
)
$ErrorActionPreference = 'Stop'
Add-Type -Namespace FF -Name U -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e);
[DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
public struct RECT { public int L, T, R, B; }
'@
Add-Type -AssemblyName System.Drawing

$exePath = (Resolve-Path $Exe).Path
if ($NoFast) { $env:DIL_NO_FAST = '1' } else { Remove-Item Env:DIL_NO_FAST -ErrorAction SilentlyContinue }
$p = Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath) -PassThru
Remove-Item Env:DIL_NO_FAST -ErrorAction SilentlyContinue
try {
    Start-Sleep -Seconds $Settle
    $p.Refresh()
    $h = $p.MainWindowHandle
    [FF.U]::SetForegroundWindow($h) | Out-Null
    $r = New-Object FF.U+RECT
    [FF.U]::GetWindowRect($h, [ref]$r) | Out-Null
    [FF.U]::SetCursorPos($r.L + $At[0], $r.T + $At[1]) | Out-Null
    Start-Sleep -Milliseconds 300
    [FF.U]::mouse_event(0x0008, 0, 0, 0, [IntPtr]::Zero)   # right down
    [FF.U]::mouse_event(0x0010, 0, 0, 0, [IntPtr]::Zero)   # right up
    Start-Sleep -Seconds 2
    if ($Shot) {
        $w = $r.R - $r.L; $hh = $r.B - $r.T
        $bmp = New-Object System.Drawing.Bitmap $w, $hh
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
        $bmp.Save($Shot)
    }
    $p.Refresh()
    $t0 = $p.TotalProcessorTime
    Start-Sleep -Seconds $Seconds
    $p.Refresh()
    $cores = (Get-CimInstance Win32_Processor | Measure-Object NumberOfLogicalProcessors -Sum).Sum
    $sec = ($p.TotalProcessorTime - $t0).TotalSeconds
    "{0}: {1:N1}% of one core = {2:N2}% of the machine, popup open" -f `
        ($(if ($Label) { $Label } else { $Exe })), ($sec / $Seconds * 100), ($sec / $Seconds / $cores * 100)
    [FF.U]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero); [FF.U]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
}
finally {
    Start-Sleep -Milliseconds 500
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep -Seconds 2 }
    if (-not $p.HasExited) { $p.Kill() }
}
