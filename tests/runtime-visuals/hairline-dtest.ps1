<#
.SYNOPSIS
    Thin lines at every display scale, read back as pixels from a real GL
    frame (the graphics review of 2026-11-15d): lines of 1 dp all as thick as
    each other at 125%, 150% and a phone's 2.625, a line under a pixel still
    a pixel, a square box's border whole pixels of its colour, and a line
    along a box's edge on the box's own last row. Built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\hairline-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'hairline.dil' -Cpp 'hairline_dtest.cpp'
exit $LASTEXITCODE
