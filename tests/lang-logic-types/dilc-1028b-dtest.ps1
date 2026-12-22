<#
.SYNOPSIS
    What the second dilc review of 2026-10-28 fixed, as the generated code
    runs it: operands and arguments evaluated left to right, an indexed
    assignment's index before its value, NaN false, Math.PI a double, constant
    division by zero, `a || b` over two values, escaped quotes in interpolation
    holes, and Number(), toFixed(), Math.max and big numbers as JavaScript
    has them. A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\dilc-1028b-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'dilc-1028b-probe.dil' -Cpp 'dilc_1028b_probe_dtest.cpp'
exit $LASTEXITCODE
