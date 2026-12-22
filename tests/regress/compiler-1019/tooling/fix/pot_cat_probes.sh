#!/usr/bin/env bash
# pot_cat_probes.sh -- dilc review 2026-10-19, tooling area:
#   --extract-strings: which dTr() positions reach the .pot (pot_strings.dil),
#     a shared import across two inputs (pot_shared_*.dil), --routes threading
#     (pot_nav.dil + pot_routes.nav), escaping and duplicate merging;
#   --compile-catalog: fuzzy/obsolete/previous entries, entries without blank
#     lines, C escapes, duplicate msgids, nplurals=3 non-Slavic, nplurals=6,
#     missing plural forms.
# Outputs under build/compiler-1019/tooling/potcat/.
set -u
ROOT=.
DILC="${DILC:-$ROOT/build/fix1019-tooling/dilc.exe}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
CASES="$HERE/cases"
OUT="$ROOT/build/fix1019-tooling/probes/potcat"
mkdir -p "$OUT"
CTL=(--controls "$ROOT/dil/controls" --style material)

echo "== 1. pot_strings.dil: which positions are extracted"
"$DILC" --check "$CASES/pot_strings.dil" "${CTL[@]}" --accessibility 2>&1 | head -5; echo "check rc=${PIPESTATUS[0]}"
"$DILC" --extract-strings "$OUT/strings.pot" "$CASES/pot_strings.dil" "${CTL[@]}" 2>"$OUT/strings.err"; echo "extract rc=$?"
cat "$OUT/strings.err"
for s in GlobalStr RootProp ListA ListB InFunction ChildProp Wide Narrow A11yName "Plural %n item(s)" "Tab" Dup TipText RepeatLitA RepeatLitB InComponent InHandler InState; do
  if grep -q -- "$s" "$OUT/strings.pot"; then echo "  extracted: $s"; else echo "  MISSING:   $s"; fi
done
echo "-- Dup entries (expect one plain + one with msgctxt ctx):"; grep -n -B3 'msgid "Dup"' "$OUT/strings.pot"
echo "-- escaping of tab/quote/backslash:"; grep -n 'Tab' "$OUT/strings.pot" | cat -A | head -3
echo "-- plural entry:"; grep -n -A4 'Plural' "$OUT/strings.pot"

echo
echo "== 2. shared import across two inputs"
"$DILC" --extract-strings "$OUT/shared.pot" "$CASES/pot_shared_a.dil" "$CASES/pot_shared_b.dil" "${CTL[@]}" 2>&1; echo "rc=$?"
grep -n "msgid\|#:" "$OUT/shared.pot" | grep -v 'msgid ""'
echo "-- reversed order:"
"$DILC" --extract-strings "$OUT/shared2.pot" "$CASES/pot_shared_b.dil" "$CASES/pot_shared_a.dil" "${CTL[@]}" 2>&1; echo "rc=$?"
grep -n "msgid\|#:" "$OUT/shared2.pot" | grep -v 'msgid ""'
echo "-- the shared file itself as an input too (3 inputs):"
"$DILC" --extract-strings "$OUT/shared3.pot" "$CASES/pot_shared_a.dil" "$CASES/pot_lib/shared.dil" "$CASES/pot_shared_b.dil" "${CTL[@]}" 2>&1; echo "rc=$?"
grep -n "msgid\|#:" "$OUT/shared3.pot" | grep -v 'msgid ""'

echo
echo "== 3. --routes threading"
"$DILC" --check "$CASES/pot_nav.dil" --routes "$CASES/pot_routes.nav" "${CTL[@]}" 2>&1 | head -5; echo "check rc=${PIPESTATUS[0]}"
"$DILC" --extract-strings "$OUT/nav.pot" "$CASES/pot_nav.dil" --routes "$CASES/pot_routes.nav" "${CTL[@]}" 2>&1 | head -5; echo "extract(with routes) rc=${PIPESTATUS[0]}"
grep -n "msgid" "$OUT/nav.pot" | grep -v 'msgid ""'
"$DILC" --extract-strings "$OUT/nav2.pot" "$CASES/pot_nav.dil" "${CTL[@]}" 2>&1 | head -5; echo "extract(no routes) rc=${PIPESTATUS[0]}"
echo "-- two inputs, both with --routes (the .nav global loaded twice?):"
"$DILC" --extract-strings "$OUT/nav3.pot" "$CASES/pot_nav.dil" "$CASES/pot_page.dil" --routes "$CASES/pot_routes.nav" "${CTL[@]}" 2>&1 | head -5; echo "rc=${PIPESTATUS[0]}"
grep -n "msgid" "$OUT/nav3.pot" | grep -v 'msgid ""'

echo
echo "== 4. --compile-catalog"
for po in cat_fuzzy cat_noblank cat_escapes cat_cs cat_ar cat_pluralmissing; do
  echo "-- $po.po"
  "$DILC" --compile-catalog "$CASES/$po.po" -o "$OUT" 2>&1; echo "rc=$?"
  grep -n "kEntries\[\] = {" -A12 "$OUT/$po.catalog.cpp" | grep -v "^--" | sed -n '2,13p' | cat -A | sed 's/\$$//' | head -12
  grep -n "PluralRule::" "$OUT/$po.catalog.cpp"
  grep -n "kPlural" "$OUT/$po.catalog.cpp" | head -3
done

echo
echo "== 5. .pot round trip: compile the extracted .pot as a catalog (all untranslated)"
cp "$OUT/strings.pot" "$OUT/xx.po"
"$DILC" --compile-catalog "$OUT/xx.po" -o "$OUT" 2>&1; echo "rc=$?"
