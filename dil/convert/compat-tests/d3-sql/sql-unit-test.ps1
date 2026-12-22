<#
.SYNOPSIS
    Builds and runs the dil::sql unit test on this machine.

.DESCRIPTION
    Links the test with dil_sql.cpp and the SQLite amalgamation, configured with
    the same -D list the apps ship with (dil\sql\sqlite_defines.txt). The
    amalgamation is fetched by dil\sql\fetch_sqlite.cmake if it is not in
    dil\third_party\sqlite yet, and compiled once into build\d3-test\sqlite3.obj
    (delete that to rebuild it).

    With -AppSource (or DIL_D3_APP_SOURCE in the environment) naming the src folder of
    a Qt app, the test also migrates a database with every migration that app has and
    prepares every SQL literal in its sources (extract_sql.py reads them out). Without
    it that part is skipped, and says so.

.EXAMPLE
    .\dil\convert\compat-tests\d3-sql\sql-unit-test.ps1
    .\dil\convert\compat-tests\d3-sql\sql-unit-test.ps1 -AppSource D:\work\myqtapp\src
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $AppSource = $env:DIL_D3_APP_SOURCE)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)))
$here = $PSScriptRoot
$work = Join-Path $root 'build\d3-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

# ---- SQLite itself -----------------------------------------------------------
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
if (-not (Test-Path (Join-Path $sqliteDir 'sqlite3.c'))) {
    & $cmake "-DDIR=$sqliteDir" -P (Join-Path $root 'dil\sql\fetch_sqlite.cmake')
    if ($LASTEXITCODE -ne 0) { throw 'could not fetch SQLite' }
}

$defines = Get-Content (Join-Path $root 'dil\sql\sqlite_defines.txt') |
    ForEach-Object { ($_ -replace '#.*$', '').Trim() } | Where-Object { $_ } |
    ForEach-Object { "/D$_" }

# ---- the real app's SQL --------------------------------------------------------
$sqlOut = $null
if ($AppSource) {
    if (-not (Test-Path -LiteralPath $AppSource -PathType Container)) { throw "-AppSource: no folder $AppSource" }
    $sqlOut = Join-Path $work 'sql'
    python (Join-Path $here 'extract_sql.py') $AppSource $sqlOut | ForEach-Object { if (-not $Quiet) { "$_" } }
    if ($LASTEXITCODE -ne 0) { throw 'extract_sql.py failed' }
} elseif (-not $Quiet) {
    'no -AppSource: the app-SQL part is skipped'
}

# ---- build -----------------------------------------------------------------------
$obj = Join-Path $work 'sqlite3.obj'
$exe = Join-Path $work 'd3-sql-test.exe'
$lines = @('@echo off', "call `"$vcvars`" >nul 2>&1")

$definesFile = Join-Path $root 'dil\sql\sqlite_defines.txt'
$stale = (-not (Test-Path $obj)) -or
         ((Get-Item $obj).LastWriteTime -lt (Get-Item (Join-Path $sqliteDir 'sqlite3.c')).LastWriteTime) -or
         ((Get-Item $obj).LastWriteTime -lt (Get-Item $definesFile).LastWriteTime)
if ($stale) {
    if (-not $Quiet) { 'compiling sqlite3.c (a minute, once)...' }
    $lines += "cl /nologo /c /O2 /w $($defines -join ' ') /Fo$obj $(Join-Path $sqliteDir 'sqlite3.c')"
}
$srcs = @((Join-Path $here 'd3_sql_test.cpp'), (Join-Path $root 'dil\sql\dil_sql.cpp'))
$lines += "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root /I$sqliteDir " +
          ($srcs -join ' ') + " $obj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build-sql.bat'
Set-Content -Path $bat -Encoding ASCII -Value $lines
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|warning' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$warnings = $out | Where-Object { "$_" -match 'warning' }
if ($warnings) { $warnings | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

$testArgs = @((Join-Path $work 'sqltest'))
if ($sqlOut) { $testArgs += $sqlOut }
& $exe @testArgs 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
