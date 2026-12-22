#!/usr/bin/env bash
# Builds every app project for Android, one after the other, one line per app
# (the counterpart of tools/windows/build-all-android.ps1).
#   tools/linux/build-all-android.sh [name...]     # only these (name or name-variant)
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
apps=(
    samples/blank samples/btprobe samples/demo samples/docpage samples/effects samples/openprobe
    samples/fetch samples/icons samples/notes samples/pickprobe samples/qry samples/reorderprobe
    samples/sql samples/winprobe
    tests/qry-core/qryapp tests/regress/canvas-probe tests/net-req/reqapp
)
# The apps whose Manifest.json lists "android" come first: tools/linux/manifest_apps.py finds them under
# samples/ (any depth), one build per AndroidManifest.<v>.xml variant. The list above is the
# projects with no Manifest.json; one that has a Manifest.json is skipped there.
found="$(python3 "$root/tools/linux/manifest_apps.py" list "$root" android)" \
    || { echo "tools/linux/manifest_apps.py could not list the apps" >&2; exit 1; }
listed=("${apps[@]}") apps=()
while IFS= read -r a; do [ -z "$a" ] || apps+=("$a"); done <<<"$found"
for a in "${listed[@]}"; do [ -f "$root/${a%%:*}/Manifest.json" ] || apps+=("$a"); done

# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
dil_app_name() {
    _n="$(sed -nE 's/^[[:space:]]*set\([[:space:]]*DIL_APP_NAME[[:space:]]+"?([A-Za-z0-9_.-]+)"?[[:space:]]*\).*/\1/p' "$1/CMakeLists.txt" 2>/dev/null | head -n 1)"
    if [ -n "$_n" ]; then echo "$_n"; else basename "$1"; fi
}

failed=()
mkdir -p "$root/build/logs"
for a in "${apps[@]}"; do
    path="${a%%:*}" variant=""; [ "$path" = "$a" ] || variant="${a#*:}"
    name="$(dil_app_name "$root/$path")"; label="$name${variant:+-$variant}"
    if [ $# -gt 0 ]; then
        case " $* " in *" $name "*|*" $label "*) ;; *) continue ;; esac
    fi
    start=$SECONDS
    log="$root/build/logs/android-$label.log"
    if "$root/build.sh" --project "$root/$path" ${variant:+--variant "$variant"} >"$log" 2>&1; then
        printf '%-24s ok    %5ss\n' "$label" $((SECONDS - start))
    else
        printf '%-24s FAIL  %5ss\n' "$label" $((SECONDS - start))
        tail -25 "$log" | sed 's/^/    /'
        failed+=("$label")
    fi
done
if [ ${#failed[@]} -gt 0 ]; then echo "FAILED: ${failed[*]}"; exit 1; fi
echo "all built"
