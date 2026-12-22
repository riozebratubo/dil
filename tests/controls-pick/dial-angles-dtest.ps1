<#
.SYNOPSIS
    Dial's startAngle/endAngle and the circular pointing, against
    the recorded run numbers. A dil::test probe, built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-pick\dial-angles-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-pick' -Dil 'dial-angles-probe.dil' -Cpp 'dial_angles_probe_dtest.cpp'
exit $LASTEXITCODE
