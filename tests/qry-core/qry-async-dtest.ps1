<#
.SYNOPSIS
    Compiles tests\qry-core\qry_async.qry with dilc, checks what
    it decided (per_thread, `into model`), then builds and runs
    qry_async_dtest.cpp against the generated C++.

.DESCRIPTION
    Same steps as qry-gen-dtest.ps1 -- dilc turns the .qry into C++ against a
    schema it builds in its own SQLite, the C++ is compiled and run against the
    same SQLite -- plus what threads need: dil_sql_qry_async.cpp (the database
    worker and the per-thread connections) and the test host's stand-ins for the
    frame loop (dil_test_host.cpp, dil_test_loop.cpp), so the test turns the loop
    itself and "the frame thread" is the thread it runs on.

    Pass -Dump to see the resolved qry_async.qry and stop.

.EXAMPLE
    .\tests\qry-core\qry-async-dtest.ps1
    .\tests\qry-core\qry-async-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-async-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}

$qry = Join-Path $here 'qry_async.qry'

if ($Dump) {
    & $dilc --dump-qry $qry
    exit $LASTEXITCODE
}

& $dilc $qry -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_async.qry' }
if (-not $Quiet) { "dilc wrote $gen\qry_async.qry.h/.cpp" }

# ---- what dilc decided ---------------------------------------------------------
$dumpText = (& $dilc --dump-qry $qry 2>&1 | ForEach-Object { "$_" }) -join "`n"
function Query-Section([string] $name) {
    $m = [regex]::Match($dumpText, "(?ms)^query [\w.]*\b$name\b.*?^\}")
    if (-not $m.Success) { throw "no query $name in the dump" }
    $m.Value
}
$expect = @(
    @{ q = 'AllNotes';     has = 'into model "app::notes()" key "id"' },
    @{ q = 'ReplaceNotes'; has = 'into model "app::notes()"' },
    @{ q = 'ReplaceNotes'; none = ' key ' },
    @{ q = 'PlainAll';     has = 'into model "app::notes()" key "id"' }
)
$bad = 0
foreach ($e in $expect) {
    $s = Query-Section $e.q
    if ($e.has -and $s -notmatch [regex]::Escape($e.has)) {
        "FAIL dump: $($e.q) should say '$($e.has)'"; $bad++
    }
    if ($e.none -and $s -match [regex]::Escape($e.none)) {
        "FAIL dump: $($e.q) should not say '$($e.none)'"; $bad++
    }
}
if ($dumpText -notmatch 'connection: per_thread') { "FAIL dump: the store Database should say connection: per_thread"; $bad++ }
if ($bad) { throw "$bad decision(s) in --dump-qry are not what qry_async.qry is meant to show" }
if (-not $Quiet) { "dump: $($expect.Count + 1) decisions as expected" }

# ---- build and run ---------------------------------------------------------------
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'   # req-build-dilc.ps1 made it, with the device's -D list
$exe = Join-Path $work 'qry-async-dtest.exe'

$dtest = @('dil_test', 'dil_test_main', 'dil_test_loop', 'dil_test_host') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'qry_async_dtest.cpp'),
    (Join-Path $gen  'qry_async.qry.cpp'),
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
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

# The tests keep their database files under build\qry-async-test\ (a relative
# path, read against the repository root).
Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
