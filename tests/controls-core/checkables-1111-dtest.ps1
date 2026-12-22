<#
.SYNOPSIS
    The checkables as recorded, from the comparison of
    2026-11-11: a ButtonGroup's checkState written (Unchecked clears an
    exclusive group, a write that cannot be leaves the property at what the
    controls say), a RadioButton outside any set turned off by a click, and a
    tristate CheckBox going round its states in an exclusive group.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\checkables-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'checkables-1111-probe.dil' -Cpp 'checkables_1111_probe_dtest.cpp'
exit $LASTEXITCODE
