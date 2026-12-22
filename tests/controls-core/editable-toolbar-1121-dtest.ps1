<#
.SYNOPSIS
    EditableToolBar: default order, merge, divider
    rule, overflow into ⋯, edit / save / discard.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\editable-toolbar-1121-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'editable-toolbar-1121-probe.dil' -Cpp 'editable_toolbar_1121_probe_dtest.cpp'
exit $LASTEXITCODE
