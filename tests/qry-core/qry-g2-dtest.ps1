<#
.SYNOPSIS
    Compiles tests\qry-core\qry_g2.qry with dilc, checks the
    statements it wrote, then builds and runs qry_g2_dtest.cpp against them.

.EXAMPLE
    .\tests\qry-core\qry-g2-dtest.ps1
    .\tests\qry-core\qry-g2-dtest.ps1 -Dump
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-g2-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet | Out-Null
}

$qry = Join-Path $here 'qry_g2.qry'
if ($Dump) {
    & $dilc --dump-qry $qry
    exit $LASTEXITCODE
}

$ErrorActionPreference = 'Continue'
$warn = & $dilc $qry -o $gen 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE -ne 0) { $warn; throw 'dilc did not compile qry_g2.qry' }

# ---- what dilc decided ---------------------------------------------------------
$dumpText = (& $dilc --dump-qry $qry 2>&1 | ForEach-Object { "$_" }) -join "`n"
function Query-Section([string] $name) {
    $m = [regex]::Match($dumpText, "(?ms)^query [\w.]*\b$name\b.*?^\}")
    if (-not $m.Success) { throw "no query $name in the dump" }
    $m.Value
}
$expect = @(
    @{ q = 'StarOwners';    has = 'UPDATE "notes" SET stars = stars + 1 WHERE (owner = ?1)' },
    @{ q = 'PinIt';         has = 'UPDATE "notes" SET pinned = ?1 WHERE "id" = ?2' },
    @{ q = 'DropOldest';    has = 'instances: notes as note' },
    @{ q = 'DropOldest';    has = 'WHERE rowid IN (SELECT rowid FROM "notes" WHERE (owner = ?1) ORDER BY id LIMIT 1)' },
    @{ q = 'SameOwner';     has = 'into model "app::same_owner()" key "id"' },
    @{ q = 'SameOwner';     has = 'WHERE (owner = ?1) AND (id <> ?2) ORDER BY id' },
    @{ q = 'AddReturning';  has = 'VALUES (?1, ?2) RETURNING "id", "created"' },
    @{ q = 'AddReturning';  has = 'rows: one of app::Note' },
    @{ q = 'BumpReturning'; has = 'WHERE (owner = ?1) RETURNING "id", "stars"' }
)
$bad = 0
foreach ($e in $expect) {
    $s = Query-Section $e.q
    if ($e.has -and $s -notmatch [regex]::Escape($e.has)) { "FAIL dump: $($e.q) should say '$($e.has)'"; $bad++ }
}
if ($bad) { throw "$bad decision(s) in --dump-qry are not what qry_g2.qry is meant to show" }
if (-not $Quiet) { "dump: $($expect.Count) decisions as expected" }

# The NOT NULL warning, on a file of its own.
$nn = Join-Path $work 'notnull.qry'
Set-Content -Path $nn -Encoding UTF8 -Value @'
Database { id: nn
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, must TEXT NOT NULL, may TEXT)" }
}
G { database: nn  table: "t"
    AddMay { kind: insert  property string may }
}
'@
$ErrorActionPreference = 'Continue'
$nnOut = (& $dilc $nn -o $gen 2>&1 | ForEach-Object { "$_" }) -join "`n"
$ErrorActionPreference = 'Stop'
if ($nnOut -notmatch 'must is NOT NULL with no default') { $nnOut; throw 'no NOT NULL warning for t.must' }
if (-not $Quiet) { 'warning: NOT NULL column nothing writes, as expected' }

# ---- build and run ---------------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'
$exe = Join-Path $work 'qry-g2-dtest.exe'
$dtest = @('dil_test', 'dil_test_main', 'dil_test_loop', 'dil_test_host') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs = @(
    (Join-Path $here 'qry_g2_dtest.cpp'),
    (Join-Path $gen  'qry_g2.qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry_async.cpp'),
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest
$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen /I$here /I$sqliteDir " +
      ($srcs -join ' ') + " $sqliteObj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) { $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }; throw 'the test did not build' }
if (-not $Quiet) { "built $exe" }

Push-Location $root
try {
    New-Item -ItemType Directory -Force -Path (Join-Path $root 'build\qry-g2-test') | Out-Null
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
