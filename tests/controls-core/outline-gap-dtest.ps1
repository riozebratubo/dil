<#
.SYNOPSIS
    The outlined TextField's label gap (material2, materialp): a field taken
    round focus -> Tab away -> focus again draws as it did the first time.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-core\outline-gap-dtest.ps1 -Style materialp
    .\tests\controls-core\outline-gap-dtest.ps1 -Style material2
#>
[CmdletBinding()]
param([switch] $Quiet,   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode
      [string] $Style = 'materialp')

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-core' -Dil 'outline-gap-probe.dil' -Cpp 'outline_gap_probe_dtest.cpp' -Style $Style
exit $LASTEXITCODE
