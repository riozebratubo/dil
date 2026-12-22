<#
.SYNOPSIS
    ComboBox open list's scroll bar (2026-11-18): shown and kept while the list
    holds more rows than it shows, none otherwise. A dil::test probe, built and
    run by tests\regress\dtest-run.ps1, in the style given (material by default).

.EXAMPLE
    .\tests\controls-core\combo-bar-1118-dtest.ps1
    foreach ($s in 'material','materialyou','fluent','cupertino','material2','simple') { .\tests\controls-core\combo-bar-1118-dtest.ps1 -Style $s }
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $Style = 'material')   # tests\dil-test.ps1 passes -Quiet

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'combo-bar-1118-probe.dil' -Cpp 'combo_bar_1118_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
