<#
.SYNOPSIS
    A TopToBottom Flow is as wide as the columns it draws at its height, so a
    Row places what follows it after them (review 2026-11-21d). A dil::test
    probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\flow-columns-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'flow-columns-probe.dil' -Cpp 'flow_columns_probe_dtest.cpp'
exit $LASTEXITCODE
