#!/usr/bin/env bash
# Hand-written port of tests/text-layout/bidi-dtest.ps1 (tools/linux/ps1sh.py cannot follow its `$env:` assignment
# and cl.exe/vcvars script and exits 2, so regen-dtest-ports.sh leaves this file alone).
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../tools/linux/dtest-lib.sh"
dtest_begin bidi-dtest bidi-dtest material
dtest_sources \
    @here/bidi_dtest.cpp \
    @root/dil/render/dil_bidi.cpp \
    @root/dil/runtime/dil_log.cpp \
    @root/dil/test/dil_test.cpp \
    @root/dil/test/dil_test_main.cpp \
    --
dtest_flags -I@root
# BidiCharacterTest.txt, from $DIL_UCD_DIR or the gitignored tests/text-layout/ucd (unicode.org/Public/UCD/latest/ucd/)
# (the run says so when the file is missing).
ucd="${DIL_UCD_DIR:-$DTEST_HERE/ucd}"
export DIL_UCD_DIR="$ucd"
if [ ! -f "$ucd/BidiCharacterTest.txt" ]; then
    mkdir -p "$ucd"
    curl -fsS --max-time 120 -o "$ucd/BidiCharacterTest.txt.part" \
        https://www.unicode.org/Public/18.0.0/ucd/BidiCharacterTest.txt &&
        mv "$ucd/BidiCharacterTest.txt.part" "$ucd/BidiCharacterTest.txt" || dtest_die "could not fetch BidiCharacterTest.txt"
fi
dtest_build
dtest_run
