#!/usr/bin/env bash
# Hand-written port of tests/qry-sqlite-system/sqlsys-conformance-dtest.ps1 (tools/linux/ps1sh.py cannot follow its
# `$engines` hashtable and exits 2, so regen-dtest-ports.sh leaves this file alone): sqlsys_conformance_dtest.cpp on the
# bundled engine (3.51) and on SQLite 3.22.0.
#   DTEST_ENGINES="351 322"   which engines (default both)
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"

run_engine() {   # 351 | 322
    dtest_begin "sqlsys-conformance-$1" "sqlsys-conformance-$1" material
    dtest_sources @here/sqlsys_conformance_dtest.cpp @root/dil/sql/dil_sql.cpp @root/dil/runtime/dil_log.cpp \
        @root/dil/test/dil_test.cpp @root/dil/test/dil_test_main.cpp --
    dtest_flags -I@root
    if [ "$1" = 322 ]; then dtest_sqlite322; else dtest_sqlite; fi
    dtest_build
    export SQLSYS_DIR="$DTEST_WORK"
    echo "== SQLite $1"
    "$DTEST_EXE" 2>&1
}

failed=0
for e in ${DTEST_ENGINES:-351 322}; do
    case "$e" in 351|322) ( run_engine "$e" ) || failed=$((failed+1)) ;; *) dtest_die "no engine '$e' (351, 322)" ;; esac
done
exit $failed
