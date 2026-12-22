#!/usr/bin/env bash
# dilc compiler review 2026-10-19, area `shader`: settles "what does GLSL say"
# questions with a real compiler (glslang, via the NDK's glslc) instead of
# memory. Every truth/*.frag (or *.vert) is a complete shader body with no
# #version line; it is compiled twice, as `#version 310 es` (precision highp
# float added) and as `#version 330 core`, and the verdicts are printed. The
# report cites these where a finding rests on a GLSL rule.
#
#   tests/regress/compiler-1019/shader/truth.sh [truth/file.frag ...]
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../../.." && pwd)"
nt="${NDK_SHADER_TOOLS:-$LOCALAPPDATA/Android/Sdk/ndk/27.0.12077973/shader-tools/windows-x86_64}"
out="$root/build/compiler-1019/shader/_truth"
mkdir -p "$out"
export MSYS2_ARG_CONV_EXCL="*"
w() { cygpath -w "$1"; }

files=("$@")
[ ${#files[@]} -eq 0 ] && files=("$here"/truth/*.frag "$here"/truth/*.vert)
for f in "${files[@]}"; do
    [ -e "$f" ] || continue
    base="$(basename "$f")"
    stage=frag
    case "$f" in *.vert) stage=vert ;; esac
    for d in es core; do
        t="$out/$base.$d.$stage"
        if [ $d = es ]; then printf '#version 310 es\nprecision highp float;\n' > "$t"; else printf '#version 330 core\n' > "$t"; fi
        cat "$f" >> "$t"
        if "$nt/glslc.exe" -S -o NUL -fshader-stage=$stage -fauto-bind-uniforms -fauto-map-locations --target-env=opengl "$(w "$t")" > "$t.log" 2>&1; then
            printf '%-36s %-5s ok\n' "$base" "$d"
        else
            printf '%-36s %-5s FAIL\n' "$base" "$d"
            grep -v '^$' "$t.log" | head -4 | sed 's/^/        /'
        fi
    done
done
