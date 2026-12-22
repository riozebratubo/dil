<#
.SYNOPSIS
    Controls review 2026-11-24b (pass 40): a SwipeDelegate round trip lands
    where it began, a checked DelayButton has no sweep, and the colour pairs
    the contrast audit measured read.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1124b-dtest.ps1
    .\tests\controls-core\review-1124b-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1124b-probe.dil' -Cpp 'review_1124b_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
