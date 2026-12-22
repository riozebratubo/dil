<#
.SYNOPSIS
    A wheel that comes in parts of a notch (a touchpad), the time picker's spin
    boxes, and a CodeView's tabs: the third controls review of 2026-11-15.
    Ten tenths of a notch are one step (each tenth used to be one), the spin
    boxes go round the clock, and a tab is columns, not a Text's own tab stop.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\wheel-1115-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'wheel-1115-probe.dil' -Cpp 'wheel_1115_probe_dtest.cpp'
exit $LASTEXITCODE
