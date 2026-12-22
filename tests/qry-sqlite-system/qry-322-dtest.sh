#!/usr/bin/env bash
# Hand-written port of tests/qry-sqlite-system/qry-322-dtest.ps1 (tools/linux/ps1sh.py cannot follow its $suites table
# and cl wrapper and exits 2, so regen-dtest-ports.sh leaves this file alone): the qry-core suites, and the upsert one,
# against Android 9's SQLite 3.22.0 with `dilc --sqlite android`. Not ported: -Bundled (the qry-core suites are that run).
#   DTEST_SUITES="gen map async upsert"   which of them (default all four)
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
q="$DTEST_ROOT/tests/qry-core"

run_suite() {   # name qry test dir [extra sources...]
    local name="$1" qry="$2" test="$3" dir="$4"; shift 4
    dtest_begin "qry-322-$name" "qry-322-$name" material
    dtest_dilc "$dir/$qry" -o @gen --sqlite android
    dtest_sources "$dir/$test" "@gen/$qry.cpp" \
        @root/dil/sql/dil_sql.cpp @root/dil/sql/dil_sql_qry.cpp @root/dil/runtime/dil_log.cpp \
        @root/dil/test/dil_test.cpp @root/dil/test/dil_test_main.cpp "$@" --
    dtest_flags -I@root -I@gen "-I$dir" "-I$q"
    dtest_sqlite322
    dtest_build
    # dtest_run exits; the suites run one after the other from here.
    "$DTEST_EXE" 2>&1
}

failed=0
for s in ${DTEST_SUITES:-gen map async upsert}; do
    case "$s" in
        gen)    ( run_suite gen    qry_gen.qry   qry_gen_dtest.cpp   "$q" ) || failed=$((failed+1)) ;;
        map)    ( run_suite map    qry_map.qry   qry_map_dtest.cpp   "$q" ) || failed=$((failed+1)) ;;
        async)  ( run_suite async  qry_async.qry qry_async_dtest.cpp "$q" \
                    @root/dil/sql/dil_sql_qry_async.cpp @root/dil/runtime/dil_after.cpp \
                    @root/dil/test/dil_test_loop.cpp @root/dil/test/dil_test_host.cpp ) || failed=$((failed+1)) ;;
        upsert) ( run_suite upsert sqlsys_upsert.qry sqlsys_upsert_dtest.cpp "$here" ) || failed=$((failed+1)) ;;
        *) dtest_die "no suite '$s' (gen, map, async, upsert)" ;;
    esac
done
exit $failed
