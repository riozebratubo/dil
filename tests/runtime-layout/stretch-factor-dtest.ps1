<#
.SYNOPSIS
    Layout.horizontalStretchFactor / verticalStretchFactor share room
    layouts do (review 2026-11-05f). A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\stretch-factor-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'stretch-factor-probe.dil' -Cpp 'stretch_factor_probe_dtest.cpp'
exit $LASTEXITCODE
