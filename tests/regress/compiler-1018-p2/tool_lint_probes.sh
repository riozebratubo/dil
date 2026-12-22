#!/usr/bin/env bash
# tool_lint_probes.sh -- pass 2 linter probes: disable-next-line across
# multi-line constructs, unknown-suppression placement, findings inherited from
# a base component (line numbers into the base / another file), CRLF files.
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

# ---- 1. disable-next-line, single-line construct (control) -------------------
cat > "$CASES/lint_next_single.dil" <<'EOF'
NextSingle : Item {
    id: root
    property int a: 1
    function go() {
        // dil-lint: disable-next-line constant-condition
        if (true) { root.a = 2 }
    }
    Text { text: "{root.a}" }
    Item { Component.onCompleted: { root.go() } }
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_next_single.dil" 2>&1)
echo "$out" | grep -q constant-condition && check "disable-next-line suppresses single-line if" none found || check "disable-next-line suppresses single-line if" none none

# ---- 2. disable-next-line, condition on the LINE AFTER the if ----------------
cat > "$CASES/lint_next_multi.dil" <<'EOF'
NextMulti : Item {
    id: root
    property int a: 1
    function go() {
        // dil-lint: disable-next-line constant-condition
        if (
            true) { root.a = 2 }
    }
    Text { text: "{root.a}" }
    Item { Component.onCompleted: { root.go() } }
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_next_multi.dil" 2>&1)
echo "--- multi-line if:"; echo "$out" | grep -i constant || true
echo "$out" | grep -q constant-condition && check "disable-next-line suppresses an if whose condition is on the next line" none found || check "disable-next-line suppresses an if whose condition is on the next line" none none

# ---- 3. unknown-suppression: finding line, and the typo does not disable all -
cat > "$CASES/lint_unknown.dil" <<'EOF'
UnknownSup : Item {
    id: root
    property int a: 1
    function go() {
        // dil-lint: disable-next-line constant-conditoin
        if (true) { root.a = 2 }
    }
    Text { text: "{root.a}" }
    Item { Component.onCompleted: { root.go() } }
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_unknown.dil" 2>&1)
echo "--- unknown suppression:"; echo "$out" | grep -E "unknown-suppression|constant-condition"
echo "$out" | grep -q "unknown-suppression" && check "typo reported as unknown-suppression" y y || check "typo reported as unknown-suppression" y n
echo "$out" | grep -q "lint_unknown.dil:5:" && check "unknown-suppression points at the comment line (5)" y y || check "unknown-suppression points at the comment line (5)" y n
echo "$out" | grep -q "constant-condition" && check "typo'd directive does not suppress the finding" y y || check "typo'd directive does not suppress the finding" y n

# ---- 4. findings inherited from a local base: duplicated? loc? ---------------
cat > "$CASES/lint_base_local.dil" <<'EOF'
BaseLocal : Item {
    MouseArea { onClicked: {} }
}
UseLocal : BaseLocal {
}
Screen4 : Item {
    BaseLocal {}
    UseLocal {}
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_base_local.dil" 2>&1)
echo "--- local base:"; echo "$out" | grep empty-handler
n=$(echo "$out" | grep -c empty-handler)
check "empty-handler in a base said once (not per derived component)" 1 "$n"

# ---- 5. findings from an IMPORTED base: which file do they point at? ---------
cat > "$CASES/lint_base_lib.dil" <<'EOF'
LibBase : Item {
    property int unusedHere: 9
    MouseArea { onClicked: {} }
}
EOF
cat > "$CASES/lint_base_user.dil" <<'EOF'
import "lint_base_lib.dil"

UserComp : LibBase {
    id: root
}
ScreenU : Item {
    UserComp {}
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_base_user.dil" 2>&1)
echo "--- imported base:"; echo "$out" | grep -E "empty-handler|unused" || echo "(no findings)"
echo "$out" | grep "empty-handler" | grep -q "lint_base_user.dil" && check "imported base's empty-handler NOT billed to the user file" n y || check "imported base's empty-handler NOT billed to the user file" n n

# ---- 6. CRLF file: directive lines still match ---------------------------------
printf 'CrlfLint : Item {\r\n    id: root\r\n    property int a: 1\r\n    function go() {\r\n        // dil-lint: disable-next-line constant-condition\r\n        if (true) { root.a = 2 }\r\n    }\r\n    Text { text: "{root.a}" }\r\n    Item { Component.onCompleted: { root.go() } }\r\n}\r\n' > "$CASES/lint_crlf.dil"
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_crlf.dil" 2>&1)
echo "$out" | grep -q constant-condition && check "CRLF: disable-next-line still suppresses" none found || check "CRLF: disable-next-line still suppresses" none none

# ---- 7. disable-file with only a typo must not disable everything -------------
cat > "$CASES/lint_file_typo.dil" <<'EOF'
// dil-lint: disable-file constant-conditoin
FileTypo : Item {
    id: root
    property int a: 1
    function go() {
        if (true) { root.a = 2 }
    }
    Text { text: "{root.a}" }
    Item { Component.onCompleted: { root.go() } }
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/lint_file_typo.dil" 2>&1)
echo "$out" | grep -q "constant-condition" && check "disable-file typo keeps other findings" y y || check "disable-file typo keeps other findings" y n
echo "$out" | grep -q "unknown-suppression" && check "disable-file typo reported" y y || check "disable-file typo reported" y n

# ---- 8. .dillint: unknown rule warned, level honored ---------------------------
mkdir -p "$CASES/dillint"
printf '{ "rules": { "constant-condition": "error", "no-such-rule": "warn" } }\n' > "$CASES/dillint/.dillint"
cat > "$CASES/dillint/cfg.dil" <<'EOF'
CfgProbe : Item {
    id: root
    property int a: 1
    function go() {
        if (true) { root.a = 2 }
    }
    Text { text: "{root.a}" }
    Item { Component.onCompleted: { root.go() } }
}
EOF
out=$(timeout 20 "$DILC" --check --lint "$CASES/dillint/cfg.dil" 2>&1); rc=$?
echo "--- .dillint:"; echo "$out" | head -5
echo "$out" | grep -q "unknown rule 'no-such-rule'" && check ".dillint unknown rule warned" y y || check ".dillint unknown rule warned" y n
echo "$out" | grep -q "error: this condition" && check ".dillint escalates to error" y y || check ".dillint escalates to error" y n
check ".dillint error level fails the run (exit 1)" 1 "$rc"

echo
echo "$pass pass, $fail fail"
