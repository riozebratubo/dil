#!/usr/bin/env bash
# cli_probes.sh -- dilc review 2026-10-19, tooling area: driver (dil_main.cpp)
# flag interactions and exit codes not covered by pass 1/2 (tool_main_cli*.sh):
# -o to a nested missing dir, --module duplicates, unknown --style/--controls,
# directory input, --with duplicates, value() at argv end, same input twice,
# two inputs with one stem under --lint -o, --check with --emit-to, warnings-only
# exit, errors in an imported file, output write failure / partial outputs,
# write_if_changed timestamps, --overlay relative path, --registry + --check,
# --extract-strings + -o, --format on the other front ends, --lint on .qry.
# Outputs under build/compiler-1019/tooling/cli/.
set -u
ROOT=.
DILC="${DILC:-$ROOT/build/fix1019-tooling/dilc.exe}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
CASES="$HERE/cases"
OUT="$ROOT/build/fix1019-tooling/probes/cli"
rm -rf "$OUT"; mkdir -p "$OUT"
CTL=(--controls "$ROOT/dil/controls" --style material)
run() { echo "\$ dilc ${*}"; "$DILC" "$@" 2>&1 | sed 's/^/    /' | head -8; echo "    rc=${PIPESTATUS[0]}"; }

echo "== 1. -o to a nested directory that does not exist"
run "$CASES/cli_ok.dil" -o "$OUT/deep/er/dir" "${CTL[@]}"
ls "$OUT/deep/er/dir" 2>&1 | sed 's/^/    /'

echo "== 2. --module given twice"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --module audio --module audio
echo "== 2b. --module that does not exist"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --module nosuchmodule

echo "== 3. unknown --style / --controls"
run "$CASES/cli_ok.dil" --check --controls "$ROOT/dil/controls" --style nosuchstyle
run "$CASES/cli_ok.dil" --check --controls "$OUT/nosuchcontrols" --style material

echo "== 4. input is a directory"
run "$CASES" --check "${CTL[@]}"
run "$CASES/one" -o "$OUT/dirin" "${CTL[@]}"

echo "== 5. value() at argv end"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" -o
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --overlay "$CASES/cli_ok.dil"
run --format --path
run --lsp --controls

echo "== 6. same input twice"
run "$CASES/cli_ok.dil" "$CASES/cli_ok.dil" --check "${CTL[@]}"
run --lint "$CASES/cli_ok.dil" "$CASES/cli_ok.dil" "${CTL[@]}"

echo "== 7. two inputs with one stem under --lint -o (second silently overwrites the first?)"
run --lint "$CASES/one/app.dil" "$CASES/two/app.dil" -o "$OUT/stem" "${CTL[@]}"
grep -l "AppOne\|AppTwo" "$OUT/stem"/app.dil.h | sed 's/^/    /'; grep -o "class App[A-Za-z]*" "$OUT/stem/app.dil.h" | head -2 | sed 's/^/    /'

echo "== 8. --check with --emit-to / -o: nothing written, exit 0"
run "$CASES/cli_ok.dil" --check -o "$OUT/chk" --emit-to "$OUT/chk-emit" "${CTL[@]}"
ls "$OUT/chk" "$OUT/chk-emit" 2>&1 | sed 's/^/    /'

echo "== 9. warnings-only run: exit 0, outputs written"
run "$CASES/cli_warn.dil" -o "$OUT/warn" "${CTL[@]}"
ls "$OUT/warn" | sed 's/^/    /'

echo "== 10. error inside an imported file: exit 1, which file named"
run "$CASES/cli_imp_bad.dil" -o "$OUT/impbad" "${CTL[@]}"
ls "$OUT/impbad" 2>&1 | sed 's/^/    /'

echo "== 11. output write failure: the .dil.cpp path is a directory; is the .dil.h left updated?"
mkdir -p "$OUT/wfail/cli_ok.dil.cpp"
run "$CASES/cli_ok.dil" -o "$OUT/wfail" "${CTL[@]}"
ls -la "$OUT/wfail" | sed 's/^/    /'
echo "== 11b. .dil.assets path is a directory"
mkdir -p "$OUT/wfail2/cli_ok.dil.assets"
run "$CASES/cli_ok.dil" -o "$OUT/wfail2" "${CTL[@]}"
ls "$OUT/wfail2" | sed 's/^/    /'

echo "== 12. write_if_changed: a second identical run leaves mtimes alone"
run "$CASES/cli_ok.dil" -o "$OUT/mt" "${CTL[@]}"
stat -c '%Y %n' "$OUT/mt"/* | sed 's/^/    /'
sleep 1.1
run "$CASES/cli_ok.dil" -o "$OUT/mt" "${CTL[@]}"
stat -c '%Y %n' "$OUT/mt"/* | sed 's/^/    /'
echo "    (the two stat blocks above should be identical)"
echo "== 12b. failing compile leaves the previous outputs in place (stale, but the build fails)"
cp "$CASES/cli_ok.dil" "$OUT/mt_src.dil"; run "$OUT/mt_src.dil" -o "$OUT/mt2" "${CTL[@]}"
printf 'CliOk : Item {\n    property int a: nosuch\n}\n' > "$OUT/mt_src.dil"
run "$OUT/mt_src.dil" -o "$OUT/mt2" "${CTL[@]}"
ls "$OUT/mt2" | sed 's/^/    /'

echo "== 13. --overlay with a relative path for <file> while the input is absolute"
cp "$CASES/cli_ok.dil" "$OUT/ov_edit.dil"
printf 'CliOk : Item {\n    property int a: nosuch\n}\n' > "$OUT/ov_buffer.txt"
( cd "$OUT" && run "$OUT/ov_edit.dil" --check "${CTL[@]}" --overlay ov_edit.dil ov_buffer.txt )
( cd "$OUT" && run ov_edit.dil --check "${CTL[@]}" --overlay "$OUT/ov_edit.dil" ov_buffer.txt )
( cd "$OUT" && run ./ov_edit.dil --check "${CTL[@]}" --overlay "OV_EDIT.DIL" ov_buffer.txt )

echo "== 14. --registry with --check (writes anyway?)"
run --registry "$OUT/reg.cpp" "$CASES/cli_ok.dil" --check
ls "$OUT/reg.cpp" 2>&1 | sed 's/^/    /'
echo "== 14b. --registry over a .req input"
run --registry "$OUT/reg2.cpp" "$CASES/cli_ok.dil" "$ROOT/tests/tooling-format-lint/format-cases/blocks.in.req"

echo "== 15. --extract-strings with -o / with a .qry input / with --check"
run --extract-strings "$OUT/x.pot" "$CASES/cli_ok.dil" -o "$OUT/xs" "${CTL[@]}"
run --extract-strings "$OUT/x2.pot" "$CASES/cli_ok.dil" "$ROOT/tests/tooling-format-lint/format-cases/query.in.qry" "${CTL[@]}"
run --extract-strings "$OUT/x3.pot" "$CASES/cli_ok.dil" --check "${CTL[@]}"
ls "$OUT/x3.pot" 2>&1 | sed 's/^/    /'

echo "== 16. --format on .qry/.req/.nav and an unknown extension"
cp "$ROOT/tests/tooling-format-lint/format-cases/query.in.qry" "$OUT/f.qry"; run --format --check "$OUT/f.qry"
cp "$ROOT/tests/tooling-format-lint/format-cases/blocks.in.req" "$OUT/f.req"; run --format --check "$OUT/f.req"
cp "$ROOT/tests/tooling-format-lint/format-cases/routes.in.nav" "$OUT/f.nav"; run --format --check "$OUT/f.nav"
cp "$CASES/cli_ok.dil" "$OUT/f.txt"; run --format --check "$OUT/f.txt"
cp "$OUT/f.qry" "$OUT/f2.txt"; run --format "$OUT/f2.txt"
echo "== 16b. --format with a directory / missing file / unknown flag"
run --format --check "$CASES/one"
run --format --check "$OUT/does_not_exist.dil"
run --format --bogus "$OUT/f.qry"

echo "== 17. --lint on a .qry / .req / .nav single input and in a multi-input list"
run --lint "$OUT/f.qry"
run --lint "$CASES/cli_ok.dil" "$OUT/f.req" "${CTL[@]}"

echo "== 18. --with duplicates and --with a missing file"
run "$OUT/f.qry" --check --with "$OUT/f.qry" --with "$OUT/f.qry"
run "$OUT/f.qry" --check --with "$OUT/nosuch.qry"

echo "== 19. unknown flags, lone dash, empty argument, --version with extra args"
run "$CASES/cli_ok.dil" --check --nosuch
run "$CASES/cli_ok.dil" --check -
run "$CASES/cli_ok.dil" --check "" "${CTL[@]}"
run --version --check
run --lint-rules extra

echo "== 20. --max-layout-passes edges"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --max-layout-passes 0
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --max-layout-passes 64
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --max-layout-passes " 3"

echo "== 21. --image-formats / --links odd lists"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --image-formats ",,webp,,bogus,"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --image-formats ""

echo "== 22. --sqlite on a .dil (accepted silently?)"
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --sqlite android
run "$CASES/cli_ok.dil" --check "${CTL[@]}" --sqlite nope

echo "== 23. --compile-icons / --compile-catalog argument shapes"
run --compile-catalog -o "$OUT/cc"
run --compile-catalog "$CASES/cat_fuzzy.po" "$CASES/cat_cs.po" -o "$OUT/cc"
run --compile-catalog "$CASES/cli_ok.dil" -o "$OUT/cc"
ls "$OUT/cc" 2>&1 | sed 's/^/    /'
run --compile-icons "$CASES/cli_ok.dil" -o "$OUT/ci"
printf 'icons/a.svg\t%s\n' "$CASES/cli_ok.dil" > "$OUT/bad.icons"; run --compile-icons "$OUT/bad.icons" -o "$OUT/ci"

echo "== 24. --debug-lines: #line names, no stray \\x01, dilmap written"
run "$CASES/cli_ok.dil" -o "$OUT/dbg" "${CTL[@]}" --debug-lines
ls "$OUT/dbg" | sed 's/^/    /'
grep -c $'\x01' "$OUT/dbg/cli_ok.dil.cpp" | sed 's/^/    x01 count: /'
grep -n "^#line" "$OUT/dbg/cli_ok.dil.cpp" | head -4 | sed 's/^/    /'

echo "== 25. --dump-req / --dump-qry on the wrong kind"
run --dump-req "$CASES/cli_ok.dil"
run --dump-qry "$OUT/f.req"
run --dump-qry "$OUT/f.qry" -o "$OUT/dq"
ls "$OUT/dq" 2>&1 | sed 's/^/    /'
