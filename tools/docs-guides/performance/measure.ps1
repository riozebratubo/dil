<#
.SYNOPSIS
    Measures each step of samples/perfguide in the desktop preview, for
    docs/PERFORMANCE.md.

.DESCRIPTION
    For every step: one run that sits still for a few seconds (the clock ticks;
    what does an idle screen cost?) and one run that flings the list, each with
    --dump-inspect, and a screenshot. Output under build\perfguide-measure\.

    Needs `.\tools\preview.ps1 -Project samples\perfguide -BuildOnly` first. Timings in
    the preview are the desktop's, and noisy when other builds run alongside;
    the counts (measure, arrange, slots, copies) are exact.

.EXAMPLE
    .\tools\docs-guides\performance\measure.ps1
    .\tools\docs-guides\performance\measure.ps1 -Steps 1,4
#>
param(
    [int[]]  $Steps = @(1, 2, 3, 4, 5),
    [string] $Out   = ''
)

$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
$exe  = Join-Path $root 'build\arm64-v8a-perfguide\dil-preview\bin\dil-preview.exe'
if (-not $Out) { $Out = Join-Path $root 'build\perfguide-measure' }
New-Item -ItemType Directory -Force $Out | Out-Null

foreach ($s in $Steps) {
    $idle  = Join-Path $Out "step$s-idle.txt"
    $fling = Join-Path $Out "step$s-fling.txt"
    $shot  = Join-Path $Out "step$s.bmp"

    # Still: about three seconds of frames, the clock ticking three times.
    $t0 = Get-Date
    & $exe --no-panel --frame-time 16ms --set "step=$s" --frames 200 `
        --dump-inspect $idle --shot $shot | Out-File (Join-Path $Out "step$s-idle.log")
    $idleSec = ((Get-Date) - $t0).TotalSeconds

    # Flung: three swipes up the list.
    $t0 = Get-Date
    & $exe --no-panel --frame-time 16ms --set "step=$s" `
        --swipe '540,1800,540,600,150' --wait 300 `
        --swipe '540,1800,540,600,150' --wait 300 `
        --swipe '540,1800,540,600,150' --frames 240 `
        --dump-inspect $fling --shot (Join-Path $Out "step$s-fling.bmp") |
        Out-File (Join-Path $Out "step$s-fling.log")
    $flingSec = ((Get-Date) - $t0).TotalSeconds

    $idleStats  = Select-String -Path (Join-Path $Out "step$s-idle.log")  -Pattern 'frame stats' | Select-Object -Last 1
    $flingStats = Select-String -Path (Join-Path $Out "step$s-fling.log") -Pattern 'frame stats' | Select-Object -Last 1
    '{0}: idle run {1:N1} s  [{2}]' -f $s, $idleSec, $(if ($idleStats) { $idleStats.Line } else { 'no frame stats' })
    '{0}: fling run {1:N1} s  [{2}]' -f $s, $flingSec, $(if ($flingStats) { $flingStats.Line } else { 'no frame stats' })
}
