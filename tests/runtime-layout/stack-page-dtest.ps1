<#
.SYNOPSIS
    A StackLayout's page shown for the first time is laid out in the frame its
    index names it, whoever writes the index and whatever else changes
    (review 2026-11-14d). A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\stack-page-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'stack-page-probe.dil' -Cpp 'stack_page_probe_dtest.cpp'
exit $LASTEXITCODE
