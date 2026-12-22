<#
.SYNOPSIS
    The DIL framework review of 2026-11-16: a window is the same whatever goes
    on in another window of the program -- one history of taps, drags and keys
    played on a screen alone, and again beside a second screen that takes
    touches, cancels and keys of its own between the first one's frames.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\regress\framework-1116\framework-1116-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1116' -Dil 'framework-1116.dil' -Cpp 'framework_1116_dtest.cpp'
exit $LASTEXITCODE
