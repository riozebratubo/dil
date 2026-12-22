<#
.SYNOPSIS
    A binding reading what a component instance measures to hears it change after
    its first measure (an app's field dialog, 2026-11-01). A dil::test
    probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\instance-measure-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'instance-measure-probe.dil' -Cpp 'instance_measure_probe_dtest.cpp'
exit $LASTEXITCODE
