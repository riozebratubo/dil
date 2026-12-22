<#
.SYNOPSIS
    ComboBox and Menu as recorded, from the comparison of
    2026-11-11f: Space on an open list takes the highlighted row, a key that
    lands on the current row is no `activated`, open() on what is already up
    leaves the highlight, an editable ComboBox reached by Tab takes the typing
    and shows a row taken from its list.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\navctl-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'navctl-1111-probe.dil' -Cpp 'navctl_1111_probe_dtest.cpp'
exit $LASTEXITCODE
