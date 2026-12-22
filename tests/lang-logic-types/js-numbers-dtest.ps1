<#
.SYNOPSIS
    Numbers as JavaScript writes them (2026-10-24): toFixed() takes a
    tie up, a real turned into text keeps JavaScript's spelling ("0.00005",
    "Infinity"), and Dil.tint() composes the alpha. A dil::test probe, built and
    run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\js-numbers-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'js-numbers-probe.dil' -Cpp 'js_numbers_probe_dtest.cpp'
exit $LASTEXITCODE
