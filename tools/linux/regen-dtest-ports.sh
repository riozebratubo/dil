#!/usr/bin/env bash
# Regenerates every `*-dtest.sh` / tests/net-http/*-test.sh port from its .ps1 with tools/linux/ps1sh.py.
# The hand-written ports are left alone: ps1sh.py cannot follow their scripts and so never writes them. They are
# tests/runtime-visuals/{async,jpeg}-dtest.sh, tests/text-layout/{bidi,linebreak}-dtest.sh,
# tests/runtime-platform/rooted-build-dtest.sh and tests/regress/combo-current-1122/combo-current-dtest.sh.
cd "$(dirname "${BASH_SOURCE[0]}")/../.." || exit 1
find tests dil \( -name '*-dtest.ps1' -o -path '*tests/net-http/*-test.ps1' \) -not -path '*/backup/*' | sort |
while IFS= read -r f; do
    python3 tools/linux/ps1sh.py "$f" 2>&1 | sed 's/^/  /'
done
