#!/usr/bin/env bash
# Builds a DIL app and installs + starts it on the attached device (deploy.bat's
# counterpart). Usage: ./deploy.sh <path/to/app> [serial] [build.sh options...]
# The app is its folder, relative to the current folder or full; nothing is looked up by name.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ $# -lt 1 ]; then
    echo "Usage: deploy.sh <path/to/app> [serial] [build.sh options...]"
    echo "  the app's folder (it holds its CMakeLists.txt), relative to the current folder or full:"
    echo "  samples/demo, ../myapp; serial is from \`adb devices\`"
    exit 1
fi
app="$1"; shift
serial=()
if [ $# -gt 0 ] && [ "${1#-}" = "$1" ]; then serial=(--serial "$1"); shift; fi
exec "$root/build.sh" "$app" --install ${serial[@]+"${serial[@]}"} "$@"
