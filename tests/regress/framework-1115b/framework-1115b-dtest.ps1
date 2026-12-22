<#
.SYNOPSIS
    The DIL framework review of 2026-11-15, second pass: a host that sleeps
    until DIL asks for a frame shows what one drawing every frame shows.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\regress\framework-1115b\framework-1115b-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1115b' -Dil 'framework-1115b.dil' -Cpp 'framework_1115b_dtest.cpp'
exit $LASTEXITCODE
