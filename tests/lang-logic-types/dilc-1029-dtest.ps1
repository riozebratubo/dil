<#
.SYNOPSIS
    What the dilc review of 2026-10-29 fixed, as the generated code runs
    it: an int sum and an index keep their operands left to right, an index
    that calls a function is taken before the value, a three-part for runs
    its step on continue and accepts a body ending in continue, break or
    return, an enum local starts at its first value, an argument naming
    stored state is a copy for a callee that writes it, and writing part of
    a property runs its on<Prop>Changed. A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\dilc-1029-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'dilc-1029-probe.dil' -Cpp 'dilc_1029_probe_dtest.cpp'
exit $LASTEXITCODE
