#!/usr/bin/env bash
# tool_fmt_probes.sh -- pass 2 formatter probes: idempotence, native-block
# byte-exactness, empty/comment-only/BOM files, no trailing newline.
set -u
DILC="${DILC:-build/dilc/bin/dilc.exe}"
HERE="$(cd "$(dirname "$0")" && pwd)"
CASES="$HERE/cases"
OUT="$HERE/out-tool"
mkdir -p "$OUT"
pass=0; fail=0
check() {
  if [ "$2" = "$3" ]; then pass=$((pass+1)); echo "PASS $1"; else fail=$((fail+1)); echo "FAIL $1 -- expected [$2] got [$3]"; fi
}

idem() { # name file
  local name="$1" f="$2"
  timeout 20 "$DILC" --format "$f" > "$OUT/idem1_$name" 2>"$OUT/idem1_$name.err"; local rc1=$?
  timeout 20 "$DILC" --format --path "$f" < "$OUT/idem1_$name" > "$OUT/idem2_$name" 2>"$OUT/idem2_$name.err"; local rc2=$?
  check "idempotence rc ($name)" "0:0" "$rc1:$rc2"
  if cmp -s "$OUT/idem1_$name" "$OUT/idem2_$name"; then
    check "format(format(x)) == format(x) ($name)" same same
  else
    check "format(format(x)) == format(x) ($name)" same different
    diff "$OUT/idem1_$name" "$OUT/idem2_$name" | head -10
  fi
}

idem tricky "$CASES/fmt_tricky.dil"
idem structure tests/tooling-format-lint/format-cases/structure.in.dil
idem spacing tests/tooling-format-lint/format-cases/spacing.in.dil
idem regexc tests/tooling-format-lint/format-cases/regex_comment.in.dil
idem blocksreq tests/tooling-format-lint/format-cases/blocks.in.req
idem queryqry tests/tooling-format-lint/format-cases/query.in.qry
idem routesnav tests/tooling-format-lint/format-cases/routes.in.nav

# the committed golden outputs must themselves be fixed points
for g in structure spacing regex_comment; do
  f=tests/tooling-format-lint/format-cases/$g.out.dil
  timeout 20 "$DILC" --format "$f" > "$OUT/fix_$g" 2>/dev/null
  cmp -s "$f" "$OUT/fix_$g" && check "golden $g.out.dil is a fixed point" same same \
    || { check "golden $g.out.dil is a fixed point" same different; diff "$f" "$OUT/fix_$g" | head -8; }
done

# ---- native block byte-exact ------------------------------------------------
timeout 20 "$DILC" --format "$CASES/fmt_tricky.dil" > "$OUT/tricky_fmt.dil" 2>/dev/null
python - "$CASES/fmt_tricky.dil" "$OUT/tricky_fmt.dil" <<'PYEOF'
import re, sys
def native(p):
    s = open(p, encoding="utf-8").read()
    i = s.index("native {")
    depth = 0; j = i
    while True:
        if s[j] == '{': depth += 1
        elif s[j] == '}':
            depth -= 1
            if depth == 0: break
        j += 1
    return s[i:j+1]
a, b = native(sys.argv[1]), native(sys.argv[2])
print("PASS native block kept byte-exact" if a == b else
      "FAIL native block kept byte-exact\n--- in:\n%s\n--- out:\n%s" % (a, b))
PYEOF

# template string byte-exact
grep -q 'and ragged   spacing kept' "$OUT/tricky_fmt.dil" \
  && check "template string body untouched" y y || check "template string body untouched" y n

# ---- empty / comment-only / BOM / no trailing newline -----------------------
: > "$CASES/fmt_empty.dil"
timeout 20 "$DILC" --format "$CASES/fmt_empty.dil" > "$OUT/empty_fmt" 2>&1; rc=$?
check "empty file formats, exit 0" "0" "$rc"
check "empty file comes back empty" "0" "$(stat -c %s "$OUT/empty_fmt")"

printf '// only a comment\n// another\n' > "$CASES/fmt_comments.dil"
timeout 20 "$DILC" --format "$CASES/fmt_comments.dil" > "$OUT/comments_fmt" 2>&1; rc=$?
check "comment-only file formats, exit 0" "0" "$rc"
cmp -s "$CASES/fmt_comments.dil" "$OUT/comments_fmt" && check "comment-only unchanged" same same || { check "comment-only unchanged" same different; diff "$CASES/fmt_comments.dil" "$OUT/comments_fmt"; }

printf '\xef\xbb\xbfBomProbe : Item {\nproperty int a:1\n}\n' > "$CASES/fmt_bom.dil"
timeout 20 "$DILC" --format "$CASES/fmt_bom.dil" > "$OUT/bom_fmt" 2>&1; rc=$?
check "BOM file formats, exit 0" "0" "$rc"
head -c3 "$OUT/bom_fmt" | cmp -s - <(printf '\xef\xbb\xbf') && check "BOM kept" y y || check "BOM kept" y n
grep -q '    property int a: 1' "$OUT/bom_fmt" && check "BOM file reformatted" y y || check "BOM file reformatted" y n

printf '\xef\xbb\xbf' > "$CASES/fmt_bomonly.dil"
timeout 20 "$DILC" --format "$CASES/fmt_bomonly.dil" > "$OUT/bomonly_fmt" 2>&1; rc=$?
check "BOM-only file exit 0" "0" "$rc"

printf 'NoNl : Item {\n    property int a: 1\n}' > "$CASES/fmt_nonl.dil"
timeout 20 "$DILC" --format "$CASES/fmt_nonl.dil" > "$OUT/nonl_fmt" 2>&1; rc=$?
check "no-trailing-newline file exit 0" "0" "$rc"
timeout 20 "$DILC" --format --path "$CASES/fmt_nonl.dil" < "$OUT/nonl_fmt" > "$OUT/nonl_fmt2" 2>&1
cmp -s "$OUT/nonl_fmt" "$OUT/nonl_fmt2" && check "no-newline file idempotent after first pass" same same || check "no-newline file idempotent after first pass" same different

# ---- .dilformat indent honored + clamped -------------------------------------
mkdir -p "$CASES/ind2"
printf 'indent: 2\n' > "$CASES/ind2/.dilformat"
printf 'Two : Item {\nproperty int a:1\n}\n' > "$CASES/ind2/two.dil"
timeout 20 "$DILC" --format "$CASES/ind2/two.dil" > "$OUT/ind2_fmt" 2>&1
grep -q '^  property int a: 1' "$OUT/ind2_fmt" && check ".dilformat indent:2 honored" y y || check ".dilformat indent:2 honored" y n
printf 'indent: 99\n' > "$CASES/ind2/.dilformat"
timeout 20 "$DILC" --format "$CASES/ind2/two.dil" > "$OUT/ind99_fmt" 2>&1
grep -q '^    property int a: 1' "$OUT/ind99_fmt" && check ".dilformat indent:99 ignored (keeps 4)" y y || check ".dilformat indent:99 ignored (keeps 4)" y n
printf 'indent: 2\n' > "$CASES/ind2/.dilformat"

echo
echo "$pass pass, $fail fail (plus the python native-block line above)"
