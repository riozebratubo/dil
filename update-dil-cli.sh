#!/usr/bin/env bash
# Builds the dil command-line tool (dil/cli) for this desktop and puts it here, at the root of
# the checkout: dil-linux-<arch> or dil-macos (a plain dil would be the dil/ folder's name).
# The Linux/macOS counterpart of update-dil-cli.ps1.
#
#   ./update-dil-cli.sh [--clean]
#
# The copy there is replaced. It is not in git: each machine builds its own. The tool works with the DIL
# checkout it is in, so don't copy it: link to it, as dil, from a folder on PATH.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build="$here/build/dil-cli-$(uname -s)-$(uname -m)"
case "$(uname -s)" in
    Darwin) dest="$here/dil-macos" ;;
    *)      dest="$here/dil-linux-$(uname -m)" ;;
esac

while [ $# -gt 0 ]; do
    case "$1" in
        --clean) rm -rf "$build" ;;
        -h|--help) sed -n '2,9p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "update-dil-cli.sh: unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
command -v cmake >/dev/null || { echo "update-dil-cli.sh: cmake not found (tools/linux/bootstrap.sh, tools/macos/bootstrap.sh)" >&2; exit 1; }

cmake -S "$here/dil/cli" -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build"

# Beside it, then renamed over it: a dil that is running keeps its own file.
cp -f "$build/dil" "$dest.new"
chmod 755 "$dest.new"
mv -f "$dest.new" "$dest"

echo
echo "-> $dest"
command -v dil >/dev/null || echo "   (to run it as dil: ln -s \"$dest\" ~/.local/bin/dil, or in another folder on PATH)"
