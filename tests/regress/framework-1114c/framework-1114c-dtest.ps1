<#
.SYNOPSIS
    The DIL framework review of 2026-11-14c (the day's third pass), as the
    runtime and the generated code run it: a TableView that any key edits
    takes a letter past ASCII for a key. A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\regress\framework-1114c\framework-1114c-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1114c' -Dil 'framework-1114c.dil' -Cpp 'framework_1114c_dtest.cpp'
exit $LASTEXITCODE
