<#
.SYNOPSIS
    Builds dilc (build\dilc, through build\dil-framework) the
    way tests\dil-test.ps1 does before its suites, and prints only what matters.
#>
param([switch] $Quiet)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere  = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs       = & $vswhere -latest -products * -property installationPath
$cmake    = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$fw       = Join-Path $root 'build\dil-framework'
$ErrorActionPreference = 'Continue'
$out = @(& $cmake -S (Join-Path $root 'dil') -B $fw 2>&1)
if ($LASTEXITCODE -ne 0) { $out | Select-Object -Last 20; exit 1 }
$out = @(& $cmake --build $fw --config Release --parallel 2>&1)
$rc = $LASTEXITCODE
$out | Where-Object { "$_" -match ' error |error C|error LNK|warning C' } | Select-Object -First 60 | ForEach-Object { "$_" }
if ($rc -ne 0) { "dilc build FAILED"; exit 1 }
if (-not $Quiet) { "dilc built" }
exit 0
