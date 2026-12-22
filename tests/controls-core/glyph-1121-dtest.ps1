<#
.SYNOPSIS
    icon.glyph / icon.family on the controls' labels:
    the glyph sits in the picture's box, takes icon.color, loses to a picture,
    costs a label without one nothing, and is drawn when given later.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\glyph-1121-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'glyph-1121-probe.dil' -Cpp 'glyph_1121_probe_dtest.cpp'
exit $LASTEXITCODE
