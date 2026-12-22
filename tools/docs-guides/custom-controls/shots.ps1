<#
.SYNOPSIS
    Preview screenshots for docs/CUSTOM_CONTROLS_AND_STYLES.md, from
    samples/customstyleguide, as PNGs into docs/images/custom-controls.

    Each variant has to be built first:
        .\build.ps1 samples\customstyleguide -Variant <v>
        .\tools\preview.ps1 -Project samples\customstyleguide -Variant <v> -BuildOnly -NoFont

.PARAMETER Variant
    material (the default): the chips, buttons and theme pages, light and dark.
    Any other variant (fluent, cupertino, brand, ...): its controls page only.
#>
param([string] $Variant = 'material')

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$out  = Join-Path $root 'docs\images\custom-controls'
$raw  = Join-Path $PSScriptRoot 'shots'
New-Item -ItemType Directory -Force $out, $raw | Out-Null
$pv = Join-Path $root "build\arm64-v8a-customstyleguide-$Variant\dil-preview\bin\dil-preview.exe"
if (-not (Test-Path $pv)) { throw "not built: $pv" }
$common = @('--no-panel', '--no-watch', '--no-font-pull', '--zoom', '0.4', '--frames', '20')

if ($Variant -eq 'material') {
    $shots = @(
        @{ name = 'chips-material';   args = @('--set', 'page=0') },
        @{ name = 'buttons-material'; args = @('--set', 'page=1') },
        @{ name = 'theme-light';      args = @('--set', 'page=2') },
        @{ name = 'theme-dark';       args = @('--set', 'page=2', '--set', 'dark=true') },
        @{ name = 'controls-material'; args = @('--set', 'page=3') }
    )
} else {
    $shots = @(@{ name = "controls-$Variant"; args = @('--set', 'page=3') })
}

foreach ($s in $shots) {
    $bmp = Join-Path $raw "$($s.name).bmp"
    Remove-Item $bmp -ErrorAction SilentlyContinue
    & $pv @($s.args + $common + @('--shot', $bmp)) | Out-Null
    if (Test-Path $bmp) {
        python (Join-Path $PSScriptRoot 'bmp2png.py') $bmp (Join-Path $out "$($s.name).png")
        "shot  $($s.name)"
    } else { "NO SHOT  $($s.name)" }
}
