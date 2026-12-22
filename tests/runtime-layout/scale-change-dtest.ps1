<#
.SYNOPSIS
    The display's scale changing while a screen is up (a window on a monitor of
    another DPI): what handlers and views sized in pixels follows it (review
    2026-11-14). A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\scale-change-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'scale-change-probe.dil' -Cpp 'scale_change_probe_dtest.cpp'
exit $LASTEXITCODE
