<#
.SYNOPSIS
    the plan, for tests\dil-test.ps1: golden_check.py -- the kinds
    probe's .dilmap against golden/, and check_lines.py's rule on its .cpp.

.EXAMPLE
    .\tests\debugger-lines\lines-test.ps1
#>
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$out = & python (Join-Path $PSScriptRoot 'golden_check.py') 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
if ($code -ne 0 -or -not $Quiet) { $out | Write-Host }
exit $code
