#!/usr/bin/env bash
# Hand-written port of tests/qry-core/qry-g2-dtest.ps1 (tools/linux/ps1sh.py cannot follow its here-string and
# Query-Section function and exits 2, so regen-dtest-ports.sh leaves this file alone).
# Keep the checks in step with the .ps1's $expect table.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
dtest_begin qry-g2-dtest qry-g2-test material
dtest_dilc @here/qry_g2.qry -o @gen
T=$'\t'
dtest_dumpcheck --dump-qry @here/qry_g2.qry -- \
    "StarOwners${T}has${T}UPDATE \"notes\" SET stars = stars + 1 WHERE (owner = ?1)${T}0" \
    "PinIt${T}has${T}UPDATE \"notes\" SET pinned = ?1 WHERE \"id\" = ?2${T}0" \
    "DropOldest${T}has${T}instances: notes as note${T}0" \
    "DropOldest${T}has${T}WHERE rowid IN (SELECT rowid FROM \"notes\" WHERE (owner = ?1) ORDER BY id LIMIT 1)${T}0" \
    "SameOwner${T}has${T}into model \"app::same_owner()\" key \"id\"${T}0" \
    "SameOwner${T}has${T}WHERE (owner = ?1) AND (id <> ?2) ORDER BY id${T}0" \
    "AddReturning${T}has${T}VALUES (?1, ?2) RETURNING \"id\", \"created\"${T}0" \
    "AddReturning${T}has${T}rows: one of app::Note${T}0" \
    "BumpReturning${T}has${T}WHERE (owner = ?1) RETURNING \"id\", \"stars\"${T}0"

# A NOT NULL column nothing writes is a warning.
mkdir -p "$DTEST_WORK"
cat > "$DTEST_WORK/notnull.qry" <<'QRY'
Database { id: nn
    Migration { version: 1; sql: "CREATE TABLE t(id INTEGER PRIMARY KEY, must TEXT NOT NULL, may TEXT)" }
}
G { database: nn  table: "t"
    AddMay { kind: insert  property string may }
}
QRY
nn_out="$("$DILC" "$DTEST_WORK/notnull.qry" -o "$DTEST_GEN" 2>&1)"
case "$nn_out" in *'must is NOT NULL with no default'*) ;; *) echo "$nn_out"; dtest_die "no NOT NULL warning for t.must" ;; esac

dtest_sources \
    @here/qry_g2_dtest.cpp \
    @gen/qry_g2.qry.cpp \
    @root/dil/sql/dil_sql.cpp \
    @root/dil/sql/dil_sql_qry.cpp \
    @root/dil/sql/dil_sql_qry_async.cpp \
    @root/dil/runtime/dil_after.cpp \
    @root/dil/runtime/dil_log.cpp \
    @root/dil/test/dil_test.cpp \
    @root/dil/test/dil_test_main.cpp \
    @root/dil/test/dil_test_loop.cpp \
    @root/dil/test/dil_test_host.cpp \
    --
dtest_flags -I@root -I@gen -I@here -I@root/dil/third_party/sqlite
dtest_sqlite
dtest_build
mkdir -p "$DTEST_ROOT/build/qry-g2-test"
dtest_run @root
