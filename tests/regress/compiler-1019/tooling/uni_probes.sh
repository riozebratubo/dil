#!/usr/bin/env bash
# uni_probes.sh -- dilc review 2026-10-19, tooling area: non-ASCII paths on
# Windows through each binary. build\dilc\bin\dilc.exe (CMake) embeds
# dil/compiler/dilc.manifest (UTF-8 active code page); build\dilc-host\dilc.exe
# (build.bat) does not, so its argv is in the system ANSI code page: a Latin-1
# name (cafe with an accent) survives, a CJK one does not. Each binary is run
# over both kinds of path for: compile -o, --check, --lint (single and the
# multi-input re-exec), --format --check/--write, --compile-icons with a
# manifest naming a non-ASCII SVG path, --extract-strings.
# Outputs under build/compiler-1019/tooling/uni/.
set -u
ROOT=.
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$ROOT/build/compiler-1019/tooling/uni"
rm -rf "$OUT"; mkdir -p "$OUT"
CTL=(--controls "$ROOT/dil/controls" --style material)
LAT="$OUT/$(printf 'caf\303\251')"             # café
CJK="$OUT/$(printf '\346\227\245\346\234\254')"  # 日本
mkdir -p "$LAT/out" "$CJK/out"
for d in "$LAT" "$CJK"; do
  printf 'UniOne : Item {\n    property int a: 1\n    Text { text: "{a}" }\n}\n' > "$d/one.dil"
  printf 'UniTwo : Item {\n    property int b: 2\n    Text { text: "{b}" }\n}\n' > "$d/two.dil"
  printf 'UniTr : Item {\n    Text { text: dTr("Hello") }\n}\n' > "$d/tr.dil"
  cp "$ROOT/samples/icons/icons/"*.svg "$d/" 2>/dev/null
  first_svg=$(ls "$d"/*.svg | head -1)
  printf 'icons/x.svg\t%s\n' "$first_svg" > "$d/icons.manifest"
done
echo "system ACP: $(cmd //c chcp 2>/dev/null | tr -d '\r')"

for exe in "$ROOT/build/dilc-host/dilc.exe" "$ROOT/build/dilc/bin/dilc.exe"; do
  echo
  echo "################ $exe (manifest strings: $(grep -c activeCodePage "$exe"))"
  for d in "$LAT" "$CJK"; do
    echo "---- dir: $d"
    r() { local what="$1"; shift; "$exe" "$@" >"$OUT/last.log" 2>&1; local rc=$?; echo "  $what: rc=$rc $(head -c 300 "$OUT/last.log" | tr '\n' '|')"; }
    r "compile -o"            "$d/one.dil" -o "$d/out" "${CTL[@]}"
    r "--check"               "$d/one.dil" --check "${CTL[@]}"
    r "--lint single"         --lint "$d/one.dil" "${CTL[@]}"
    r "--lint multi (re-exec)" --lint "$d/one.dil" "$d/two.dil" "${CTL[@]}"
    r "--format --check"      --format --check "$d/one.dil"
    cp "$d/one.dil" "$d/fmt.dil"; printf 'UniFmt : Item {\nproperty int a:1\n}\n' > "$d/fmt.dil"
    r "--format --write"      --format --write "$d/fmt.dil"
    echo "  fmt.dil after write: $(head -c 60 "$d/fmt.dil" | tr '\n' '|')"
    r "--compile-icons"       --compile-icons "$d/icons.manifest" -o "$d/out"
    r "--extract-strings"     --extract-strings "$d/out/tr.pot" "$d/tr.dil" "${CTL[@]}"
    r "--debug-lines"         "$d/one.dil" -o "$d/out" "${CTL[@]}" --debug-lines
    grep -m1 "^#line" "$d/out/one.dil.cpp" 2>/dev/null | sed 's/^/  first #line: /'
    ls "$d/out" 2>/dev/null | tr '\n' ' ' | sed 's/^/  out: /'; echo
    rm -rf "$d/out"; mkdir -p "$d/out"
  done
done
