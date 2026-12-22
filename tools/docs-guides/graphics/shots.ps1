<#
.SYNOPSIS
    docs/GRAPHICS.md: shoots every step of samples\graphicsguide in the preview
    and writes the PNGs the guide embeds into docs\images\graphics\.

.DESCRIPTION
    Runs the already built preview (build .\tools\preview.ps1 -Project
    samples\graphicsguide -BuildOnly first) once per step at --zoom 0.5 with a fixed
    frame time, so animations land in the same place every run; then crops each
    BMP to the card with bmp2png.py. The BMPs stay in build\docs-graphics\.

.EXAMPLE
    .\tools\docs-guides\graphics\shots.ps1
    .\tools\docs-guides\graphics\shots.ps1 -Steps 2 -Extra '--tap','610,716'
    .\tools\docs-guides\graphics\shots.ps1 -Steps 9 -Frames 40 -Extra '--tap','506,433'

    The guide's pictures were made with: all steps plain, then step 2 with the
    tap above (bar 5 picked, the rest dimmed) and step 9 with the tap above,
    shot mid-turn.
#>
[CmdletBinding()]
param(
    [int[]]    $Steps = @(1, 2, 3, 4, 5, 6, 7, 8, 9),
    [string[]] $Extra = @(),
    [string]   $Suffix = '',
    [int]      $Frames = 90,
    [string]   $Renderer = ''
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$exe  = Join-Path $root 'build\arm64-v8a-graphicsguide\dil-preview\bin\dil-preview.exe'
$bmps = Join-Path $root 'build\docs-graphics'
$pngs = Join-Path $root 'docs\images\graphics'
New-Item -ItemType Directory -Force $bmps, $pngs | Out-Null

# What to keep of each shot, in its own pixels (the preview fits zoom 0.5 down
# to 0.371 on this machine: about 1.04 px a dp, under a 46 px status bar): the
# step label and the card, taller on step 7. --tap takes device px; see bmp2png.py.
$boxes = @{ 7 = '8,50,453,460' }

foreach ($s in $Steps) {
    $bmp = Join-Path $bmps "step$s$Suffix.bmp"
    $png = Join-Path $pngs "step$s$Suffix.png"
    $args = @('--no-font-pull', '--zoom', '0.5', '--frame-time', '16ms', '--frames', "$Frames",
              '--set', "step=$s") + $Extra
    if ($Renderer) { $args += @('--renderer', $Renderer) }
    & $exe @args --shot $bmp | Out-Null
    $box = if ($boxes.ContainsKey($s)) { $boxes[$s] } else { '8,50,453,382' }
    python (Join-Path $PSScriptRoot 'bmp2png.py') $bmp $png $box
}
