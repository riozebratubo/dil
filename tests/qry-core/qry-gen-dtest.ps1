<#
.SYNOPSIS
    Compiles tests\qry-core\qry_gen.qry with dilc, checks the
    statements it decided to write, then builds and runs qry_gen_dtest.cpp
    against the generated C++.

.DESCRIPTION
    Same steps as qry-map-dtest.ps1 -- dilc turns the .qry into C++ against a
    schema it builds in its own SQLite, the C++ is compiled and run against the
    same SQLite -- with `dilc --dump-qry` in between: it prints the SQL of every
    form of each generated statement and, for a column statement, which columns
    it writes from which members. This script holds a few of those to what they
    must be. A test on a table that happens to match would pass with a wrong
    statement (an upsert that overwrites the key it should keep, a limit that is
    not there), so the dump is where the text is looked at.

    Pass -Dump to see the resolved qry_gen.qry and stop.

.EXAMPLE
    .\tests\qry-core\qry-gen-dtest.ps1
    .\tests\qry-core\qry-gen-dtest.ps1 -Dump
    .\tests\qry-core\qry-gen-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-gen-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}

$qry = Join-Path $here 'qry_gen.qry'

if ($Dump) {
    & $dilc --dump-qry $qry
    exit $LASTEXITCODE
}

& $dilc $qry -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_gen.qry' }
if (-not $Quiet) { "dilc wrote $gen\qry_gen.qry.h/.cpp" }

# ---- the statements dilc decided to write ----------------------------------------
$dumpText = (& $dilc --dump-qry $qry 2>&1 | ForEach-Object { "$_" }) -join "`n"   # not $dump: that is the -Dump switch
function Query-Section([string] $name) {
    $m = [regex]::Match($dumpText, "(?ms)^query [\w.]*\b$name\b.*?^\}")
    if (-not $m.Success) { throw "no query $name in the dump" }
    $m.Value
}
$expect = @(
    # a select: columns by position, LIMIT 1 for `one`, the limit and offset forms
    @{ q = 'AllPosts';     has = 'columns by position' },
    @{ q = 'GetPost';      has = 'WHERE (id = ?1) LIMIT 1' },
    @{ q = 'PostExists';   has = 'LIMIT 1' },
    @{ q = 'Newest';       has = 'ORDER BY id DESC LIMIT 2' },
    @{ q = 'SkipFirst';    has = 'ORDER BY id LIMIT -1 OFFSET ?1' },
    @{ q = 'Search';       has = 'variant 16:' },                                   # 2 x 2 x 2 x 2
    @{ q = 'Search';       has = 'WHERE 1 AND (text LIKE ?1) ORDER BY id DESC LIMIT ?2 OFFSET ?3' },
    @{ q = 'UsesShared';   has = 'WHERE (user_id = ?1) ORDER BY id' },
    @{ q = 'PostSummaries'; has = 'a generated struct, columns by position' },
    # a column statement: which columns, from which members
    @{ q = 'AddPost';      has = 'column id <- post.id  omit-when-default  writeback  natural' },
    @{ q = 'AddPost';      has = 'variant 6:' },     # id, kind, created, level may be left out: all in, all out, each out alone
    @{ q = 'AddPost';      none = 'variant 7:' },
    @{ q = 'AddMapped';    has = 'column user_id <- post.owner  on-null' },
    @{ q = 'AddMapped';    has = 'column tags <- post.tags  text-enum  via app::TagsCodec' },
    @{ q = 'AddPostProps'; has = 'INSERT INTO "posts" ("text", "user_id", "score") VALUES (?1, ?2, ?3)' },
    @{ q = 'AddNote';      has = 'column stars <- stars  omit-when-default' },     # from the description's `default`
    # an upsert: the target, and the key left alone when the conflict is elsewhere
    @{ q = 'SavePostById'; has = 'ON CONFLICT ("id") DO UPDATE SET "text" = excluded."text"' },
    @{ q = 'SavePost';     has = 'ON CONFLICT ("text") DO UPDATE SET "user_id" = excluded."user_id"' },
    @{ q = 'SavePost';     none = 'SET "id" =' },
    @{ q = 'SaveKv';       has = 'ON CONFLICT ("k") DO UPDATE SET "v" = excluded."v"' },
    # update and delete: the key finds the row
    @{ q = 'UpdatePost';   has = 'WHERE "id" = ?9' },
    @{ q = 'RenamePost';   has = 'UPDATE "posts" SET "text" = ?1 WHERE "id" = ?2' },
    @{ q = 'SetWeight';    has = 'UPDATE "tags" SET "weight" = ?1 WHERE "post_id" = ?2 AND "name" = ?3' },
    @{ q = 'DeleteTag';    has = 'DELETE FROM "tags" WHERE "post_id" = ?1 AND "name" = ?2' },
    @{ q = 'DeletePost';   has = 'DELETE FROM "posts" WHERE "id" = ?1' },
    # fragments: the lines, and the limit's sub-select on the rowid or on the key
    @{ q = 'UpdateText';   has = 'UPDATE "posts" SET text = ?1 WHERE (id = ?2)' },
    @{ q = 'BumpScores';   has = 'UPDATE "posts" SET score = COALESCE(score, 0) + ?1' },
    @{ q = 'DeleteAll';    has = 'DELETE FROM "posts"' },
    @{ q = 'TrimOld';      has = 'WHERE rowid IN (SELECT rowid FROM "posts" WHERE (user_id = ?1) ORDER BY id LIMIT ?2)' },
    @{ q = 'TrimKv';       has = 'WHERE "k" IN (SELECT "k" FROM "kv" WHERE (k LIKE ?1) LIMIT 1)' }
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
if ($bad) { throw "$bad decision(s) in --dump-qry are not what qry_gen.qry is meant to show" }
if (-not $Quiet) { "dump: $($expect.Count) statements as expected" }

# ---- build and run ---------------------------------------------------------------
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'   # req-build-dilc.ps1 made it, with the device's -D list
$exe = Join-Path $work 'qry-gen-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'qry_gen_dtest.cpp'),
    (Join-Path $gen  'qry_gen.qry.cpp'),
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
