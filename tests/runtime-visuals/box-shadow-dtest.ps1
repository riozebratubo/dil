<#
.SYNOPSIS
    Box shadows worked out per pixel, read back as pixels from a real GL frame:
    RectangularShadow against the reference's (recorded),
    and the shadows a Rectangle's Layer.Shadow, a shadow-only MultiEffect and
    a Canvas fillRect now draw without a layer against the layer blur they
    replace; and which of them still need a layer. Built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\box-shadow-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'box-shadow.dil' -Cpp 'box_shadow_dtest.cpp'
exit $LASTEXITCODE
