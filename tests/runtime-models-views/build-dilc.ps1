<#
.SYNOPSIS
    Rebuilds dilc alone (Release) into build\dilc\bin, the way the
    app build does, and prints only its errors and warnings.

.EXAMPLE
    .\tests\runtime-models-views\build-dilc.ps1
#>
[CmdletBinding()]
param([string] $Config = 'Release')

$root  = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$cache = Join-Path $root 'build\dilc\build\CMakeCache.txt'
$line  = Select-String -Path $cache -Pattern '^CMAKE_COMMAND:INTERNAL=' | Select-Object -First 1
$cmake = $line.Line.Substring($line.Line.IndexOf('=') + 1)

$out = & $cmake --build (Join-Path $root 'build\dilc\build') --config $Config 2>&1 |
       ForEach-Object { "$_" }
$code = $LASTEXITCODE
$out | Where-Object { $_ -match ': (error|warning) ' } | Select-Object -Unique -First 80
if ($code -ne 0) { Write-Host "dilc build FAILED ($code)" -ForegroundColor Red }
else { Write-Host 'dilc built' -ForegroundColor Green }
exit $code
