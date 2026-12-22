#!/usr/bin/env bash
# dilc compiler review 2026-10-19, area `shader`: runs probe .dil files through
# every shader backend and validates what comes out.
#
#   tests/regress/compiler-1019/shader/run.sh sh_foo.dil [sh_bar.dil ...]
#
# Per probe, under build/compiler-1019/shader/<name>/:
#   plain.log       dilc with NO translator flag -- what an Android / GL build
#                   runs (the shared front end + the GLES writer only)
#   all.log         dilc with --hlsl-dump --spirv --msl and DILC_GLES_DUMP set
#   gen/            the generated C++ (from whichever run succeeded last)
#   hlsl/*.hlsl     + .log/.asm/.cso from fxc (ps_4_0 ps_custom, or vs_4_0
#                   vs_custom when the file is a vertex program)
#   spv/*.spv       + .log from spirv-val (vulkan1.0) and .dis from spirv-dis
#   msl/*.metal     read by eye: no Metal compiler on this machine
#   gles_N.frag/vert  the GLES writer's raw output (DILC_GLES_DUMP)
#   gles/           the FINAL GL texts extracted from gen/<name>.dil.cpp (the
#                   string the runtime compiles: effect_gl_text()'s #defines +
#                   writer output), wrapped as dil/render/dil_gl.cpp wraps them
#                   and compiled by the NDK's glslc as 310 es and 330 core
#                   (gles_check.py; 310 because glslc cannot target 300 es --
#                   pass-2's gles_validate.sh explains why that is sound)
#
# Nothing here enforces an expectation; the verdicts are read and recorded in
# shader-report.md. Tools: build\dilc-host\dilc.exe, the Windows SDK's fxc,
# the NDK's shader-tools (glslc, spirv-val, spirv-dis).
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../../.." && pwd)"
dilc="${DILC:-$root/build/dilc-host/dilc.exe}"
fxc="${FXC:-/c/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/fxc.exe}"
nt="${NDK_SHADER_TOOLS:-$LOCALAPPDATA/Android/Sdk/ndk/27.0.12077973/shader-tools/windows-x86_64}"
export MSYS2_ARG_CONV_EXCL="*"
w() { cygpath -w "$1"; }

for f in "$@"; do
    name="$(basename "$f" .dil)"
    # OUTROOT: the fix round (2026-10-20) runs into its own tree, so the
    # review's outputs stay as they were.
    out="${OUTROOT:-$root/build/compiler-1019/shader}/$name"
    rm -rf "$out"
    mkdir -p "$out/gen" "$out/gles"
    echo "=== $name"

    "$dilc" "$(w "$f")" -o "$(w "$out/gen")" --namespace cases > "$out/plain.log" 2>&1
    rc=$?
    echo "--- plain dilc (no translator flags) exit $rc"
    sed 's/^/    /' "$out/plain.log"

    # --hlsl-fxc as well as --hlsl-dump: translate_shader_vertex() never writes
    # a dump, so the VERTEX program's fxc verdict only ever shows up as dilc's
    # own "fxc refused the HLSL" error.
    DILC_GLES_DUMP="$(w "$out")" "$dilc" "$(w "$f")" -o "$(w "$out/gen")" --namespace cases \
        --hlsl-dump "$(w "$out/hlsl")" --hlsl-fxc "$(w "$fxc")" --spirv "$(w "$out/spv")" --msl "$(w "$out/msl")" > "$out/all.log" 2>&1
    rc=$?
    echo "--- all-backends dilc exit $rc"
    sed 's/^/    /' "$out/all.log"

    for h in "$out"/hlsl/*.hlsl; do
        [ -e "$h" ] || continue
        prof=ps_4_0; entry=ps_custom
        grep -q 'vs_custom' "$h" && { prof=vs_4_0; entry=vs_custom; }
        if "$fxc" /nologo /T $prof /E $entry /O3 /Fc "$(w "$h.asm")" /Fo "$(w "$h.cso")" "$(w "$h")" > "$h.log" 2>&1; then
            echo "    fxc ok    $(basename "$h") ($prof)"
        else
            echo "    fxc FAIL  $(basename "$h") ($prof)"
            grep -v '^$' "$h.log" | head -6 | sed 's/^/        /'
        fi
    done

    for s in "$out"/spv/*.spv; do
        [ -e "$s" ] || continue
        "$nt/spirv-dis.exe" "$(w "$s")" -o "$(w "$s.dis")" > /dev/null 2>&1
        if "$nt/spirv-val.exe" --target-env vulkan1.0 "$(w "$s")" > "$s.log" 2>&1; then
            echo "    spirv-val ok   $(basename "$s")"
        else
            echo "    spirv-val FAIL $(basename "$s")"
            head -6 "$s.log" | sed 's/^/        /'
        fi
    done

    for m in "$out"/msl/*.metal; do
        [ -e "$m" ] || continue
        echo "    msl written    $(basename "$m")"
    done

    if [ -e "$out/gen/$name.dil.cpp" ]; then
        python -I "$(w "$here/gles_check.py")" "$(w "$out/gen/$name.dil.cpp")" "$(w "$out/gles")" 2>&1 | sed 's/^/    /'
    else
        echo "    (no generated C++: nothing for the GL check)"
    fi

    # The embed flags are the only path that carries the VERTEX stage's SPIR-V
    # and MSL anywhere (and what a Linux / macOS app build uses): a third run
    # into gen-embed/, then embed_check.py validates every module it finds.
    if grep -q 'vertex *{' "$f"; then
        mkdir -p "$out/gen-embed" "$out/embed"
        "$dilc" "$(w "$f")" -o "$(w "$out/gen-embed")" --namespace cases --spirv-embed --msl-embed > "$out/embed.log" 2>&1
        rc=$?
        echo "--- embed run (--spirv-embed --msl-embed) exit $rc"
        sed 's/^/    /' "$out/embed.log"
        if [ -e "$out/gen-embed/$name.dil.cpp" ]; then
            python -I "$(w "$here/embed_check.py")" "$(w "$out/gen-embed/$name.dil.cpp")" "$(w "$out/embed")" 2>&1 | sed 's/^/    /'
        fi
    fi
done
