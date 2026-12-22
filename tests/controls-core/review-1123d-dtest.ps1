<#
.SYNOPSIS
    Controls review 2026-11-23d: controls destroyed while active (a popup up,
    a press held, a drag under way), rows and children going while in use, and
    what a control is given changing under a press or the focus.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1123d-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1123d-probe.dil' -Cpp 'review_1123d_probe_dtest.cpp'
exit $LASTEXITCODE
