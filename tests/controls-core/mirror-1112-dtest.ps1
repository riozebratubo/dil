<#
.SYNOPSIS
    Controls under LayoutMirroring and in a right-to-left language, against the reference
    Quick Controls 6.12, from the review of 2026-11-12d: a Slider, a
    ProgressBar, a Switch, a SpinBox and a Dial are mirrored when their layout
    is (they asked only the language), a part that writes LayoutMirroring off
    is left alone, and a popup's layout follows the language as the screen's.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\mirror-1112-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'mirror-1112-probe.dil' -Cpp 'mirror_1112_probe_dtest.cpp'
exit $LASTEXITCODE
