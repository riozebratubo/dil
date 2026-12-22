#!/usr/bin/env bash
# The preview's hot-reload unit (ui_reload.so) must be unloadable: dlclose() has to really let it go, so the
# next build's copy is the code that runs and the old one does not pile up. glibc refuses to unload a library
# marked NODELETE, or one with STB_GNU_UNIQUE symbols (what GCC makes of an inline function's static) -- this
# fails the build on either (hot reload of a .so).
#   dil/tools/linux/check-reload-unit.sh <libui_reload.so>
set -uo pipefail
f="$1"
[ -f "$f" ] || { echo "check-reload-unit: no $f" >&2; exit 1; }
rc=0
if readelf -d "$f" 2>/dev/null | grep -q 'FLAGS_1.*NODELETE'; then
    echo "check-reload-unit: $f is marked NODELETE: dlclose() would keep it" >&2
    rc=1
fi
u="$(readelf -sW --dyn-syms "$f" 2>/dev/null | awk '$5 == "UNIQUE"' | wc -l)"
if [ "$u" -gt 0 ]; then
    echo "check-reload-unit: $f has $u STB_GNU_UNIQUE symbol(s): dlclose() would keep it" >&2
    readelf -sW --dyn-syms "$f" | awk '$5 == "UNIQUE" { print "  " $8 }' | head -10 >&2
    rc=1
fi
[ "$rc" != 0 ] || echo "check-reload-unit: $f can be unloaded"
exit $rc
