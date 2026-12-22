<#
.SYNOPSIS
    compiles tests\qry-legacy\qry_legacy.qry with dilc, then
    builds and runs qry_legacy_dtest.cpp: migrate() with an app-owned counter,
    `ensure column` and a Baseline, on files of every age.

.EXAMPLE
    .\tests\qry-legacy\legacy-dtest.ps1
    .\tests\qry-legacy\legacy-dtest.ps1 -Dump
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-legacy-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet | Out-Null
}

$qry = Join-Path $here 'qry_legacy.qry'
if ($Dump) {
    & $dilc --dump-qry $qry
    exit $LASTEXITCODE
}

$ErrorActionPreference = 'Continue'
$warn = & $dilc $qry -o $gen 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE -ne 0) { $warn; throw 'dilc did not compile qry_legacy.qry' }
if ($warn -and -not $Quiet) { $warn }

$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'
$exe = Join-Path $work 'qry-legacy-dtest.exe'
$dtest = @('dil_test', 'dil_test_main', 'dil_test_loop', 'dil_test_host') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs = @(
    (Join-Path $here 'qry_legacy_dtest.cpp'),
    (Join-Path $gen  'qry_legacy.qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry_async.cpp'),
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest
$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen /I$here /I$sqliteDir " +
      ($srcs -join ' ') + " $sqliteObj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) { $out | Where-Object { "$_" -match 'error|warning C' } | ForEach-Object { "$_" }; throw 'the test did not build' }
$out | Where-Object { "$_" -match 'warning C' } | ForEach-Object { "$_" }
if (-not $Quiet) { "built $exe" }

Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
