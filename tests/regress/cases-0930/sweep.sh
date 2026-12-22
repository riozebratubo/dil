#!/bin/sh
# Runs `dilc --check-app --all` on every app directory under converted/ and
# samples/ with two dilc binaries and prints where their verdicts differ.
#
#   sh tests/regress/cases-0930/sweep.sh <old dilc> <new dilc>
set -u
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
OLD=$1
NEW=$2
OUT=$ROOT/build/dil-review-0930/sweep
mkdir -p "$OUT"
cd "$ROOT"
for d in converted/* samples/*; do
    [ -f "$d/CMakeLists.txt" ] || continue
    n=$(echo "$d" | tr '/' '_')
    "$OLD" --check-app --all "$d" > "$OUT/$n.old" 2>&1
    "$NEW" --check-app --all "$d" > "$OUT/$n.new" 2>&1
    if cmp -s "$OUT/$n.old" "$OUT/$n.new"; then
        echo "same  $d: $(tail -1 "$OUT/$n.new")"
    else
        echo "DIFF  $d"
        diff "$OUT/$n.old" "$OUT/$n.new" | head -20
    fi
done
