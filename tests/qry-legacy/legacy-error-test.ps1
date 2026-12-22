<#
.SYNOPSIS
    What dilc says about `versions: ... column`, `ensure
    column` and `Baseline` -- the errors, and the files it has to accept.

.DESCRIPTION
    The same shape as tests\qry-core\qry-error-test.ps1: each case is a small
    .qry written into build\qry-legacy-error-test and compiled. A bad one must
    fail with a phrase in the message; a good one must compile (and may have to
    warn, or not). A few --dump-qry lines are checked at the end.

.EXAMPLE
    .\tests\qry-legacy\legacy-error-test.ps1
    .\tests\qry-legacy\legacy-error-test.ps1 -Show
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Show, [switch] $Android, [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-legacy-error-test' }
$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
New-Item -ItemType Directory -Force -Path $work | Out-Null
if (-not $DilcExe -and -not (Test-Path $dilc)) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet
}
# -Android checks every case on Android 9's SQLite (3.22) as well.
$engine = if ($Android) { @('--sqlite', 'android') } else { @() }

# A two-step chain and a Baseline that matches it, for the cases to bend.
$chain = @'
Database { id: d
    versions: table "schema_version" column "version"
    Migration { version: 1; sql: "CREATE TABLE schema_version(version INTEGER PRIMARY KEY, applied_on TEXT);
                                  CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT)" }
    Migration { version: 2
        ensure column t.n "INTEGER DEFAULT 0"
        sql: "CREATE INDEX ix_t_n ON t(n)" }
'@

$cases = @(
    #-- ensure column: the grammar ---------------------------------------------
    @{ name = 'ensure-no-column-word'; want = '`ensure` is written `ensure column'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure t.b "TEXT" } }' },
    @{ name = 'ensure-no-dot'; want = 'names the column as table.column'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column b "TEXT" } }' },
    @{ name = 'ensure-no-decl'; want = 'comes its declaration, quoted'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b } }' },
    @{ name = 'ensure-after-sql'; want = 'goes before the migration''s `sql:`'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; sql: "SELECT 1"; ensure column t.b "TEXT" } }' },
    @{ name = 'ensure-blank-decl'; want = 'needs its declaration'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "  " } }' },
    @{ name = 'ensure-twice'; want = 'already ensures t.b'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "TEXT"; ensure column T.B "TEXT" } }' },
    @{ name = 'ensure-in-baseline'; want = 'belongs in a Migration'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; ensure column t.b "TEXT"; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'migration-empty'; want = 'needs its `sql:` (or `ensure column` lines)'; src = 'Database { id: d
  Migration { version: 1 } }' },

    #-- ensure column: the replay ----------------------------------------------
    @{ name = 'ensure-no-table'; want = 'there is no table nope at this point of the chain'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column nope.b "TEXT" } }' },
    @{ name = 'ensure-primary-key'; want = 'ensure column t.b does not run'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "INTEGER PRIMARY KEY" } }' },
    @{ name = 'ensure-notnull-no-default'; want = 'is NOT NULL with no default, which SQLite cannot add to a table that has rows'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "TEXT NOT NULL" } }' },
    @{ name = 'ensure-nonconstant-default'; want = 'cannot be ADDed to a table that has rows'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "DATETIME DEFAULT CURRENT_TIMESTAMP" } }' },
    @{ name = 'ensure-then-sql-uses-it'; want = 'no such column: c'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "TEXT"; sql: "UPDATE t SET c = 1" } }' },

    #-- versions: ... column ---------------------------------------------------
    @{ name = 'versions-column-bad-name'; want = 'is a column''s name'; src = 'Database { id: d
  versions: table "sv" column "a b"
  Migration { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'versions-column-not-a-string'; want = 'expected a quoted string'; src = 'Database { id: d
  versions: table "sv" column version
  Migration { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'versions-column-not-in-table'; want = 'its version cannot be recorded in sv.version'; src = 'Database { id: d
  versions: table "sv" column "version"
  Migration { version: 1; sql: "CREATE TABLE sv(v INTEGER PRIMARY KEY)" } }' },
    @{ name = 'versions-column-notnull-other'; want = 'its version cannot be recorded in sv.version'; src = 'Database { id: d
  versions: table "sv" column "version"
  Migration { version: 1; sql: "CREATE TABLE sv(version INTEGER PRIMARY KEY, who TEXT NOT NULL)" } }' },

    #-- Baseline: the grammar --------------------------------------------------
    @{ name = 'baseline-no-migrations'; want = 'this Database has none'; src = 'Database { id: d
  Baseline { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'baseline-not-a-migration'; want = 'is not one of the migrations'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 3; sql: "CREATE TABLE u(a)" }
  Baseline { version: 2; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'baseline-twice'; want = 'a Database has one Baseline'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'baseline-no-sql'; want = 'a Baseline needs its `sql:`'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1 } }' },
    @{ name = 'baseline-no-version'; want = 'a Baseline needs a `version:`'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'baseline-unknown-key'; want = 'a Baseline holds `version:`, `sql:` and `allow extra` lines, not `colour`'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)"; colour: red } }' },
    @{ name = 'allow-bad-form'; want = '`allow` is written `allow extra column'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)"; allow column t.a } }' },
    @{ name = 'allow-column-no-dot'; want = 'names the column as table.column'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)"; allow extra column a } }' },
    @{ name = 'allow-twice'; want = 'already in the Baseline'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a, b)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)"; allow extra column t.b; allow extra column t.B } }' },
    @{ name = 'baseline-bad-sql'; want = 'the Baseline does not run'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a" } }' },

    #-- Baseline: the proof ----------------------------------------------------
    @{ name = 'proof-extra-column'; want = '`allow extra column t.old` if that is meant'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, old TEXT)" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY)" } }' },
    @{ name = 'proof-missing-column'; want = 'a column t.new that the migrations never add'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY)" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, new TEXT)" } }' },
    @{ name = 'proof-type'; want = 't.a is declared `INTEGER` by the migrations and `TEXT` by the Baseline'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a TEXT)" } }' },
    @{ name = 'proof-default'; want = 't.a''s default is 0 by the migrations and 1 by the Baseline'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER DEFAULT 0)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a INTEGER DEFAULT 1)" } }' },
    @{ name = 'proof-default-none'; want = 't.a''s default is none by the migrations'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a INTEGER DEFAULT 1)" } }' },
    @{ name = 'proof-notnull'; want = 't.a is not NOT NULL by the migrations'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a INTEGER NOT NULL)" } }' },
    @{ name = 'proof-pk'; want = 't.a is not in the primary key by the migrations'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER, b TEXT)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a INTEGER PRIMARY KEY, b TEXT)" } }' },
    @{ name = 'proof-autoincrement'; want = 't is not AUTOINCREMENT by the migrations'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER PRIMARY KEY)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a INTEGER PRIMARY KEY AUTOINCREMENT)" } }' },
    @{ name = 'proof-without-rowid'; want = 'WITHOUT ROWID'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a TEXT PRIMARY KEY)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a TEXT PRIMARY KEY) WITHOUT ROWID" } }' },
    @{ name = 'proof-foreign-key'; want = 'foreign key (P) REFERENCES P(ID)'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE p(id INTEGER PRIMARY KEY); CREATE TABLE c(id INTEGER PRIMARY KEY, p INTEGER)" }
  Baseline { version: 1; sql: "CREATE TABLE p(id INTEGER PRIMARY KEY); CREATE TABLE c(id INTEGER PRIMARY KEY, p INTEGER REFERENCES p(id))" } }' },
    @{ name = 'proof-foreign-key-action'; want = 'ON DELETE CASCADE'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE p(id INTEGER PRIMARY KEY); CREATE TABLE c(id INTEGER PRIMARY KEY, p INTEGER REFERENCES p(id))" }
  Baseline { version: 1; sql: "CREATE TABLE p(id INTEGER PRIMARY KEY); CREATE TABLE c(id INTEGER PRIMARY KEY, p INTEGER REFERENCES p(id) ON DELETE CASCADE)" } }' },
    @{ name = 'proof-unique-constraint'; want = 'key constraint UNIQUE (A)'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a TEXT UNIQUE)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a TEXT)" } }' },
    @{ name = 'proof-index-missing'; want = 'an index ix, and the Baseline makes none'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'proof-index-extra-in-baseline'; want = 'an index ix that the migrations never make'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a)" } }' },
    @{ name = 'proof-index-unique'; want = 'the index ix is t (A) by the migrations and t UNIQUE (A)'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE UNIQUE INDEX ix ON t(a)" } }' },
    @{ name = 'proof-index-desc'; want = '(A DESC)'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a DESC)" } }' },
    @{ name = 'proof-index-collate'; want = 'COLLATE NOCASE'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a COLLATE NOCASE)" } }' },
    @{ name = 'proof-index-partial'; want = 'WHERE A > 0'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE INDEX ix ON t(a) WHERE a > 0" } }' },
    @{ name = 'proof-index-columns'; want = 'the index ix is t (A) by the migrations and t (A, B)'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a, b); CREATE INDEX ix ON t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a, b); CREATE INDEX ix ON t(a, b)" } }' },
    @{ name = 'proof-view'; want = 'the view V is not the same'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE VIEW v AS SELECT a FROM t" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE VIEW v AS SELECT a FROM t WHERE a > 0" } }' },
    @{ name = 'proof-trigger-missing'; want = 'a trigger TR that the Baseline does not make'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE TRIGGER tr AFTER INSERT ON t BEGIN SELECT 1; END" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'proof-extra-table'; want = '`allow extra table gone` if that is meant'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a); CREATE TABLE gone(x)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)" } }' },
    @{ name = 'proof-missing-table'; want = 'a table fresh that the migrations never make'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE TABLE fresh(x)" } }' },
    @{ name = 'proof-extra-notnull'; want = 'is NOT NULL with no default, so an INSERT written for a fresh file fails'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, legacy TEXT NOT NULL)" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY)"; allow extra column t.legacy } }' },
    @{ name = 'proof-counter-layout'; want = 'a column schema_version.applied_on that the migrations never add'; src = 'Database { id: d
  versions: table "schema_version" column "version"
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a); CREATE TABLE schema_version(version INTEGER PRIMARY KEY, applied_on TEXT)" } }' },
    @{ name = 'proof-after-baseline-step'; want = 'migration 2 (on a file the Baseline made) does not run'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; sql: "ALTER TABLE t ADD COLUMN b TEXT" }
  Baseline { version: 1; sql: "CREATE TABLE t(a, b TEXT)" } }' },

    #-- Baseline: the queries --------------------------------------------------
    # (A query that fails on the chain alone cannot be written: the proof makes
    # the chain the Baseline plus allowed extras, so it fails on the Baseline.)
    @{ name = 'query-on-allowed-extra'; want = 'no such column: legacy'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, legacy TEXT)" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY)"; allow extra column t.legacy } }
Q { query: "SELECT legacy FROM t" }' },
    @{ name = 'order-star'; want = 'the statement takes `*` on t, whose columns an old file'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a TEXT)" }
  Migration { version: 2; ensure column t.b "TEXT" }
  Baseline { version: 2; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, b TEXT, a TEXT)" } }
Q { query: "SELECT * FROM t" }' },
    @{ name = 'order-insert-no-list'; want = 'the INSERT has no column list on t'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a TEXT)" }
  Migration { version: 2; ensure column t.b "TEXT" }
  Baseline { version: 2; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, b TEXT, a TEXT)" } }
Q { query: "INSERT INTO t VALUES (1, ''x'', ''y'')" }' },
    # `returning "*"` on a generated write gets the same order guard a
    # hand-written `*` does (dilc review pass 2, 2026-10-18).
    @{ name = 'order-returning-star'; eng = 'bundled'; want = 'the statement takes `*` on t, whose columns an old file'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a TEXT)" }
  Migration { version: 2; ensure column t.b "TEXT" }
  Baseline { version: 2; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, b TEXT, a TEXT)" } }
Q { table: "t"  kind: insert  property string a  returning "*"  returns: one }' },
    # The DIL-owned versions table (`versions: table` with no `column`) exists
    # before migration 1 runs, here as on the device (dilc review pass 2,
    # 2026-10-18).
    @{ name = 'dil-versions-create'; want = 'table dv already exists'; src = 'Database { id: d
  versions: table "dv"
  Migration { version: 1; sql: "CREATE TABLE dv(x TEXT)" } }' },
    # The 3.22 rewrite's edges (dilc review pass 2, 2026-10-18): a conflict
    # target with a DEFAULT that a form may omit compares NULL where real
    # ON CONFLICT would match the default...
    @{ name = 'upsert-322-defaulted-target'; eng = 'android'; want = 'cannot match a defaulted conflict target'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE cfg(id INTEGER PRIMARY KEY, k TEXT UNIQUE DEFAULT ''main'', v INTEGER)" } }
P { table: "cfg"  kind: upsert  conflict: "k"  property string k  property int v }' },
    # ...a PRIMARY KEY collated differently from its column is as unfaithful
    # as the unique-index case...
    @{ name = 'upsert-322-pk-collation'; eng = 'android'; want = 'collates'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a TEXT, v INTEGER, PRIMARY KEY (a COLLATE NOCASE))" } }
U { property string a  property int v
  query: "INSERT INTO t (a, v) VALUES ({a}, {v}) ON CONFLICT (a) DO UPDATE SET v = excluded.v" }' },
    # ...and ON CONFLICT split across two concatenated fragments of one hole
    # is still an upsert.
    @{ name = 'upsert-322-hole-split-keywords'; eng = 'android'; want = 'an upsert with a {{ }} hole'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(k TEXT PRIMARY KEY, v INTEGER)" } }
U { property string k  property int v  property bool soft: true
  query: "INSERT INTO t (k, v) VALUES ({k}, {v}) {{ soft ? \"ON \" + \"CONFLICT (k) DO NOTHING\" : \"\" }}" }' },

    #-- the Baseline's proof sees what table_info does not (dilc review 2026-10-19)
    @{ name = 'baseline-collate-differs'; want = 't.name is COLLATE NOCASE by the migrations and COLLATE BINARY by the Baseline'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT COLLATE NOCASE)" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT)" } }' },
    @{ name = 'baseline-column-check-differs'; want = 't.n''s CHECK is'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, n INTEGER CHECK (n > 0))" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, n INTEGER)" } }' },
    @{ name = 'baseline-table-check-differs'; want = 'CHECK constraint'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a INTEGER, b INTEGER, CHECK (a < b))" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a INTEGER, b INTEGER)" } }' },
    @{ name = 'baseline-generated-differs'; eng = 'bundled'; want = 't.total'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a INTEGER, b INTEGER, total INTEGER GENERATED ALWAYS AS (a + b) VIRTUAL)" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a INTEGER, b INTEGER, total INTEGER)" } }' },
    @{ name = 'baseline-strict-differs'; eng = 'bundled'; want = 't is STRICT by the migrations and is not by the Baseline'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, n INTEGER) STRICT" }
  Baseline { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, n INTEGER)" } }' }
)

$n = 0; $failed = 0
foreach ($c in $cases) {
    ++$n
    $path = Join-Path $work ($c.name + '.qry')
    Set-Content -Path $path -Encoding UTF8 -Value $c.src
    # A case may pin its engine (`eng = 'android'`: the 3.22 rewrite's own
    # errors; `eng = 'bundled'`: `returning`, which 3.22 lacks).
    $eng  = if ($c.eng) { @('--sqlite', $c.eng) } else { $engine }
    $out  = & $dilc @eng $path -o (Join-Path $work 'gen') 2>&1 | Out-String
    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }
    if ($LASTEXITCODE -eq 0) {
        "  FAIL  $($c.name): dilc accepted it"
        $failed++
    } elseif ($out -notmatch [regex]::Escape($c.want)) {
        "  FAIL  $($c.name): the message does not say `"$($c.want)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}

$good = @(
    @{ name = 'good-chain-and-baseline'; src = $chain + '
    Baseline { version: 2; sql: "CREATE TABLE schema_version(version INTEGER PRIMARY KEY, applied_on TEXT);
                                 CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, n INTEGER DEFAULT 0);
                                 CREATE INDEX ix_t_n ON t(n)" }
}
Q { query: "SELECT id, name, n FROM t" }
V { query: "SELECT MAX(version) FROM schema_version"  returns: scalar int }';
       quiet = 'warning' },
    @{ name = 'good-allow-and-order'; src = 'Database { id: d
  versions: table "schema_version" column "version"
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, kind TEXT, a TEXT)" }
  Migration { version: 2; ensure column t.b "REAL DEFAULT 0"; sql: "UPDATE t SET b = 1 WHERE kind = ''x''" }
  Migration { version: 3; sql: "CREATE TABLE u(id INTEGER PRIMARY KEY)" }
  Baseline { version: 2; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, b REAL DEFAULT 0, a TEXT)"
             allow extra column t.kind } }
Q { query: "SELECT id, a, b FROM t" }
I { property string a  query: "INSERT INTO t(a, b) VALUES ({a}, 2)" }
U { query: "SELECT id FROM u" }';
       quiet = 'warning' },
    @{ name = 'good-unused-allow-warns'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Baseline { version: 1; sql: "CREATE TABLE t(a)"; allow extra index nope } }';
       warn = 'this `allow` line allows nothing' },
    @{ name = 'good-ensure-only'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a)" }
  Migration { version: 2; ensure column t.b "TEXT"; ensure column t.a "TEXT" } }
Q { query: "SELECT a, b FROM t" }' },
    @{ name = 'good-counter-minimal'; src = 'Database { id: d
  versions: table "sv" column "v"
  Migration { version: 1; sql: "CREATE TABLE t(a)" } }
Q { query: "SELECT MAX(v) FROM sv"  returns: scalar int }' },
    @{ name = 'good-baseline-user-version'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a TEXT)" }
  Migration { version: 2; ensure column t.b "TEXT" }
  Baseline { version: 2; sql: "CREATE TABLE t(a TEXT, b TEXT)" } }
Q { query: "SELECT a, b FROM t" }';
       quiet = 'warning' },
    @{ name = 'good-v2-move-case'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE p(id INTEGER PRIMARY KEY); CREATE TABLE v(id INTEGER PRIMARY KEY, pid INTEGER, type TEXT)" }
  Migration { version: 2
      ensure column p.type "TEXT"
      sql: "UPDATE p SET type = CASE WHEN (SELECT type FROM v WHERE v.pid = p.id LIMIT 1) IS NULL THEN p.type
                                    ELSE (SELECT type FROM v WHERE v.pid = p.id LIMIT 1) END;
            UPDATE v SET type = NULL" }
  Baseline { version: 2; sql: "CREATE TABLE p(id INTEGER PRIMARY KEY, type TEXT); CREATE TABLE v(id INTEGER PRIMARY KEY, pid INTEGER)"
             allow extra column v.type } }' },
    # ensure column with NOT inside a CHECK: only `NOT NULL` at constraint
    # level counts as the constraint (dilc review pass 2, 2026-10-18).
    @{ name = 'good-ensure-check-not'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER); INSERT INTO t VALUES (1)" }
  Migration { version: 2; ensure column t.c "TEXT CHECK(c NOT LIKE ''x%'')" } }
Q { query: "SELECT c FROM t"  returns: list string }';
       quiet = 'warning' },
    # The DIL-owned versions table is readable: migrate() makes it before
    # migration 1, and so does the replay (dilc review pass 2, 2026-10-18).
    @{ name = 'good-dil-versions-select'; src = 'Database { id: d
  versions: table "dv"
  Migration { version: 1; sql: "CREATE TABLE t(a INTEGER)" } }
V { query: "SELECT version FROM dv WHERE id = 1"  returns: scalar int }' },
    # INSERT INTO t DEFAULT VALUES names no column: order-safe on a table the
    # two schemas order differently (dilc review pass 2, 2026-10-18).
    @{ name = 'good-order-insert-default-values'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a TEXT)" }
  Migration { version: 2; ensure column t.b "TEXT" }
  Baseline { version: 2; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, b TEXT, a TEXT)" } }
Q { query: "INSERT INTO t DEFAULT VALUES" }' },
    # `returning` with the columns named passes the order guard.
    @{ name = 'good-order-returning-named'; eng = 'bundled'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, a TEXT)" }
  Migration { version: 2; ensure column t.b "TEXT" }
  Baseline { version: 2; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, b TEXT, a TEXT)" } }
Q { table: "t"  kind: insert  property string a  returning "id, a"  returns: one }' },
    # The 3.22 rewrite on a unique-index target runs the collation check
    # against the engine it will run on; this crashed when dilc was linked
    # with a stale sqlite322.obj (dilc review pass 2, 2026-10-18).
    @{ name = 'good-upsert-322-unique-index'; eng = 'android'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, k TEXT, v INTEGER); CREATE UNIQUE INDEX uk ON t(k)" } }
U { property string k  property int v
  query: "INSERT INTO t (k, v) VALUES ({k}, {v}) ON CONFLICT (k) DO UPDATE SET v = excluded.v" }' },
    # ...and a PRIMARY KEY target whose collations agree stays accepted.
    @{ name = 'good-upsert-322-pk'; eng = 'android'; src = 'Database { id: d
  Migration { version: 1; sql: "CREATE TABLE t(k TEXT PRIMARY KEY, v INTEGER) WITHOUT ROWID" } }
U { property string k  property int v
  query: "INSERT INTO t (k, v) VALUES ({k}, {v}) ON CONFLICT (k) DO NOTHING" }' }
)
foreach ($c in $good) {
    ++$n
    $path = Join-Path $work ($c.name + '.qry')
    Set-Content -Path $path -Encoding UTF8 -Value $c.src
    $eng  = if ($c.eng) { @('--sqlite', $c.eng) } else { $engine }
    $out  = & $dilc @eng $path -o (Join-Path $work 'gen') 2>&1 | Out-String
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

# What --dump-qry shows of them.
$dumps = @(
    @{ file = 'good-allow-and-order'; want = 'versions: table "schema_version" column "version" (max, one row)' },
    @{ file = 'good-allow-and-order'; want = 'migration 2: ensure column t.b REAL DEFAULT 0' },
    @{ file = 'good-allow-and-order'; want = 'baseline 2: CREATE TABLE t(' },
    @{ file = 'good-allow-and-order'; want = 'baseline allows extra column t.kind' },
    @{ file = 'good-ensure-only'; want = 'migration 2: ensure column t.a TEXT' }
)
foreach ($m in $dumps) {
    ++$n
    $d = & $dilc --dump-qry (Join-Path $work ($m.file + '.qry')) 2>&1 | Out-String
    if ($d -notmatch [regex]::Escape($m.want)) {
        "  FAIL  $($m.file): the dump does not say `"$($m.want)`""
        $failed++
    }
}
# An ensure-only migration has no empty sql line in the dump.
++$n
$d = & $dilc --dump-qry (Join-Path $work 'good-ensure-only.qry') 2>&1 | Out-String
if ($d -match 'migration 2: *\r?\n') { "  FAIL  good-ensure-only: the dump shows an empty sql line"; $failed++ }

"$n cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)
