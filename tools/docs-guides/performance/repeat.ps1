<#
.SYNOPSIS
    Runs each perfguide step several times, still and flung, and prints only
    src/frame_stats.cpp's line for each run -- the timing half of measure.ps1,
    repeated because desktop timings are noisy (other builds, the GPU's clock).
.EXAMPLE
    .\tools\docs-guides\performance\repeat.ps1 -Reps 3
#>
param(
    [int[]] $Steps = @(1, 2, 3, 4, 5),
    [int]   $Reps  = 3
)

$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
$exe  = Join-Path $root 'build\arm64-v8a-perfguide\dil-preview\bin\dil-preview.exe'
$tmp  = Join-Path $root 'build\perfguide-measure\repeat.bmp'

foreach ($s in $Steps) {
    for ($r = 1; $r -le $Reps; $r++) {
        $line = & $exe --no-panel --frame-time 16ms --set "step=$s" --frames 200 --shot $tmp |
            Select-String 'frame stats'
        "step $s still  #$r  $line"
        $line = & $exe --no-panel --frame-time 16ms --set "step=$s" `
            --swipe '540,1800,540,600,150' --wait 300 `
            --swipe '540,1800,540,600,150' --wait 300 `
            --swipe '540,1800,540,600,150' --frames 240 --shot $tmp |
            Select-String 'frame stats'
        "step $s flung  #$r  $line"
    }
}

# Step 5's slow job, tapped (the Rank button, device px), on the frame thread
# and then on a thread of its own. The shot shows how long the job took.
foreach ($t in 'false', 'true') {
    for ($r = 1; $r -le $Reps; $r++) {
        $shot = Join-Path $root "build\perfguide-measure\rank-$t.bmp"
        $line = & $exe --no-panel --frame-time 16ms --set step=5 --set "threaded=$t" `
            --tap '1035,349' --frames 300 --shot $shot |
            Select-String 'frame stats'
        "rank threaded=$t  #$r  $line"
    }
}
