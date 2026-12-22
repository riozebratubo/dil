#!/usr/bin/env bash
# dilc review 2026-10-02 fixes: the Windows-side counterpart of
# tools/linux/hlsl-identity.sh. On a core.autocrlf checkout the goldens carry
# CRLF while dilc writes LF, so the byte-for-byte check there reports every
# file as different; this compares modulo CR. An err case that has no golden
# error file yet gets one captured, LF only.
#
#   tests/regress/shader-1002/hlsl-golden-check.sh
#
# Guarded against empty expansions: set -u refuses an unset variable, and every
# rm -rf goes through ${var:?}, which aborts on an empty one instead of letting
# the path collapse toward /.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
dilc="${DILC:-$root/build/dilc/bin/dilc.exe}"
golden="$root/tools/linux/hlsl-cases-golden"
work="$root/build/hlsl-id-probe"

[ -x "$dilc" ] || { echo "no dilc at $dilc"; exit 2; }
[ -d "$golden" ] || { echo "no goldens at $golden"; exit 2; }
mkdir -p "${work:?}"

fail=0

inputs=("$root"/tools/windows/hlsl-cases/ok_*.dil
        "$root/dil/controls/common/checkers.dil"
        "$root/dil/controls/common/saturation_lightness_picker.dil"
        "$root/samples/effects/effects.dil"
        "$root/samples/demo/main_screen.dil")

for f in "${inputs[@]}"; do
    name="$(basename "$f" .dil)"
    [ -n "$name" ] || { echo "empty case name for $f"; exit 2; }
    out="${work:?}/${name:?}"
    rm -rf "$out"
    mkdir -p "$out/gen"
    if ! "$dilc" "$f" -o "$out/gen" --namespace cases --hlsl-dump "$out/hlsl" >"$out/log" 2>&1; then
        echo "$name FAIL (dilc refused it)"
        head -5 "$out/log" | sed 's/^/    /'
        fail=1
        continue
    fi
    ok=1
    for g in "$golden/$name"/*; do
        [ -e "$g" ] || { ok=0; break; }
        diff --strip-trailing-cr "$g" "$out/hlsl/$(basename "$g")" >/dev/null 2>&1 || ok=0
    done
    if [ "$ok" -eq 1 ]; then
        printf '%-34s identical (mod CR)\n' "$name"
    else
        echo "$name DIFFERS"
        diff --strip-trailing-cr -r "$golden/$name" "$out/hlsl" | head -10 || true
        fail=1
    fi
done

for f in "$root"/tools/windows/hlsl-cases/err_*.dil; do
    name="$(basename "$f" .dil)"
    [ -n "$name" ] || { echo "empty case name for $f"; exit 2; }
    out="${work:?}/${name:?}"
    rm -rf "$out"
    mkdir -p "$out/gen"
    rc=0
    "$dilc" "$f" -o "$out/gen" --namespace cases --hlsl-dump "$out/hlsl" >"$out/log" 2>&1 || rc=$?
    if [ "$rc" -eq 0 ]; then
        echo "$name FAIL (dilc accepted it)"
        fail=1
        continue
    fi
    sed -n 's/^.*: error: //p' "$out/log" | tr -d '\r' >"$out/err.txt"
    g="$golden/errors/$name.txt"
    if [ -f "$g" ]; then
        if diff --strip-trailing-cr "$g" "$out/err.txt" >/dev/null 2>&1; then
            printf '%-34s same error (mod CR)\n' "$name"
        else
            echo "$name error DIFFERS"
            diff --strip-trailing-cr "$g" "$out/err.txt" | head -6 || true
            fail=1
        fi
    else
        cp "$out/err.txt" "$g"
        printf '%-34s golden captured\n' "$name"
    fi
done

echo "fail=$fail"
exit "$fail"
