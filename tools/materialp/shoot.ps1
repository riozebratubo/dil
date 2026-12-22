<#
.SYNOPSIS
    Shoots the controls gallery in one style, every shot that
    tests\snapshots\images\material2-before holds, into tools\materialp\shots\<style>.

.DESCRIPTION
    The same shot list as tools\docs-guides\dil-controls\shoot.ps1, without its
    last step (bmp2png.py rewrites docs\dil_controls\images). Builds the preview
    unless -NoBuild.

.EXAMPLE
    .\tools\materialp\shoot.ps1 -Style material2
    .\tools\materialp\shoot.ps1 -Style materialp -NoBuild -Only buttons,checks
#>
param(
    [Parameter(Mandatory)] [string] $Style,
    [switch]   $NoBuild,
    [string[]] $Only = @()
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path

$shots = @(
    'buttons|GalleryButtons|',
    'checks|GalleryChecks|',
    'text|GalleryText|',
    'sliders|GallerySliders|',
    'indicators|GalleryIndicators|',
    'delegates|GalleryDelegates|',
    'popups-menu|GalleryPopups|--set show=3',
    'popups-dialog|GalleryPopups|--set show=2',
    'containers|GalleryContainers|',
    'buttons-dark|GalleryButtons|--set dark=true',
    'checks-dark|GalleryChecks|--set dark=true',
    'code|GalleryCode|',
    'time|GalleryTime|',
    'time24|GalleryTime24|',
    'probe-tumbler|ProbeTumblerNoWrap|',
    'color|GalleryColor|',
    'color-dialog|GalleryColor|--set show=1',
    'tooltip|GalleryIndicators|--set show=1',
    'split|GallerySplit|',
    'navigation|GalleryNavigation|',
    'navigation-drawer|GalleryNavigation|--set show=1',
    'stack|GalleryStack|',
    'stack-detail|GalleryStack|--set show=1',
    'popups|GalleryPopups|',
    'popups-popup|GalleryPopups|--set show=1',
    'popups-combo|GalleryPopups|--set show=4',
    'popups-message|GalleryPopups|--set show=5',
    'popups-form|GalleryPopups|--set show=6',
    'delegates-swiped|GalleryDelegates|--swipe 600,688,120,688,250 --frames 120'
)

$build = Join-Path $root "build\arm64-v8a-controlsgallery-$Style"
$exe = Join-Path $build 'dil-preview\bin\dil-preview.exe'
if (-not $NoBuild) {
    if (-not (Test-Path (Join-Path $build 'CMakeCache.txt'))) {
        & (Join-Path $root 'build.ps1') -Project (Join-Path $root 'samples\controlsgallery') -Variant $Style
        if ($LASTEXITCODE) { throw "build.ps1 failed for $Style" }
    }
    & (Join-Path $root 'tools\preview.ps1') -Project (Join-Path $root 'samples\controlsgallery') -Variant $Style -BuildOnly -NoFont
    if ($LASTEXITCODE) { throw "preview build failed for $Style" }
}
$out = Join-Path $PSScriptRoot "shots\$Style"
New-Item -ItemType Directory -Force $out | Out-Null
foreach ($s in $shots) {
    $name, $component, $extra = $s.Split('|')
    if ($Only.Count -and -not ($Only -contains $name)) { continue }
    $bmp = Join-Path $out "$name.bmp"
    if (Test-Path $bmp) { Remove-Item $bmp }
    $pargs = @($component, '--device', '2', '--no-watch', '--no-font-pull', '--frames', '90', '--shot', $bmp)
    if ($extra) { $pargs += $extra.Split(' ') }
    Write-Host "$Style  $name"
    & $exe @pargs | Out-Null
    if (-not (Test-Path $bmp)) { Write-Host "  no shot written" -ForegroundColor Yellow }
}
