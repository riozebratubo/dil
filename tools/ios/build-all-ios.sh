#!/usr/bin/env bash
# Builds every app project for iOS, one after the other, one line per app (the counterpart of
# tools/windows/build-all-windows.ps1 and tools/linux/build-all-linux.sh): a proof set.
#   tools/ios/build-all-ios.sh [--sdk simulator|device [--sign ID --profile F]] [name...]
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
sdk=simulator sign="" profile="" names=()
while [ $# -gt 0 ]; do
    case "$1" in
        --sdk) sdk="$2"; shift 2 ;;
        --sign) sign="$2"; shift 2 ;;
        --profile) profile="$2"; shift 2 ;;
        *) names+=("$1"); shift ;;
    esac
done
# project path, variant (the apps that have a IosManifest.json)
apps=(
    samples/blank samples/btprobe samples/demo samples/docpage samples/effects samples/openprobe
    samples/fetch samples/icons samples/notes samples/pickprobe samples/qry samples/reorderprobe
    samples/sql samples/winprobe samples/multiwin samples/cupertino samples/fluent samples/materialyou samples/neu
    samples/notifywork tools/macos/menuprobe
)
# The apps whose Manifest.json lists "ios" come first: tools/linux/manifest_apps.py finds them under
# samples/ (any depth), one build per IosManifest.<v>.json variant. The list above is the
# projects with no Manifest.json; one that has a Manifest.json is skipped there.
found="$(python3 "$root/tools/linux/manifest_apps.py" list "$root" ios)" \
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
for entry in "${apps[@]}"; do
    path="${entry%%:*}" variant=""; [ "$path" = "$entry" ] || variant="${entry#*:}"
    [ -f "$root/$path/CMakeLists.txt" ] || continue
    name="$(dil_app_name "$root/$path")"; label="$name${variant:+-$variant}"
    if [ ${#names[@]} -gt 0 ]; then
        case " ${names[*]} " in *" $name "*|*" $label "*) ;; *) continue ;; esac
    fi
    start=$SECONDS
    log="$root/build/logs/ios-$sdk-$label.log"
    if "$root/build.sh" --platform ios --sdk "$sdk" ${sign:+--sign "$sign" --profile "$profile"} --project "$root/$path" ${variant:+--variant "$variant"} \
         >"$log" 2>&1; then
        printf '%-24s ok    %5ss  %s B exe / %s B app  (%s)\n' "$label" $((SECONDS - start)) \
            "$(grep -h 'executable (stripped)' "$log" | awk '{print $3}')" "$(grep -h '^\.app' "$log" | awk '{print $2}')" \
            "$(grep -h '^slices' "$log" | sed 's/^slices *//')"
    else
        printf '%-24s FAIL  %5ss  (see %s)\n' "$label" $((SECONDS - start)) "$log"
        grep -E " error|Error|FAILED" "$log" | head -6 | sed 's/^/    /'
        failed+=("$label")
    fi
done
if [ ${#failed[@]} -gt 0 ]; then echo "FAILED: ${failed[*]}"; exit 1; fi
echo "all built"
