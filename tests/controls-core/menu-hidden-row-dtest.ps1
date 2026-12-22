<#
.SYNOPSIS
    A Menu row hidden between two openings: the menu is as tall as the rows
    it shows (an app's window menu kept a switched-off row's room,
    2026-11-27). A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\menu-hidden-row-dtest.ps1
    .\tests\controls-core\menu-hidden-row-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'menu-hidden-row-probe.dil' -Cpp 'menu_hidden_row_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
