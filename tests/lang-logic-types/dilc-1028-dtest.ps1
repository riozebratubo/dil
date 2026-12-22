<#
.SYNOPSIS
    What the dilc review of 2026-10-28 fixed, as the generated code runs it:
    reals as doubles, wrapping ints, map keys written with their default
    value, compound assignments that evaluate their index once, the operators
    DIL lacked, a component's own signal on its root, and StackView's
    initialItem given a Component. A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\dilc-1028-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'dilc-1028-probe.dil' -Cpp 'dilc_1028_probe_dtest.cpp'
exit $LASTEXITCODE
