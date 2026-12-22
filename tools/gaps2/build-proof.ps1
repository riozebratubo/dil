<#
.SYNOPSIS
    Configures, builds and runs a dil/test/proof/<Name> suite,
    printing only errors and the test results.
.EXAMPLE
    .\tools\gaps2\build-proof.ps1 -Name g1
#>
param([Parameter(Mandatory)] [string] $Name, [switch] $NoRun, [string] $Filter = '', [string] $Src = '')
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
$src = if ($Src) { Join-Path $root $Src } else { Join-Path $root "dil\test\proof\$Name" }
$bin = Join-Path $root "build\dil-test-proof-$Name"
$out = @(& $cmake -S $src -B $bin 2>&1)
if ($LASTEXITCODE -ne 0) { $out | Select-Object -Last 30; exit 1 }
$out = @(& $cmake --build $bin --config Release --parallel 2>&1)
$rc = $LASTEXITCODE
$out | Where-Object { "$_" -match '\berror\b|dilc:' -and "$_" -notmatch 'MSB8066' } |
    Select-Object -First 60 | ForEach-Object { ("$_" -replace '\s*\[[^\]]*\.vcxproj\]$', '') }
if ($rc -ne 0) { "BUILD FAILED"; exit 1 }
"built"
if ($NoRun) { exit 0 }
$args2 = @('--test-dir', $bin, '-C', 'Release', '--output-on-failure')
if ($Filter) { $args2 += @('-R', $Filter) }
& $ctest @args2 2>&1 | Select-Object -Last 80
