<#
.SYNOPSIS
    The dilc review of 2026-11-01's accessibility case: a screen reader starting
    reaches the Accessible.name of a component held by one that names nothing
    itself, and of one in a block's copies. A dil::test probe built with
    --accessibility by tests\regress\dtest-run.ps1 (not in the material bundle,
    which is built without it).

.EXAMPLE
    .\tests\lang-logic-types\dilc-1101-names-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'dilc-1101-names-probe.dil' -Cpp 'dilc_1101_names_dtest.cpp' -Accessibility
exit $LASTEXITCODE
