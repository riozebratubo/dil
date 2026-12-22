<#
.SYNOPSIS
    v11 stage 4: what the app holds in memory, from inside and from outside.

.DESCRIPTION
    Inside: DIL's own counters, logged under "dilmem" when debug.dil.mem
    changes -- item count, the draw list's buffers, the glyph atlas, what the
    static-subtree recordings hold, and malloc's in-use bytes.

    Outside: `dumpsys meminfo`, which sees the whole process -- native heap,
    graphics memory, and the total PSS a person's phone actually pays.

    The app draws only when something changes (v11 stage 4), so the property
    is read on the next frame: a key press wakes it.

.EXAMPLE
    .\tests\runtime-platform\memory-audit.ps1
    .\tests\runtime-platform\memory-audit.ps1 -Serial <serial> -Package com.example.dilmin
#>
[CmdletBinding()]
param(
    [string] $Serial  = $env:ANDROID_SERIAL,
    [string] $Package = 'com.example.dilmin'
)

$ErrorActionPreference = 'Stop'
$target = @()
if ($Serial) { $target = @('-s', $Serial) }

$pidText = (& adb @target shell pidof $Package).Trim()
if (-not $pidText) { throw "$Package is not running; start it first" }
"pid $pidText"

& adb @target logcat -c
# A value it has not seen, so the app logs again on the next frame.
& adb @target shell setprop debug.dil.mem (Get-Date -Format 'HHmmss')
& adb @target shell input keyevent KEYCODE_SHIFT_LEFT | Out-Null
Start-Sleep -Seconds 2

Write-Host ''
Write-Host '=== DIL, from inside ===' -ForegroundColor Cyan
$line = & adb @target logcat -d -s dilmem
if ($line) { $line | Where-Object { $_ -match 'dilmem' } | ForEach-Object { ($_ -split 'dilmem\s*:\s*')[-1] } }
else { Write-Host '(nothing logged: is this a build with the debug props?)' }

Write-Host ''
Write-Host '=== The process, from outside (dumpsys meminfo) ===' -ForegroundColor Cyan
$mem = & adb @target shell dumpsys meminfo $pidText
$mem | Where-Object {
    $_ -match '^\s*(Native Heap|Graphics|GL mtrack|EGL mtrack|TOTAL PSS|TOTAL RSS|Code|Stack|Private Other|System)'
} | ForEach-Object { $_.TrimEnd() }
