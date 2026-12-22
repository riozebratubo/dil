<#
.SYNOPSIS
    Dil.locale(name), Locale's properties and names, toLocaleString(locale,
    format, precision) and Number.fromLocaleString in DIL code (review
    2026-11-05f). A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\lang-logic-types\locale-names-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\lang-logic-types' -Dil 'locale-names-probe.dil' -Cpp 'locale_names_dtest.cpp'
exit $LASTEXITCODE
