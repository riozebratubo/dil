# Runs a built Windows app for a few seconds at each of several frame costs and
# prints how its host paced the frames: the frames shown a second, the divisor
# (dil::FrameDivisor: every how many refreshes a frame is shown) and whether
# the animations' clock kept up with the wall clock.
#
#   tools\dil-pacing\host-pacing-test.ps1 -Exe out\calculator-win64\calculator.exe -Id calculator
#       [-Costs 0,3,7,12,18] [-Seconds 6] [-Env @{ DIL_NO_WAITABLE = '1' }]
#
# The app has to animate on its own once it is up (the calculator sample's
# moving background does): nothing is clicked. Each frame is made to take
# -Costs ms longer through DIL_FRAME_COST_MS, the frame log (DIL_FRAMES=1) goes
# to the app's log file (--log), and its "dilframe" lines are read back.
# Works for a DIL app and an rdil one alike: both hosts read the same switches.
param(
    [Parameter(Mandatory)][string] $Exe,
    [Parameter(Mandatory)][string] $Id,
    [double[]] $Costs = @(0, 3, 7, 12, 18),
    [int] $Seconds = 6,
    [hashtable] $Env = @{}
)
$ErrorActionPreference = 'Stop'
$log = Join-Path $env:LOCALAPPDATA "$Id\logs\$Id.log"
foreach ($cost in $Costs) {
    if (Test-Path $log) { Remove-Item $log -Force }
    $env:DIL_FRAMES = '1'
    $env:DIL_FRAME_COST_MS = "$cost"
    foreach ($k in $Env.Keys) { Set-Item "Env:$k" $Env[$k] }
    $p = Start-Process $Exe -ArgumentList '--log' -PassThru
    Start-Sleep -Seconds $Seconds
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep -Milliseconds 800 }
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
    Remove-Item Env:DIL_FRAMES, Env:DIL_FRAME_COST_MS
    foreach ($k in $Env.Keys) { Remove-Item "Env:$k" }
    "=== each frame $cost ms longer"
    if (-not (Test-Path $log)) { '  (no log written)'; continue }
    $lines = Get-Content $log
    $lines | Select-String 'frames are shown every' | ForEach-Object { '  ' + ($_.Line -replace '^.*?: ', '') }
    # The seconds in the middle of the run: the first one has the launch in it.
    $built = @($lines | Select-String 'dilframe: built ')
    $pace  = @($lines | Select-String 'dilframe: pace: ')
    $from = [Math]::Min(1, [Math]::Max(0, $built.Count - 1))
    for ($i = $from; $i -lt $built.Count; ++$i) {
        $b = $built[$i].Line
        $shown = if ($b -match 'shown (\d+)') { $Matches[1] } else { '?' }
        $skip  = if ($b -match 'skipped (\d+)') { $Matches[1] } else { '?' }
        $pc    = if ($i -lt $pace.Count) { $pace[$i].Line -replace '^.*pace: ', '' } else { '' }
        "  shown $shown skipped $skip | $pc"
    }
}
