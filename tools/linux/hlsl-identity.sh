#!/usr/bin/env bash
# Dil_hlsl.cpp's output must stay byte-identical when the GLSL
# front end is shared with the SPIR-V emitter. dilc --hlsl-dump writes the
# complete HLSL of every ShaderEffect; this compares it, and the error each
# err_*.dil case of tools/windows/hlsl-cases gives, with the capture taken
# before the move (tools/linux/hlsl-cases-golden/).
#   tools/linux/hlsl-identity.sh           # check
#   tools/linux/hlsl-identity.sh capture   # (re)write the golden files
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
dilc="${DILC:-$root/build/dilc/bin/dilc}"
golden="$root/tools/linux/hlsl-cases-golden"
mode="${1:-check}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

inputs=("$root"/tools/windows/hlsl-cases/ok_*.dil
        "$root/dil/controls/common/checkers.dil"
        "$root/dil/controls/common/saturation_lightness_picker.dil"
        "$root/samples/effects/effects.dil"
        "$root/samples/demo/main_screen.dil")

pass=0
fail=0
for f in "${inputs[@]}"; do
    name="$(basename "$f" .dil)"
    out="$work/$name"
    mkdir -p "$out/gen"
    "$dilc" "$f" -o "$out/gen" --namespace cases --hlsl-dump "$out/hlsl" >"$out/log" 2>&1
    rc=$?
    mkdir -p "$out/hlsl"
    if [ "$mode" = capture ]; then
        rm -rf "${golden:?}/$name"
        mkdir -p "$golden/$name"
        cp "$out"/hlsl/* "$golden/$name/" 2>/dev/null
        echo "captured $name ($(ls "$golden/$name" | wc -l) shader(s), dilc exit $rc)"
        continue
    fi
    if [ $rc -ne 0 ]; then
        echo "$name FAIL dilc exit $rc"
        head -5 "$out/log" | sed 's/^/    /'
        fail=$((fail + 1))
        continue
    fi
    if diff -r -q "$golden/$name" "$out/hlsl" >/dev/null 2>&1; then
        printf '%-34s identical (%s shader(s))\n' "$name" "$(ls "$golden/$name" | wc -l)"
        pass=$((pass + 1))
    else
        echo "$name DIFFERS"
        diff -r "$golden/$name" "$out/hlsl" | head -10
        fail=$((fail + 1))
    fi
done

# The error cases: the message is the file's own `ShaderEffect: line N: ...`,
# without the path in front.
mkdir -p "$golden/errors"
for f in "$root"/tools/windows/hlsl-cases/err_*.dil; do
    name="$(basename "$f" .dil)"
    "$dilc" "$f" -o "$work/gen" --namespace cases --hlsl-dump "$work/hlsl" >"$work/log" 2>&1
    rc=$?
    sed -n 's/^.*: error: //p' "$work/log" >"$work/err.txt"
    if [ "$mode" = capture ]; then
        cp "$work/err.txt" "$golden/errors/$name.txt"
        echo "captured $name (dilc exit $rc)"
        continue
    fi
    if [ $rc -ne 0 ] && cmp -s "$golden/errors/$name.txt" "$work/err.txt"; then
        printf '%-34s same error\n' "$name"
        pass=$((pass + 1))
    else
        echo "$name DIFFERS (dilc exit $rc)"
        diff "$golden/errors/$name.txt" "$work/err.txt" | head -6
        fail=$((fail + 1))
    fi
done

[ "$mode" = capture ] && exit 0
echo "$pass identical, $fail different"
[ $fail -eq 0 ]
