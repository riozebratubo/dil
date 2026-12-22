<#
.SYNOPSIS
    Cascading submenus (the Menu.cascade, 2026-11-28): beside their row with
    the menu staying up, picks closing both, Escape and Left only the
    submenu, the pointer's rest opening and closing them, the flip at the
    screen's edge, cascade off as before, and openBeside(). A dil::test
    probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\menu-cascade-dtest.ps1
    .\tests\controls-core\menu-cascade-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'menu-cascade-probe.dil' -Cpp 'menu_cascade_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
