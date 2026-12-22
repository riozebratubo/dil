<#
.SYNOPSIS
    Controls review 2026-11-23c: PullToRefresh / BottomSheet keep a view
    swapped for another, AutocompleteField's highlight after typing and under
    a resting mouse, DatePicker's swipe inside a wide day.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1123c-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1123c-probe.dil' -Cpp 'review_1123c_probe_dtest.cpp'
exit $LASTEXITCODE
