<#
.SYNOPSIS
    A divider dragged, then a menu opened from its pane: the divider stays
    and the menu opens at its button (PopRoaster,
    2026-12-24). A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\split-menu-dtest.ps1
    .\tests\controls-core\split-menu-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'split-menu-probe.dil' -Cpp 'split_menu_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
