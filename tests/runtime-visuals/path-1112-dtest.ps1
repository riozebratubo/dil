<#
.SYNOPSIS
    Path elements against the reference path, from the comparison of
    2026-11-12: a PathAngleArc swept past a turn ends where it began, a rounded
    PathRectangle leaves the path at the end of its top-left corner, and what
    follows a PathSvg ending in "z" starts a contour of its own. Built and run
    by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\path-1112-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'path-1112-probe.dil' -Cpp 'path_1112_probe_dtest.cpp'
exit $LASTEXITCODE
