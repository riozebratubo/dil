<#
.SYNOPSIS
    A NaN, an infinity or INT_MAX written to a property for a frame neither
    throws nor hangs, and the screen is right once the value is sane again
    (review 2026-11-14). A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\not-a-number-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'not-a-number-probe.dil' -Cpp 'not_a_number_probe_dtest.cpp'
exit $LASTEXITCODE
