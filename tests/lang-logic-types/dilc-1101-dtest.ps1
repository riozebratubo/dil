<#
.SYNOPSIS
    What the dilc review of 2026-11-01 fixed, as the generated code runs it: a
    derived handler's parameters merged under the base's names in one pass,
    \u{...} in a template literal, Clipboard.* reaching a computed global and a
    page held hidden, and `if / else if` chains picked once per recompute. A
    dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\dilc-1101-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'dilc-1101-probe.dil' -Cpp 'dilc_1101_probe_dtest.cpp'
exit $LASTEXITCODE
