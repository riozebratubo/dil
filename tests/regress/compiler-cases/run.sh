#!/bin/sh
# Runs every probe case of the 2026-09-25 dilc review against a built dilc and,
# where dilc succeeds, syntax-checks the C++ it wrote with the NDK's clang, the
# way tests/runtime-platform/cases.ps1 does. These are probes, not a pass/fail suite:
# read the output against README.md, which says what each one showed.
#
#   sh tests/regress/compiler-cases/run.sh [path/to/dilc.exe]
set -u
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
DILC=${1:-$ROOT/build/dilc/bin/dilc.exe}
OUT=$ROOT/build/dil-review-cc
CASES=$ROOT/tests/regress/compiler-cases
mkdir -p "$OUT"

SDK=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}}
NDK=$(ls -d "$SDK"/ndk/* 2>/dev/null | sort -V | tail -1)
CLANG="$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"

check() {
    [ -f "$1" ] || return 0
    "$CLANG" --target=aarch64-linux-android24 -fsyntax-only -std=c++17 \
        -fno-exceptions -fno-rtti -Wall -Wextra -I"$ROOT" -I"$OUT" "$1" 2>&1 |
        grep "error\|warning" | head -6
}

cd "$ROOT"
# Windows Python does not read Git Bash's /d/... paths: relative ones.
python tests/regress/compiler-cases/t35_image_collision/make_pngs.py >/dev/null
python -c "s='x'*20000; open('tests/regress/compiler-cases/t09_long_string.dil','w',newline='\n').write('// probe: a string literal longer than MSVC allows in one piece (16380)\nS : Item {\n    property string s: \"'+s+'\"\n    Text { text: \"'+s+'\" }\n}\n')"

for f in "$CASES"/t*.dil; do
    n=$(basename "$f" .dil)
    echo "=== $n"
    "$DILC" "$f" -o "$OUT" 2>&1 | head -8
    check "$OUT/$n.dil.cpp"
done

echo "=== t06 --extract-strings, two inputs sharing an import"
"$DILC" --extract-strings "$OUT/t06.pot" "$CASES/t06_extract/a.dil" "$CASES/t06_extract/b.dil" 2>&1 | head -4
echo "=== t36 --extract-strings, two inputs sharing a control"
"$DILC" --extract-strings "$OUT/t36.pot" "$CASES/t36_extract_controls/p.dil" "$CASES/t36_extract_controls/q.dil" 2>&1 | head -4
echo "=== t07 a base file's native block, prepended once per derived component"
"$DILC" "$CASES/t07_dupnative/derived.dil" -o "$OUT/t07" 2>&1 | head -4
grep -n "base_helper" "$OUT/t07/derived.dil.cpp"
echo "=== t35 two pictures whose paths sanitise to one blob name"
"$DILC" "$CASES/t35_image_collision/main.dil" -o "$OUT/t35" 2>&1 | head -4
grep -n "kImage_" "$OUT/t35/main.dil.cpp"
