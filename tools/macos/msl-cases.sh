#!/bin/bash
# The MSL emitter's cases, the counterpart of
# tools/linux/spirv-cases.sh, over the same cases (tools/linux/spirv-cases/*.dil,
# plus any MSL-only ones in tools/macos/msl-cases/). Each says on its first line
# what must happen:
#
#     // expect: ok          dilc --msl writes MSL, and the validator compiles it
#     // expect: <text>      dilc fails, and <text> is part of what it prints --
#                            and what it prints is what dilc --spirv prints
#
# Also translated and validated: the shaders DIL ships (controls,
# samples/effects, demo) and the built-in shaders (dilc --msl-builtins), each on
# its own and all of them as one library.
#
# The validator is a development tool, never part of a build:
# `xcrun -sdk macosx metal` when the Metal toolchain is installed (from Xcode 26
# a separate download: xcodebuild -downloadComponent MetalToolchain); else the
# system's own MSL compiler through tools/macos/msl-compile.m when there is a
# Metal device; without either the cases still run and the validation is
# reported as skipped. Bash 3.2 (macOS's /bin/bash).
#
#   tools/macos/msl-cases.sh [-q] [--sdk macosx|iphoneos]
#
# --sdk iphoneos validates the same MSL for iOS: `xcrun -sdk iphoneos metal -std=ios-metal2.4`, the
# Metal language version iOS 16 and later takes. The runtime fallback validator compiles for the device it runs on, so
# it is not used for iOS: without the Metal toolchain the iOS validation is reported as skipped.
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
dilc="${DILC:-$root/build/dilc/bin/dilc}"
quiet=0 sdk=macosx std=macos-metal2.1
while [ $# -gt 0 ]; do
    case "$1" in
        -q) quiet=1; shift ;;
        --sdk) sdk="$2"; shift 2 ;;
        *) echo "msl-cases.sh: unknown option $1" >&2; exit 64 ;;
    esac
done
[ "$sdk" != iphoneos ] || std=ios-metal2.4
[ -x "$dilc" ] || { echo "no dilc at $dilc (build.sh --tools)"; exit 2; }

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# Which validator.
val=""
printf '#include <metal_stdlib>\nusing namespace metal;\nfragment float4 f() { return float4(1.0); }\n' >"$work/probe.metal"
if xcrun -sdk $sdk metal -c -std=$std "$work/probe.metal" -o /dev/null >"$work/probe.log" 2>&1; then
    val=xcrun
    echo "validator: xcrun -sdk $sdk metal ($(xcrun -sdk $sdk metal --version 2>/dev/null | head -1))"
elif [ "$sdk" = macosx ] && clang -fobjc-arc -framework Metal -framework Foundation "$root/tools/macos/msl-compile.m" \
        -o "$work/msl-compile" >"$work/probe.log" 2>&1 && "$work/msl-compile" "$work/probe.metal" >>"$work/probe.log" 2>&1; then
    val=runtime
    echo "validator: the system's MSL compiler (newLibraryWithSource, tools/macos/msl-compile.m)"
else
    echo "validator: not available -- validation skipped (no Metal toolchain for xcrun metal:"
    echo "  xcodebuild -downloadComponent MetalToolchain; and no Metal device for the runtime compiler)"
fi

pass=0
fail=0
validated=0

validate() {   # <file.metal> [entry] -> 0 when it compiles, or when there is no validator
    case "$val" in
        xcrun)   xcrun -sdk $sdk metal -c -std=$std "$1" -o /dev/null >"$work/val.log" 2>&1 ;;
        runtime) if [ -n "${2:-}" ]; then "$work/msl-compile" -entry "$2" "$1" >"$work/val.log" 2>&1
                 else "$work/msl-compile" "$1" >"$work/val.log" 2>&1; fi ;;
        *)       return 0 ;;
    esac
}

counted() {   # a file was validated (or would have been)
    [ -n "$val" ] && validated=$((validated + 1))
    return 0
}

note_fail() {
    fail=$((fail + 1))
    echo "$1 FAIL ($2)"
    head -${3:-8} "$work/out.log" 2>/dev/null | sed 's/^/    /'
    [ -s "$work/val.log" ] && head -12 "$work/val.log" | sed 's/^/    /'
    : >"$work/val.log"
}

run_one() {   # <name> <expect> <file.dil>
    local name="$1" expect="$2" f="$3" out="$work/case"
    rm -rf "$out"
    mkdir -p "$out/gen"
    : >"$work/val.log"
    "$dilc" "$f" -o "$out/gen" --namespace cases --msl "$out/msl" >"$work/out.log" 2>&1
    local rc=$?
    if [ "$expect" = ok ]; then
        if [ $rc -ne 0 ]; then note_fail "$name" "dilc exit $rc"; return; fi
        local n=0 s
        for s in "$out"/msl/*.metal; do
            [ -e "$s" ] || continue
            n=$((n + 1))
            if ! validate "$s" dil_effect; then note_fail "$name" "the validator rejected $(basename "$s")"; return; fi
            counted
        done
        if [ $n -eq 0 ]; then note_fail "$name" "no MSL written"; return; fi
    else
        if [ $rc -eq 0 ] || ! grep -qF -- "$expect" "$work/out.log"; then
            note_fail "$name" "expected: $expect; dilc exit $rc"
            return
        fi
        # The same words as for SPIR-V (one front end, dil_glsl_subset.h).
        "$dilc" "$f" -o "$out/gen2" --namespace cases --spirv "$out/spv" >"$work/spv.log" 2>&1
        if [ "$(grep -F 'ShaderEffect' "$work/out.log")" != "$(grep -F 'ShaderEffect' "$work/spv.log")" ]; then
            note_fail "$name" "the message differs from dilc --spirv's: $(grep -F 'ShaderEffect' "$work/spv.log" | head -1)"
            return
        fi
    fi
    pass=$((pass + 1))
    [ $quiet = 1 ] || printf '%-34s ok\n' "$name"
}

for f in "$root"/tools/linux/spirv-cases/*.dil "$root"/tools/macos/msl-cases/*.dil; do
    [ -e "$f" ] || continue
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

# The built-in shaders: the header dilc writes, its strings written back out
# as .metal files by a small program that includes it.
hdr="$work/dil_msl_builtins.h"
mkdir -p "$work/builtins"
if "$dilc" --msl-builtins "$hdr" >"$work/out.log" 2>&1; then
    {
        echo '#include "dil_msl_builtins.h"'
        echo '#include <cstdio>'
        echo 'static void put(const char* dir, const char* name, const char* s)'
        echo '{ char p[1024]; snprintf(p, sizeof p, "%s/%s.metal", dir, name); FILE* f = fopen(p, "wb"); fputs(s, f); fclose(f); }'
        echo 'int main(int, char** argv) {'
        sed -n 's/^inline constexpr char kMsl\([A-Za-z0-9_]*\)\[\] =$/    put(argv[1], "\1", dil::gpu::msl::kMsl\1);/p' "$hdr"
        echo '    return 0; }'
    } >"$work/unpack.cpp"
    if clang++ -std=c++17 -I"$work" "$work/unpack.cpp" -o "$work/unpack" >"$work/out.log" 2>&1 &&
       "$work/unpack" "$work/builtins" >>"$work/out.log" 2>&1; then
        n=0
        for s in "$work"/builtins/*.metal; do
            [ -e "$s" ] || continue
            n=$((n + 1))
            b="$(basename "$s" .metal)"
            if validate "$s" "dil_$b"; then
                pass=$((pass + 1))
                counted
                [ $quiet = 1 ] || printf '%-34s ok\n' "builtin/$b"
            else
                note_fail "builtin/$b" "the validator rejected it"
            fi
        done
        [ $n -gt 0 ] || note_fail "builtins" "no built-in shader in the header"
        # All of them as one library: the namespaces keep their names apart.
        cat "$work"/builtins/*.metal >"$work/all.metal"
        if validate "$work/all.metal" dil_MainVert; then
            pass=$((pass + 1))
            counted
            [ $quiet = 1 ] || printf '%-34s ok\n' "builtin/(one library)"
        else
            note_fail "builtin/(one library)" "the validator rejected the concatenation"
        fi
    else
        note_fail "builtins" "the header does not compile as C++"
    fi
else
    note_fail "builtins" "dilc --msl-builtins failed"
fi

if [ -n "$val" ]; then
    echo "$pass passed, $fail failed ($validated MSL file(s) validated)"
else
    echo "$pass passed, $fail failed (validation skipped: no MSL compiler on this machine)"
fi
[ $fail -eq 0 ]
