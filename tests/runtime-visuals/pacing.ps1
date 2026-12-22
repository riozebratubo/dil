<#
.SYNOPSIS
    SurfaceFlinger frame pacing for the DIL app, in one number.

.DESCRIPTION
    v7 stage 1 replaced the renderer, so the question "is it still hitting every
    vsync" has to be answered from the compositor rather than from the in-app
    fps counter, which the memory notes is smoothed and misleading on a display
    that switches refresh rates.

    `dumpsys SurfaceFlinger --latency <layer>` prints, for up to 128 recent
    frames, three timestamps a line; the middle one is when the frame was
    presented. The gaps between consecutive presents are the frame intervals.

    The layer is the app's buffer layer -- the NativeActivity child with the
    highest id -- found automatically.

.EXAMPLE
    .\tests\runtime-visuals\pacing.ps1 -Serial <serial>
    .\tests\runtime-visuals\pacing.ps1 -Serial <serial> -Samples 3
#>
[CmdletBinding()]
param(
    [string] $Serial = $env:ANDROID_SERIAL,
    [int]    $Samples = 3,
    [string] $Package = 'com.example.dilmin'
)

$ErrorActionPreference = 'Stop'
$adb = @('adb')
if ($Serial) { $adb += @('-s', $Serial) }

# The buffer layer is the bare "<package>/<activity>#<id>" line with the highest
# id; the wrappers around it (ActivityRecordInputSink, ActivityRecord{...}) are
# not the one that presents.
$list = & $adb[0] $adb[1..($adb.Count - 1)] shell "dumpsys SurfaceFlinger --list"
$layer = $list |
    Where-Object { $_ -match "^\s*[0-9a-f]*\s*$([regex]::Escape($Package))/[^\s{]+#\d+\s*$" } |
    ForEach-Object { $_.Trim() -replace '^[0-9a-f]+\s+', '' } |
    Sort-Object { [int]($_ -replace '.*#', '') } |
    Select-Object -Last 1

if (-not $layer) { throw "no buffer layer for $Package; is it in the foreground?" }
"layer: $layer"

for ($s = 0; $s -lt $Samples; $s++) {
    # Clearing first, so the window measured is the one just waited through.
    & $adb[0] $adb[1..($adb.Count - 1)] shell "dumpsys SurfaceFlinger --latency-clear '$layer'" | Out-Null
    Start-Sleep -Seconds 2
    $raw = & $adb[0] $adb[1..($adb.Count - 1)] shell "dumpsys SurfaceFlinger --latency '$layer'"

    $present = @()
    foreach ($line in $raw) {
        $f = ($line -split '\s+') | Where-Object { $_ -ne '' }
        if ($f.Count -ne 3) { continue }
        $p = 0L
        if (-not [long]::TryParse($f[1], [ref]$p)) { continue }
        # 0 and the "pending" sentinel are frames that never presented.
        if ($p -le 0 -or $p -eq 9223372036854775807) { continue }
        $present += $p
    }
    if ($present.Count -lt 10) { "  sample $($s + 1): only $($present.Count) presented frames"; continue }

    $gaps = for ($i = 1; $i -lt $present.Count; $i++) { ($present[$i] - $present[$i - 1]) / 1e6 }
    $gaps = $gaps | Where-Object { $_ -gt 0.1 -and $_ -lt 200 }
    $med  = ($gaps | Sort-Object)[[int]($gaps.Count / 2)]
    # A frame that took more than one and a half intervals missed a vsync.
    $missed = ($gaps | Where-Object { $_ -gt $med * 1.5 }).Count
    $fps = 1000.0 / $med

    '  sample {0}: {1} frames, median {2:N2} ms ({3:N1} fps), worst {4:N2} ms, missed {5}' -f `
        ($s + 1), $present.Count, $med, $fps, ($gaps | Measure-Object -Maximum).Maximum, $missed
}
