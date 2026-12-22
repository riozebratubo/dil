<#
.SYNOPSIS
    BoxLayout::order_fn: a layout's children in the
    app's order, kept after a Repeater in the layout rebuilds them.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\layout-order-1121-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'layout-order-1121-probe.dil' -Cpp 'layout_order_1121_probe_dtest.cpp'
exit $LASTEXITCODE
