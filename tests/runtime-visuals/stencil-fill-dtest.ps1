<#
.SYNOPSIS
    Fills by stencil and cover (Shape.CurveRenderer, Canvas.FramebufferObject),
    read back as pixels from a real GL frame beside the same fills cut into
    triangles on the CPU: a self-crossing star under both fill rules, the star
    scaled, a 200-point Canvas circle, and one layer for each such fill. Built
    and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\stencil-fill-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'stencil-fill.dil' -Cpp 'stencil_fill_dtest.cpp'
exit $LASTEXITCODE
