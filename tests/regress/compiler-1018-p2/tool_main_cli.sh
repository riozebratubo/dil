#!/usr/bin/env bash
# tool_main_cli.sh -- pass 2 driver (dil_main.cpp) probes: extension casing,
# multi-input lint quoting on Windows (spaces, unicode, %VAR% names), exit
# codes, --overlay failure, --format flag combos.
set -u
DILC="${DILC:-build/dilc/bin/dilc.exe}"
HERE="$(cd "$(dirname "$0")" && pwd)"
CASES="$HERE/cases"
OUT="$HERE/out-tool"
mkdir -p "$CASES" "$OUT"
pass=0; fail=0
check() { # name expected actual
  if [ "$2" = "$3" ]; then pass=$((pass+1)); echo "PASS $1"; else fail=$((fail+1)); echo "FAIL $1 -- expected [$2] got [$3]"; fi
}

# ---- 1. extension casing: .REQ treated as which front end? -----------------
printf 'Api {\n    id: api\n    base: "https://example.com"\n    Get fetch { url: "/x" }\n}\n' > "$CASES/upper_req.req"
cp "$CASES/upper_req.req" "$CASES/UPPER.REQ"
lc_out=$(timeout 20 "$DILC" --check "$CASES/upper_req.req" 2>&1); lc_rc=$?
uc_out=$(timeout 20 "$DILC" --check "$CASES/UPPER.REQ" 2>&1); uc_rc=$?
echo "lowercase .req: rc=$lc_rc"; echo "$lc_out" | head -3
echo "UPPERCASE .REQ: rc=$uc_rc"; echo "$uc_out" | head -3
check "extension casing: .REQ checks like .req (same exit)" "$lc_rc" "$uc_rc"

# ---- 2. multi-input --lint on Windows: spaces and unicode in names ---------
# (fix round 2026-10-19: the name was written with literal \xc3\xa9 bytes-as-
# text, which Windows cannot even create; $(printf) writes the real bytes, as
# tool_main_cli2.sh already did.)
U="$CASES/$(printf 'h\303\251llo.dil')"
printf 'SpacedOne : Item {\n    property int a: 1\n    Text { text: "{a}" }\n}\n' > "$CASES/with space.dil"
printf 'UnicodeOne : Item {\n    property int b: 2\n    Text { text: "{b}" }\n}\n' > "$U"
out=$(timeout 40 "$DILC" --lint --check "$CASES/with space.dil" "$U" 2>&1); rc=$?
echo "--- multi lint (space + unicode): rc=$rc"; echo "$out" | head -5
check "multi-input lint, clean files exit 0" "0" "$rc"

# one broken file among them: worst exit wins
printf 'BrokenTwo : Item {\n    property int c: nosuch\n}\n' > "$CASES/broken two.dil"
out=$(timeout 40 "$DILC" --lint --check "$CASES/with space.dil" "$CASES/broken two.dil" 2>&1); rc=$?
echo "--- multi lint with one broken: rc=$rc"; echo "$out" | head -5
check "multi-input lint, one broken file exits 1" "1" "$rc"
echo "$out" | grep -q "nosuch" && check "broken file's error is printed" "y" "y" || check "broken file's error is printed" "y" "n"

# ---- 3. %VAR% in a file name through the cmd.exe re-exec -------------------
printf 'PercentOne : Item {\n    property int d: 4\n    Text { text: "{d}" }\n}\n' > "$CASES/x%TEMP%y.dil"
single_rc=0
timeout 20 "$DILC" --lint --check "$CASES/x%TEMP%y.dil" >/dev/null 2>&1 || single_rc=$?
out=$(timeout 40 "$DILC" --lint --check "$CASES/x%TEMP%y.dil" "$CASES/with space.dil" 2>&1); multi_rc=$?
echo "--- %TEMP% name: single rc=$single_rc, multi rc=$multi_rc"; echo "$out" | head -4
check "%VAR% file name: multi-input lint matches single-input exit" "$single_rc" "$multi_rc"

# ---- 4. --overlay with a missing copy file ---------------------------------
out=$(timeout 20 "$DILC" --check "$CASES/with space.dil" --overlay "$CASES/with space.dil" "$CASES/does_not_exist.txt" 2>&1); rc=$?
check "--overlay with missing copy exits 2" "2" "$rc"

# ---- 5. --format flag combos and exit codes --------------------------------
printf 'FmtCli : Item {\nproperty int a:1\n}\n' > "$CASES/fmt_cli.dil"
timeout 20 "$DILC" --format --check "$CASES/fmt_cli.dil" >/dev/null 2>&1; rc=$?
check "--format --check on unformatted file exits 1" "1" "$rc"
timeout 20 "$DILC" --format --write "$CASES/fmt_cli.dil" >/dev/null 2>&1; rc=$?
check "--format --write exits 0" "0" "$rc"
timeout 20 "$DILC" --format --check "$CASES/fmt_cli.dil" >/dev/null 2>&1; rc=$?
check "--format --check after write exits 0" "0" "$rc"
ls "$CASES"/fmt_cli.dil.dilformat-tmp >/dev/null 2>&1 && check "no temp file left" "none" "left" || check "no temp file left" "none" "none"

# mixed EOL refusal: exit 2, file untouched, no temp left
printf 'MixedCli : Item {\r\nproperty int a:1\n}\r\n' > "$CASES/fmt_cli_mixed.dil"
cp "$CASES/fmt_cli_mixed.dil" "$OUT/fmt_cli_mixed.before"
timeout 20 "$DILC" --format --write "$CASES/fmt_cli_mixed.dil" >/dev/null 2>&1; rc=$?
check "--format --write mixed EOL exits 2" "2" "$rc"
cmp -s "$CASES/fmt_cli_mixed.dil" "$OUT/fmt_cli_mixed.before" && check "mixed EOL file untouched" "same" "same" || check "mixed EOL file untouched" "same" "different"
ls "$CASES"/fmt_cli_mixed.dil.dilformat-tmp >/dev/null 2>&1 && check "no temp left on refusal" "none" "left" || check "no temp left on refusal" "none" "none"

# ---- 6. stdin --format with --path / --kind ---------------------------------
echo 'Api {
id: x
}' | timeout 20 "$DILC" --format --kind req > "$OUT/stdin_req.out" 2>"$OUT/stdin_req.err"; rc=$?
check "stdin --format --kind req exits 0" "0" "$rc"
grep -q '    id: x' "$OUT/stdin_req.out" && check "stdin req formatted" "y" "y" || check "stdin req formatted" "y" "n"

# refusal on stdin: mixed EOLs -> exit 2 and input echoed unchanged
printf 'A : Item {\r\nproperty int a:1\n}\r\n' | timeout 20 "$DILC" --format > "$OUT/stdin_mixed.out" 2>"$OUT/stdin_mixed.err"; rc=$?
check "stdin --format mixed EOL exits 2" "2" "$rc"
printf 'A : Item {\r\nproperty int a:1\n}\r\n' | cmp -s - "$OUT/stdin_mixed.out" && check "stdin mixed echoed unchanged" "same" "same" || check "stdin mixed echoed unchanged" "same" "different"

# ---- 7. unknown option and a file that starts with '-' ---------------------
timeout 20 "$DILC" --check --no-such-flag "$CASES/fmt_cli.dil" >/dev/null 2>&1; rc=$?
check "unknown option exits 2" "2" "$rc"
printf 'Dash : Item {\n    Text { text: "d" }\n}\n' > "$CASES/-dash.dil"
timeout 20 "$DILC" --check "$CASES/-dash.dil" >/dev/null 2>&1; rc=$?
check "path with leading dash via absolute path works (0)" "0" "$rc"

# ---- 8. --check .qry --with itself (self-exclusion) --------------------------
# (fix round 2026-10-19: the block was written `Database M {`, which the .qry
# front end refuses -- the id goes inside -- so the probe measured a parse
# error, not the self-exclusion; tool_main_cli2.sh case 3 had the valid form.)
printf 'Database {\n    id: m\n    Migration {\n        version: 1\n        sql: "CREATE TABLE t(a INTEGER)"\n    }\n}\n' > "$CASES/selfwith.qry"
timeout 20 "$DILC" --check "$CASES/selfwith.qry" --with "$CASES/selfwith.qry" >/dev/null 2>&1; rc=$?
check "--with self is skipped (exit 0)" "0" "$rc"

echo
echo "$pass pass, $fail fail"
exit $([ $fail -eq 0 ] && echo 0 || echo 1)
