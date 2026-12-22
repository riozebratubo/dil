<#
.SYNOPSIS
    What the dilc review of 2026-11-11 fixed, as the generated code runs
    it: a property reading what a Column of `for` rows measures to follows
    the rows in the frame they change, what reads such a property follows it
    when a block makes copies, removeAt takes its index before the walk
    down to its list, a size is measured again once the copies inside it
    have run, and a place a binding read is compared with what it read.
    A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\dilc-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'dilc-1111-probe.dil' -Cpp 'dilc_1111_probe_dtest.cpp'
exit $LASTEXITCODE
