<#
.SYNOPSIS
    Buttons, SpinBox, Drawer and Tumbler as recorded, from the
    comparison of 2026-11-12b: a press let go off a button is canceled, a
    button disabled under the finger lets go, a SpinBox's field takes no more
    digits than its range, a Drawer that is not interactive is not shut by a
    press beside it, a Drawer's signals pair up, and a Tumbler keeps its row.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\ctl-1112-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'ctl-1112-probe.dil' -Cpp 'ctl_1112_probe_dtest.cpp'
exit $LASTEXITCODE
