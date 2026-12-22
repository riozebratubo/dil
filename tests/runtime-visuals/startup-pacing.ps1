<#
.SYNOPSIS
    SurfaceFlinger frame pacing across the moment a large picture is decoded.

.DESCRIPTION
    pacing.ps1 answers "is the app hitting every vsync when nothing in
    particular is happening". `asynchronous` raises a narrower question: the
    1600 x 1200 JPEG on the v7 page is asked for three seconds after the DIL
    screen opens, and decoding it costs far more than a frame. Does a frame go
    late?

    The three seconds are counted in DIL's own frames, and DIL is only ticked
    while its screen is up -- so the clock starts at the press on "Open DIL
    screen", not at `am start`. The latency ring holds 128 frames, about two
    seconds at 60 Hz, so a read four seconds after that press covers roughly
    2 s to 4 s and the decode sits in the middle of it.

    The comparison the plan asks for is against the same build with
    `asynchronous: false`, where the decode happens where the frame is drawn.

.EXAMPLE
    .\tests\runtime-visuals\startup-pacing.ps1 -Serial <serial>
    .\tests\runtime-visuals\startup-pacing.ps1 -Serial <serial> -Runs 3 -ReadAtMs 4000
#>
[CmdletBinding()]
param(
    [string] $Serial = $env:ANDROID_SERIAL,
    [int]    $Runs = 3,

    # When to read the ring, measured from the press that opens the DIL screen.
    # The picture is asked for 3000 ms in; a read at 4000 ms leaves the decode
    # about a second inside a two-second window.
    [int]    $ReadAtMs = 4000,

    [string] $Package = 'com.example.dilmin',
    [string] $Activity = 'android.app.NativeActivity'
)

$ErrorActionPreference = 'Stop'
$adb = @('adb')
if ($Serial) { $adb += @('-s', $Serial) }

function Sh([string] $cmd) {
    & $adb[0] $adb[1..($adb.Count - 1)] shell $cmd
}

function LayerName {
    $list = Sh "dumpsys SurfaceFlinger --list"
    $list |
        Where-Object { $_ -match "^\s*[0-9a-f]*\s*$([regex]::Escape($Package))/[^\s{]+#\d+\s*$" } |
        ForEach-Object { $_.Trim() -replace '^[0-9a-f]+\s+', '' } |
        Sort-Object { [int]($_ -replace '.*#', '') } |
        Select-Object -Last 1
}

$worsts = @()
$misses = 0
for ($r = 0; $r -lt $Runs; $r++) {
    Sh "am force-stop $Package" | Out-Null
    Start-Sleep -Milliseconds 400
    Sh "input keyevent KEYCODE_WAKEUP" | Out-Null
    Sh "am start -n $Package/$Activity" | Out-Null
    Start-Sleep -Milliseconds 1800

    $layer = LayerName
    if (-not $layer) { "  run $($r + 1): no buffer layer"; continue }

    # "Open DIL screen", the full-width button under the menu bar. A swipe of
    # zero length with a duration, because `input tap` puts press and release in
    # one frame and the app never sees a click.
    Sh "input swipe 500 274 500 274 130" | Out-Null
    $t0 = Get-Date

    $left = $ReadAtMs - [int]((Get-Date) - $t0).TotalMilliseconds
    if ($left -gt 0) { Start-Sleep -Milliseconds $left }
    $raw = Sh "dumpsys SurfaceFlinger --latency '$layer'"

    $present = @()
    foreach ($line in $raw) {
        $f = ($line -split '\s+') | Where-Object { $_ -ne '' }
        if ($f.Count -ne 3) { continue }
        $p = 0L
        if (-not [long]::TryParse($f[1], [ref]$p)) { continue }
        if ($p -le 0 -or $p -eq 9223372036854775807) { continue }
        $present += $p
    }
    if ($present.Count -lt 10) { "  run $($r + 1): only $($present.Count) presented frames"; continue }

    $span = ($present[-1] - $present[0]) / 1e6
    $gaps = for ($i = 1; $i -lt $present.Count; $i++) { ($present[$i] - $present[$i - 1]) / 1e6 }
    $gaps = $gaps | Where-Object { $_ -gt 0.1 }
    $med  = ($gaps | Sort-Object)[[int]($gaps.Count / 2)]
    $worst = ($gaps | Measure-Object -Maximum).Maximum
    # A frame that took more than one and a half intervals missed a vsync.
    $missed = ($gaps | Where-Object { $_ -gt $med * 1.5 }).Count
    $worsts += $worst
    $misses += $missed

    '  run {0}: {1} frames over {2:N0} ms, median {3:N2} ms, worst {4:N2} ms, missed {5}' -f `
        ($r + 1), $present.Count, $span, $med, $worst, $missed
}

if ($worsts.Count) {
    '  worst frame across {0} runs: {1:N2} ms, {2} missed in all' -f `
        $worsts.Count, ($worsts | Measure-Object -Maximum).Maximum, $misses
}
