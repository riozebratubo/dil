#!/usr/bin/env bash
# dilc review pass 2, fix 1: validates the GLSL the writer re-emitted (what
# shader_gles_harness.exe --wrap wrote) with the NDK's glslc (glslang).
#   *.core.frag / *.core.vert  compiled as written (#version 330 core)
#   *.es.frag / *.es.vert      compiled with the version line swapped to
#                              `#version 310 es`: glslc cannot target 300 es,
#                              and ES 3.10 keeps the two rules the writer is
#                              for (no implicit conversions; constant global
#                              initialisers), so a 310-clean text is clean
#                              under 300 es for everything the writer changes.
#   tests/regress/compiler-1018-p2/gles_validate.sh <wrap-dir>
set -uo pipefail
dir="${1:?usage: gles_validate.sh <wrap-dir>}"
glslc="${GLSLC:-$LOCALAPPDATA/Android/Sdk/ndk/27.0.12077973/shader-tools/windows-x86_64/glslc.exe}"
[ -x "$glslc" ] || { echo "no glslc at $glslc"; exit 2; }
export MSYS2_ARG_CONV_EXCL="*"

pass=0 fail=0
for f in "$dir"/*.core.frag "$dir"/*.core.vert "$dir"/*.es.frag "$dir"/*.es.vert; do
    [ -e "$f" ] || continue
    src="$f"
    case "$f" in
        *.es.*)
            src="$f.310"
            sed 's/^#version 300 es$/#version 310 es/' "$f" > "$src"
            ;;
    esac
    stage=frag
    case "$f" in *.vert|*.vert.310) stage=vert ;; esac
    if "$glslc" -S -o NUL -fshader-stage=$stage -fauto-bind-uniforms -fauto-map-locations \
                --target-env=opengl "$src" > "$dir/val.log" 2>&1; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL $(basename "$f")"
        head -6 "$dir/val.log" | sed 's/^/    /'
    fi
done
echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
