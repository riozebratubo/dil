<#
.SYNOPSIS
    A sheet in an overlay that starts hidden (samples/calculator's settings,
    2026-12-13): every binding reading the overlay's size follows it once
    shown. A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-models-views\sheet-shown-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-models-views' -Dil 'sheet-shown-probe.dil' -Cpp 'sheet_shown_probe_dtest.cpp'
exit $LASTEXITCODE
