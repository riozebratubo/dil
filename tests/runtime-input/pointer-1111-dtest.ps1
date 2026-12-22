<#
.SYNOPSIS
    The pointer as the reference has it, from the comparison of 2026-11-11:
    propagateComposedEvents (a click not kept goes on down), a hovering area
    keeping the hover from what it covers, exits said before entries, a mouse
    with a button held, and a TapHandler inside a MouseArea.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\pointer-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'pointer-1111-probe.dil' -Cpp 'pointer_1111_probe_dtest.cpp'
exit $LASTEXITCODE
