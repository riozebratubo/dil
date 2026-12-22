<#
.SYNOPSIS
    A ListView's current row against the reference Quick, from the review of 2026-11-11g:
    the last row reaching a StrictlyEnforceRange range, the header and footer
    coming into view with the first and the last row, and Up or
    decrementCurrentIndex() with no current row.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-models-views\listnav-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-models-views' -Dil 'listnav-1111-probe.dil' -Cpp 'listnav_1111_probe_dtest.cpp'
exit $LASTEXITCODE
