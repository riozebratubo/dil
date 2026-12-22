<#
.SYNOPSIS
    Checks that dilc refuses a bad `Query` element in a .dil, and says something
    useful about it.

.DESCRIPTION
    The other half of qry-element-dtest.ps1: that one checks what a correct Query
    does, this one checks what an incorrect one is told. A Query is resolved
    against the .qry files the compile was given (--queries), so each case is a
    tiny .dil compiled against the .qry written below, and checked for a non-zero
    exit and a phrase the message has to contain. The good cases at the end have
    to compile, so the test cannot pass by refusing everything.

    Needs PowerShell 7 (`?:`).

.EXAMPLE
    .\tests\qry-core\qry-element-error-test.ps1
    .\tests\qry-core\qry-element-error-test.ps1 -Show      # every message, as printed
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Show, [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-element-error-test' }
$gen  = Join-Path $work 'gen'
$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
New-Item -ItemType Directory -Force -Path $gen | Out-Null

if (-not $DilcExe -and -not (Test-Path $dilc)) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet
}

$qry = Join-Path $work 'elem.qry'
Set-Content -Path $qry -Encoding UTF8 -Value @'
enum E { A, B }

Database { id: layer
    connection: per_thread
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT NOT NULL, n INTEGER)" }
}
Database { id: apps
    Migration { version: 1; sql: "CREATE TABLE u(id INTEGER PRIMARY KEY)" }
}

G {
    database: layer
    table:    "t"

    Count { query: "SELECT count(*) FROM t"  returns: scalar int }
    One { kind: select  property int key  where "id = {key}"  returns: one }
    OneNative { kind: select  property int key  where "id = {key}"  returns: one  entity: native "app::T" }
    Many { kind: select }
    Named { query: "SELECT name FROM t WHERE id = {key}"  property int key  returns: scalar string }
    Needs { query: "SELECT count(*) FROM t WHERE n >= {n}"  property int n  returns: scalar int }
    Bulk { query: "SELECT count(*) FROM t WHERE n IN ({ns})"  property list<int> ns  returns: scalar int }
    Tagged { query: "SELECT count(*) FROM t WHERE name IN ({names})"  property list<string> names  returns: scalar int }
    Kind { query: "SELECT count(*) FROM t WHERE n = {e}"  property E e: E.A  returns: scalar int }
    Add { kind: insert  entity: native "app::T"  instance: row }
    Like { kind: select  entity: native "app::T"  instance: row  where "n = {row.n}" }
    Any { query: "SELECT 1 FROM t"  returns: exists }
    Wipe { kind: delete  where all }
    Opt { query: "SELECT count(*) FROM t WHERE n = {n}"  property int n: null  returns: scalar int }
    Limit { query: "SELECT count(*) FROM t WHERE n >= {threshold}"  property int threshold: 5  returns: scalar int }
    Names { query: "SELECT name FROM t"  returns: list string }
    NameOf { query: "SELECT id, name FROM t"  returns: map int -> string }
}

Foreign {
    database: apps
    Mine { query: "SELECT count(*) FROM u"  returns: scalar int }
}
'@
& $dilc $qry -o $gen 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'elem.qry does not compile; the .dil cases cannot run' }

# name, expected phrase, source
$cases = @(
    @{ name = 'no-query'; want = "a Query needs 'query:'"; src = 'S : Item { Query { id: q } }' },
    @{ name = 'unknown-id'; want = 'no query has the id'; src = 'S : Item { Query { id: q; query: "nope" } }' },
    @{ name = 'did-you-mean-id'; want = 'did you mean'; src = 'S : Item { Query { id: q; query: "coun" } }' },
    @{ name = 'id-not-a-literal'; want = 'written out'; src = @'
S : Item {
    property string which: "count"
    Query { id: q; query: which }
}
'@ },
    @{ name = 'takes-an-object'; want = "of the app's own class"; src = 'S : Item { Query { id: q; query: "add" } }' },
    @{ name = 'required-property'; want = 'has to be given one here'; src = 'S : Item { Query { id: q; query: "needs" } }' },
    @{ name = 'required-list-property'; want = 'has to be given one here'; src = 'S : Item { Query { id: q; query: "bulk" } }' },
    @{ name = 'unknown-property'; want = "has no property 'zzz'"; src = 'S : Item { Query { id: q; query: "count"; zzz: 1 } }' },
    @{ name = 'did-you-mean-property'; want = 'did you mean'; src = 'S : Item { Query { id: q; query: "limit"; threshhold: 1 } }' },
    @{ name = 'wrong-type'; want = "'names'"; src = 'S : Item { Query { id: q; query: "tagged"; names: 5 } }' },
    @{ name = 'writes-a-report'; want = 'is what a Query reports'; src = 'S : Item { Query { id: q; query: "count"; busy: true } }' },
    @{ name = 'enum-property-not-a-name'; want = "'e'"; src = 'S : Item { Query { id: q; query: "kind"; e: 1 } }' },
    @{ name = 'enum-property-unknown-name'; want = 'is not a value of E'; src = 'S : Item { Query { id: q; query: "kind"; e: "C" } }' },
    @{ name = 'select-with-an-instance'; want = "of the app's own class"; src = 'S : Item { Query { id: q; query: "like" } }' },
    @{ name = 'holds-children'; want = 'holds no elements'; src = 'S : Item { Query { id: q; query: "count"; Item { } } }' },
    @{ name = 'no-result-of-a-write'; want = 'declares no result'; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "wipe"; onFinished: { total = result.value } }
}
'@ },
    @{ name = 'result-of-a-list'; want = 'reads through a model'; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "many"; onFinished: { total = result.value } }
}
'@ },
    @{ name = 'result-of-a-native-row'; want = 'members DIL cannot see'; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "oneNative"; key: 1; onFinished: { total = result.id } }
}
'@ },
    @{ name = 'values-of-a-list-t'; want = 'which only C++ reads: a Query has no result.values'; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "names"; onFinished: { total = result.values } }
}
'@ },
    @{ name = 'values-of-a-map'; want = 'returns a map (`returns: map K -> V`)'; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "nameOf"; onFinished: { total = result.values } }
}
'@ },
    @{ name = 'unknown-result'; want = "has no 'nope'"; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "count"; onFinished: { total = result.nope } }
}
'@ },
    @{ name = 'did-you-mean-result'; want = 'did you mean'; src = @'
S : Item {
    property int total: 0
    Query { id: q; query: "count"; onFinished: { total = result.valu } }
}
'@ },
    @{ name = 'no-such-method'; want = 'has run and cancel'; src = @'
S : Item {
    Query { id: q; query: "count" }
    function go() { q.send() }
}
'@ },
    @{ name = 'run-in-a-binding'; want = 'a binding cannot run or cancel a query'; src = @'
S : Item {
    Query { id: q; query: "count" }
    Text { text: "{q.run()}" }
}
'@ },
    @{ name = 'own-qryfailure'; want = "'QryFailure' is DIL's own"; src = @'
enum QryFailure { Nope }
S : Item { Query { id: q; query: "count" } }
'@ }
)

$failed = 0
foreach ($c in $cases) {
    $path = Join-Path $work ($c.name + '.dil')
    Set-Content -Path $path -Encoding UTF8 -Value $c.src

    $out = & $dilc $path -o $gen --controls (Join-Path $root 'dil\controls') --queries $qry 2>&1 | Out-String
    $code = $LASTEXITCODE

    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }

    if ($code -eq 0) {
        "  FAIL  $($c.name): dilc accepted it"
        $failed++
    } elseif ($out -notmatch [regex]::Escape($c.want)) {
        "  FAIL  $($c.name): the message does not say `"$($c.want)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}

# A Query written with no .qry behind it at all: the same screen, compiled without --queries.
$orphan = Join-Path $work 'orphan.dil'
Set-Content -Path $orphan -Encoding UTF8 -Value 'S : Item { Query { id: q; query: "count" } }'
$out = & $dilc $orphan -o $gen --controls (Join-Path $root 'dil\controls') 2>&1 | Out-String
if ($LASTEXITCODE -eq 0) {
    '  FAIL  orphan.dil: dilc accepted a Query with no .qry behind it'
    $failed++
} elseif ($out -notmatch 'compiled against no \.qry file') {
    '  FAIL  orphan.dil: the message does not say which .qry is missing'
    $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
    $failed++
}

# ...and screens that should compile, so this half cannot pass by refusing everything.
$good = @(
    @{ name = 'good-everything'; src = @'
S : Item {
    id: app
    property string line: ""
    property int    n:    0
    property real   avg:  0
    property bool   yes:  false
    property string who:  "dil"

    Query {
        id: c
        query: "count"
        onFinished: { app.n = result.value; app.yes = result.found }
        onFailed:   { app.line = "{failure}: {message} {code}" }
    }
    Query { id: one; query: "one"; key: app.n
        onFinished: { app.line = result.name; app.n = result.id; app.avg = result.n; app.yes = result.found } }
    Query { id: named; query: "named"; key: 1; onFinished: { app.line = result.value } }
    Query { id: needs; query: "needs"; n: 3 * app.n }
    Query { id: tagged; query: "tagged"; names: ["a", "b"] }
    Query { id: kind; query: "kind" }
    Query { id: any; query: "any"; onFinished: { app.yes = result.exists } }
    Query { id: wipe; query: "wipe"; onFinished: { app.n = changes + lastRowid + rowCount } }
    Query { id: many; query: "many"; onFinished: { app.n = rowCount } }
    Query { id: names; query: "names"; onFinished: { app.n = rowCount } }
    Query { id: nameOf; query: "nameOf"; onFinished: { app.n = rowCount } }
    Query { id: opt; query: "opt"; n: app.n }
    Query { id: mine; query: "mine" }
    Query { id: bulk; query: "bulk"; ns: [1, 2, app.n] }
    Query { id: kind2; query: "kind"; e: "B" }
    Query { id: kind3; query: "kind"; e: app.who }

    Text { text: c.busy ? "..." : app.line }
    Text { text: needs.failure == QryFailure.Require ? "require" : "{needs.elapsed}" }
    Text { text: c.success ? "ok" : "{c.code}" }
    function go()   { c.run(); one.run(); many.run() }
    function stop() { c.cancel() }
}
'@ }
)
foreach ($c in $good) {
    $path = Join-Path $work ($c.name + '.dil')
    Set-Content -Path $path -Encoding UTF8 -Value $c.src
    $out = & $dilc $path -o $gen --controls (Join-Path $root 'dil\controls') --queries $qry 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) {
        "  FAIL  $($c.name): dilc refused a Query element that is fine"
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}

"$($cases.Count + $good.Count + 1) cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)
