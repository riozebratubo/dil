#!/usr/bin/env bash
# Builds every app project for Linux, one after the other, one line per app (the counterpart of
# tools/windows/build-all-windows.ps1): every sample builds.
#   tools/linux/build-all-linux.sh [--arch x86_64|aarch64|both] [--no-appimage] [name...]
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
arch="$(uname -m)" appimage=1 names=()
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) [ $# -ge 2 ] || { echo "--arch needs a value" >&2; exit 2; }; arch="$2"; shift 2 ;;
        --no-appimage) appimage=0; shift ;;
        *) names+=("$1"); shift ;;
    esac
done
archs=("$arch"); [ "$arch" != both ] || archs=(x86_64 aarch64)
# project path, variant (the apps that have a LinuxManifest.json or WindowsManifest.json); samples/, converted/ and apps/
apps=(
    samples/blank samples/btprobe samples/demo samples/docpage samples/effects samples/openprobe
    samples/fetch samples/icons samples/notes samples/pickprobe samples/qry samples/reorderprobe
    samples/sql samples/winprobe samples/multiwin samples/cupertino samples/fluent samples/materialyou samples/neu
    samples/notifywork
)
# The apps whose Manifest.json lists "linux" come first: tools/linux/manifest_apps.py finds them under
# samples/ (any depth), one build per LinuxManifest.<v>.json variant. The list above is the
# projects with no Manifest.json; one that has a Manifest.json is skipped there.
found="$(python3 "$root/tools/linux/manifest_apps.py" list "$root" linux)" \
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
for a in "${archs[@]}"; do
  for entry in "${apps[@]}"; do
    path="${entry%%:*}" variant=""; [ "$path" = "$entry" ] || variant="${entry#*:}"
    [ -f "$root/$path/CMakeLists.txt" ] || continue
    name="$(dil_app_name "$root/$path")"; label="$name${variant:+-$variant}"
    if [ ${#names[@]} -gt 0 ]; then
        case " ${names[*]} " in *" $name "*|*" $label "*) ;; *) continue ;; esac
    fi
    start=$SECONDS
    log="$root/build/logs/linux-$a-$label.log"
    if "$root/build.sh" --platform linux --arch "$a" --project "$root/$path" ${variant:+--variant "$variant"} \
         $([ "$appimage" = 1 ] || echo --no-appimage) >"$log" 2>&1; then
        printf '%-8s %-24s ok    %5ss  %s\n' "$a" "$label" $((SECONDS - start)) \
            "$(grep -h 'binary (stripped)' "$log" | awk '{print $3}') B / $(grep -h '^AppImage' "$log" | awk '{print $2}') B"
    else
        printf '%-8s %-24s FAIL  %5ss\n' "$a" "$label" $((SECONDS - start))
        grep -E "error|Error" "$log" | head -8 | sed 's/^/    /'
        failed+=("$a/$label")
    fi
  done
done
if [ ${#failed[@]} -gt 0 ]; then echo "FAILED: ${failed[*]}"; exit 1; fi
echo "all built"
