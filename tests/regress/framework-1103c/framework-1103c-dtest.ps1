<#
.SYNOPSIS
    The DIL framework review of 2026-11-03c, as the generated code runs it:
    a RichText's or MarkdownText's size following its text in the frame the
    text changes in (it lagged one change behind, and the first layout was of
    the raw markup), `&nbsp;` as a space a line does not break at, and where a
    wheel turned (MouseArea, WheelHandler) and a drag entered and dropped
    (DropArea) reported in dp from the item's corner rather than in screen
    pixels. A dil::test probe, built and run by tests\regress\dtest-run.ps1
    (and by tests\regress\probes-material-bundle.ps1, which is what
    tests\dil-test.ps1 runs).

.EXAMPLE
    .\tests\regress\framework-1103c\framework-1103c-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1103c' -Dil 'framework-1103c.dil' -Cpp 'framework_1103c_dtest.cpp'
exit $LASTEXITCODE
