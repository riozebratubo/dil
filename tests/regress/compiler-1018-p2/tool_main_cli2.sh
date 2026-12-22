#!/usr/bin/env bash
# tool_main_cli2.sh -- pass 2 driver probes, round 2: valid .req with an
# uppercase extension, unicode file names in the multi-input lint re-exec,
# .qry --with self-exclusion with a valid file.
set -u
DILC="${DILC:-build/dilc/bin/dilc.exe}"
HERE="$(cd "$(dirname "$0")" && pwd)"
CASES="$HERE/cases"
OUT="$HERE/out-tool"
mkdir -p "$CASES" "$OUT"
pass=0; fail=0
check() {
  if [ "$2" = "$3" ]; then pass=$((pass+1)); echo "PASS $1"; else fail=$((fail+1)); echo "FAIL $1 -- expected [$2] got [$3]"; fi
}

# ---- 1. a VALID .req, lowercase vs uppercase extension ----------------------
cat > "$CASES/valid_req.req" <<'REQEOF'
Ping {
    id: ping
    base "https://example.com/"
    url "x"
    result json value path "" into var
}
REQEOF
cp "$CASES/valid_req.req" "$CASES/VALID2.REQ"
lc_out=$(timeout 20 "$DILC" --check "$CASES/valid_req.req" 2>&1); lc_rc=$?
uc_out=$(timeout 20 "$DILC" --check "$CASES/VALID2.REQ" 2>&1); uc_rc=$?
echo "lowercase: rc=$lc_rc"; echo "$lc_out" | head -2
echo "UPPERCASE: rc=$uc_rc"; echo "$uc_out" | head -2
check ".REQ (uppercase) goes through the .req front end like .req" "$lc_rc" "$uc_rc"

# ---- 2. unicode name through the multi-input lint re-exec -------------------
U="$CASES/$(printf 'h\303\251llo caf\303\251.dil')"
printf 'UnicodeOne : Item {\n    property int b: 2\n    Text { text: "{b}" }\n}\n' > "$U"
timeout 20 "$DILC" --lint --check "$U" >/dev/null 2>&1; single_rc=$?
out=$(timeout 40 "$DILC" --lint --check "$U" "$CASES/with space.dil" 2>&1); multi_rc=$?
echo "--- unicode name: single rc=$single_rc multi rc=$multi_rc"; echo "$out" | head -4
check "unicode file name: single-input --lint --check works" "0" "$single_rc"
check "unicode file name: multi-input lint matches single" "$single_rc" "$multi_rc"

# ---- 3. valid .qry, --with self ---------------------------------------------
cat > "$CASES/selfwith2.qry" <<'QRYEOF'
Database {
    id: m
    Migration {
        version: 1
        sql: "CREATE TABLE t(a INTEGER)"
    }
}
QRYEOF
out=$(timeout 20 "$DILC" --check "$CASES/selfwith2.qry" 2>&1); rc=$?
echo "--- qry alone: rc=$rc"; echo "$out" | head -3
check "valid .qry checks clean" "0" "$rc"
out=$(timeout 20 "$DILC" --check "$CASES/selfwith2.qry" --with "$CASES/selfwith2.qry" 2>&1); rc2=$?
echo "--- qry --with self: rc=$rc2"; echo "$out" | head -3
check "--with self is skipped (same as alone)" "$rc" "$rc2"

echo
echo "$pass pass, $fail fail"
exit $([ $fail -eq 0 ] && echo 0 || echo 1)
