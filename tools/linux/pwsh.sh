#!/usr/bin/env bash
# PowerShell 7 (Linux or macOS) for the few dev-only runners that are PowerShell programs rather than build recipes (the .req and
# .qry front-end error tests): fetched once into ~/.cache/dil/pwsh, pinned by version and SHA-256, never installed
# system-wide and never needed to build an app. Runs its arguments with a `python` on PATH (the scripts call
# `python`; Ubuntu has only python3).
#   tools/linux/pwsh.sh -File script.ps1 [args]
set -euo pipefail
ver=7.6.6
case "$(uname -s)-$(uname -m)" in
    Darwin-x86_64) pkg=osx-x64   sha=e325ed9f666894eb39a5ea52800b602da2fb4242bbe9747ceddb39cdc66de805 ;;
    Darwin-arm64)  pkg=osx-arm64 sha=6df833d094ebac1c1a74340d7b3437f4aaf5e03ce640484a1c4359f3ce8b3db1 ;;
    *)             pkg=linux-x64 sha=ddbc4a2d113bbd46d283cfedcbcd117a70caefd7673f41f2b4e0000badf103bc ;;
esac
dir="$HOME/.cache/dil/pwsh/$ver"
if [ ! -x "$dir/pwsh" ]; then
    mkdir -p "$dir"
    tgz="$dir.tar.gz"
    echo "fetching PowerShell $ver (dev tool, once) ..." >&2
    curl -sSL -o "$tgz" "https://github.com/PowerShell/PowerShell/releases/download/v$ver/powershell-$ver-$pkg.tar.gz"
    got="$(shasum -a 256 "$tgz" | cut -d' ' -f1)"
    [ "$got" = "$sha" ] || { rm -f "$tgz"; echo "pwsh.sh: SHA-256 mismatch ($got)" >&2; exit 1; }
    tar -xzf "$tgz" -C "$dir"
    rm -f "$tgz"
    chmod +x "$dir/pwsh"
    # A tarball fetched by curl carries no quarantine flag, but clear it in case a browser fetched one.
    [ "$(uname -s)" != Darwin ] || xattr -dr com.apple.quarantine "$dir" 2>/dev/null || true
fi
shim="$HOME/.cache/dil/pwsh/bin"
mkdir -p "$shim"
# A script, not a symlink: macOS's /usr/bin/python3 is an xcrun shim that resolves the tool by argv[0].
if [ ! -e "$shim/python" ] || [ -L "$shim/python" ]; then
    rm -f "$shim/python"
    printf '#!/bin/sh\nexec "%s" "$@"\n' "$(command -v python3)" > "$shim/python"
    chmod +x "$shim/python"
fi
PATH="$shim:$PATH" POWERSHELL_TELEMETRY_OPTOUT=1 DOTNET_CLI_TELEMETRY_OPTOUT=1 exec "$dir/pwsh" -NoProfile -NonInteractive "$@"
