<#
.SYNOPSIS
    Controls review 2026-11-23b: DatePicker (time row, years' keys, Today/Now,
    wheel and swipe, title), AutocompleteField under a resting mouse,
    BottomSheet (drag cap, detents, late list, no polling), LargeTopAppBar's
    range, and a Text as wide as itself not elided.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\review-1123b-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'review-1123b-probe.dil' -Cpp 'review_1123b_probe_dtest.cpp'
exit $LASTEXITCODE
