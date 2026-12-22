<#
.SYNOPSIS
    The DIL framework review of 2026-11-15, as the runtime and the generated
    code run it: a page of controls is the same driven by a mouse or a finger,
    at any display scale, with frames between its events, and on a machine
    that has been up for weeks; popups over each other keep their order and
    what is under them; a state leaves for the element's own height binding.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\regress\framework-1115\framework-1115-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1115' -Dil 'framework-1115.dil' -Cpp 'framework_1115_dtest.cpp'
exit $LASTEXITCODE
