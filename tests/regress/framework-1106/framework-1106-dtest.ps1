<#
.SYNOPSIS
    The DIL framework review of 2026-11-06 (whole-DIL read): a created
    instance moved to another owner wakes that owner, a right-to-left
    ScrollBar's handle where it puts it, and a Canvas ImageData whose script
    grew its size. A dil::test probe, built and run by tests\regress\dtest-run.ps1
    (and by tests\regress\probes-material-bundle.ps1).

.EXAMPLE
    .\tests\regress\framework-1106\framework-1106-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1106' -Dil 'framework-1106.dil' -Cpp 'framework_1106_dtest.cpp'
exit $LASTEXITCODE
