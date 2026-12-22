<#
.SYNOPSIS
    Complex-text stage L: builds and runs locale_dtest.cpp -- the generated CLDR
    locale tables with dil_i18n.cpp and dil_date.cpp, nothing else.

.EXAMPLE
    .\tests\text-layout\locale-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\locale-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'locale-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$locs  = @('de', 'de_CH', 'de_AT', 'en', 'pt', 'en_IN', 'es', 'pl', 'fr', 'hi', 'fa', 'ar_EG', 'bn', 'ja', 'ru', 'zh', 'zh_Hant') |
         ForEach-Object { Join-Path $root "dil\runtime\locale\dil_loc_$_.cpp" }
$srcs  = @((Join-Path $here 'locale_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_i18n.cpp'),
           (Join-Path $root 'dil\runtime\dil_date.cpp'), (Join-Path $root 'dil\runtime\dil_log.cpp')) + $locs + $dtest

$cl = "cl /nologo /std:c++17 /EHsc /W4 /utf-8 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
