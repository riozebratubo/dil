<#
.SYNOPSIS
    Controls review 2026-11-23f: controls at a large text size (200%, and a
    change while the screen is up), and menus growing to their rows.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1123f-dtest.ps1
    .\tests\controls-core\review-1123f-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1123f-probe.dil' -Cpp 'review_1123f_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
