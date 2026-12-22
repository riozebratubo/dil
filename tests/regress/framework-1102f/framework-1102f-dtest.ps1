<#
.SYNOPSIS
    The DIL framework review of 2026-11-02f (core runtime), as the generated
    code runs it: handlers that create into a list or a container being walked
    (an animation's onFinished, a Timer's onTriggered), MouseArea's release
    with a drag target, a drag whose item goes away, a reparent into the item
    itself, anchors to hidden siblings and a hidden Loader's onLoaded, negative
    z under the parent, centred anchors on whole units, and Timer's interval,
    start() and restart(). A dil::test probe, built and run by
    tests\regress\dtest-run.ps1 (and by tests\regress\probes-material-bundle.ps1,
    which is what tests\dil-test.ps1 runs).

.EXAMPLE
    .\tests\regress\framework-1102f\framework-1102f-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
& $run -Dir 'framework-1102f' -Dil 'framework-1102f.dil' -Cpp 'framework_1102f_dtest.cpp'
exit $LASTEXITCODE
