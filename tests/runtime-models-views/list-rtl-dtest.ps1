<#
.SYNOPSIS
    ListView and GridView right to left (layoutDirection, LayoutMirroring) as
    the reference places them (review 2026-11-05f). A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-models-views\list-rtl-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-models-views' -Dil 'list-rtl-probe.dil' -Cpp 'list_rtl_probe_dtest.cpp'
exit $LASTEXITCODE
