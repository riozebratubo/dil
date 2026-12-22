<#
.SYNOPSIS
    Controls review 2026-11-24c (pass 41): StackView z-order, Tumbler fade, finger press not hover,
    popup enter/exit fades and small rounded boxes snapped to whole pixels.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1124c-dtest.ps1
    .\tests\controls-core\review-1124c-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1124c-probe.dil' -Cpp 'review_1124c_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
