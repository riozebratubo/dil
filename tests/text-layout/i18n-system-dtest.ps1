<#
.SYNOPSIS
    Builds and runs i18n_system_dtest.cpp -- following the
    system's language, dil_i18n.cpp and dil_dyntr.cpp against a faked host.

.EXAMPLE
    .\tests\text-layout\i18n-system-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\i18n-system-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'i18n-system-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @((Join-Path $here 'i18n_system_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_i18n.cpp'),
           (Join-Path $root 'dil\runtime\dil_dyntr.cpp'), (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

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
