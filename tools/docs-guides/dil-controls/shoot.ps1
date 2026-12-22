<#
.SYNOPSIS
    Photographs samples\controlsgallery for docs\dil_controls\images.

.DESCRIPTION
    For each style: builds the gallery's variant (build.ps1, once, which also
    configures the preview), builds its preview, then runs dil-preview once per
    shot -- a component of gallery.dil, optionally with --set values -- and
    writes BMPs into tools\docs-guides\dil-controls\shots\<style>\. bmp2png.py
    then crops and converts them into docs\dil_controls\images\.

    The shot list is below. A shot is "name|Component|extra preview args".

.EXAMPLE
    .\tools\docs-guides\dil-controls\shoot.ps1
    .\tools\docs-guides\dil-controls\shoot.ps1 -Styles fluent -NoBuild
    .\tools\docs-guides\dil-controls\shoot.ps1 -Styles material -Only popups-menu
#>
param(
    [string[]] $Styles = @('material', 'simple', 'material2', 'fluent', 'cupertino', 'materialyou'),
    [switch]   $NoBuild,
    [string[]] $Only = @(),
    # Shots for every style; the rest only for $Primary.
    [string]   $Primary = 'material'
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$here = $PSScriptRoot

# Taken in every style: the pages where the styles differ most.
$everyStyle = @(
    'buttons|GalleryButtons|',
    'checks|GalleryChecks|',
    'text|GalleryText|',
    'sliders|GallerySliders|',
    'indicators|GalleryIndicators|',
    'delegates|GalleryDelegates|',
    'popups-menu|GalleryPopups|--set show=3',
    'popups-dialog|GalleryPopups|--set show=2',
    'containers|GalleryContainers|'
)
# Taken in the primary style only.
$primaryOnly = @(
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

foreach ($style in $Styles) {
    $build = Join-Path $root "build\arm64-v8a-controlsgallery-$style"
    $exe = Join-Path $build 'dil-preview\bin\dil-preview.exe'
    if (-not $NoBuild) {
        if (-not (Test-Path (Join-Path $build 'CMakeCache.txt'))) {
            & (Join-Path $root 'build.ps1') -Project (Join-Path $root 'samples\controlsgallery') -Variant $style
            if ($LASTEXITCODE) { throw "build.ps1 failed for $style" }
        }
        & (Join-Path $root 'tools\preview.ps1') -Project (Join-Path $root 'samples\controlsgallery') -Variant $style -BuildOnly -NoFont
        if ($LASTEXITCODE) { throw "preview build failed for $style" }
    }
    $out = Join-Path $here "shots\$style"
    New-Item -ItemType Directory -Force $out | Out-Null

    $shots = $everyStyle
    if ($style -eq $Primary) { $shots = $shots + $primaryOnly }
    foreach ($s in $shots) {
        $name, $component, $extra = $s.Split('|')
        if ($Only.Count -and -not ($Only -contains $name)) { continue }
        $bmp = Join-Path $out "$name.bmp"
        $pargs = @($component, '--device', '2', '--no-watch', '--no-font-pull', '--frames', '90', '--shot', $bmp)
        if ($extra) { $pargs += $extra.Split(' ') }
        Write-Host "$style  $name  $($pargs -join ' ')"
        & $exe @pargs | Out-Null
        if (-not (Test-Path $bmp)) { Write-Host "  no shot written" -ForegroundColor Yellow }
    }
}

python (Join-Path $here 'bmp2png.py')
