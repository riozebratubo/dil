#!/usr/bin/env bash
# The SPIR-V emitter's cases, the counterpart of
# tools/windows/hlsl-cases.ps1. Each tools/linux/spirv-cases/*.dil says on its
# first line what must happen:
#
#     // expect: ok          dilc --spirv writes SPIR-V, and spirv-val accepts it
#     // expect: <text>      dilc fails, and <text> is part of what it prints
#
# Also validated: the shaders DIL ships (controls, samples/effects, demo) and
# the built-in shaders (dilc --spirv-builtins). spirv-val is a development tool,
# never part of a build: it is looked for in $SPIRV_VAL, on PATH, and in
# ~/.cache/dil/spirv-tools (which this script fills with `apt-get download
# spirv-tools` + `dpkg -x`, no root needed) -- without one the cases still run
# and the validation is reported as skipped.
#
#   tools/linux/spirv-cases.sh [-q]
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
dilc="${DILC:-$root/build/dilc/bin/dilc}"
quiet=0
[ "${1:-}" = "-q" ] && quiet=1
[ -x "$dilc" ] || { echo "no dilc at $dilc (build.sh --tools)"; exit 2; }

cache="$HOME/.cache/dil/spirv-tools"
val="${SPIRV_VAL:-$(command -v spirv-val || true)}"
if [ -z "$val" ] && [ -x "$cache/usr/bin/spirv-val" ]; then
    val="$cache/usr/bin/spirv-val"
fi
if [ -z "$val" ]; then
    echo "spirv-val not found; fetching spirv-tools into $cache"
    tmp="$(mktemp -d)"
    if (cd "$tmp" && apt-get download spirv-tools >/dev/null 2>&1 && mkdir -p "$cache" && dpkg -x ./spirv-tools_*.deb "$cache"); then
        val="$cache/usr/bin/spirv-val"
    fi
    rm -rf "$tmp"
fi
if [ -n "$val" ]; then
    # The package's own libraries, when it was unpacked by hand.
    [ -d "$cache/usr/lib/x86_64-linux-gnu" ] && export LD_LIBRARY_PATH="$cache/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
    echo "spirv-val: $("$val" --version 2>/dev/null | head -1)"
else
    echo "spirv-val: not available -- validation skipped"
fi

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

pass=0
fail=0
validated=0

validate() {   # <file.spv> -> 0 when valid or when there is no validator
    [ -n "$val" ] || return 0
    "$val" --target-env vulkan1.0 "$1" >"$work/val.log" 2>&1
}

note_fail() {
    fail=$((fail + 1))
    echo "$1 FAIL ($2)"
    head -${3:-8} "$work/out.log" 2>/dev/null | sed 's/^/    /'
    [ -s "$work/val.log" ] && head -8 "$work/val.log" | sed 's/^/    /'
    : >"$work/val.log"
}

run_one() {   # <name> <expect> <file.dil>
    local name="$1" expect="$2" f="$3" out="$work/$1"
    rm -rf "$out"
    mkdir -p "$out/gen"
    : >"$work/val.log"
    "$dilc" "$f" -o "$out/gen" --namespace cases --spirv "$out/spv" >"$work/out.log" 2>&1
    local rc=$?
    if [ "$expect" = ok ]; then
        if [ $rc -ne 0 ]; then note_fail "$name" "dilc exit $rc"; return; fi
        local n=0 s
        for s in "$out"/spv/*.spv; do
            [ -e "$s" ] || continue
            n=$((n + 1))
            if ! validate "$s"; then note_fail "$name" "spirv-val rejected $(basename "$s")"; return; fi
            validated=$((validated + 1))
        done
        if [ $n -eq 0 ]; then note_fail "$name" "no SPIR-V written"; return; fi
    else
        if [ $rc -eq 0 ] || ! grep -qF -- "$expect" "$work/out.log"; then
            note_fail "$name" "expected: $expect; dilc exit $rc"
            return
        fi
    fi
    pass=$((pass + 1))
    [ $quiet = 1 ] || printf '%-34s ok\n' "$name"
}

for f in "$root"/tools/linux/spirv-cases/*.dil; do
    first="$(head -1 "$f")"
    case "$first" in
        "// expect: "*) ;;
        *) echo "$(basename "$f"): no '// expect:' line"; exit 2 ;;
    esac
    run_one "$(basename "$f")" "${first#// expect: }" "$f"
done

# The shaders DIL ships.
for f in "$root/dil/controls/common/checkers.dil" "$root/dil/controls/common/saturation_lightness_picker.dil" \
         "$root/samples/effects/effects.dil" "$root/samples/demo/main_screen.dil"; do
    run_one "shipped/$(basename "$f")" ok "$f"
done

# The built-in shaders: the header dilc writes, turned back into .spv files.
hdr="$work/builtins.h"
if "$dilc" --spirv-builtins "$hdr" >"$work/out.log" 2>&1; then
    python3 - "$hdr" "$work/builtins" <<'EOF'
import os, re, struct, sys
src = open(sys.argv[1]).read()
os.makedirs(sys.argv[2], exist_ok=True)
for name, body in re.findall(r'k(\w+)\[\] = \{(.*?)\};', src, re.S):
    words = [int(x, 16) for x in re.findall(r'0x[0-9a-f]{8}', body)]
    open(os.path.join(sys.argv[2], name + '.spv'), 'wb').write(struct.pack('<%dI' % len(words), *words))
EOF
    for s in "$work"/builtins/*.spv; do
        if validate "$s"; then
            pass=$((pass + 1))
            validated=$((validated + 1))
            [ $quiet = 1 ] || printf '%-34s ok\n' "builtin/$(basename "$s" .spv)"
        else
            note_fail "builtin/$(basename "$s" .spv)" "spirv-val rejected it"
        fi
    done
else
    note_fail "builtins" "dilc --spirv-builtins failed"
fi

echo "$pass passed, $fail failed ($validated SPIR-V module(s) validated)"
[ $fail -eq 0 ]
