<#
.SYNOPSIS
    Arithmetic and Math.* as JavaScript answers them (2026-11-05f): each
    probe property against what the reference run logs for the same expression. A
    dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\js-math-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'js-math-probe.dil' -Cpp 'js_math_probe_dtest.cpp'
exit $LASTEXITCODE
