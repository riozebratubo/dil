<#
.SYNOPSIS
    Controls review 2026-11-25 (pass 43): controls keep their drag on a page that scrolls the same
    way (SwipeView, Flickable), the wheel passes a sideways SwipeView, a TextArea selects from below
    its text, and right to left: TimePicker hour first, editable ComboBox text, a dialog's arrows;
    a ComboBox list scrolled back shows its top padding.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1125-dtest.ps1
    .\tests\controls-core\review-1125-dtest.ps1 -Style simple
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1125-probe.dil' -Cpp 'review_1125_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
