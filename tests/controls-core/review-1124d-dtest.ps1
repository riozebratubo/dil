<#
.SYNOPSIS
    Controls review 2026-11-24d (pass 42): ComboBox press, Dial and SwipeDelegate hover, one-line
    text boxes on the same rows, keyboard focus on indicators and delegates, flat press in dark,
    empty Button height, touch handles and bar in the field's colours.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1124d-dtest.ps1
    .\tests\controls-core\review-1124d-dtest.ps1 -Style simple
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1124d-probe.dil' -Cpp 'review_1124d_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
