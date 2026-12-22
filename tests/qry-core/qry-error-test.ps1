<#
.SYNOPSIS
    Checks that dilc refuses a bad .qry, and says something useful about it.

.DESCRIPTION
    The other half of qry-unit-dtest.ps1: that one checks what a correct .qry
    compiles to, this one checks what an incorrect one is told. DIL's bargain
    is errors at build time with a file and a line, so the messages are part of
    the feature and worth a test of their own.

    Each case is a tiny .qry written into build\qry-error-test, compiled, and
    checked for a non-zero exit and for a phrase the message has to contain.
    The "good" cases at the end have to compile -- so the test cannot pass by
    refusing everything -- and some of them have to warn, or not warn.

.EXAMPLE
    .\tests\qry-core\qry-error-test.ps1
    .\tests\qry-core\qry-error-test.ps1 -Show      # every message, as printed
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Show, [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-error-test' }
$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
New-Item -ItemType Directory -Force -Path $work | Out-Null

if (-not $DilcExe -and -not (Test-Path $dilc)) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet
}

# The schemas a `table` is compared with: fx_ok.db, fx_ok.sql, fx_bad.sql, notadb.db.
python (Join-Path $PSScriptRoot 'make_fixtures.py') $work | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'make_fixtures.py failed' }

# One Database with a table to query, in front of every case that needs one.
$pre = @'
Database { id: d
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, n INTEGER, s TEXT, state TEXT)" }
}

'@

# name, expected phrase, source (with $pre in front unless `bare`)
$cases = @(
    #-- the grammar -----------------------------------------------------------
    #-- into model (stage 4) --------------------------------------------------
    @{ name = 'into-not-model'; want = '`into` takes `model'; src = 'Q { kind: select  table: "t"  into rows "x" }' },
    @{ name = 'into-model-empty'; want = 'this one is empty'; src = 'Q { kind: select  table: "t"  into model "  " }' },
    @{ name = 'into-model-not-a-string'; want = 'expected a quoted string'; src = 'Q { kind: select  table: "t"  into model x }' },

    #-- boxed --------------------------------------------
    @{ name = 'boxed-into-model'; want = '`boxed` rows are std::unique_ptr'; src = 'Q { kind: select  table: "t"  entity: native "a::P" boxed  into model "m()" }' },
    @{ name = 'boxed-group-into-model'; want = '`boxed` rows are std::unique_ptr'; src = 'G { table: "t"  entity: native "a::P" boxed  Q { kind: select  into model "m()" } }' },
    @{ name = 'boxed-without-entity'; want = '`boxed` goes after the class an entity names'; src = 'Q { query: "SELECT id FROM t"  returns: list  boxed }' },

    #-- list T and map K -> V ---------------------------
    @{ name = 'values-with-entity'; want = '`entity:` says what rows go into, and `returns: list int` gives the first column'; src = 'Q { query: "SELECT id FROM t"  returns: list int  entity: native "a::P" }' },
    @{ name = 'values-with-map-line'; want = 'take the `map` lines out'; src = 'Q { query: "SELECT id, name FROM t"  returns: map int -> string  map id -> key }' },
    @{ name = 'values-into-model'; want = '`into model` takes rows, and `returns: list string`'; src = 'Q { query: "SELECT name FROM t"  returns: list string  into model "m()" }' },
    @{ name = 'map-one-column'; want = 'gives the first two columns of each row, and its statement returns 1 column'; src = 'Q { query: "SELECT id FROM t"  returns: map int -> int }' },
    @{ name = 'list-no-columns'; want = 'its statement returns 0 columns'; src = 'Q { query: "DELETE FROM t"  returns: list int }' },
    @{ name = 'map-no-arrow'; want = 'expected -> and the value''s type'; src = 'Q { query: "SELECT id, name FROM t"  returns: map int string }' },
    @{ name = 'map-no-key-type'; want = '`returns: map` takes a key and a value type'; src = 'Q { query: "SELECT id, name FROM t"  returns: map }' },
    @{ name = 'map-optional-key'; want = 'a map''s key cannot be optional'; src = 'Q { query: "SELECT id, name FROM t"  returns: map int? -> string }' },
    @{ name = 'values-generated-select'; want = 'a generated select returns rows'; src = 'Q { table: "t"  kind: select  returns: list int }' },
    @{ name = 'values-on-insert'; want = 'not `map int -> int`'; src = 'Q { table: "t"  kind: insert  property string name  returns: map int -> int }' },
    @{ name = 'into-model-twice'; want = 'is said twice'; src = 'Q { kind: select  table: "t"  into model "a()"  into model "b()" }' },
    @{ name = 'into-model-key-not-a-name'; want = 'names a member of the row'; src = 'Q { kind: select  table: "t"  into model "m()" key "a b" }' },
    @{ name = 'into-model-key-not-a-string'; want = 'expected a quoted string'; src = 'Q { kind: select  table: "t"  into model "m()" key id }' },
    @{ name = 'into-model-key-not-a-member'; want = 'is not a member of the row dilc writes'; src = 'Q { kind: select  table: "t"  into model "m()" key "nope" }' },
    @{ name = 'into-model-on-one'; want = 'takes the rows of a list'; src = 'Q { kind: select  table: "t"  returns: one  into model "m()" }' },
    @{ name = 'into-model-on-scalar'; want = 'takes the rows of a list'; src = 'Q { query: "SELECT count(*) FROM t"  returns: scalar int  into model "m()" }' },
    @{ name = 'into-model-on-a-write'; want = 'takes no `into model`'; src = 'Q { kind: insert  table: "t"  property string name  into model "m()" }' },
    @{ name = 'into-model-on-exists'; want = 'takes the rows of a list'; src = 'Q { query: "SELECT 1 FROM t"  returns: exists  into model "m()" }' },
    @{ name = 'returns-nonsense'; want = 'is not a result shape'; src = 'Q { query: "SELECT 1"  returns: sideways }' },
    @{ name = 'returns-scalar-type'; want = 'is not a scalar type'; src = 'Q { query: "SELECT 1"  returns: scalar blob }' },
    @{ name = 'setting-twice'; want = 'is said twice in this block'; src = 'Q { table: "a"  table: "b"  query: "SELECT 1" }' },
    @{ name = 'query-twice'; want = 'is said twice in this block'; src = 'Q { query: "SELECT 1"  query: "SELECT 2" }' },
    @{ name = 'setting-no-colon'; want = 'a setting is written'; src = 'Q { table "a"  query: "SELECT 1" }' },
    @{ name = 'unknown-keyword'; want = 'is not something a query block declares'; src = 'Q { colour: red  query: "SELECT 1" }' },
    @{ name = 'unterminated-block'; want = 'unterminated block Q'; src = 'Q { query: "SELECT 1"' },
    @{ name = 'unterminated-string'; want = 'unterminated string literal'; src = "Q { query: `"SELECT 1 }" },
    @{ name = 'block-without-brace'; want = 'expected { after the block name'; src = 'Q query: "SELECT 1"' },
    @{ name = 'nested-too-deep'; want = 'blocks nest one level'; src = 'G { A { B { query: "SELECT 1" } } }' },
    @{ name = 'group-carries-property'; want = 'a group carries defaults only'; src = 'G { property int x  A { query: "SELECT 1" } }' },
    @{ name = 'require-no-message'; want = 'says why it failed'; src = 'Q { property int x: 1  require x > 0  query: "SELECT 1" }' },
    @{ name = 'property-bad-list'; want = 'is not one this layer binds'; src = 'Q { property list<blob> x  query: "SELECT 1" }' },
    @{ name = 'property-reserved-name'; want = 'cannot be a property'; src = 'Q { property int and  query: "SELECT 1" }' },
    @{ name = 'property-int-default-real'; want = 'an int default is a whole number'; src = 'Q { property int x: 1.5  query: "SELECT 1" }' },
    @{ name = 'property-bool-default'; want = 'a bool default is true or false'; src = 'Q { property bool x: 1  query: "SELECT 1" }' },
    @{ name = 'enum-default-wrong-enum'; want = 'is not it'; src = "enum A { X }`nenum B { Y }`nQ { property A a: B.Y  query: `"SELECT 1`" }" },
    @{ name = 'enum-default-no-value'; want = 'has no value called SIDE'; src = "enum Order { ASC, DESC }`nQ { property Order o: Order.SIDE  query: `"SELECT 1`" }" },
    @{ name = 'enum-empty'; want = 'has no values'; src = "enum Order { }`nQ { query: `"SELECT 1`" }" },
    # An empty enum named bare in a hole: typing it read values[0] and crashed dilc (review 2026-11-04g).
    @{ name = 'enum-empty-in-hole'; want = 'has no values'; src = "enum Order { }`nQ { property int x: 1  query: `"SELECT id FROM t WHERE id = {x} {{ Order }}`"  returns: list }" },
    @{ name = 'enum-duplicate-value'; want = 'already has a value called'; src = "enum Order { A, A }`nQ { query: `"SELECT 1`" }" },
    @{ name = 'enum-duplicate-number'; want = 'the value 1 is already used by ''A'''; src = "enum Order { A = 1, B = 1 }`nQ { query: `"SELECT 1`" }" },
    @{ name = 'enum-collides-with-block'; want = 'is already an enum'; src = "Order { query: `"SELECT 1`" }`nenum Order { A }" },
    @{ name = 'enum-hidden-by-a-grouped-block'; want = 'would hide the enum'; src = "enum Status { A }`nG { Status { query: `"SELECT 1`" } }" },
    @{ name = 'stray-token'; want = 'expected a block name'; src = '42' },
    @{ name = 'lone-brace-in-sql'; want = 'a lone } closes nothing'; src = 'Q { query: "SELECT 1 }" }' },
    @{ name = 'unclosed-brace-in-sql'; want = 'is never closed'; src = 'Q { query: "SELECT {x" }' },
    @{ name = 'bad-bind-text'; want = 'is not a bind'; src = 'Q { query: "SELECT {a b}" }' },
    @{ name = 'unclosed-hole'; want = 'never closed by a }}'; src = 'Q { query: "SELECT {{ 1" }' },
    @{ name = 'empty-hole'; want = 'an empty {{ }}'; src = 'Q { query: "SELECT {{ }}" }' },
    @{ name = 'hole-in-fragment'; want = 'a fragment cannot hold a {{ }}'; src = 'Q { property bool b: true  query: "SELECT 1 {{ b ? ''{{ 1 }}'' : '''' }}" }' },
    @{ name = 'bad-suffix'; want = 'is bound as `int` or `text`'; src = 'Q { property int x: 1  query: "SELECT {x:blob}" }' },

    #-- Database ---------------------------------------------------------------
    @{ name = 'database-no-id'; bare = $true; want = 'a Database needs an id'; src = 'Database { Migration { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'database-id-not-identifier'; bare = $true; want = 'has to be an identifier'; src = 'Database { id: "a-b" }' },
    @{ name = 'database-unknown-keyword'; bare = $true; want = 'is not something a Database declares'; src = 'Database { id: d  colour: red }' },
    @{ name = 'database-duplicate-id'; bare = $true; want = 'is already'; src = "Database { id: d }`nDatabase { id: d }" },
    @{ name = 'connection-twice'; bare = $true; want = 'is said twice'; src = 'Database { id: d  connection: per_thread  connection: app }' },
    @{ name = 'connection-nonsense'; bare = $true; want = '`connection:` is `app`'; src = 'Database { id: d  connection: sideways }' },
    @{ name = 'migration-duplicate'; bare = $true; want = 'is already declared on line'; src = "Database { id: d`n Migration { version: 1; sql: `"CREATE TABLE a(x)`" }`n Migration { version: 1; sql: `"CREATE TABLE b(x)`" } }" },
    @{ name = 'migration-no-sql'; bare = $true; want = 'needs its `sql:`'; src = 'Database { id: d  Migration { version: 1 } }' },
    @{ name = 'migration-no-version'; bare = $true; want = 'needs a `version:`'; src = 'Database { id: d  Migration { sql: "CREATE TABLE a(x)" } }' },
    @{ name = 'migration-version-zero'; bare = $true; want = 'a whole number from 1'; src = 'Database { id: d  Migration { version: 0; sql: "CREATE TABLE a(x)" } }' },
    @{ name = 'migration-unknown-key'; bare = $true; want = 'holds `version:`, `sql:` and `ensure column` lines'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(x)"; colour: red } }' },
    @{ name = 'migration-fails'; bare = $true; want = 'does not run'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE (" } }' },
    @{ name = 'migration-vacuum'; bare = $true; want = 'holds VACUUM'; src = 'Database { id: d  Migration { version: 1; sql: "VACUUM" } }' },
    @{ name = 'migration-journal-mode'; bare = $true; want = 'sets PRAGMA journal_mode'; src = 'Database { id: d  Migration { version: 1; sql: "PRAGMA journal_mode = DELETE" } }' },
    @{ name = 'migration-commit'; bare = $true; want = 'unable to commit'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(x); COMMIT" } }' },
    @{ name = 'migration-begin'; bare = $true; want = 'does not run'; src = 'Database { id: d  Migration { version: 1; sql: "BEGIN; CREATE TABLE a(x)" } }' },
    @{ name = 'table-duplicate'; bare = $true; want = 'is already described'; src = "Database { id: d`n table a { column int x }`n table a { column int y } }" },
    @{ name = 'table-no-columns'; bare = $true; want = 'describes no column'; src = 'Database { id: d  table a { } }' },
    @{ name = 'column-duplicate'; bare = $true; want = 'already has a column called'; src = 'Database { id: d  table a { column int x  column string x } }' },
    @{ name = 'column-bad-type'; bare = $true; want = 'is not a column type'; src = 'Database { id: d  table a { column number x } }' },
    @{ name = 'table-migrated-and-described'; bare = $true; want = 'both created by a migration and described'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(x)" }  table a { column int x } }' },
    @{ name = 'versions-bad-name'; bare = $true; want = 'has to be an identifier'; src = 'Database { id: d  versions: table "a b" }' },
    @{ name = 'versions-not-table'; bare = $true; want = 'is `table "name"`'; src = 'Database { id: d  versions: user_version }' },
    @{ name = 'function-duplicate'; bare = $true; want = 'is already declared in this Database'; src = 'Database { id: d  function f(1)  function f(2) }' },
    @{ name = 'function-bad'; bare = $true; want = 'the number of arguments'; src = 'Database { id: d  function f(x) }' },
    @{ name = 'collation-duplicate'; bare = $true; want = 'is already declared in this Database'; src = 'Database { id: d  collation c  collation c }' },

    #-- sources ----------------------------------------------------------------
    @{ name = 'source-missing'; bare = $true; want = 'cannot open'; src = 'Database { id: d  table things { source: "no_such.db"  column int id } }' },
    @{ name = 'source-not-a-database'; bare = $true; want = 'is not a SQLite database'; src = 'Database { id: d  table things { source: "notadb.db"  column int id } }' },
    @{ name = 'source-sql-fails'; bare = $true; want = 'does not run'; src = 'Database { id: d  table things { source: "fx_bad.sql"  column int id } }' },
    @{ name = 'source-sql-missing'; bare = $true; want = 'cannot read'; src = 'Database { id: d  table things { source: "no_such.sql"  column int id } }' },
    @{ name = 'source-no-table'; bare = $true; want = 'has no table called missing_t'; src = 'Database { id: d  table missing_t { source: "fx_ok.db"  column int id } }' },
    @{ name = 'source-no-column'; bare = $true; want = 'describes a column nope, and the source has none'; src = 'Database { id: d  table things { source: "fx_ok.db"  column int id  column int nope } }' },
    @{ name = 'source-wrong-type'; bare = $true; want = 'describes score as string'; src = 'Database { id: d  table things { source: "fx_ok.db"  column int id  column string score } }' },
    @{ name = 'source-wrong-type-sql'; bare = $true; want = 'describes id as string'; src = 'Database { id: d  table things { source: "fx_ok.sql"  column string id } }' },
    @{ name = 'source-blob-vs-text'; bare = $true; want = 'describes raw as string'; src = 'Database { id: d  table things { source: "fx_ok.db"  column string raw } }' },
    @{ name = 'source-default-from-database'; bare = $true; want = 'describes a column nope'; src = 'Database { id: d  source: "fx_ok.db"  table things { column int id  column int nope } }' },
    @{ name = 'source-version-not-accounted'; bare = $true; want = 'do not account for'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(x)" }  table things { source: "fx_ok.db"  column int id } }' },

    #-- `use`, ids, names --------------------------------------------------------
    @{ name = 'id-inferred-twice'; want = 'inferred from the block'; src = 'A { Get { query: "SELECT 1" } }
B { Get { query: "SELECT 2" } }' },
    @{ name = 'id-explicit-twice'; want = 'is also the id of'; src = 'X { id: same  query: "SELECT 1" }
Y { id: same  query: "SELECT 2" }' },
    @{ name = 'id-with-space'; want = 'without spaces or quotes'; src = 'X { id: "a b"  query: "SELECT 1" }' },
    @{ name = 'block-duplicate'; want = 'is already declared on line'; src = 'X { query: "SELECT 1" }
X { query: "SELECT 2" }' },
    @{ name = 'use-unknown'; want = 'there is no block called'; src = 'A { use Nowhere  query: "SELECT 1" }' },
    @{ name = 'use-unknown-suggests'; want = "did you mean 'Shared'"; src = 'Shared { property int x: 1 }
A { use Sharde  query: "SELECT 1" }' },
    @{ name = 'use-self'; want = 'cannot use itself'; src = 'A { use A  query: "SELECT 1" }' },
    @{ name = 'use-twice'; want = 'a second `use` would double'; src = 'Shared { property int x: 1 }
A { use Shared  use Shared  query: "SELECT {x}" }' },
    @{ name = 'use-cycle'; want = 'uses itself'; src = 'A { use B  query: "SELECT 1" }
B { use A }' },
    @{ name = 'use-group'; want = 'is a group'; src = 'G { P { query: "SELECT 1" } }
A { use G  query: "SELECT 2" }' },
    @{ name = 'use-ambiguous'; want = 'names more than one block'; src = 'G1 { P { property int x: 1 } Z { query: "SELECT 1" } }
G2 { P { property int y: 1 } W { query: "SELECT 2" } }
A { use P  query: "SELECT 3" }' },
    @{ name = 'use-too-deep'; want = 'deep at most'; src = 'B0 { property int x: 1 }
B1 { use B0 }
B2 { use B1 }
B3 { use B2 }
B4 { use B3 }
B5 { use B4 }
B6 { use B5 }
B7 { use B6 }
B8 { use B7 }
B9 { use B8 }
A  { use B9  query: "SELECT 1" }' },
    @{ name = 'property-twice'; want = 'is already declared in'; src = 'Q { property int x  property int x  query: "SELECT 1" }' },

    #-- the database a query runs against -----------------------------------------
    @{ name = 'no-database'; bare = $true; want = 'runs against no Database'; src = 'Q { query: "SELECT 1" }' },
    @{ name = 'two-databases-no-choice'; bare = $true; want = 'does not say which Database'; src = 'Database { id: one }
Database { id: two }
Q { query: "SELECT 1" }' },
    @{ name = 'database-typo'; bare = $true; want = "did you mean 'library'"; src = 'Database { id: library }
Q { database: libary  query: "SELECT 1" }' },

    #-- binds, holes, expressions --------------------------------------------------
    @{ name = 'bind-unknown'; want = "did you mean 'username'"; src = 'Q { property string username  query: "SELECT {usernme}" }' },
    @{ name = 'bind-suffix-int-on-string'; want = 'which binds as text'; src = 'Q { property string s  query: "SELECT {s:int}" }' },
    @{ name = 'bind-suffix-text-on-list'; want = 'does not bind as text'; src = 'Q { property list<int> l  query: "SELECT {l:text}" }' },
    @{ name = 'hole-bool'; want = 'is a bool'; src = 'Q { property bool flag: true  query: "SELECT {{ flag }}" }' },
    @{ name = 'hole-unknown-name'; want = 'there is no property called nope'; src = 'Q { query: "SELECT {{ nope }}" }' },
    @{ name = 'hole-null'; want = 'is not text'; src = 'Q { query: "SELECT {{ null }}" }' },
    @{ name = 'hole-table-unset'; want = '`table` is not set here'; src = 'Q { query: "SELECT * FROM {{table}}" }' },
    @{ name = 'hole-enum-bare'; want = 'is an enum; write one of its values'; src = 'enum Order { ASC }
Q { query: "SELECT {{ Order }}" }' },
    @{ name = 'hole-enum-value'; want = 'has no value called'; src = 'enum Order { ASC, DESC }
Q { query: "SELECT {{ Order.SIDEWAYS }}" }' },
    @{ name = 'condition-not-bool'; want = 'needs a bool'; src = 'Q { property int x  require x "x must be 1"  query: "SELECT 1" }' },
    @{ name = 'condition-hint-null'; want = 'asks whether an optional property is set'; src = 'Q { property int x  require x "x must be 1"  query: "SELECT 1" }' },
    @{ name = 'compare-string-int'; want = 'cannot compare'; src = 'Q { property string x  require x == 1 "no"  query: "SELECT 1" }' },
    @{ name = 'compare-null-literal'; want = 'compares nothing'; src = 'Q { property int x: 1  require null == null "no"  query: "SELECT 1" }' },
    @{ name = 'compare-null-expr'; want = 'only a property can be compared with null'; src = 'Q { property int x: 1  require x + 1 != null "no"  query: "SELECT 1" }' },
    @{ name = 'modulo-real'; want = '`%` takes two ints'; src = 'Q { property int x: 1  require x % 2.5 == 0 "no"  query: "SELECT 1" }' },
    @{ name = 'less-than-bool'; want = 'compares two numbers or two strings'; src = 'Q { property bool b: true  require b < true "no"  query: "SELECT 1" }' },
    @{ name = 'ternary-mismatch'; want = 'have to be the same kind of thing'; src = 'Q { property bool b: true  query: "SELECT {{ b ? 1 : ''x'' }}" }' },
    @{ name = 'length-of-int'; want = 'is the length of a string or a list'; src = 'Q { property int x: 1  require x.length > 0 "no"  query: "SELECT 1" }' },
    @{ name = 'unit-in-expression'; want = 'has no unit'; src = 'Q { property int x: 1  require x > 5px "no"  query: "SELECT 1" }' },
    @{ name = 'word-operator-alone'; want = 'is an operator here'; src = 'Q { property bool b: true  require and b "no"  query: "SELECT 1" }' },
    @{ name = 'ternary-no-colon'; want = 'needs its `:`'; src = 'Q { property bool b: true  query: "SELECT {{ b ? ''x'' }}" }' },
    @{ name = 'variant-cap'; want = 'the most it will is 64'; src = 'Q { property bool a: true
  query: "SELECT 1 {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }}" }' },
    @{ name = 'enum-property-unknown-enum'; want = 'is not a property type'; src = 'enum Order { ASC }
Q { property Ordr o  query: "SELECT 1" }' },
    @{ name = 'enum-property-did-you-mean'; want = "did you mean 'Order'"; src = 'enum Order { ASC }
Q { property Ordr o  query: "SELECT 1" }' },
    @{ name = 'group-database-typo'; bare = $true; want = "did you mean 'library'"; src = 'Database { id: library }
G { database: libary
  Q { query: "SELECT 1" } }' },

    #-- prepared against the schema --------------------------------------------------
    @{ name = 'sql-no-such-column'; want = 'no such column: nope'; src = 'Q { query: "SELECT nope FROM t" }' },
    @{ name = 'sql-no-such-table'; want = 'no such table: nothere'; src = 'Q { query: "SELECT * FROM nothere" }' },
    @{ name = 'sql-syntax'; want = 'syntax error'; src = 'Q { query: "SELEC 1" }' },
    @{ name = 'sql-question-mark'; want = 'parameter mark(s) of its own'; src = 'Q { query: "SELECT ? FROM t" }' },
    @{ name = 'sql-bind-in-string'; want = 'sits inside a SQL string or comment'; src = 'Q { property string w  query: "SELECT name FROM t WHERE name = ''{w}''" }' },
    @{ name = 'sql-bind-in-comment'; want = 'sits inside a SQL string or comment'; src = 'Q { property string w  query: "SELECT name FROM t -- {w}" }' },
    @{ name = 'list-bind-outside-in'; want = 'a list binds inside IN'; src = 'Q { property list<int> ids  query: "SELECT 1 FROM t WHERE n = {ids}" }' },
    @{ name = 'sql-two-statements'; want = 'a query is one statement'; src = 'Q { query: "SELECT 1; SELECT 2" }' },
    @{ name = 'sql-empty'; want = 'the query is empty'; src = 'Q { query: "  " }' },
    @{ name = 'sql-only-a-comment'; want = 'the query is empty'; src = 'Q { query: "-- nothing here" }' },
    @{ name = 'sql-json-omitted'; want = 'no such function: json_extract'; src = 'Q { query: "SELECT json_extract(name, ''$.a'') FROM t" }' },
    @{ name = 'sql-unregistered-function'; want = 'no such function: fold'; src = 'Q { query: "SELECT fold(name) FROM t" }' },
    @{ name = 'sql-unregistered-collation'; want = 'no such collation sequence: reverse'; src = 'Q { query: "SELECT name FROM t ORDER BY name COLLATE reverse" }' },
    @{ name = 'sql-hole-variant-fails'; want = 'in the form:'; src = 'Q { property bool b: true
  query: "SELECT {{ b ? ''nope'' : ''id'' }} FROM t" }' },
    @{ name = 'sql-table-hole-wrong'; want = 'no such table: nothere'; src = 'Q { table: "nothere"  query: "SELECT * FROM {{table}}" }' },
    @{ name = 'enum-bind-unknown-column'; want = 'say {st:int} or {st:text}'; src = 'enum Order { A, B }
Q { property Order st  query: "SELECT abs({st}) FROM t" }' },
    @{ name = 'enum-bind-unknown-column-unchecked'; want = 'say {st:int} or {st:text}'; src = 'enum Order { A, B }
Q { property Order st  property string c
  query: "SELECT 1 FROM t WHERE abs({st}) = 1 {{ c }}" }' },
    @{ name = 'enum-bind-ambiguous'; want = 'meets an integer column in one form'; src = 'enum Order { A, B }
Q { property Order o  property bool b: true
  query: "SELECT count(*) FROM t WHERE {{ b ? ''n'' : ''s'' }} = {o}" }' },
    @{ name = 'enum-bind-real-column'; bare = $true; want = 'say {o:int} or {o:text}'; src = 'enum Order { A, B }
Database { id: d  Migration { version: 1; sql: "CREATE TABLE r(x REAL)" } }
Q { property Order o  query: "SELECT count(*) FROM r WHERE x = {o}" }' },

    #-- rows: entity, returns, map (stage 2) -----------------------------------------
    @{ name = 'entity-not-native'; want = '`entity:` is `native "app::Post"`'; src = 'Q { entity: Post  query: "SELECT id FROM t" }' },
    @{ name = 'entity-empty'; want = 'names a class'; src = 'Q { entity: native ""  query: "SELECT id FROM t" }' },
    @{ name = 'entity-twice'; want = 'is said twice in this block'; src = 'Q { entity: native "a::X"  entity: native "a::Y"  query: "SELECT id FROM t" }' },
    @{ name = 'entity-with-scalar'; want = 'says what rows go into'; src = 'Q { entity: native "app::X"  query: "SELECT 1"  returns: scalar int }' },
    @{ name = 'entity-with-changes'; want = 'which returns none'; src = 'Q { entity: native "app::X"  query: "UPDATE t SET n = 1"  returns: changes }' },
    @{ name = 'entity-with-exists'; want = 'which returns none'; src = 'Q { entity: native "app::X"  query: "SELECT 1 FROM t"  returns: exists }' },
    @{ name = 'returns-shape-twice'; want = 'is said twice in this block'; src = 'Q { query: "SELECT id FROM t"  returns: list  returns: one }' },
    @{ name = 'returns-list-no-columns'; want = 'returns no columns'; src = 'Q { returns: list  query: "UPDATE t SET n = 1" }' },
    @{ name = 'returns-one-no-columns'; want = 'returns no columns'; src = 'Q { entity: native "app::X"  returns: one  query: "DELETE FROM t" }' },
    @{ name = 'map-on-a-query-without-rows'; want = 'returns no rows'; src = 'Q { query: "SELECT 1"  map natural }' },
    @{ name = 'map-on-scalar'; want = 'returns no rows'; src = 'Q { query: "SELECT 1"  returns: scalar int  map id -> x }' },
    @{ name = 'map-no-arrow'; want = 'expected -> after the column'; src = 'Q { entity: native "a::X"  map name  query: "SELECT name FROM t" }' },
    @{ name = 'map-not-a-column'; want = 'a `map` line is `map natural`'; src = 'Q { entity: native "a::X"  map 5  query: "SELECT name FROM t" }' },
    @{ name = 'map-no-member'; want = 'expected the member the column goes into'; src = 'Q { entity: native "a::X"  map name -> 5  query: "SELECT name FROM t" }' },
    @{ name = 'map-nested-member'; want = 'a map target is one member name'; src = 'Q { entity: native "a::X"  map name -> a.b  query: "SELECT name FROM t" }' },
    @{ name = 'map-member-keyword'; want = 'it is a C++ keyword'; src = 'Q { entity: native "a::X"  map name -> class  query: "SELECT name FROM t" }' },
    @{ name = 'map-column-not-returned'; want = 'the query returns no column called nme'; src = 'Q { entity: native "a::X"  map nme -> title  query: "SELECT id, name FROM t" }' },
    @{ name = 'map-column-typo-suggests'; want = "did you mean 'state'"; src = 'Q { entity: native "a::X"  map stat -> title  query: "SELECT id, state FROM t" }' },
    @{ name = 'map-on-null-no-value'; want = 'is followed by a value'; src = 'Q { entity: native "a::X"  map n -> n on null  query: "SELECT n FROM t" }' },
    @{ name = 'map-on-null-twice'; want = '`on null` is said twice'; src = 'Q { entity: native "a::X"  map n -> n on null 1 on null 2  query: "SELECT n FROM t" }' },
    @{ name = 'map-on-null-bad-enum'; want = 'has no such value'; src = 'enum E { A }
Q { entity: native "a::X"  map n -> n on null E.Z  query: "SELECT n FROM t" }' },
    @{ name = 'map-on-null-unknown-enum'; want = 'there is no enum called Nope'; src = 'Q { entity: native "a::X"  map n -> n on null Nope.Z  query: "SELECT n FROM t" }' },
    @{ name = 'map-via-empty'; want = '`via` names a class'; src = 'Q { entity: native "a::X"  map n -> n via ""  query: "SELECT n FROM t" }' },
    @{ name = 'map-via-twice'; want = '`via` is said twice'; src = 'Q { entity: native "a::X"  map n -> n via "a::C" via "a::D"  query: "SELECT n FROM t" }' },
    @{ name = 'map-via-with-a-generated-struct'; want = 'this query has no `entity:`'; src = 'Q { returns: list  map n -> num via "a::C"  query: "SELECT n FROM t" }' },
    @{ name = 'map-braces-unterminated'; want = 'unterminated `map {`'; src = 'Q { entity: native "a::X"  map { n -> n' },
    @{ name = 'group-carries-map'; want = 'a group carries defaults only'; src = 'G { map natural  A { query: "SELECT 1" } }' },
    @{ name = 'generated-struct-unchecked'; want = 'this query is not checked so dilc does not know them'; src = 'Q { returns: list  query: "SELECT id FROM t"  unchecked }' },
    @{ name = 'generated-struct-free-hole'; want = 'this query is not checked'; src = 'Q { returns: list  property string w  query: "SELECT id FROM t WHERE {{ w }}" }' },
    @{ name = 'generated-struct-expression'; want = 'the column `count(*)` cannot be a member of the struct'; src = 'Q { returns: list  query: "SELECT count(*) FROM t" }' },
    @{ name = 'generated-struct-expression-hint'; want = 'AS "name:int"'; src = 'Q { returns: list  query: "SELECT count(*) FROM t" }' },
    @{ name = 'generated-struct-unknown-type'; want = 'the type of the column `one` is not known'; src = 'Q { returns: list  query: "SELECT 1 AS one FROM t" }' },
    @{ name = 'generated-struct-bad-suffix'; want = 'the column `n:blob` cannot be a member'; src = 'Q { returns: list  query: "SELECT count(*) AS \"n:blob\" FROM t" }' },
    @{ name = 'rows-forms-differ'; want = 'return different columns'; src = 'Q { returns: list  property bool b: true
  query: "SELECT {{ b ? ''id'' : ''name'' }} FROM t" }' },
    @{ name = 'rows-forms-differ-count'; want = '2 column(s) and another 1'; src = 'Q { returns: list  property bool b: true
  query: "SELECT id {{ b ? '', name'' : '''' }} FROM t" }' },
    @{ name = 'values-forms-differ'; want = 'return different columns'; src = 'Q { returns: list int  property bool b: true
  query: "SELECT {{ b ? ''id, n'' : ''id'' }} FROM t" }' },
    @{ name = 'scalar-forms-differ'; want = 'return different columns'; src = 'Q { returns: scalar int  property bool b: true
  query: "SELECT {{ b ? ''id, n'' : ''id'' }} FROM t" }' },

    #-- generated statements (stage 3): the grammar ---------------------------------
    @{ name = 'gen-kind-unknown'; want = 'is not a kind of statement to generate'; src = 'Q { table: "t"  kind: merge }' },
    @{ name = 'gen-kind-not-a-word'; want = '`kind:` is select, insert, update, upsert or delete'; src = 'Q { table: "t"  kind: 5 }' },
    @{ name = 'gen-kind-twice'; want = 'is said twice in this block'; src = 'Q { table: "t"  kind: select  kind: delete  where all }' },
    @{ name = 'gen-kind-and-query'; want = 'says both `kind:` and `query:`'; src = 'Q { table: "t"  kind: select  query: "SELECT 1" }' },
    @{ name = 'gen-kind-no-table'; want = 'needs a `table:`'; src = 'Q { kind: select }' },
    @{ name = 'gen-where-no-string'; want = '`where` is `where "user_id'; src = 'Q { table: "t"  kind: select  where id }' },
    @{ name = 'gen-where-unclosed-bind'; want = 'a { is never closed'; src = 'Q { table: "t"  kind: select  where "id = {" }' },
    @{ name = 'gen-where-hole'; want = 'a fragment cannot hold a {{ }}'; src = 'Q { table: "t"  kind: select  property bool b  where "{{ b ? ''1'' : ''0'' }}" }' },
    @{ name = 'gen-where-bind-no-property'; want = '{nope} binds a property'; src = 'Q { table: "t"  kind: select  where "id = {nope}" }' },
    @{ name = 'gen-where-when-no-property'; want = 'there is no property called nope'; src = 'Q { table: "t"  kind: select  where "id = 1" when nope }' },
    @{ name = 'gen-where-when-not-bool'; want = 'a `when` needs a bool'; src = 'Q { table: "t"  kind: select  property int n  where "id = 1" when n }' },
    @{ name = 'gen-where-all-twice'; want = '`where all` is said twice'; src = 'Q { table: "t"  kind: delete  where all  where all }' },
    @{ name = 'gen-set-no-string'; want = '`set` is `set "text = {text}"`'; src = 'Q { table: "t"  kind: update  set name }' },
    @{ name = 'gen-order-no-string'; want = '`order:` is a quoted string of SQL'; src = 'Q { table: "t"  kind: select  order: id }' },
    @{ name = 'gen-order-twice'; want = 'is said twice in this block'; src = 'Q { table: "t"  kind: select  order: "id"  order: "n" }' },
    @{ name = 'gen-limit-negative'; want = 'is a whole number, zero or more'; src = 'Q { table: "t"  kind: select  limit: -1 }' },
    @{ name = 'gen-limit-real'; want = 'is a whole number, zero or more'; src = 'Q { table: "t"  kind: select  limit: 1.5 }' },
    @{ name = 'gen-limit-unknown-property'; want = 'names a property, and there is none called nope'; src = 'Q { table: "t"  kind: select  limit: nope }' },
    @{ name = 'gen-limit-string-property'; want = 'is a string property, and a limit is an int'; src = 'Q { table: "t"  kind: select  property string c  limit: c }' },
    @{ name = 'gen-offset-real-property'; want = 'is a real property, and an offset is an int'; src = 'Q { table: "t"  kind: select  property real c  offset: c }' },
    @{ name = 'gen-instance-twice'; want = 'a query has one `instance:` or `instances:`'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p  instances: q }' },
    @{ name = 'gen-instance-no-name'; want = 'names the row'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: "p" }' },
    @{ name = 'gen-conflict-empty'; want = 'names the columns a conflict is looked for on'; src = 'Q { table: "t"  kind: upsert  conflict: " , " }' },
    @{ name = 'gen-with-a-query-where'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  where "id = 1" }' },
    @{ name = 'gen-with-a-query-set'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  set "n = 1" }' },
    @{ name = 'gen-with-a-query-order'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  order: "id" }' },
    @{ name = 'gen-with-a-query-limit'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  limit: 3 }' },
    @{ name = 'gen-with-a-query-offset'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  offset: 3 }' },
    @{ name = 'gen-with-a-query-where-all'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "DELETE FROM t"  where all }' },
    @{ name = 'gen-with-a-query-instance'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  entity: native "a::P"  instance: p }' },
    @{ name = 'gen-with-a-query-conflict'; want = 'belongs to a generated statement'; src = 'Q { table: "t"  query: "SELECT 1"  conflict: "id" }' },
    @{ name = 'gen-group-carries-kind'; want = 'a group carries defaults only'; src = 'G { kind: select  A { table: "t"  kind: select } }' },
    @{ name = 'gen-group-carries-where'; want = 'a group carries defaults only'; src = 'G { where all  A { table: "t"  kind: select } }' },

    #-- generated statements: what each kind takes -----------------------------------
    @{ name = 'gen-select-set'; want = 'takes no `set`: that is an update''s'; src = 'Q { table: "t"  kind: select  set "n = 1" }' },
    @{ name = 'gen-select-where-all'; want = 'takes no `where all`'; src = 'Q { table: "t"  kind: select  where all }' },
    @{ name = 'gen-select-conflict'; want = 'takes no `conflict:`'; src = 'Q { table: "t"  kind: select  conflict: "id" }' },
    @{ name = 'gen-select-returns-scalar'; want = 'a generated select returns rows'; src = 'Q { table: "t"  kind: select  returns: scalar int }' },
    @{ name = 'gen-select-returns-changes'; want = 'a generated select returns rows'; src = 'Q { table: "t"  kind: select  returns: changes }' },
    @{ name = 'gen-insert-where'; want = 'takes no `where`'; src = 'Q { table: "t"  kind: insert  property string name  where "id = 1" }' },
    @{ name = 'gen-insert-set'; want = 'takes no `set`'; src = 'Q { table: "t"  kind: insert  property string name  set "n = 1" }' },
    @{ name = 'gen-insert-where-all'; want = 'takes no `where all`'; src = 'Q { table: "t"  kind: insert  property string name  where all }' },
    @{ name = 'gen-insert-order'; want = 'takes no `order:`'; src = 'Q { table: "t"  kind: insert  property string name  order: "id" }' },
    @{ name = 'gen-insert-limit'; want = 'takes no `limit:`'; src = 'Q { table: "t"  kind: insert  property string name  limit: 1 }' },
    @{ name = 'gen-insert-offset'; want = 'takes no `offset:`'; src = 'Q { table: "t"  kind: insert  property string name  offset: 1 }' },
    @{ name = 'gen-insert-conflict'; want = 'that is an upsert''s: say `kind: upsert`'; src = 'Q { table: "t"  kind: insert  property string name  conflict: "id" }' },
    @{ name = 'gen-insert-returns-list'; want = 'returns no rows'; src = 'Q { table: "t"  kind: insert  property string name  returns: list }' },
    @{ name = 'gen-update-conflict'; want = 'takes no `conflict:`'; src = 'Q { table: "t"  kind: update  set "n = 1"  where all  conflict: "id" }' },
    @{ name = 'gen-update-offset'; want = 'takes no `offset:`'; src = 'Q { table: "t"  kind: update  set "n = 1"  where all  offset: 1 }' },
    @{ name = 'gen-update-order-no-limit'; want = 'without a `limit:` it changes nothing'; src = 'Q { table: "t"  kind: update  set "n = 1"  where all  order: "id" }' },
    @{ name = 'gen-update-where-no-set'; want = 'needs its `set` lines'; src = 'Q { table: "t"  kind: update  where "id = 1" }' },
    @{ name = 'gen-update-set-no-where'; want = 'changes every row; say `where all`'; src = 'Q { table: "t"  kind: update  set "n = 1" }' },
    @{ name = 'gen-update-where-and-where-all'; want = '`where all` says there is no condition'; src = 'Q { table: "t"  kind: update  set "n = 1"  where all  where "id = 1" }' },
    @{ name = 'gen-delete-set'; want = 'takes no `set`'; src = 'Q { table: "t"  kind: delete  where all  set "n = 1" }' },
    @{ name = 'gen-delete-limit-no-where'; want = 'deletes every row; say `where all`'; src = 'Q { table: "t"  kind: delete  limit: 5 }' },
    @{ name = 'gen-delete-offset'; want = 'takes no `offset:`'; src = 'Q { table: "t"  kind: delete  where all  offset: 5 }' },

    #-- generated statements: the instance -----------------------------------------
    @{ name = 'gen-instance-no-entity'; want = 'takes an object of the app''s own class'; src = 'Q { table: "t"  kind: insert  instance: p }' },
    @{ name = 'gen-instance-name-reserved'; want = 'cannot name the row'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: db }' },
    @{ name = 'gen-instance-name-is-a-property'; want = 'is a property of Q too'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p  property int p: 1 }' },
    @{ name = 'gen-entity-without-instance'; want = '`entity:` says what an `instance:` is'; src = 'Q { table: "t"  kind: insert  property string name  entity: native "a::P" }' },
    @{ name = 'gen-require-string-literal'; want = 'a `require` needs a bool'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p  require "x" "message" }' },
    @{ name = 'gen-require-null-arithmetic'; want = '`null` can only be compared'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p  require p.id + null "x" }' },
    @{ name = 'gen-instance-outside-instance'; want = 'is neither an enum nor a property'; src = 'Q { table: "t"  kind: insert  property string name  require p.name != "" "x" }' },

    #-- generated statements: against the schema -------------------------------------
    @{ name = 'gen-no-such-table'; want = 'is neither created by a migration nor described'; src = 'Q { table: "nope"  kind: select }' },
    @{ name = 'gen-table-typo-suggests'; bare = $true; want = "did you mean 'items'"; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE items(id INTEGER PRIMARY KEY)" } }
Q { table: "itens"  kind: select }' },
    @{ name = 'gen-update-no-key'; bare = $true; want = 'has none (a `key` on a column, or a PRIMARY KEY)'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE nk(a TEXT, b TEXT)" } }
Q { table: "nk"  kind: update  property string a  property string b }' },
    @{ name = 'gen-delete-no-key'; bare = $true; want = 'has none (a `key` on a column, or a PRIMARY KEY)'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE nk(a TEXT, b TEXT)" } }
Q { table: "nk"  kind: delete  property string a }' },
    @{ name = 'gen-update-key-without-property'; want = 'has no property called id for it'; src = 'Q { table: "t"  kind: update  property string name }' },
    @{ name = 'gen-update-nothing-to-set'; want = 'that is not the key'; src = 'Q { table: "t"  kind: update  property int id }' },
    @{ name = 'gen-update-key-not-mapped'; want = 'the `map` lines pair no property with it'; src = 'Q { table: "t"  kind: update  property int id  property string name  map name -> name }' },
    @{ name = 'gen-insert-pairs-nothing'; want = 'pair with no column of t'; src = 'Q { table: "t"  kind: insert  property string zzz }' },
    @{ name = 'gen-map-column-unknown'; want = 'has no column called nme'; src = 'Q { table: "t"  kind: insert  property string name  map nme -> name }' },
    @{ name = 'gen-map-column-typo-suggests'; want = "did you mean 'state'"; src = 'Q { table: "t"  kind: insert  property string st  map stat -> st }' },
    @{ name = 'gen-map-property-unknown'; want = 'has no property called nope to take the value from'; src = 'Q { table: "t"  kind: insert  property string name  map name -> nope }' },
    @{ name = 'gen-map-two-members'; want = 'a column that is written takes its value from one'; src = 'Q { table: "t"  kind: insert  property string a  property string b  map name -> a  map name -> b }' },
    @{ name = 'gen-map-generated-column'; bare = $true; want = 'is a generated column, which is read and never written'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE g(a INTEGER, b INTEGER GENERATED ALWAYS AS (a * 2) VIRTUAL)" } }
Q { table: "g"  kind: insert  property int a  property int b  map b -> b }' },
    @{ name = 'gen-map-on-null-bad-enum'; want = 'has no such value'; src = 'enum E { A }
Q { table: "t"  kind: insert  property int n  map n -> n on null E.Z }' },
    @{ name = 'gen-upsert-no-conflict-no-key'; bare = $true; want = 'an upsert needs the columns a conflict is looked for on'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE nk(a TEXT, b TEXT)" } }
Q { table: "nk"  kind: upsert  property string a }' },
    @{ name = 'gen-upsert-conflict-unknown'; want = 'has no column called nope'; src = 'Q { table: "t"  kind: upsert  property string name  conflict: "nope" }' },
    @{ name = 'gen-upsert-conflict-not-unique'; want = 'ON CONFLICT clause does not match'; src = 'Q { table: "t"  kind: upsert  property string name  conflict: "name" }' },
    @{ name = 'gen-limit-without-rowid-composite'; bare = $true; want = 'has a key of several columns'; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE w(a TEXT, b TEXT, PRIMARY KEY (a, b)) WITHOUT ROWID" } }
Q { table: "w"  kind: delete  where "a = 1"  limit: 3 }' },

    #-- dilc review 2026-10-19 (fix round, area qry) ---------------------------
    # Q1-11: an optional property alone in a hole
    @{ name = 'qry-hole-optional-enum'; want = 'may be unset (`: null`)'; src = 'enum O { ASC, DESC }
Q { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir }}" }' },
    @{ name = 'qry-hole-optional-int-arith'; want = 'may be unset (`: null`)'; src = 'Q { property int n: null  query: "SELECT id FROM t LIMIT {{ n + 1 }}"  unchecked }' },
    # Q1-4 / Q2-4: C++ keywords as names
    @{ name = 'qry-kw-enum-value'; want = 'cannot be a value of enum Mode: it is a C++ keyword'; src = 'enum Mode { auto, manual }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-kw-enum-name'; want = 'cannot name an enum: it is a C++ keyword'; src = 'enum class { A }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-kw-block'; want = 'cannot name a block, which is a C++ class: it is a C++ keyword'; src = 'new { query: "SELECT 1" }' },
    @{ name = 'qry-kw-group'; want = 'cannot name a group, which is a C++ namespace: it is a C++ keyword'; src = 'class { A { query: "SELECT 1" } }' },
    @{ name = 'qry-kw-database'; bare = $true; want = 'cannot be a Database''s id'; src = 'Database { id: std  Migration { version: 1; sql: "CREATE TABLE t(x)" } }
Q { query: "SELECT 1" }' },
    # Q1-5: names the generated class declares for itself
    @{ name = 'qry-block-row'; want = 'every query''s class declares a `Row` of its own'; src = 'Row { returns: list  query: "SELECT id FROM t" }' },
    @{ name = 'qry-block-result'; want = 'every query''s class declares a `Result` of its own'; src = 'Result { query: "SELECT 1" }' },
    @{ name = 'qry-block-done'; want = 'every query''s class declares a `Done` of its own'; src = 'Done { query: "SELECT 1" }' },
    @{ name = 'qry-enum-result'; want = 'cannot name an enum: every query''s class declares a `Result`'; src = 'enum Result { Ok, Bad }
Q { property Result r: Result.Ok  query: "SELECT 1" }' },
    # Q1-6: `on null` of the wrong type into a struct dilc writes
    @{ name = 'qry-on-null-string-into-int'; want = 'the member is an int, and the `on null` value is a string'; src = 'Q { returns: list  query: "SELECT n FROM t"  map n -> n on null "none" }' },
    @{ name = 'qry-on-null-int-into-string'; want = 'the member is a string, and the `on null` value is an int'; src = 'Q { returns: list  query: "SELECT name FROM t"  map name -> name on null 5 }' },
    # Q1-8: whole numbers past an int64
    @{ name = 'qry-int-default-overflow'; want = 'a whole number a 64-bit int can hold'; src = 'Q { property int over: 9223372036854775808  query: "SELECT 1" }' },
    @{ name = 'qry-enum-value-overflow'; want = 'a whole number a 64-bit int can hold'; src = 'enum Big { A = 9223372036854775808 }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-limit-overflow'; want = 'a whole number a 64-bit int can hold'; src = 'Q { table: "t"  kind: select  limit: 9223372036854775808 }' },
    @{ name = 'qry-expr-int-overflow'; want = 'a whole number here is one a 64-bit int can hold'; src = 'Q { property int c: 1  require c != 99999999999999999999 "x"  query: "SELECT 1" }' },
    # Q1-9: an item error in a group does not swallow its first block
    @{ name = 'qry-group-skip-cascade'; want = '`entity:` is `native "app::Post"`'; nowant = 'expected a block name'; src = 'G { entity: "app::X"
  A { query: "SELECT 1" }
  B { query: "SELECT 2" } }' },
    # Q1-12: `== null` on what is always there
    @{ name = 'qry-null-compare-length'; want = 'only a property can be compared with null: `s.length` always has a value'; src = 'Q { property string s: "x"  require s.length == null "x"  query: "SELECT 1" }' },
    @{ name = 'qry-null-compare-enum'; want = 'only a property can be compared with null: `E.A` always has a value'; src = 'enum E { A }
Q { require E.A != null "x"  query: "SELECT 1" }' },
    # Q1-13: `use G.P` from outside G does not carry G's defaults
    @{ name = 'qry-use-outside-group-defaults'; want = 'needs a `table:`'; src = 'G { table: "t"  P { property int x: 1 } Z { query: "SELECT 1" } }
Q { use G.P  kind: select }' },
    # Q1-14: two used blocks, one property, two types
    @{ name = 'qry-use-two-types'; want = 'which both declare a property key: int in A, string in B'; src = 'A { property int key: 1 }
B { property string key: "x" }
Q { use A  use B  query: "SELECT {key}" }' },
    # Q1-15: the row named like a property's member
    @{ name = 'qry-instance-shadows-member'; want = 'cannot name the row: the generated class holds the property name'; src = 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: name_  property string name }' },
    # Q1-16, Q1-18, Q1-19, Q1-20
    @{ name = 'qry-bind-empty-suffix'; want = 'after the colon comes how it is bound'; src = 'Q { property int x: 1  query: "SELECT {x:}" }' },
    @{ name = 'qry-enum-no-commas'; want = 'the values of an enum are separated by commas'; src = 'enum E { A B C }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-enum-unit'; want = 'an enum value''s number has no unit'; src = 'enum E { A = 5px }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-deep-ternary'; want = 'nests more than 64 deep'; src = 'Q { property bool b: true  query: "SELECT {{ ' + ('b ? ''a'' : (' * 70) + '''z''' + (')' * 70) + ' }}" }' },
    @{ name = 'qry-deep-unary'; want = 'nests more than 128 operators deep'; src = 'Q { property bool b: true  require ' + ('!' * 200) + 'b "x"  query: "SELECT 1" }' },
    @{ name = 'qry-returning-colon'; want = '`returning` takes no colon'; src = 'Q { table: "t"  kind: insert  property string name  returning: "id" }' },
    @{ name = 'qry-column-attr-twice'; bare = $true; want = 'is said twice on column id'; src = 'Database { id: d  table things { column int id key key } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'qry-function-args'; bare = $true; want = 'a function takes 0 to 127 arguments'; src = 'Database { id: d  function f(1000000000000)  Migration { version: 1; sql: "CREATE TABLE t(x)" } }
Q { query: "SELECT 1" }' },
    # improvements: messages, backtick SQL, a default left out, a doubled SQL quote
    @{ name = 'qry-backtick-query'; want = 'a `...` string reads its {x} as literal braces'; src = 'Q { property int x: 1  query: `SELECT {x}` }' },
    @{ name = 'qry-default-missing-at-colon'; want = 'is followed by its default value'; src = 'Q { property int x:
  query: "SELECT 1" }' },
    @{ name = 'qry-doubled-sql-quote'; want = 'two quoted fragments side by side'; src = 'Q { property bool b: true  query: "SELECT {{ b ? ''it''''s'' : ''x'' }}" }' },
    @{ name = 'qry-kind-came-with-use'; want = '`kind:` came with `use Gen`'; src = 'Gen { table: "t"  kind: select }
Own { use Gen  query: "SELECT 1" }' },
    @{ name = 'qry-require-overlay-named'; want = '(this `require` came with `use Typed`'; src = 'Typed { property int x: 1  require x > 0 "x" }
Overlay { use Typed  property string x: "a"  query: "SELECT 1" }' },
    # Q2-9: a compound SELECT says each column's type
    @{ name = 'qry-compound-no-suffix'; want = 'of a compound SELECT (UNION, EXCEPT or INTERSECT) has no type of its own'; src = 'Q { returns: list  query: "SELECT n FROM t UNION SELECT name FROM t" }' },
    # Q2-10: `unique` descriptions
    @{ name = 'qry-unique-not-in-source'; bare = $true; want = 'the source has no unique index over exactly those columns'; src = 'Database { id: d
  table things { source: "fx_unique.sql"  column int id key  column string name unique  column string slug } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'qry-unique-unknown-column'; bare = $true; want = 'which table things does not describe'; src = 'Database { id: d
  table things { source: "fx_unique.sql"  column int id key  column string slug  unique (slug, nope) } }
Q { query: "SELECT id FROM things" }' },
    # Q2-12: a --with Database that does not build
    @{ name = 'qry-with-broken-database'; bare = $true; want = 'whose schema does not build'; lib = 'Database { id: lib  Migration { version: 1; sql: "CREATE TABLE (" } }';
       src = 'Q { database: lib  query: "SELECT 1" }' },
    # improvements: PRAGMA foreign_keys in a migration; TRUE/FALSE defaults on 3.22
    @{ name = 'qry-migration-pragma-fk'; bare = $true; want = 'sets PRAGMA foreign_keys'; src = 'Database { id: d  Migration { version: 1; sql: "PRAGMA foreign_keys = ON; CREATE TABLE a(id INTEGER PRIMARY KEY)" } }
Q { query: "SELECT 1" }' },
    @{ name = 'qry-322-default-true'; bare = $true; args = @('--sqlite', 'android'); want = 'reads as the text ''TRUE'''; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(id INTEGER PRIMARY KEY, f INTEGER NOT NULL DEFAULT TRUE)" } }
Q { query: "SELECT 1" }' },
    # Q2-5: a hole with several texts in a 3.22 upsert is still refused
    @{ name = 'qry-322-upsert-hole-two-texts'; args = @('--sqlite', 'android'); want = 'that can write more than one text'; src = 'Q { property bool b: true  property int id  property string name
  query: "INSERT INTO t (id, name) VALUES ({id}, {name}) ON CONFLICT (id) DO UPDATE SET name = {{ b ? ''excluded.name'' : ''name'' }}" }' }
)

$failed = 0
$n = 0
foreach ($c in $cases) {
    ++$n
    $path = Join-Path $work ($c.name + '.qry')
    $src  = if ($c.bare) { $c.src } else { $pre + $c.src }
    Set-Content -Path $path -Encoding UTF8 -Value $src
    $extra = if ($c.args) { @($c.args) } else { @() }
    if ($c.lib) {
        $lib = Join-Path $work ($c.name + '_lib.qry')
        Set-Content -Path $lib -Encoding UTF8 -Value $c.lib
        $extra += @('--with', $lib)
    }

    $out = & $dilc $path -o (Join-Path $work 'gen') @extra 2>&1 | Out-String
    $code = $LASTEXITCODE

    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }

    if ($code -eq 0) {
        "  FAIL  $($c.name): dilc accepted it"
        $failed++
    } elseif ($out -notmatch [regex]::Escape($c.want)) {
        "  FAIL  $($c.name): the message does not say `"$($c.want)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    } elseif ($c.nowant -and $out -match [regex]::Escape($c.nowant)) {
        "  FAIL  $($c.name): the output says `"$($c.nowant)`", which it must not"
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}

#-----------------------------------------------------------------------------
# What has to compile: so this test cannot pass by refusing everything.
#-----------------------------------------------------------------------------

# name, source, and optionally `warn` (a phrase the output has to hold) or
# `quiet` (a phrase it must not).
$good = @(
    @{ name = 'good-minimal'; src = $pre + 'Q { query: "SELECT 1" returns: scalar int }' },
    @{ name = 'good-unchecked-bad-sql'; src = $pre + 'Q { query: "SELECT nonsense FROM nowhere" unchecked }' },
    @{ name = 'good-unchecked-many-variants'; src = $pre + 'Q { property bool a: true
  query: "SELECT 1 {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }} {{ a ? ''+1'' : '''' }}"
  unchecked }' },
    @{ name = 'good-free-hole-warns'; src = $pre + 'Q { property string w  query: "SELECT count(*) FROM t WHERE {{ w }}" }';
       warn = 'is not checked against the schema' },
    @{ name = 'good-free-hole-unchecked-quiet'; src = $pre + 'Q { property string w  query: "SELECT count(*) FROM t WHERE {{ w }}" unchecked }';
       quiet = 'warning' },
    @{ name = 'good-function-declared'; bare = $true; src = 'Database { id: d  function fold(1)  collation reverse
  Migration { version: 1; sql: "CREATE TABLE t(name TEXT)" } }
Q { query: "SELECT fold(name) FROM t ORDER BY name COLLATE reverse" }' },
    @{ name = 'good-source-db'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.db"  column int id key  column string name  column real score null  column bytes raw null } }
Q { query: "SELECT id, name FROM things WHERE score > 0" }' },
    @{ name = 'good-source-sql'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.sql"  column int id key  column string name } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'good-source-default'; bare = $true; src = 'Database { id: d  source: "fx_ok.db"
  table things { column int id key  column string name } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'good-source-bool-and-numeric'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.db"  column bool id  column string name } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'good-source-untyped-warns'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.db"  column int id  column int loose null } }
Q { query: "SELECT loose FROM things" }';
       warn = 'is declared with no type in the source' },
    @{ name = 'good-source-untyped-unchecked-quiet'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.db"  unchecked  column int id  column int loose null } }
Q { query: "SELECT loose FROM things" }';
       quiet = 'warning' },
    @{ name = 'good-force-warns'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.db"  force  column int id  column int nope null } }
Q { query: "SELECT id FROM things" }';
       warn = 'forced' },
    @{ name = 'good-force-unchecked-quiet'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.db"  force  unchecked  column int id  column int nope null } }
Q { query: "SELECT id FROM things" }';
       quiet = 'warning' },
    @{ name = 'good-versions-table-with-source'; bare = $true; src = 'Database { id: d  versions: table "vv"
  Migration { version: 1; sql: "CREATE TABLE a(x)" }
  table things { source: "fx_ok.db"  column int id } }
Q { query: "SELECT id FROM things" }' },
    @{ name = 'good-use-group-defaults'; src = $pre + 'ByName { property string name  require name != "" "a name" }
G { database: d  table: "t"
  A { use ByName  query: "SELECT count(*) FROM {{table}} WHERE name = {name}" returns: scalar int }
  B { use ByName  table: "t"  query: "SELECT {{table}}.id FROM {{table}}" } }' },
    @{ name = 'good-qualified-use'; src = $pre + 'G { P { property int x: 1 } Z { query: "SELECT 1" } }
H { Q { use G.P  query: "SELECT {x}" } }' },
    @{ name = 'good-string-escapes'; src = $pre + 'Q { property bool b: true
  query: "SELECT ''a\{b\}'' {{ b ? \"AND name = ''done''\" : ''AND name = \''x\''''  }} FROM t" }' },
    @{ name = 'good-acronym-ids'; src = $pre + 'URLCache { query: "SELECT 1" }
ID { query: "SELECT 2" }
GetPosts { query: "SELECT 3" }' },
    @{ name = 'good-enum-binds'; src = $pre + 'enum Status { Draft, Open = 1 }
Q { property Status st  property list<int> ids
  query: "UPDATE t SET n = {st} WHERE id IN ({ids}) AND state = {st:text}"
  }
I { property Status st  property Status st2
  query: "INSERT INTO t (n, state) VALUES ({st}, {st2})" }' },
    @{ name = 'good-not-and-or-words'; src = $pre + 'Q { property int a: 1  property int b: null
  require not (a > 5) and (b == null or b > 0) "bad"
  query: "SELECT 1" }' },

    # threads and models (stage 4)
    @{ name = 'good-per-thread'; bare = $true; src = 'Database { id: d  connection: per_thread
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT)" } }
Q { table: "t"  kind: select }' },
    @{ name = 'good-into-model-native'; src = $pre + 'Q { kind: select  table: "t"  entity: native "app::Row"  into model "app::rows()" key "id" }' },
    @{ name = 'good-into-model-no-key'; src = $pre + 'Q { kind: select  table: "t"  entity: native "app::Row"  into model "app::rows()" }' },
    @{ name = 'good-into-model-generated-struct'; src = $pre + 'Q { kind: select  table: "t"  into model "rows()" key "id" }' },
    @{ name = 'good-into-model-a-query'; src = $pre + 'Q { returns: list  query: "SELECT id, name FROM t"  into model "rows()" key "name" }' },
    @{ name = 'good-into-model-by-use'; src = $pre + 'M { entity: native "app::Row"  into model "rows()" key "id" }
Q { use M  kind: select  table: "t" }' },

    # rows (stage 2)
    @{ name = 'good-generated-list'; src = $pre + 'Q { returns: list  query: "SELECT id, name, n FROM t" }' },
    @{ name = 'good-generated-one'; src = $pre + 'Q { returns: one  query: "SELECT id FROM t WHERE id = 1" }' },
    @{ name = 'good-exists-and-changes'; src = $pre + 'E { returns: exists  query: "SELECT 1 FROM t" }
C { returns: changes  query: "UPDATE t SET n = 1" }
N { returns: none  query: "UPDATE t SET n = 2" }' },
    @{ name = 'good-native-entity'; src = $pre + 'Q { entity: native "app::X"  query: "SELECT id, name FROM t" }' },
    @{ name = 'good-alias-suffixes'; src = $pre + 'Q { returns: list
  query: "SELECT count(*) AS \"n:int\", max(n) AS \"top:int?\", min(name) AS \"first:string?\", 1.5 AS \"r:real\", 1 AS \"b:bool\", x''00'' AS \"raw:bytes\" FROM t" }';
       quiet = 'warning' },
    @{ name = 'good-star-generated'; src = $pre + 'Q { returns: list  query: "SELECT * FROM t" }' },
    @{ name = 'good-star-native-and-unchecked'; src = $pre + 'A { entity: native "app::X"  query: "SELECT * FROM t" }
B { entity: native "app::X"  property string w  query: "SELECT id FROM t WHERE {{ w }}"  unchecked }' },
    @{ name = 'good-map-forms'; src = $pre + 'enum E { A, B }
Q { entity: native "app::X"
  map natural camel
  map name -> title
  map { n -> num on null 0 ; s -> str on null "none" }
  map state -> st on null E.A via "app::Codec"
  map id -> id on null -1
  map "weird name" -> weird
  map id -> ident
  query: "SELECT id, name, n, s, state, id AS \"weird name\" FROM t" }';
       quiet = 'warning' },
    @{ name = 'good-group-entity-is-a-default'; src = $pre + 'G { entity: native "app::X"
  A { query: "SELECT id FROM t" }
  B { query: "UPDATE t SET n = 1"  returns: changes }
  C { query: "UPDATE t SET n = 2" }
  D { query: "SELECT count(*) FROM t"  returns: scalar int } }' },
    @{ name = 'good-use-brings-entity-and-lines'; src = $pre + 'Shape { entity: native "app::X"  map natural  map name -> title }
Q { use Shape  query: "SELECT id, name FROM t" }' },
    @{ name = 'good-outer-join-optional'; src = $pre + 'Q { returns: list  query: "SELECT a.id, b.name FROM t a LEFT JOIN t b ON b.id = a.n" }' },
    @{ name = 'good-join-dup-column-warns'; src = $pre + 'Q { returns: list  query: "SELECT a.id, b.id FROM t a JOIN t b ON b.n = a.id" }';
       warn = 'takes the last one' },
    @{ name = 'good-text-pk-nullable'; bare = $true; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE tp(name TEXT PRIMARY KEY, v INTEGER)" } }
Q { returns: list  query: "SELECT name, v FROM tp" }' },

    # generated statements (stage 3)
    @{ name = 'good-gen-select'; src = $pre + 'Q { table: "t"  kind: select }' },
    @{ name = 'good-gen-select-forms'; src = $pre + 'enum D { ASC, DESC }
Q { table: "t"  kind: select  property int uid: null  property D dir: D.ASC  property int n: 10  property int skip: null
  where "n = {uid}" when uid != null
  where "name IS NOT NULL"
  order: "id {{dir}}"  limit: n  offset: skip  returns: list }';
       quiet = 'warning' },
    @{ name = 'good-gen-select-free-hole-warns'; src = $pre + 'Q { table: "t"  kind: select  entity: native "a::P"  property string c  order: "{{ c }}" }';
       warn = 'is not checked against the schema' },
    @{ name = 'good-gen-select-free-hole-unchecked-quiet'; src = $pre + 'Q { table: "t"  kind: select  entity: native "a::P"  property string c  order: "{{ c }}"  unchecked }';
       quiet = 'warning' },
    @{ name = 'good-gen-insert-props'; src = $pre + 'Q { table: "t"  kind: insert  property string name  property int n: null }' },
    @{ name = 'good-gen-insert-instance'; src = $pre + 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p
  require p.name != "" "a name" }' },
    @{ name = 'good-gen-batch'; src = $pre + 'Q { table: "t"  kind: upsert  entity: native "a::P"  instances: p
  require p.n >= 0 and p.name != "" "a row" }' },
    @{ name = 'good-gen-many-defaults-checked'; bare = $true; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE w(id INTEGER PRIMARY KEY, a INT DEFAULT 0, b INT DEFAULT 0, c INT DEFAULT 0, d INT DEFAULT 0, e INT DEFAULT 0, f INT DEFAULT 0, g INT DEFAULT 0, h INT DEFAULT 0, i INT DEFAULT 0, j INT DEFAULT 0, k INT DEFAULT 0)" } }
Q { table: "w"  kind: insert  entity: native "a::P"  instance: p }';
       quiet = 'warning' },
    @{ name = 'good-gen-unchecked-write'; src = $pre + 'Q { table: "t"  kind: insert  property string name  unchecked }' },
    @{ name = 'good-gen-update-delete-forms'; src = $pre + 'A { table: "t"  kind: update  property int id  property string name }
B { table: "t"  kind: delete  property int id }
C { table: "t"  kind: update  set "n = n + {by}"  property int by  where "id = {id}"  property int id }
D { table: "t"  kind: delete  where all }
E { table: "t"  kind: update  set "n = 0"  where "n > 1"  limit: 5  order: "id" }' },
    @{ name = 'good-gen-limit-without-rowid-key'; bare = $true; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE w(a TEXT PRIMARY KEY, b TEXT) WITHOUT ROWID" } }
Q { table: "w"  kind: update  set "b = 1"  where "a = 1"  limit: 3  order: "a" }' },
    @{ name = 'good-gen-use-carries-lines'; src = $pre + 'Mine { property int uid  where "n = {uid}"  order: "id"  limit: 3 }
Q { use Mine  table: "t"  kind: select }
R { use Mine  table: "t"  kind: select  order: "name" }' },
    @{ name = 'good-gen-map-forms'; src = $pre + 'enum E { A, B }
Q { table: "t"  kind: insert  property string title  property int num: 0  property E st: E.A
  map natural
  map name -> title
  map n -> num on null 0
  map state -> st via "a::Codec" }' },
    @{ name = 'good-gen-upsert-conflict'; src = $pre + 'Q { table: "t"  kind: upsert  property int id  property string name  conflict: "id" }' },

    #-- dilc review 2026-10-19 (fix round, area qry) ---------------------------
    # Q1-1 / Q2-1: arithmetic in a hole writes its value (texts checked below)
    @{ name = 'good-qry-hole-arith'; src = $pre + 'Plus { property int n: 5  query: "SELECT id FROM t LIMIT {{ n + 1 }}"  unchecked }
Neg { property int n: 5  query: "SELECT id FROM t WHERE n > {{ -n }}"  unchecked }
RealLit { query: "SELECT id FROM t WHERE n > {{ 1.5 }}" }
Len { property list<int> ids: [1, 2]  query: "SELECT id FROM t LIMIT {{ ids.length }}"  unchecked }
Div { property int n: 7  query: "SELECT id FROM t LIMIT {{ n / 2 }}"  unchecked }' },
    @{ name = 'good-qry-hole-arith-warns'; src = $pre + 'W { property int n: 5  query: "SELECT id FROM t LIMIT {{ n + 1 }}" }';
       warn = 'is arithmetic: the hole writes the number it comes to' },
    # Q1-11: an optional property in a hole, asked about first
    @{ name = 'good-qry-hole-optional-guarded'; src = $pre + 'enum O { ASC, DESC }
Q { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir != null ? dir : O.ASC }}" }
R { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir == null ? O.DESC : dir }}" }
S { property O dir: null  query: "SELECT id FROM t ORDER BY id {{ dir ? dir : O.ASC }}" }
T { property string w: null  query: "SELECT id FROM t {{ w != null ? ''WHERE '' + w : '''' }}"  unchecked }' },
    # Q1-2: an instance-taking write is a writer, whatever gives it its entity
    @{ name = 'good-qry-instance-write-own-entity'; src = $pre + 'Shape { entity: native "app::Note" }
StarOwn { table: "t"  kind: update  entity: native "app::Note"  instance: note  set "n = n + 1"  where "id = {note.id}" }
StarUse { use Shape  table: "t"  kind: update  instance: note  set "n = n + 1"  where "id = {note.id}" }
StarChanges { table: "t"  kind: update  entity: native "app::Note"  instance: note  set "n = 0"  where "id = {note.id}"  returns: changes }
DropOwn { table: "t"  kind: delete  entity: native "app::Note"  instance: note  where "id = {note.id}" }' },
    # Q1-3: a group's entity stays a default through a sibling's `use`
    @{ name = 'good-qry-group-entity-through-use'; src = $pre + 'G { table: "t"  entity: native "app::Note"
  Owner { property string who }
  ByName { property string who  where "name = {who}" }
  CountMine { use Owner  query: "SELECT count(*) FROM t WHERE name = {who}"  returns: scalar int }
  StarMine { use ByName  kind: update  set "n = n + 1" }
  StarNote { use ByName  kind: update  instance: note  set "n = n + 1" }
  All { kind: select } }' },
    # Q1-5: a block called Q (the whole suite calls its blocks that) runs from text
    @{ name = 'good-qry-block-called-q'; src = $pre + 'Q { property int n: 1  query: "SELECT id FROM t WHERE n = {n}" }
G { Q { id: gq  query: "SELECT 2" } }' },
    # Q1-7: an unknown escape keeps its backslash (the dump below)
    @{ name = 'good-qry-escape-kept'; src = $pre + 'Q { query: "SELECT id FROM t WHERE name LIKE ''%\_%'' ESCAPE ''\\''" }' },
    # Q1-8: the largest int64, and one a double cannot spell, exactly
    @{ name = 'good-qry-int-edges'; src = $pre + 'Q { property int big: 9223372036854775807  property int small: -9223372036854775808
  property int precise: 12345678901234567  query: "SELECT {big}, {small}, {precise}" }' },
    # Q1-10: a diamond `use` says Base's lines once (the dump below)
    @{ name = 'good-qry-diamond-use'; src = $pre + 'Base { property int uid  require uid > 0 "a user"  where "n = {uid}" }
Mid { use Base  order: "id" }
Q { use Base  use Mid  table: "t"  kind: select }' },
    # Q2-5: `{{table}}` in a hand-written upsert under --sqlite android
    @{ name = 'good-qry-322-upsert-table-hole'; args = @('--sqlite', 'android'); src = $pre + 'Save { table: "t"  property int id  property string name
  query: "INSERT INTO {{table}} (id, name) VALUES ({id}, {name}) ON CONFLICT (id) DO UPDATE SET name = excluded.name" }
Seen { table: "t"  property int id  property string name  returns: exists
  query: "INSERT INTO {{table}} (id, name) VALUES ({id}, {name}) ON CONFLICT (id) DO UPDATE SET name = excluded.name" }' },
    # Q2-6 / Q2-13: a described table's nullability and NOT NULL from its source
    @{ name = 'good-qry-source-nullability'; bare = $true; src = 'Database { id: d
  table things { source: "fx_ok.sql"  column int id key  column string name  column real score } }
Read { returns: list  query: "SELECT id, name, score FROM things" }
AddNoName { table: "things"  kind: insert  property real score }';
       warn = 'things.name is NOT NULL with no default' },
    # Q2-8: a NOT NULL column read through a view's LEFT JOIN may be NULL
    @{ name = 'good-qry-view-outer-join'; bare = $true; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE a(id INTEGER PRIMARY KEY, name TEXT NOT NULL);
  CREATE TABLE b(a_id INTEGER, note TEXT NOT NULL);
  CREATE VIEW v AS SELECT a.id, a.name, b.note FROM a LEFT JOIN b ON b.a_id = a.id" } }
Q { returns: list  query: "SELECT id, name, note FROM v" }' },
    # Q2-9: a compound SELECT with every column typed
    @{ name = 'good-qry-compound-typed'; src = $pre + 'Q { returns: list  query: "SELECT n AS \"v:string?\" FROM t UNION SELECT name FROM t" }' },
    # Q2-10: an upsert on a described table's UNIQUE index (the source's, copied; or said)
    @{ name = 'good-qry-described-unique'; bare = $true; src = 'Database { id: d
  table things { source: "fx_unique.sql"  column int id key  column string name  column string slug } }
Save { table: "things"  kind: upsert  property string slug  property string name  conflict: "slug" }
Hand { property string slug  property string name
  query: "INSERT INTO things (slug, name) VALUES ({slug}, {name}) ON CONFLICT (slug) DO UPDATE SET name = excluded.name" }' },
    @{ name = 'good-qry-described-unique-said'; bare = $true; src = 'Database { id: d
  table things { column int id key  column string name  column string slug unique  column string a  column string b  unique (a, b) } }
BySlug { table: "things"  kind: upsert  property string slug  property string name  conflict: "slug" }
ByPair { table: "things"  kind: upsert  property string a  property string b  property string name  conflict: "a, b" }' },
    # Q2-11: `returning "*"` reads by name (the dump below)
    @{ name = 'good-qry-returning-star'; src = $pre + 'Q { table: "t"  kind: insert  entity: native "a::P"  instance: p  returning "*"  returns: one }' },
    # the enum bind of a SET assignment is typed by the UPDATE's own table
    @{ name = 'good-qry-enum-bind-set-target'; bare = $true; src = 'Database { id: d  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, state INTEGER);
  CREATE TABLE u(id INTEGER PRIMARY KEY, t_id INTEGER, state TEXT)" } }
enum S { Open, Done }
A { property S st  query: "UPDATE t SET state = {st} WHERE id IN (SELECT t_id FROM u WHERE id > 0)" }' },
    # an unused fragment is said; two user_version Databases are said
    @{ name = 'good-qry-unused-fragment-warns'; src = $pre + 'Frag { property int x: 1  where "n = {x}" }
Q { query: "SELECT 1" }';
       warn = 'and no block uses it' },
    # Two user_version Databases: a .qry never says which file a Database opens,
    # so dilc cannot see two on one file and says nothing (the qry_async /
    # qry_element / qry_fk shapes: each on its own file).
    @{ name = 'good-qry-two-user-version-dbs-quiet'; bare = $true; src = 'Database { id: a  Migration { version: 1; sql: "CREATE TABLE x(i)" } }
Database { id: b  Migration { version: 1; sql: "CREATE TABLE y(i)" } }
Q { database: a  query: "SELECT i FROM x" }';
       quiet = 'user_version' },
    @{ name = 'good-qry-two-dbs-per-thread-quiet'; bare = $true; src = 'Database { id: store  connection: per_thread
  Migration { version: 1; sql: "CREATE TABLE notes(id INTEGER PRIMARY KEY, body TEXT)" } }
Database { id: plain  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY)" } }
Database { id: other  Migration { version: 1; sql: "CREATE TABLE u(id INTEGER PRIMARY KEY)" } }
A { database: store  kind: select  table: "notes" }
B { database: plain  kind: select  table: "t" }';
       quiet = 'warning' }
)

foreach ($c in $good) {
    ++$n
    $path = Join-Path $work ($c.name + '.qry')
    $src  = if ($c.bare) { $c.src } else { $c.src }
    Set-Content -Path $path -Encoding UTF8 -Value $src
    $extra = if ($c.args) { @($c.args) } else { @() }
    $out  = & $dilc $path -o (Join-Path $work 'gen') @extra 2>&1 | Out-String
    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }
    if ($LASTEXITCODE -ne 0) {
        "  FAIL  $($c.name): dilc refused a .qry that is fine"
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    } elseif ($c.warn -and $out -notmatch [regex]::Escape($c.warn)) {
        "  FAIL  $($c.name): the warning does not say `"$($c.warn)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    } elseif ($c.quiet -and $out -match [regex]::Escape($c.quiet)) {
        "  FAIL  $($c.name): it was to be silent, and said `"$($c.quiet)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}

# The ids inference gives, case for case (the match is case-sensitive: `urlcache`
# would be the wrong answer).
$dumped = & $dilc --dump-qry (Join-Path $work 'good-acronym-ids.qry') 2>&1 | Out-String
foreach ($want in 'id=urlCache', 'id=id ', 'id=getPosts') {
    ++$n
    if ($dumped -cnotmatch [regex]::Escape($want)) {
        "  FAIL  good-acronym-ids: the dump does not say `"$want`""
        $failed++
    }
}

# How rows are read, decided case for case: a `*` maps by name, named columns by
# position, and an unchecked query by name.
$modes = @(
    @{ file = 'good-star-generated'; want = 'columns by name' },
    @{ file = 'good-generated-list'; want = 'columns by position' },
    @{ file = 'good-native-entity'; want = 'columns by position' },
    @{ file = 'good-alias-suffixes'; want = 'member first: string?' },
    @{ file = 'good-alias-suffixes'; want = 'member top: int?' },
    @{ file = 'good-alias-suffixes'; want = 'member raw: bytes' },
    @{ file = 'good-outer-join-optional'; want = 'member name: string?' },
    @{ file = 'good-outer-join-optional'; want = 'member id: int?' },
    @{ file = 'good-generated-list'; want = 'member id: int' },
    # A TEXT PRIMARY KEY in a rowid table may hold NULL (SQLite keeps the
    # quirk), so it is optional; the rowid alias stays non-null (dilc review
    # pass 2, 2026-10-18).
    @{ file = 'good-text-pk-nullable'; want = 'member name: string?' },
    @{ file = 'good-text-pk-nullable'; want = 'member v: int?' },
    # dilc review 2026-10-19 (fix round, area qry)
    @{ file = 'good-qry-escape-kept'; want = 'LIKE ''%\_%'' ESCAPE ''\''' },
    @{ file = 'good-qry-int-edges'; want = 'property int big : 9223372036854775807' },
    @{ file = 'good-qry-int-edges'; want = 'property int small : -9223372036854775808' },
    @{ file = 'good-qry-int-edges'; want = 'property int precise : 12345678901234567' },
    @{ file = 'good-qry-diamond-use'; want = 'WHERE (n = ?1) ORDER BY id' },
    @{ file = 'good-qry-source-nullability'; want = 'member score: real?' },
    @{ file = 'good-qry-source-nullability'; want = 'member name: string' },
    @{ file = 'good-qry-view-outer-join'; want = 'member note: string?' },
    @{ file = 'good-qry-compound-typed'; want = 'member v: string?' },
    @{ file = 'good-qry-returning-star'; want = 'columns by name' }
)
foreach ($m in $modes) {
    ++$n
    $d = & $dilc --dump-qry (Join-Path $work ($m.file + '.qry')) 2>&1 | Out-String
    if ($d -notmatch [regex]::Escape($m.want)) {
        "  FAIL  $($m.file): the dump does not say `"$($m.want)`""
        $failed++
    }
}
# ...and a non-nullable id that is not a member of an outer join says so.
++$n
$d = & $dilc --dump-qry (Join-Path $work 'good-generated-list.qry') 2>&1 | Out-String
if ($d -match 'member id: int\?') {
    "  FAIL  good-generated-list: a primary key is not optional"
    $failed++
}

# What the emitted C++ says, case for case (dilc review 2026-10-19).
$texts = @(
    # Q1-1 / Q2-1: the value of arithmetic, not its operands' texts
    # ...and an int's +, - and * wrap rather than overflow (dilc review 2026-11-04h)
    @{ file = 'good-qry-hole-arith'; want = 'a.text(std::to_string(static_cast<long long>(::dil::sql::qry::iadd(::dil::sql::qry::val(n_), int64_t(1)))));' },
    @{ file = 'good-qry-hole-arith'; want = 'a.text(std::to_string(static_cast<long long>(::dil::sql::qry::ineg(::dil::sql::qry::val(n_)))));' },
    @{ file = 'good-qry-hole-arith'; want = 'a.text("1.5");' },
    @{ file = 'good-qry-hole-arith'; want = 'a.text(std::to_string(static_cast<long long>(::dil::sql::qry::len(ids_))));' },
    @{ file = 'good-qry-hole-arith'; want = '::dil::sql::qry::idiv(::dil::sql::qry::val(n_), int64_t(2))' },
    # Q1-5: run_text names the class from outside, and the alias is not `Q`
    @{ file = 'good-qry-block-called-q'; want = '    ::qry::Q q;' },
    @{ file = 'good-qry-block-called-q'; want = '    ::qry::G::Q q;' },
    @{ file = 'good-qry-block-called-q'; want = 'namespace DilQ_ = ::dil::sql::qry;' },
    # Q2-5 / Q2-14 / Q2-15: the 3.22 pair, with its bind count, on every path
    @{ file = 'good-qry-322-upsert-table-hole'; want = 'a.update_first("UPDATE t SET name = (?2) WHERE id = (?1)", 2);' },
    @{ file = 'good-qry-322-upsert-table-hole'; want = 'r.exists = false;' }
)
foreach ($t in $texts) {
    ++$n
    $cpp = Join-Path $work ('gen\' + $t.file + '.qry.cpp')
    $body = if (Test-Path $cpp) { Get-Content -Raw $cpp } else { '' }
    if ($body.IndexOf($t.want) -lt 0) {
        "  FAIL  $($t.file): the emitted C++ does not say `"$($t.want)`""
        $failed++
    }
}
# ...and what it must not.
$dumpNot = @(
    # Q1-10: Base's where once, not twice
    @{ file = 'good-qry-diamond-use'; not = '?2' }
)
foreach ($m in $dumpNot) {
    ++$n
    $d = & $dilc --dump-qry (Join-Path $work ($m.file + '.qry')) 2>&1 | Out-String
    if ($d.Contains($m.not)) {
        "  FAIL  $($m.file): the dump says `"$($m.not)`", which it must not"
        $failed++
    }
}

"$n cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)
