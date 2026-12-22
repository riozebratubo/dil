#!/usr/bin/env bash
# Hand-written port of tests/text-layout/linebreak-dtest.ps1 (tools/linux/ps1sh.py cannot follow its `$env:` assignment
# and exits 2, so regen-dtest-ports.sh leaves this file alone).
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
dtest_begin linebreak-dtest linebreak-dtest material
dtest_sources \
    @here/linebreak_dtest.cpp \
    @root/dil/runtime/dil_log.cpp \
    @root/dil/test/dil_test.cpp \
    @root/dil/test/dil_test_main.cpp \
    --
dtest_flags -I@root
# LineBreakTest.txt, gitignored, beside the other string tests' data.
ucd="$DTEST_ROOT/tests/text-strings/ucd"
export DIL_LINEBREAK_TEST="${DIL_LINEBREAK_TEST:-$ucd/LineBreakTest.txt}"
if [ ! -f "$DIL_LINEBREAK_TEST" ]; then
    mkdir -p "$ucd"
    curl -fsS --max-time 120 -o "$ucd/LineBreakTest.txt.part" \
        https://www.unicode.org/Public/18.0.0/ucd/auxiliary/LineBreakTest.txt &&
        mv "$ucd/LineBreakTest.txt.part" "$ucd/LineBreakTest.txt" || dtest_die "could not fetch LineBreakTest.txt"
fi
dtest_build
dtest_run
