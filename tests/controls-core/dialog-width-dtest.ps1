<#
.SYNOPSIS
    A desktop's dialog is as wide as what it holds, not as its window
    (dialog_width_probe_dtest.cpp against dialog-width-probe.dil).

.EXAMPLE
    .\tests\controls-core\dialog-width-dtest.ps1 [-Style fluent]
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'material')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'dialog-width-probe.dil' -Cpp 'dialog_width_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
