<#
.SYNOPSIS
    A Column under LayoutMirroring leaves its unanchored children at their own
    x, as the Column does (review 2026-11-05f). A dil::test probe, built and
    run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-layout\column-mirror-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'column-mirror-probe.dil' -Cpp 'column_mirror_probe_dtest.cpp'
exit $LASTEXITCODE
