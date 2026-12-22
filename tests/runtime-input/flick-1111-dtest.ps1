<#
.SYNOPSIS
    A Flickable and what is inside it against the reference Quick, from the review of
    2026-11-11g: a MouseArea dragging its drag.target keeps the gesture from
    the list around it, and a plain wheel over a sideways row scrolls the
    page that holds it.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\flick-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'flick-1111-probe.dil' -Cpp 'flick_1111_probe_dtest.cpp'
exit $LASTEXITCODE
