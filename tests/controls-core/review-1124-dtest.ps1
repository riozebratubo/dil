<#
.SYNOPSIS
    Controls review 2026-11-24 (pass 39): path independence -- a theme or
    accent changed live, a window resized, popups at every edge -- against
    the same state built directly.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1124-dtest.ps1
    .\tests\controls-core\review-1124-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1124-probe.dil' -Cpp 'review_1124_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
