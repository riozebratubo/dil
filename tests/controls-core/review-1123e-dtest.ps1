<#
.SYNOPSIS
    Controls review 2026-11-23e: a screen's handlers fighting the control that
    called them (veto, clamp, reformat, re-open, model swapped or emptied, the
    control taken away from inside its own signal), and the pressed() signal.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1123e-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1123e-probe.dil' -Cpp 'review_1123e_probe_dtest.cpp'
exit $LASTEXITCODE
