<#
.SYNOPSIS
    Screenshots of samples/calculator in the desktop preview, driven by taps:
    the scenarios used to check the motion while building it.

.DESCRIPTION
    Positions are written in dp (the preview's first device preset is 2.8125
    device px per dp) and turned into the device px `--tap` wants. Each
    scenario writes build\calc-shots\<name>.bmp and a .png beside it.

.EXAMPLE
    .\tools\calculator\shots.ps1                # all of them
    .\tools\calculator\shots.ps1 -Only answer
#>
param([string] $Only = '', [double] $Scale = 2.8125)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe  = Join-Path $root 'build\arm64-v8a-calculator\dil-preview\bin\dil-preview.exe'
$out  = Join-Path $root 'build\calc-shots'
New-Item -ItemType Directory -Force $out | Out-Null

function Tap([double] $xdp, [double] $ydp) { '--tap'; "{0},{1}" -f [int]($xdp * $Scale), [int]($ydp * $Scale) }
function Swipe([double] $x0, [double] $y0, [double] $x1, [double] $y1, [int] $ms = 300) {
    '--swipe'; "{0},{1},{2},{3},{4}" -f [int]($x0 * $Scale), [int]($y0 * $Scale), [int]($x1 * $Scale), [int]($y1 * $Scale), $ms
}

# The simple pad in portrait, sci off (centres in dp, from a shot at 1.0433 px/dp).
$col = @(60, 165, 268, 371)
$row = @(443, 545, 648, 750, 853)
function K([string] $label) {
    $grid = @{ 'AC' = @(0,0); 'back' = @(0,1); '%' = @(0,2); '/' = @(0,3)
               '7' = @(1,0); '8' = @(1,1); '9' = @(1,2); '*' = @(1,3)
               '4' = @(2,0); '5' = @(2,1); '6' = @(2,2); '-' = @(2,3)
               '1' = @(3,0); '2' = @(3,1); '3' = @(3,2); '+' = @(3,3)
               'neg' = @(4,0); '0' = @(4,1); '.' = @(4,2); '=' = @(4,3) }
    $rc = $grid[$label]
    Tap $col[$rc[1]] $row[$rc[0]]
}

$scenarios = [ordered]@{
    'portrait'  = @()
    'typing'    = @((K '1'), (K '2'), (K '3'), (K '4'), (K '5'), (K '+'), (K '6'), (K '7'), '--shot-delay', '2.5')
    'answer'    = @((K '6'), (K '*'), (K '7'), (K '='), '--shot-delay', '2.2')
    'confetti'  = @((K '6'), (K '*'), (K '7'), (K '='), '--shot-delay', '1.75')
    'error'     = @((K '1'), (K '/'), (K '0'), (K '='), '--shot-delay', '1.15')
    'ripple'    = @((K '5'), '--shot-delay', '0.45')
    'ripple-corner' = @((Tap 140 625), '--shot-delay', '0.42')
    'sci'       = @((Tap 260 72), '--shot-delay', '2.0')
    'sci-mid'   = @((Tap 260 72), '--shot-delay', '0.62')
    'landscape' = @('--landscape', '--shot-delay', '2.0')
    'history'   = @((K '2'), (K '+'), (K '2'), (K '='), (K '9'), (K '*'), (K '9'), (K '='), (Tap 32 72), '--shot-delay', '3.4')
    'settings'  = @((Tap 383 72), '--shot-delay', '1.6')
}

$ErrorActionPreference = 'Continue'   # the preview logs to stderr
foreach ($name in $scenarios.Keys) {
    if ($Only -and $name -ne $Only) { continue }
    $bmp  = Join-Path $out "$name.bmp"
    $args = @('--no-watch', '--no-font-pull', '--zoom', '0.4', '--wait', '160') + $scenarios[$name] + @('--shot', $bmp)
    & $exe @args 2>&1 | Where-Object { "$_" -match 'wrote|error|warning' }
    python -c "from PIL import Image; Image.open(r'$bmp').save(r'$($bmp -replace '\.bmp$', '.png')')"
}
