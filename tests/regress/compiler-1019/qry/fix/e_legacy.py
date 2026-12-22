L = [
(r"""U { property string k  property int v  property bool soft: true
  query: "INSERT INTO t (k, v) VALUES ({k}, {v}) {{ soft ? \"ON \" + \"CONFLICT (k) DO NOTHING\" : \"\" }}" }' }
)""", r"""U { property string k  property int v  property bool soft: true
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
)"""),
]
