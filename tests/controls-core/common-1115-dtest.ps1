<#
.SYNOPSIS
    The members the controls share, from the controls review of 2026-11-15:
    `padding` written is every side on every control and left alone is the
    style's; the font group reaches a button's label; the wheel steps a control
    that asks for it (wheelEnabled) and no other.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\common-1115-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'common-1115-probe.dil' -Cpp 'common_1115_probe_dtest.cpp'
exit $LASTEXITCODE
