<#
.SYNOPSIS
    Screenshots of samples/calculatortheme in the desktop preview, one set per
    built variant (DIL style), driven by taps.

.DESCRIPTION
    Each variant must have been built for Android first (build.ps1
    samples\calculatortheme -Variant <style>, or -Variant all): the preview is that
    build directory's `preview` target. Shots go to build\calctheme-shots\<variant>-<name>.png.

.EXAMPLE
    .\tests\apps-calculatortheme\shots.ps1                          # every built variant
    .\tests\apps-calculatortheme\shots.ps1 -Variants fluent -Only answer
#>
param([string[]] $Variants = @(), [string] $Only = '', [switch] $NoBuild)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $root 'tools\variants.ps1')
if (-not $Variants.Count) { $Variants = Get-DilVariants (Join-Path $root 'samples\calculatortheme') $root }
$out = Join-Path $root 'build\calctheme-shots'
New-Item -ItemType Directory -Force $out | Out-Null

$cmakeDir = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'Android\Sdk\cmake') -Directory |
    Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } | Select-Object -Last 1 -ExpandProperty FullName
$cmake = Join-Path $cmakeDir 'bin\cmake.exe'

# Positions are measured on the shots themselves: the simple pad's key centres
# in portrait, sci off, the tool bar's buttons and tabs. The preview fits
# --zoom 0.4 down to 1.0433 shot px per dp on the first preset, whose device
# has 2.8125 px per dp; --tap takes device px.
function Tap([double] $x, [double] $y) { '--tap'; "{0},{1}" -f [int]($x * 2.8125 / 1.0433), [int]($y * 2.8125 / 1.0433) }
function Swipe([double] $x0, [double] $y0, [double] $x1, [double] $y1, [int] $ms = 300) {
    $k = 2.8125 / 1.0433
    '--swipe'; "{0},{1},{2},{3},{4}" -f [int]($x0 * $k), [int]($y0 * $k), [int]($x1 * $k), [int]($y1 * $k), $ms
}
$col = @(60, 170, 280, 388)
$row = @(456, 566, 674, 784, 894)
$barY = 76
function K([string] $label) {
    $grid = @{ 'AC' = @(0,0); 'back' = @(0,1); '%' = @(0,2); '/' = @(0,3)
               '7' = @(1,0); '8' = @(1,1); '9' = @(1,2); '*' = @(1,3)
               '4' = @(2,0); '5' = @(2,1); '6' = @(2,2); '-' = @(2,3)
               '1' = @(3,0); '2' = @(3,1); '3' = @(3,2); '+' = @(3,3)
               'neg' = @(4,0); '0' = @(4,1); '.' = @(4,2); '=' = @(4,3) }
    $rc = $grid[$label]
    Tap $col[$rc[1]] $row[$rc[0]]
}

# `--wait` is a step of its own among the gestures: after a tap that opens the
# drawer, one lets the slide finish before the next press, or the press lands
# on a panel still moving (or on the scrim, which shuts it).
$scenarios = [ordered]@{
    'portrait'  = @()
    'typing'    = @((K '1'), (K '2'), (K '3'), (K '4'), (K '5'), (K '+'), (K '6'), (K '7'), '--shot-delay', '2.5')
    'answer'    = @((K '6'), (K '*'), (K '7'), (K '='), '--shot-delay', '2.0')
    'error'     = @((K '1'), (K '/'), (K '0'), (K '='), '--shot-delay', '2.0')
    'sci'       = @((Tap 300 $barY), '--shot-delay', '1.0')
    'landscape' = @('--landscape')
    'history'   = @((K '2'), (K '+'), (K '2'), (K '='), (K '9'), (K '*'), (K '9'), (K '='), (Tap 24 $barY), '--shot-delay', '1.5')
    'settings'  = @((Tap 430 $barY), '--shot-delay', '1.0')
    # The drawer's first row (9×9) tapped: the drawer shuts, 9×9 is back on the line.
    'reuse'     = @((K '2'), (K '+'), (K '2'), (K '='), (K '9'), (K '*'), (K '9'), (K '='), (Tap 24 $barY), '--wait', '500', (Tap 100 127), '--shot-delay', '1.5')
    # The second row (2+2) swiped aside, which deletes it: one row left.
    'swipe'     = @((K '2'), (K '+'), (K '2'), (K '='), (K '9'), (K '*'), (K '9'), (K '='), (Tap 24 $barY), '--wait', '500', (Swipe 280 173 60 173 300), '--shot-delay', '1.5')
    # A long press on ⌫ clears the line.
    'hold-back' = @((K '1'), (K '2'), (K '3'), (Swipe 170 456 170 456 900), '--shot-delay', '3.0')
}

foreach ($v in $Variants) {
    $build = Join-Path $root "build\arm64-v8a-calculatortheme-$v"
    $exe = Join-Path $build 'dil-preview\bin\dil-preview.exe'
    if (-not (Test-Path (Join-Path $build 'CMakeCache.txt'))) { Write-Host "$v`: not built, skipped"; continue }
    if (-not $NoBuild) {
        & $cmake --build $build --target preview | Out-Null
        if ($LASTEXITCODE) { throw "$v`: the preview did not build" }
    }
    $ErrorActionPreference = 'Continue'   # the preview logs to stderr
    foreach ($name in $scenarios.Keys) {
        if ($Only -and $name -ne $Only) { continue }
        $bmp = Join-Path $out "$v-$name.bmp"
        $args = @('--no-watch', '--no-font-pull', '--zoom', '0.4', '--wait', '160') + $scenarios[$name] + @('--shot', $bmp)
        & $exe @args 2>&1 | Out-Null
        if (Test-Path $bmp) {
            $png = [IO.Path]::ChangeExtension($bmp, '.png')
            Add-Type -AssemblyName System.Drawing
            $img = [Drawing.Image]::FromFile($bmp); $img.Save($png, [Drawing.Imaging.ImageFormat]::Png); $img.Dispose()
            Remove-Item $bmp
            Write-Host "$v-$name.png"
        } else {
            Write-Host "$v-$name`: no shot"
        }
    }
    $ErrorActionPreference = 'Stop'
}
