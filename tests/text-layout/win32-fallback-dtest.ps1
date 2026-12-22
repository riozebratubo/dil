<#
.SYNOPSIS
    Windows' last-resort CJK faces cover the enclosed and compatibility letters,
    Bopomofo and the radicals (review 2026-11-07). Built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\text-layout\win32-fallback-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\text-layout' -Dil 'win32-fallback-probe.dil' -Cpp 'win32_fallback_dtest.cpp'
exit $LASTEXITCODE
