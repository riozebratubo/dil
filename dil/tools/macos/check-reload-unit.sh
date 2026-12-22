#!/usr/bin/env bash
# The preview's hot-reload unit (libui_reload.dylib) must be unloadable: dlclose() has to really let it go, so the
# next build's copy is the code that runs and the old ones do not pile up. dyld never unloads an image that
# carries Objective-C (classes, categories, selectors: the runtime cannot take them back), so the reload unit stays
# plain C++ -- this fails the build when `otool -l` finds an __objc_classlist or __objc_imageinfo section in it
# (the sibling of dil/tools/linux/check-reload-unit.sh). Thread-local variables pin an image too, so
# a __thread_vars section is refused as well.
#   dil/tools/macos/check-reload-unit.sh <libui_reload.dylib>
set -uo pipefail
f="${1:-}"
[ -f "$f" ] || { echo "check-reload-unit: no $f" >&2; exit 1; }
sections="$(otool -l "$f" 2>/dev/null | awk '$1 == "sectname" { print $2 }')"
[ -n "$sections" ] || { echo "check-reload-unit: otool -l could not read $f" >&2; exit 1; }
rc=0
for s in __objc_classlist __objc_imageinfo __objc_catlist __thread_vars; do
    if printf '%s\n' "$sections" | grep -qx "$s"; then
        case "$s" in
            __thread_vars) why="thread-local variables" ;;
            *)             why="Objective-C" ;;
        esac
        echo "check-reload-unit: $f has a $s section ($why): dyld would never unload it" >&2
        rc=1
    fi
done
[ "$rc" != 0 ] || echo "check-reload-unit: $f can be unloaded"
exit $rc
