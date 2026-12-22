# 11. SQLite engines and Android

## The engine dilc checks against

dilc links a host build of **the same pinned SQLite amalgamation the app ships**, with the
device's exact `-D` list (`dil/sql/sqlite_defines.txt`). What it refuses at build time is
what the phone would refuse at run time. For example, `json_extract()` fails the build
because DIL omits JSON. dilc reads table metadata through `PRAGMA table_xinfo` and the
column-metadata API. These are build-tool additions that don't change the grammar.

**`DELETE ... LIMIT` is not in the amalgamation's grammar**: that option only takes effect
when SQLite is built from its canonical sources. So a generated delete or update with
`limit:` uses `rowid IN (SELECT rowid ... LIMIT ?)` instead (chapter
[7](07-generated-statements.md)), and a hand-written `query:` writes `LIMIT {n}` only
where SQLite takes it (a `SELECT`).

## Android's own SQLite: `SQLITE system`

An Android app can use the phone's SQLite instead of carrying its own:

```cmake
dil_app(SOURCES main.cpp DIL main.dil QUERIES app.qry SQL SQLITE system)   # bundled is the default
```

The `dil::sql` API and every compiled `.qry` stay the same. The APK gets about 330 KB
smaller, and statements get slower, because they go through Android's per-statement
machinery over JNI. `dil/README.md` ("Android's own SQLite") has the measurements.

**Android 9 is the floor, and its SQLite is 3.22.** dilc checks every `.qry` of such an
app against a pinned official **3.22.0** built with Android 9's own options
(`dilc --sqlite android`, set by the build), and the preview runs on 3.22.0 too. These are
not in 3.22:

| Feature | Needs | In a `.qry` |
|---|---|---|
| upsert (`ON CONFLICT ... DO`) | 3.24 | **rewritten** (below) |
| window functions, `RENAME COLUMN` | 3.25 | build error |
| `VACUUM INTO` | 3.27 | |
| `iif()` | 3.32 | build error |
| `UPDATE ... FROM` | 3.33 | build error |
| `RETURNING`, `DROP COLUMN` | 3.35 | build error. `returning` on a generated write is refused. Write a `DROP COLUMN` migration as the classic table rebuild |
| JSON functions | | build error |

### Upserts are rewritten

A generated `kind: upsert`, and a hand-written one of this shape:

```sql
INSERT INTO t (cols) VALUES (one row) ON CONFLICT (target) DO NOTHING
INSERT INTO t (cols) VALUES (one row) ON CONFLICT (target) DO UPDATE SET c = ..., ...
```

are rewritten into what 3.22 runs:

- `DO UPDATE`: an `UPDATE` on the target first, and the `INSERT` only when it changed no
  row, in one savepoint. `excluded.c` becomes the value the `INSERT` gives `c`;
- `DO NOTHING`: `INSERT ... SELECT ... WHERE NOT EXISTS (...)`.

dilc checks that the target is the key or a unique index, as `ON CONFLICT` would. A form
with no faithful rewrite is a build error that says why: several `VALUES` rows,
`INSERT ... SELECT`, no target, `DO UPDATE ... WHERE`, a `{bind}` after `ON CONFLICT`, or
a `{{ }}` hole that can write more than one text. A hole with one text known at build
time (`INSERT INTO {{table}} ...`) is written in first, and the upsert is rewritten as if
it said the name. The rewritten pair runs as one on every path, whatever `returns:` says
(on 3.22 neither statement returns a row).

A migration that says `DEFAULT TRUE` or `DEFAULT FALSE` is refused here: 3.22 reads the
bare word as the text `'TRUE'`, newer engines as 1. Write `DEFAULT 1` / `DEFAULT 0`.

An upsert written as a C++ string straight to `dil::sql` is never seen by dilc. It fails
on Android 9 and 10 (and in the preview) until it is rewritten by hand.

### What else differs on Android's engine

- A `.qry` Database can't declare a `function` or `collation`: Android takes no C
  callbacks into its engine.
- `cancel()` / `interrupt()` stops a statement that reads rows. One that writes runs to
  its end (its answer is still dropped).
- Rows arrive a window at a time. A query of many windows that runs outside a transaction
  is re-run for each window, so writes from another connection in between can show. Wrap
  a long read that must be consistent in a transaction.
- `Database::native()` doesn't exist: there is no `sqlite3*`.
- Each `Database` is one SQLite connection, as on the bundled engine.

The suites for this are in `tests/qry-sqlite-system`. `qry-322-dtest.ps1` runs the `.qry`
suites and the upsert rewrite on 3.22 (`-Bundled` for the reference).
