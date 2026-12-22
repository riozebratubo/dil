<#
.SYNOPSIS
    Configures (once), builds and runs a CMake + DIL Test
    project's suites -- an app's and another app' tests/ -- with Visual Studio's
    cmake and ctest, and prints the build errors or the ctest summary.

.EXAMPLE
    .\tests\qry-entities\ctest-suite.ps1 -Source an app's suite -Build an app's suite
#>
[CmdletBinding()]
param([Parameter(Mandatory)] [string] $Source, [Parameter(Mandatory)] [string] $Build,
      [string] $Config = 'Release', [string[]] $CMakeArgs = @())
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
$vs    = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$bin   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$cmake = Join-Path $bin 'cmake.exe'
$ctest = Join-Path $bin 'ctest.exe'
if (-not (Test-Path (Join-Path $Build 'CMakeCache.txt'))) {
    & $cmake -S $Source -B $Build -A x64 @CMakeArgs | Out-Null
    if ($LASTEXITCODE) { throw "$Source did not configure" }
}
$out = & $cmake --build $Build --config $Config --parallel 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE) {
    $out | Where-Object { $_ -match 'error C|error LNK|fatal error|error MSB|: error' } | Select-Object -First 40 |
        ForEach-Object { Write-Host $_ }
    Write-Host "$Source did not build"
    exit 1
}
& $ctest --test-dir $Build -C $Config --output-on-failure 2>&1 | ForEach-Object { "$_" } |
    Select-String 'tests passed|tests failed|Failed|\*\*\*|Totals' | ForEach-Object { $_.Line }
exit $LASTEXITCODE
