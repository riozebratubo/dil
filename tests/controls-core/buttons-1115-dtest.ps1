<#
.SYNOPSIS
    Every button-like control through the same gestures, from the controls
    review of 2026-11-15: a tap, a click, a press taken away (let go elsewhere,
    cancelled, disabled or hidden under the finger), Space and click() say the
    same on all fourteen; a finger's press holds while a mouse rests elsewhere
    in the window; a MenuItem says clicked; a wrapped Button keeps its weight.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\buttons-1115-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'buttons-1115-probe.dil' -Cpp 'buttons_1115_probe_dtest.cpp'
exit $LASTEXITCODE
