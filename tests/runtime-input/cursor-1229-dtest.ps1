<#
.SYNOPSIS
    The pointer's shape over text: the I-beam over a field, the hand over a
    link that answers a click, the arrow over text that can be neither edited
    nor selected, and a MouseArea's own cursorShape above all of them.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\cursor-1229-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'cursor-1229-probe.dil' -Cpp 'cursor_1229_probe_dtest.cpp'
exit $LASTEXITCODE
