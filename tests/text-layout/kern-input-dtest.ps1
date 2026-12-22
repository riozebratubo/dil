<#
.SYNOPSIS
    Pair kerning in TextInput and TextEdit (2026-10-24) as a dil::test probe:
    the caret sits where each kerned glyph is drawn, and a TextEdit wraps where
    a Text of the same width does. Built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\text-layout\kern-input-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\text-layout' -Dil 'kern-input-probe.dil' -Cpp 'kern_input_probe_dtest.cpp'
exit $LASTEXITCODE
