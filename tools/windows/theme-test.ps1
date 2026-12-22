<#
.SYNOPSIS
    W5's "switching dark/light and text size in Windows Settings restyles a running
    app", driven from outside: starts the app, flips the two registry values
    Settings writes (AppsUseLightTheme, TextScaleFactor), broadcasts the setting
    change Windows itself broadcasts, and reads the app's log and its title bar
    back. Restores both values afterwards.

.EXAMPLE
    tools\windows\theme-test.ps1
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
public static class Th {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, string l, uint f, uint t, out IntPtr r);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out int v, int size);
}
'@

$personalize = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
$access      = 'HKCU:\Software\Microsoft\Accessibility'
$oldLight = (Get-ItemProperty $personalize -Name AppsUseLightTheme -ErrorAction SilentlyContinue).AppsUseLightTheme
$oldScale = (Get-ItemProperty $access -Name TextScaleFactor -ErrorAction SilentlyContinue).TextScaleFactor

function Broadcast($what) {
    $r = [IntPtr]::Zero
    [void][Th]::SendMessageTimeout([IntPtr]0xFFFF, 0x1A, [IntPtr]::Zero, $what, 2, 3000, [ref]$r)   # WM_SETTINGCHANGE
    Start-Sleep -Milliseconds 700
}

$logFile = Join-Path $env:LOCALAPPDATA "$id\logs\$id.log"
Remove-Item $logFile -ErrorAction SilentlyContinue
$ok = $true
function Check($cond, $pass, $fail) { if ($cond) { "PASS  $pass" } else { "FAIL  $fail"; $script:ok = $false } }

$p = Start-Process $exe.FullName -ArgumentList '--log' -PassThru
try {
    for ($i = 0; $i -lt 100 -and $p.MainWindowHandle -eq 0; ++$i) { Start-Sleep -Milliseconds 100; $p.Refresh() }
    $h = $p.MainWindowHandle
    Start-Sleep -Milliseconds 800

    $goDark = [bool]$oldLight   # it was light: go dark, and the other way round
    Set-ItemProperty $personalize -Name AppsUseLightTheme -Value ([int](-not $goDark)) -Type DWord
    Broadcast 'ImmersiveColorSet'
    $v = 0; [void][Th]::DwmGetWindowAttribute($h, 20, [ref]$v, 4)
    $log = Get-Content $logFile
    $want = if ($goDark) { 'dark' } else { 'light' }
    Check (@($log | Select-String "system theme: $want").Count -ge 1) "switching to $want restyled the running app (log)" "the app did not notice the switch to $want"
    Check (($v -eq 1) -eq $goDark) "the title bar is $want ($v)" "the title bar is not $want ($v)"

    Set-ItemProperty $access -Name TextScaleFactor -Value 150 -Type DWord
    Broadcast 'WindowMetrics'
    $log = Get-Content $logFile
    Check (@($log | Select-String 'text 1.50').Count -ge 1) 'the text size (150 %) reached the app' 'the app did not notice the text size'
}
finally {
    if ($null -ne $oldLight) { Set-ItemProperty $personalize -Name AppsUseLightTheme -Value $oldLight -Type DWord }
    if ($null -ne $oldScale) { Set-ItemProperty $access -Name TextScaleFactor -Value $oldScale -Type DWord }
    else { Remove-ItemProperty $access -Name TextScaleFactor -ErrorAction SilentlyContinue }
    Broadcast 'ImmersiveColorSet'
    [void]$p.CloseMainWindow(); [void]$p.WaitForExit(5000); if (-not $p.HasExited) { $p.Kill() }
}
if (-not $ok) { exit 1 }
