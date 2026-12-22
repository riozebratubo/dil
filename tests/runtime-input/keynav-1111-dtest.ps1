<#
.SYNOPSIS
    Keys, KeyNavigation and Keys.forwardTo as the reference has them, from the
    comparison of 2026-11-11: Keys, then the element, then KeyNavigation (a
    text field moves its cursor before focus moves on); the way back a
    KeyNavigation link implies; forwards before handlers, and a forwarded Tab.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\keynav-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'keynav-1111-probe.dil' -Cpp 'keynav_1111_probe_dtest.cpp'
exit $LASTEXITCODE
