<#
.SYNOPSIS
    W2's "opens, keeps its window geometry, survives a minimise/restore" check,
    driven from outside with user32: moves and sizes the window, minimises and
    restores it, closes it, starts the app again and compares the rectangle.

.EXAMPLE
    tools\windows\geometry-test.ps1 -App blank
#>
param([string] $App = 'blank', [string] $ExePath = '')

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe  = if ($ExePath) { Get-Item $ExePath } else { Get-ChildItem (Join-Path $root "out\$App-win64") -Filter '*.exe' | Select-Object -First 1 }
if (-not $exe) { throw "build $App for Windows first" }
$id = [IO.Path]::GetFileNameWithoutExtension($exe.Name)

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W32 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
}
'@

function Start-App {
    $p = Start-Process $exe.FullName -PassThru
    for ($i = 0; $i -lt 100 -and $p.MainWindowHandle -eq 0; ++$i) { Start-Sleep -Milliseconds 100; $p.Refresh() }
    if ($p.MainWindowHandle -eq 0) { throw 'no window' }
    Start-Sleep -Milliseconds 500
    return $p
}

$data = Join-Path $env:LOCALAPPDATA $id
Remove-Item (Join-Path $data 'files\dil.settings') -ErrorAction SilentlyContinue

$p = Start-App
$h = $p.MainWindowHandle
$r = New-Object W32+RECT
[void][W32]::GetWindowRect($h, [ref]$r)
"first run     : $($r.L),$($r.T) $($r.R - $r.L)x$($r.B - $r.T)  dpi $([W32]::GetDpiForWindow($h))"

[void][W32]::SetWindowPos($h, [IntPtr]::Zero, 100, 120, 760, 520, 0x14)
Start-Sleep -Milliseconds 400
[void][W32]::ShowWindow($h, 6); Start-Sleep -Milliseconds 500      # SW_MINIMIZE
"minimised     : $([W32]::IsIconic($h))"
# Minimised, an idle app does nothing: the loop once came back with the frame
# still owed and spun a core for as long as the window was down (2026-11-04).
$p.Refresh(); $cpu0 = $p.TotalProcessorTime
Start-Sleep -Milliseconds 1500
$p.Refresh(); $spent = ($p.TotalProcessorTime - $cpu0).TotalMilliseconds
"minimised cpu : $([int]$spent) ms in 1500 ms"
if ($spent -gt 300) { [void]$p.CloseMainWindow(); if (-not $p.WaitForExit(5000)) { $p.Kill() }; "FAIL  busy while minimised"; exit 1 }
[void][W32]::ShowWindow($h, 9); Start-Sleep -Milliseconds 600      # SW_RESTORE
"restored      : iconic=$([W32]::IsIconic($h)) responding=$($p.Responding)"
[void][W32]::GetWindowRect($h, [ref]$r)
$want = "$($r.L),$($r.T) $($r.R - $r.L)x$($r.B - $r.T)"
"after restore : $want"
[void]$p.CloseMainWindow()
if (-not $p.WaitForExit(5000)) { $p.Kill(); throw 'did not close' }

$p2 = Start-App
[void][W32]::GetWindowRect($p2.MainWindowHandle, [ref]$r)
$got = "$($r.L),$($r.T) $($r.R - $r.L)x$($r.B - $r.T)"
"second run    : $got"
[void]$p2.CloseMainWindow(); [void]$p2.WaitForExit(5000)
if ($p2 -and -not $p2.HasExited) { $p2.Kill() }

if ($got -eq $want) { 'PASS  geometry remembered' } else { "FAIL  wanted $want"; exit 1 }
