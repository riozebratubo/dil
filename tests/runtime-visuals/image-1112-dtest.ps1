<#
.SYNOPSIS
    Image against the reference 6.12, from the review of 2026-11-12e: a mirrored
    tiling turns over all that shows, a mirrored Image.Pad in a box narrower
    than its picture turns over the part that shows, and PreserveAspectFit
    with one side given works out the other. A dil::test probe, built and run
    by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\image-1112-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'image-1112-probe.dil' -Cpp 'image_1112_probe_dtest.cpp'
exit $LASTEXITCODE
