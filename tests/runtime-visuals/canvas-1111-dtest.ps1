<#
.SYNOPSIS
    The Canvas against the reference's, from the comparison of 2026-11-11f, read back
    as pixels from a real GL frame: a see-through stroke that crosses itself
    (one line, a grid drawn as one path) and one under "lighter" are painted
    once, and roundedRect() leaves the path where a path's does. Built
    and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\canvas-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'canvas-1111-probe.dil' -Cpp 'canvas_1111_probe_dtest.cpp'
exit $LASTEXITCODE
