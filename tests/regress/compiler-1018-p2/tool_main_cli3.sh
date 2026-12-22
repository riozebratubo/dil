#!/usr/bin/env bash
# tool_main_cli3.sh -- pass 2 FIX-ROUND driver probes (2026-10-19):
#   M20 extension dispatch ignores case (.REQ/.QRY/.NAV)
#   M32 %VAR% file names survive the Windows multi-input --lint re-exec
#       (CreateProcessW, no cmd.exe) -- fixture under build\p2fix-tool\
#   L   -h/--help prints usage on stdout and exits 0; unknown options keep
#       stderr + exit 2
#   L   --format --write --check writes NOTHING and exits 1 (hash-checked)
# Point DILC at the build under test (default: build\dilc\bin).
set -u
DILC="${DILC:-build/dilc/bin/dilc.exe}"
HERE="$(cd "$(dirname "$0")" && pwd)"
CASES="$HERE/cases"
OUT="$HERE/out-tool"
PROBE=build/p2fix-tool/lintprobe
mkdir -p "$CASES" "$OUT" "$PROBE"
pass=0; fail=0
check() {
  if [ "$2" = "$3" ]; then pass=$((pass+1)); echo "PASS $1"; else fail=$((fail+1)); echo "FAIL $1 -- expected [$2] got [$3]"; fi
}

# ---- 1. extension casing on all three front ends -----------------------------
# (VALID2.REQ vs valid_req.req is tool_main_cli2.sh case 1.)
printf 'Database {\n    id: m\n    Migration {\n        version: 1\n        sql: "CREATE TABLE t(a INTEGER)"\n    }\n}\n' > "$CASES/casing.qry"
cp "$CASES/casing.qry" "$CASES/CASING2.QRY"
timeout 20 "$DILC" --check "$CASES/casing.qry" >/dev/null 2>&1; lc=$?
timeout 20 "$DILC" --check "$CASES/CASING2.QRY" >/dev/null 2>&1; uc=$?
check ".QRY (uppercase) goes through the .qry front end" "$lc" "$uc"
printf 'routes NavC\nroute home() -> HomePage\n' > "$CASES/casing.nav"
cp "$CASES/casing.nav" "$CASES/CASING3.NAV"
timeout 20 "$DILC" --check "$CASES/casing.nav" >/dev/null 2>&1; lc=$?
timeout 20 "$DILC" --check "$CASES/CASING3.NAV" >/dev/null 2>&1; uc=$?
check ".NAV (uppercase) goes through the .nav front end" "$lc" "$uc"

# ---- 2. %VAR% name through the re-exec, fixture under build\p2fix-tool ------
printf 'PercentOne : Item {\n    property int d: 4\n    Text { text: "{d}" }\n}\n' > "$PROBE/x%TEMP%y.dil"
printf 'SpacedOne : Item {\n    property int a: 1\n    Text { text: "{a}" }\n}\n' > "$PROBE/with space.dil"
timeout 20 "$DILC" --lint --check "$PROBE/x%TEMP%y.dil" >/dev/null 2>&1; single=$?
out=$(timeout 40 "$DILC" --lint --check "$PROBE/x%TEMP%y.dil" "$PROBE/with space.dil" 2>&1); multi=$?
echo "$out" | head -2
check "%TEMP% name: multi-input lint matches single-input exit" "$single" "$multi"
echo "$out" | grep -q "cannot read" && check "%TEMP% name: no mangled path re-read" none mangled \
  || check "%TEMP% name: no mangled path re-read" none none
# worst exit still wins, and the child's output still reaches the pipe
printf 'BrokenTwo : Item {\n    property int c: nosuch\n}\n' > "$PROBE/broken two.dil"
out=$(timeout 40 "$DILC" --lint --check "$PROBE/with space.dil" "$PROBE/broken two.dil" 2>&1); rc=$?
check "re-exec: worst exit wins (broken file -> 1)" "1" "$rc"
echo "$out" | grep -q nosuch && check "re-exec: child output captured through the pipe" y y \
  || check "re-exec: child output captured through the pipe" y n

# ---- 3. -h / --help ----------------------------------------------------------
timeout 20 "$DILC" -h > "$OUT/help.out" 2> "$OUT/help.err"; rc=$?
check "-h exits 0" "0" "$rc"
grep -q "usage: dilc" "$OUT/help.out" && check "-h prints usage on STDOUT" y y || check "-h prints usage on STDOUT" y n
[ -s "$OUT/help.err" ] && check "-h writes nothing to stderr" empty nonempty || check "-h writes nothing to stderr" empty empty
timeout 20 "$DILC" --help >/dev/null 2>&1; rc=$?
check "--help exits 0" "0" "$rc"
timeout 20 "$DILC" --no-such-flag x.dil > "$OUT/unk.out" 2> "$OUT/unk.err"; rc=$?
check "unknown option still exits 2" "2" "$rc"
[ -s "$OUT/unk.out" ] && check "unknown option keeps usage on stderr" empty nonempty || check "unknown option keeps usage on stderr" empty empty

# ---- 4. --format --write --check: nothing written, exit says "would change" --
printf 'FmtWC : Item {\nproperty int a:1\n}\n' > "$OUT/fmt_wc.dil"
h0=$(sha256sum "$OUT/fmt_wc.dil" | cut -d' ' -f1)
timeout 20 "$DILC" --format --write --check "$OUT/fmt_wc.dil" > "$OUT/fmt_wc.msg" 2>&1; rc=$?
h1=$(sha256sum "$OUT/fmt_wc.dil" | cut -d' ' -f1)
check "--format --write --check exits 1 on an unformatted file" "1" "$rc"
check "--format --write --check leaves the file untouched (hash)" "$h0" "$h1"
grep -q "would be reformatted" "$OUT/fmt_wc.msg" && check "...and says it would reformat" y y \
  || check "...and says it would reformat" y n
timeout 20 "$DILC" --format --write "$OUT/fmt_wc.dil" >/dev/null 2>&1; rc=$?
h2=$(sha256sum "$OUT/fmt_wc.dil" | cut -d' ' -f1)
check "--format --write alone still writes (exit 0)" "0" "$rc"
[ "$h1" = "$h2" ] && check "--format --write alone changed the file" changed same \
  || check "--format --write alone changed the file" changed changed
timeout 20 "$DILC" --format --write --check "$OUT/fmt_wc.dil" >/dev/null 2>&1; rc=$?
check "--format --write --check exits 0 once formatted" "0" "$rc"

echo
echo "$pass pass, $fail fail"
exit $([ $fail -eq 0 ] && echo 0 || echo 1)
