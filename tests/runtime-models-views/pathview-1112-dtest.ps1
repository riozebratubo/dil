<#
.SYNOPSIS
    A PathView against the reference Quick, from the review of 2026-11-12c: ApplyRange
    brings the current row into its range, the current row is brought onto a
    path that holds fewer rows than there are, positionViewAtIndex's
    SnapPosition is the range's start, and Contain does nothing when every row
    is on the path.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-models-views\pathview-1112-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-models-views' -Dil 'pathview-1112-probe.dil' -Cpp 'pathview_1112_probe_dtest.cpp'
exit $LASTEXITCODE
