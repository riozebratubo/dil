<#
.SYNOPSIS
    Windows text that arrives as WM_CHAR with no key-down that typed it
    (SendInput's unicode, Alt+Numpad, surrogate pairs), and a key-down's own
    WM_CHAR typed once (review 2026-11-01c). Built and run by
    tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\win32-chars-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'win32-chars-probe.dil' -Cpp 'win32_chars_dtest.cpp'
exit $LASTEXITCODE
