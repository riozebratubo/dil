#!/usr/bin/env bash
# Builds tools/macos/ax-smoke into build/ax-smoke.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
mkdir -p "$root/build"
clang -fobjc-arc -Wno-deprecated-declarations -mmacosx-version-min=12.0 "$root/tools/macos/ax-smoke/ax-smoke.m" -framework AppKit \
    -framework ApplicationServices -o "$root/build/ax-smoke"
echo "-> $root/build/ax-smoke"
