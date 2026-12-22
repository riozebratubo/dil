<#
.SYNOPSIS
    What the renderer draws, from the rendering review's fourth pass of
    2026-10-25, read back as pixels from a real GL frame: a stencil fill's
    layer told apart by its fill rule, a layer on whole pixels, Layer.Shadow
    without its layer (a child over the corners, mixed radii), a scaled
    picture with no halo, an editor's glyphs holding still as a selection
    splits its line, a picture shrunk to its sourceSize with no dark edge,
    and a Text.Outline as wide on every side. Built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\render-review-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'render-review.dil' -Cpp 'render_review_dtest.cpp'
exit $LASTEXITCODE
