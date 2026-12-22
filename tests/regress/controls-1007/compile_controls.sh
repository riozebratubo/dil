#!/bin/sh
# Compile every control under every style with dilc (pass 6 fixes check).
root=$(cd "$(dirname "$0")/../../.." && pwd)
dilc=${DILC:-$root/build/dilc/bin/dilc.exe}
out=$root/build/dtest-controls-1007/allgen
mkdir -p "$out"
fail=0
for st in ${STYLES:-material materialyou material2 fluent cupertino simple}; do
  for f in "$root"/dil/controls/$st/*.dil "$root"/dil/controls/common/*.dil; do
    if ! "$dilc" "$f" -o "$out/$st" --controls "$root/dil/controls" --style $st > "$out/log.txt" 2>&1; then
      echo "[$st] $(basename "$f"):"; grep -m5 error "$out/log.txt"; fail=1
    fi
  done
done
[ $fail = 0 ] && echo "all controls compile"
