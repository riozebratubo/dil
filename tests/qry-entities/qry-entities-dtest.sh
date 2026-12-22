#!/usr/bin/env bash
# Hand-written port of tests/qry-entities/qry-entities-dtest.ps1 (tools/linux/ps1sh.py cannot follow its Query-Section
# function and cl wrapper and exits 2, so regen-dtest-ports.sh leaves this file alone). Keep it in step with the .ps1.
# Not ported: -Bless (re-run the .ps1, or delete a golden/<Query>.txt and this script writes it), dump_expect.ps1
# (the file does not exist) and the NDK clang -fsyntax-only pass (needs an Android NDK; the Android build covers it).
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
dtest_begin qry-entities-dtest qry-entities-test material
dtest_dilc @here/qry_entities.qry -o @gen

# The dump's sections against golden/<Query>.txt.
python3 -I - "$DILC" "$DTEST_HERE/qry_entities.qry" "$DTEST_HERE/golden" <<'PY' || dtest_die "dump goldens differ"
import os, re, subprocess, sys
dilc, qry, gold = sys.argv[1:4]
r = subprocess.run([dilc, '--dump-qry', qry], capture_output=True, text=True)
dump = (r.stdout + r.stderr).replace('\r\n', '\n')
bad = 0
names = ['ByPosition', 'ByName', 'ProfileFirst', 'AddCamel', 'ListBoxed', 'AddMany', 'Settings', 'Users']
for q in names:
    m = re.search(r'(?ms)^query [\w.]*\b%s\b.*?^\}' % q, dump)
    if not m:
        print('no query %s in the dump' % q); bad += 1; continue
    g = os.path.join(gold, q + '.txt')
    if not os.path.exists(g):
        open(g, 'w').write(m.group(0) + '\n'); continue
    want = open(g).read().replace('\r', '').rstrip('\n')
    if want != m.group(0):
        print('FAIL golden: %s differs\n--- want\n%s\n--- got\n%s' % (q, want, m.group(0))); bad += 1
print('goldens: %d dump sections as expected' % (len(names) - bad)) if not bad else sys.exit(1)
PY

# Cases the C++ compiler must refuse.
# The compiler the other suites use (dtest_build.py's toolchain(): Debian 11 sysroot on Linux, Xcode's clang on a Mac).
if [ "$(uname -s)" = Darwin ]; then CXX=(clang++)
else
    sysroot="$DTEST_ROOT/build/sysroot-$DTEST_ARCH"
    gcc="$(ls -d "$sysroot"/usr/lib/gcc/"$DTEST_ARCH"-linux-gnu/* | tail -1)"
    CXX=(clang++ "--target=$DTEST_ARCH-linux-gnu" "--sysroot=$sysroot" "--gcc-install-dir=$gcc")
fi
negdir="$DTEST_WORK/neg"; mkdir -p "$negdir"
nbad=0
neg() {   # file, text the compiler must say
    "$DILC" "$DTEST_HERE/neg/$1" -o "$negdir" >/dev/null 2>&1 || { echo "FAIL neg: dilc refused $1 (the C++ compiler is the one to)"; nbad=$((nbad+1)); return; }
    local out
    if out="$("${CXX[@]}" -std=c++17 -fsyntax-only -I"$DTEST_ROOT" -I"$negdir" -I"$DTEST_HERE/neg" -I"$DTEST_ROOT/dil/third_party/sqlite" "$negdir/$1.cpp" 2>&1)"; then
        echo "FAIL neg: $1 compiled"; nbad=$((nbad+1)); return
    fi
    case "$out" in *"$2"*) echo "neg: $1 refused as expected" ;; *) echo "FAIL neg: $1 did not say: $2"; echo "$out" | head -20; nbad=$((nbad+1)) ;; esac
}
neg neg_two_setters.qry 'two setters for the member `user_id`, set_user_id() and setUserId()'
neg neg_two_getters.qry 'two getters for the member `user_id`'
neg neg_no_member.qry   'which a `map` line names'
[ $nbad = 0 ] || dtest_die "$nbad case(s) the compiler must refuse"

dtest_sources \
    @here/qry_entities_dtest.cpp \
    @gen/qry_entities.qry.cpp \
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
dtest_run @root
