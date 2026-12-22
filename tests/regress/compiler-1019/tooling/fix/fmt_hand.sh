#!/usr/bin/env bash
# fmt_hand.sh -- dilc review 2026-10-19, tooling area: the hand-made formatter
# probes in fmt/ (adjacency-sensitive constructs the token round-trip guard
# cannot see). Each file is compiled as written, formatted into a copy,
# compiled again, and the generated .h/.cpp compared after the paths are
# normalised; the textual diff of the formatting is printed too.
# Outputs under build/compiler-1019/tooling/fmt/hand/.
set -u
ROOT=.
DILC="${DILC:-$ROOT/build/fix1019-tooling/dilc.exe}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/fix1019-tooling/probes/fmt/hand"
rm -rf "$OUT"; mkdir -p "$OUT/src" "$OUT/orig" "$OUT/fmt"
CTL=(--controls "$ROOT/dil/controls" --style material)
for f in "$HERE"/fmt/*.dil; do
  b=$(basename "$f" .dil)
  echo "=============== $b"
  cp "$f" "$OUT/src/$b.dil"
  "$DILC" --format --write "$OUT/src/$b.dil" 2>&1 | sed 's/^/  format: /'
  diff -u "$f" "$OUT/src/$b.dil" | tail -n +3 | sed 's/^/  /'
  "$DILC" "$f" -o "$OUT/orig" "${CTL[@]}" >"$OUT/orig/$b.log" 2>&1; r1=$?
  "$DILC" "$OUT/src/$b.dil" -o "$OUT/fmt" "${CTL[@]}" >"$OUT/fmt/$b.log" 2>&1; r2=$?
  echo "  compile: original rc=$r1, formatted rc=$r2"
  if [ $r1 -ne 0 ]; then head -5 "$OUT/orig/$b.log" | sed 's/^/    orig: /'; fi
  if [ $r2 -ne 0 ]; then head -5 "$OUT/fmt/$b.log" | sed 's/^/    fmt:  /'; fi
  if [ $r1 -eq 0 ] && [ $r2 -eq 0 ]; then
    for ext in dil.h dil.cpp; do
      sed -e "s|$HERE/fmt|<SRC>|g; s|$OUT/src|<SRC>|g; s|tests/regress/compiler-1019/tooling/fmt|<SRC>|g; s|build/compiler-1019/tooling/fmt/hand/src|<SRC>|g; s|/orig/|/X/|g; s|/fmt/|/X/|g" "$OUT/orig/$b.$ext" > "$OUT/orig/$b.$ext.norm"
      sed -e "s|$HERE/fmt|<SRC>|g; s|$OUT/src|<SRC>|g; s|tests/regress/compiler-1019/tooling/fmt|<SRC>|g; s|build/compiler-1019/tooling/fmt/hand/src|<SRC>|g; s|/orig/|/X/|g; s|/fmt/|/X/|g" "$OUT/fmt/$b.$ext" > "$OUT/fmt/$b.$ext.norm"
      if cmp -s "$OUT/orig/$b.$ext.norm" "$OUT/fmt/$b.$ext.norm"; then echo "  $ext: identical"; else echo "  $ext: DIFFERS"; diff "$OUT/orig/$b.$ext.norm" "$OUT/fmt/$b.$ext.norm" | head -10 | sed 's/^/    /'; fi
    done
  fi
done
