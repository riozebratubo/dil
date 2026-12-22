<#
.SYNOPSIS
    The formatter's and the linter's own cases (format-cases.py, lint-cases.py)
    against build\dilc\bin\dilc.exe, for tests\dil-test.ps1.

.EXAMPLE
    .\tests\tooling-format-lint\cases-test.ps1
#>
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$failed = 0
foreach ($py in 'format-cases.py', 'lint-cases.py') {
    $out = & python (Join-Path $PSScriptRoot $py) 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { $failed++; $out | Write-Host }
    elseif (-not $Quiet) { $out | Write-Host }
}
exit $failed
