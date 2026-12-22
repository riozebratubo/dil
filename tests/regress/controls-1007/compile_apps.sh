#!/bin/sh
# Compile every app/sample/autoconv .dil with dilc against the current controls
# (pass 6 fixes: catches handler clashes between controls and apps).
root=$(cd "$(dirname "$0")/../../.." && pwd)
dilc=${DILC:-$root/build/dilc/bin/dilc.exe}
out=$root/build/dtest-controls-1007/apps
mkdir -p "$out"
n=0; bad=0
for d in "$root"/converted/*/ui "$root"/samples/* "$root"/autoconv/*/ui; do
  [ -d "$d" ] || continue
  for f in "$d"/*.dil; do
    [ -f "$f" ] || continue
    n=$((n+1))
    if ! "$dilc" "$f" -o "$out/x" --controls "$root/dil/controls" --style ${STYLE:-materialyou} > "$out/log.txt" 2>&1; then
      bad=$((bad+1)); echo "== ${f#$root/}"; grep -m3 error "$out/log.txt"
    fi
  done
done
echo "$n files, $bad failed"
