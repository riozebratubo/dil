<#
.SYNOPSIS
    What the renderer draws, as pixels against (from the rendering
    review of 2026-10-24): hard-edged gradients, the order of a transform:
    list, a scaled layer wider than the screen, Desaturate's grey and
    MultiEffect's colour order; and from the review of 2026-10-25, Canvas
    clearRect inside a clip, isPointInPath under a transform and conical
    gradients, ConicalGradient and RadialGradient items, and a
    PathCurve after a PathLine; from its third pass, a gradient rectangle's
    edges, borders wider than their radius or under an opacity, Image.Pad's
    offset and a Canvas line after closePath; from the review of 2026-10-26,
    a radial gradient with its focus outside, an odd dash pattern,
    BorderImage mirror, a gradient under an opaque rounded border and
    Image.AlignRight. Built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\render-probe-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'render-probe.dil' -Cpp 'render_probe_dtest.cpp'
exit $LASTEXITCODE
