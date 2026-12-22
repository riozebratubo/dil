<#
.SYNOPSIS
    Builds and runs collate_dtest.cpp -- dil::collate against
    ICU's answers (collate_oracle.js), with every generated tailoring linked.

.EXAMPLE
    .\tests\text-layout\collate-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\collate-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'collate-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$colls = Get-ChildItem (Join-Path $root 'dil\runtime\locale') -Filter 'dil_coll_*.cpp' | ForEach-Object { $_.FullName }
$srcs  = @((Join-Path $here 'collate_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_i18n.cpp'),
           (Join-Path $root 'dil\runtime\dil_collate.cpp'), (Join-Path $root 'dil\runtime\dil_collate_root.cpp'),
           (Join-Path $root 'dil\runtime\dil_normalize.cpp'), (Join-Path $root 'dil\runtime\dil_unicode.cpp'),
           (Join-Path $root 'dil\runtime\dil_log.cpp')) + $colls + $dtest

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

Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
