<#
.SYNOPSIS
    Compiles tests\qry-core\qry_map.qry with dilc, checks how it
    decided to map each query, then builds and runs qry_map_dtest.cpp against
    the generated C++.

.DESCRIPTION
    Same two steps as qry-unit-dtest.ps1 -- dilc turns the .qry into C++ against a
    schema it builds in its own SQLite, and the C++ is compiled and run against
    the same SQLite -- with one more in between: `dilc --dump-qry` prints how each
    query's columns are read (by position or by name, into which members), and
    this script holds a few of those decisions to what they must be. A query
    that should be mapped by name and is not would pass the runtime test on a
    table that happens to match, so the dump is where it shows.

    Pass -Dump to see the resolved qry_map.qry and stop.

.EXAMPLE
    .\tests\qry-core\qry-map-dtest.ps1
    .\tests\qry-core\qry-map-dtest.ps1 -Dump
    .\tests\qry-core\qry-map-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-map-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}

$qry = Join-Path $here 'qry_map.qry'

if ($Dump) {
    & $dilc --dump-qry $qry
    exit $LASTEXITCODE
}

& $dilc $qry -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_map.qry' }
if (-not $Quiet) { "dilc wrote $gen\qry_map.qry.h/.cpp" }

# ---- how dilc decided to read each query --------------------------------------
$dumpText = (& $dilc --dump-qry $qry 2>&1 | ForEach-Object { "$_" }) -join "`n"   # not $dump: that is the -Dump switch
function Query-Section([string] $name) {
    $m = [regex]::Match($dumpText, "(?ms)^query [\w.]*\b$name\b.*?^\}")
    if (-not $m.Success) { throw "no query $name in the dump" }
    $m.Value
}
$expect = @(
    @{ q = 'ListGenerated';  has = 'a generated struct, columns by position' },
    @{ q = 'ListNative';     has = 'columns by position' },
    @{ q = 'ListMapped';     has = 'columns by position' },
    @{ q = 'Summary';        has = 'a generated struct, columns by position' },
    @{ q = 'ListFree';       has = 'columns by name' },        # unchecked
    @{ q = 'ListPicked';     has = 'columns by name' },
    @{ q = 'LegacyNative';   has = 'columns by name' },        # checked, but a * in it
    @{ q = 'LegacyGenerated'; has = 'a generated struct, columns by name' },
    @{ q = 'LegacyFixed';    has = 'columns by position' },    # named columns: by position
    @{ q = 'InsertOwner';    none = 'rows:' },                 # the group's entity does not make it a query of rows
    @{ q = 'ListOwners';     has = 'rows: list of app::Owner' }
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
if ($bad) { throw "$bad decision(s) in --dump-qry are not what qry_map.qry is meant to show" }
if (-not $Quiet) { "dump: $($expect.Count) mapping decisions as expected" }

# ---- build and run ---------------------------------------------------------------
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'   # req-build-dilc.ps1 made it, with the device's -D list
$exe = Join-Path $work 'qry-map-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'qry_map_dtest.cpp'),
    (Join-Path $gen  'qry_map.qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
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

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
