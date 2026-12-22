<#
.SYNOPSIS
    What is shown, made or resized is drawn in its place from the first frame:
    the first frame after each change is the settled picture (Files,
    2026-11-17: the Keys page's clear buttons at x 0 for a frame, a button's
    label above it). A dil::test probe, built and run by
    tests\regress\dtest-run.ps1, in the Fluent style Files uses.

.EXAMPLE
    .\tests\runtime-layout\first-frame-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-layout' -Dil 'first-frame-probe.dil' -Cpp 'first_frame_probe_dtest.cpp' -Style fluent
exit $LASTEXITCODE
