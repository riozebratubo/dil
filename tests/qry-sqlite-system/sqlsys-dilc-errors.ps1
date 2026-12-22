<#
.SYNOPSIS
    What dilc --sqlite android refuses, and that it refuses only that.

.DESCRIPTION
    Each case is a tiny .qry compiled twice: with the bundled engine (3.51),
    where it must compile -- unless the case says it fails there too -- and
    with --sqlite android (SQLite 3.22.0, Android 9's), where it must fail with
    the phrase given. The good cases at the end compile under both, so the test
    cannot pass by refusing everything.

    Writes into build\sqlsys-dilc-errors. Needs build\dilc-host\dilc.exe.

.EXAMPLE
    .\tests\qry-sqlite-system\sqlsys-dilc-errors.ps1
    .\tests\qry-sqlite-system\sqlsys-dilc-errors.ps1 -Show
#>
[CmdletBinding()]
param([switch] $Show)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\sqlsys-dilc-errors'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$pre = @'
Database { id: d
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT UNIQUE, n INTEGER, s TEXT)" }
}

'@

$cases = @(
    @{ name = 'returning'; want = 'near "RETURNING"'
       src = $pre + 'Q { property string name  query: "INSERT INTO t(name) VALUES ({name}) RETURNING id"  returns: scalar int }' },
    # Hand-written upserts dilc cannot rewrite faithfully for 3.22.
    @{ name = 'upsert-two-rows'; want = 'more than one VALUES row'
       src = $pre + 'Q { property string a  property string b  query: "INSERT INTO t(name) VALUES ({a}), ({b}) ON CONFLICT(name) DO NOTHING" }' },
    @{ name = 'upsert-select'; want = 'INSERT ... SELECT'
       src = $pre + 'Q { query: "INSERT INTO t(name) SELECT s FROM t WHERE 1 ON CONFLICT(name) DO NOTHING" }' },
    @{ name = 'upsert-no-target'; want = 'ON CONFLICT with no target'
       src = $pre + 'Q { property string name  query: "INSERT INTO t(name) VALUES ({name}) ON CONFLICT DO NOTHING" }' },
    @{ name = 'upsert-update-where'; want = 'DO UPDATE ... WHERE'
       src = $pre + 'Q { property string name  query: "INSERT INTO t(name, n) VALUES ({name}, 1) ON CONFLICT(name) DO UPDATE SET n = n + 1 WHERE n < 5" }' },
    @{ name = 'upsert-bind-after'; want = 'a {bind} after ON CONFLICT'
       src = $pre + 'Q { property string name  property int k  query: "INSERT INTO t(name) VALUES ({name}) ON CONFLICT(name) DO UPDATE SET n = {k}" }' },
    @{ name = 'upsert-hole'; want = 'a {{ }} hole'
       src = $pre + 'Q { property string name  property bool up: false  query: "INSERT INTO t(name) VALUES ({name}) {{ up ? ''ON CONFLICT(name) DO NOTHING'' : '''' }}" }' },
    @{ name = 'upsert-excluded-unwritten'; want = 'a column the INSERT does not write'
       src = $pre + 'Q { property string name  query: "INSERT INTO t(name) VALUES ({name}) ON CONFLICT(name) DO UPDATE SET s = excluded.s" }' },
    @{ name = 'upsert-target-not-unique-hand'; want = "is not the table's PRIMARY KEY"; bundledFails = $true
       src = $pre + 'Q { property string s  query: "INSERT INTO t(s) VALUES ({s}) ON CONFLICT(s) DO NOTHING" }' },
    @{ name = 'window-function'; want = 'SQLite 3.22.0'
       src = $pre + 'Q { query: "SELECT row_number() OVER (ORDER BY id) FROM t"  returns: scalar int }' },
    @{ name = 'iif'; want = 'no such function: iif'
       src = $pre + 'Q { query: "SELECT iif(n > 0, 1, 0) FROM t"  returns: scalar int }' },
    @{ name = 'drop-column'; want = 'SQLite 3.22.0'
       src = @'
Database { id: d
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, s TEXT)" }
    Migration { version: 2; sql: "ALTER TABLE t DROP COLUMN s" }
}
Q { query: "SELECT count(*) FROM t"  returns: scalar int }
'@ },
    @{ name = 'rename-column'; want = 'SQLite 3.22.0'
       src = @'
Database { id: d
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT)" }
    Migration { version: 2; sql: "ALTER TABLE t RENAME COLUMN name TO title" }
}
Q { query: "SELECT count(*) FROM t"  returns: scalar int }
'@ },
    @{ name = 'app-function'; want = 'cannot be given a function'
       src = @'
Database { id: d
    function fold(1)
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT)" }
}
Q { query: "SELECT fold(name) FROM t"  returns: scalar string }
'@ },
    @{ name = 'app-collation'; want = 'cannot be given a collation'
       src = @'
Database { id: d
    collation reverse
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT)" }
}
Q { query: "SELECT name FROM t ORDER BY name COLLATE reverse"  returns: scalar string }
'@ },
    # Fails under both: the bundled engine's ON CONFLICT refuses the target, and
    # under android dilc has to say the same without that clause.
    @{ name = 'upsert-target-not-unique'; want = "is not the table's PRIMARY KEY"; bundledFails = $true
       src = $pre + 'Q { kind: upsert  table: "t"  property string s  property int n  conflict: "s" }' }
)

$good = @(
    @{ name = 'good-generated-upsert-unique'
       src = $pre + 'Q { kind: upsert  table: "t"  property string name  property int n  conflict: "name" }' },
    @{ name = 'good-generated-upsert-key'
       src = $pre + 'Q { kind: upsert  table: "t"  property int id  property string s }' },
    @{ name = 'good-generated-upsert-nothing'
       src = $pre + 'Q { kind: upsert  table: "t"  property string name  conflict: "name" }' },
    @{ name = 'good-hand-upsert-nothing'
       src = $pre + 'Q { property string name  query: "INSERT INTO t(name) VALUES ({name}) ON CONFLICT(name) DO NOTHING"  returns: changes }' },
    @{ name = 'good-hand-upsert-update'
       src = $pre + 'Q { property string name  property int n  query: "INSERT INTO t(name, n) VALUES ({name}, {n}) ON CONFLICT(name) DO UPDATE SET n = n + excluded.n"  returns: changes }' },
    @{ name = 'good-plain-sql'
       src = $pre + 'Q { property int n  query: "SELECT count(*) FROM t WHERE n > {n} AND name LIKE ''a%''"  returns: scalar int }' }
)

$bad = 0
function Run-Dilc([string] $file, [string] $engine) {
    $out = & $dilc $file -o (Join-Path $work 'gen') --sqlite $engine 2>&1 | ForEach-Object { "$_" }
    return @{ code = $LASTEXITCODE; text = ($out -join "`n") }
}

foreach ($c in $cases + $good) {
    $file = Join-Path $work "$($c.name).qry"
    Set-Content -Path $file -Value $c.src -Encoding UTF8
    $b = Run-Dilc $file 'bundled'
    $a = Run-Dilc $file 'android'
    if ($Show) { "--- $($c.name) [bundled $($b.code)]`n$($b.text)`n--- $($c.name) [android $($a.code)]`n$($a.text)" }
    $isGood = $c.name -like 'good-*'
    if ($isGood) {
        if ($b.code -ne 0) { "FAIL $($c.name): bundled refused it:`n$($b.text)"; $bad++ }
        if ($a.code -ne 0) { "FAIL $($c.name): android refused it:`n$($a.text)"; $bad++ }
        continue
    }
    if (-not $c.bundledFails -and $b.code -ne 0) { "FAIL $($c.name): bundled refused it:`n$($b.text)"; $bad++ }
    if ($a.code -eq 0) { "FAIL $($c.name): android compiled it"; $bad++ }
    elseif ($a.text -notmatch [regex]::Escape($c.want)) { "FAIL $($c.name): android said, without '$($c.want)':`n$($a.text)"; $bad++ }
}
$n = $cases.Count + $good.Count
if ($bad) { "$bad failure(s) in $n cases"; exit 1 }
"sqlsys-dilc-errors: $n cases as expected"
exit 0
