<#
.SYNOPSIS
    dilc review 2026-10-19, qry2: builds and runs qry2_dtest.cpp against the C++
    dilc wrote for probes 02 and 03 (the tests\qry-core\qry-gen-dtest.ps1 recipe:
    MSVC cl, the bundled SQLite object build\dilc-host\sqlite3.obj).

.EXAMPLE
    .\build-dtest.ps1
#>
[CmdletBinding()]
param([string] $Dilc = '', [string] $Work = '')

$ErrorActionPreference = 'Stop'
$root = '.'
$here = $PSScriptRoot
$work = if ($Work) { $Work } else { Join-Path $root 'build\compiler-1019\qry2\dtest' }
New-Item -ItemType Directory -Force -Path $work | Out-Null
$dilc = if ($Dilc) { $Dilc } else { Join-Path $root 'build\dilc-host\dilc.exe' }

foreach ($c in 'qry2_02_batch_writeback', 'qry2_03_returning_writeback') {
    & $dilc (Join-Path $here ($c + '.qry')) -o $work
    if ($LASTEXITCODE -ne 0) { throw "dilc refused $c" }
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'
$exe = Join-Path $work 'qry2-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs = @(
    (Join-Path $here 'qry2_dtest.cpp'),
    (Join-Path $work 'qry2_02_batch_writeback.qry.cpp'),
    (Join-Path $work 'qry2_03_returning_writeback.qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$work /I$here /I$sqliteDir " +
      ($srcs -join ' ') + " $sqliteObj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
"built $exe"
& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
