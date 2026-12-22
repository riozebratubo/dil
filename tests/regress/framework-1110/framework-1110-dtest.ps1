<#
.SYNOPSIS
    The DIL framework review of 2026-11-10 (the minor items): a Canvas
    colour with a NaN or infinite number is ignored, a window number past an
    int is saturated, and a held TapHandler wants only its long-press frame
    unless timeHeld is shown.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1 (and by
    tests\regress\probes-material-bundle.ps1).

.EXAMPLE
    .\tests\regress\framework-1110\framework-1110-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1110' -Dil 'framework-1110.dil' -Cpp 'framework_1110_dtest.cpp'
exit $LASTEXITCODE
