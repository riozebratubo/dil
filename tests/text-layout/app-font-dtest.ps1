<#
.SYNOPSIS
    The app font changed at run time (2026-10-24) as a dil::test probe: a
    plain Text follows a later font::set_app_font() call, and what holds it
    re-lays out. Built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\text-layout\app-font-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\text-layout' -Dil 'app-font-probe.dil' -Cpp 'app_font_probe_dtest.cpp'
exit $LASTEXITCODE
