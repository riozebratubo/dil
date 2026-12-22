<#
.SYNOPSIS
    A mouse on a TextInput and a TextEdit, from the review of 2026-11-12d:
    Shift+click extends the selection, a drag selects from its first pixel, a
    third click takes the line (a TextEdit's paragraph), a drag after a double
    click goes by words, and the right and middle buttons leave the field alone.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\text-mouse-1112-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'text-mouse-1112-probe.dil' -Cpp 'text_mouse_1112_probe_dtest.cpp'
exit $LASTEXITCODE
