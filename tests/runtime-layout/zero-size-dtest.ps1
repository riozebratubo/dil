<#
.SYNOPSIS
    Row, Column, Grid and Flow leave out a child with no width or no height, as
    the positioners do (2026-10-24): no room, cell or spacing. A dil::test
    probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\zero-size-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'zero-size-probe.dil' -Cpp 'zero_size_probe_dtest.cpp'
exit $LASTEXITCODE
