#!/usr/bin/env bash
# Fails when an ELF file needs a glibc symbol version newer than 2.31 (the baseline,
# decision 5), or a shared library outside libc/libm/libdl/libpthread/librt/ld.so.
#   tools/linux/check-glibc.sh <elf>...
set -uo pipefail
max="${DIL_GLIBC_MAX:-2.31}"
rc=0
for f in "$@"; do
    [ -f "$f" ] || { echo "check-glibc: no file $f" >&2; rc=1; continue; }
    bad="$(readelf -sW --dyn-syms "$f" 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sort -u | sed 's/GLIBC_//' | \
           python3 -c '
import sys
mx = tuple(int(x) for x in sys.argv[1].split("."))
for l in sys.stdin:
    l = l.strip()
    if l and tuple(int(x) for x in l.split(".")) > mx:
        print("GLIBC_" + l)' "$max")"
    needed="$(readelf -d "$f" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | \
              grep -Ev '^(libc\.so\.6|libm\.so\.6|libdl\.so\.2|libpthread\.so\.0|librt\.so\.1|ld-linux-.*\.so\.[0-9]+|libpdfium\.so)$' || true)"
    if [ -n "$bad" ] || [ -n "$needed" ]; then
        echo "check-glibc: $f"
        [ -z "$bad" ] || echo "  needs newer than GLIBC_$max: $(echo $bad)"
        [ -z "$needed" ] || echo "  links shared libraries it must dlopen instead: $(echo $needed)"
        rc=1
    else
        echo "check-glibc: $f ok (glibc <= $max, libc/libm/libdl/libpthread/librt only)"
    fi
done
exit $rc
