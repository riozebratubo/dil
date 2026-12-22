<#
.SYNOPSIS
    The DIL framework review of 2026-11-04 (whole-DIL read): GridLayout's
    placement, and string literals' escapes as JavaScript's. A
    dil::test probe, built and run by tests\regress\dtest-run.ps1 (and by
    tests\regress\probes-material-bundle.ps1).

.EXAMPLE
    .\tests\regress\framework-1104\framework-1104-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1104' -Dil 'framework-1104.dil' -Cpp 'framework_1104_dtest.cpp'
exit $LASTEXITCODE
