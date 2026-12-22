<#
.SYNOPSIS
    The DIL framework review of 2026-11-02g, as the generated code runs it:
    a hidden field's onEditingFinished giving focus up while focus is
    settled, `focus: true` / `focus` / Tab on a TextField (its editor is its
    focus), Keys on a TextField hearing a key once, a binding to a polled
    reading (ListView.currentIndex) that went back to its default in the
    first frame, the currentIndexCleared, no tap after a long press, a
    TableView's current row removed, and TreeChildren following its root. A
    dil::test probe, built and run by tests\regress\dtest-run.ps1 (and by
    tests\regress\probes-material-bundle.ps1, which is what tests\dil-test.ps1
    runs).

.EXAMPLE
    .\tests\regress\framework-1102g\framework-1102g-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1102g' -Dil 'framework-1102g.dil' -Cpp 'framework_1102g_dtest.cpp'
exit $LASTEXITCODE
