<#
.SYNOPSIS
    Two fingers on the controls, Space and the pointer on one button, and a
    SwipeDelegate given a height: the second controls review of 2026-11-15.
    A second finger landing on a control that holds a press goes nowhere (it
    used to press what lay behind), a press made two ways is one click, and a
    row given a height fills it.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\touch-1115-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'touch-1115-probe.dil' -Cpp 'touch_1115_probe_dtest.cpp'
exit $LASTEXITCODE
