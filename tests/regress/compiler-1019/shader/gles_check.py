"""dilc compiler review 2026-10-19, area `shader`: validates the GL texts an app
ships. Reads a generated <name>.dil.cpp, pulls every `.fragment = "..."` and
`.vertex = "..."` string literal out of it (what dil::ShaderEffect registers
and dil/render/dil_gl.cpp compiles), wraps each exactly as dil_gl.cpp does
(kCustomPrelude / kCustomVertexPrelude + kCustomVertexTail, copied below --
keep in step by hand) under both GL dialects, and compiles them with the NDK's
glslc:

    <n>.es.frag / .es.vert      #version 310 es  (glslc cannot target 300 es;
                                ES 3.10 keeps every rule the writer is for:
                                no implicit conversions, constant global
                                initialisers, function/parameter scoping)
    <n>.core.frag / .core.vert  #version 330 core

    python -I gles_check.py <name>.dil.cpp <out dir>
"""
import os
import re
import subprocess
import sys

CUSTOM_PRELUDE = (
    "uniform sampler2D uTex;\n"
    "uniform sampler2D uTex1;\n"
    "uniform sampler2D uTex2;\n"
    "uniform sampler2D uTex3;\n"
    "uniform highp vec4 uU[4];\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n"
    "#define source uTex\n"
    "#define dil_TexCoord0 vUV\n"
    "#define dil_Opacity (1.0)\n"
    "#define u0 (uU[0].x)\n"
    "#define u1 (uU[0].y)\n"
    "#define u2 (uU[0].z)\n"
    "#define u3 (uU[0].w)\n"
    "#define u4 (uU[1].x)\n"
    "#define u5 (uU[1].y)\n"
    "#define u6 (uU[1].z)\n"
    "#define u7 (uU[1].w)\n"
)

CUSTOM_VERTEX_PRELUDE = (
    "uniform highp mat4 dil_Matrix;\n"
    "uniform highp vec4 uU[4];\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUV;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "out highp vec2 vUV;\n"
    "out lowp  vec4 vCol;\n"
    "#define dil_TexCoord0 vUV\n"
    "#define dil_Opacity (1.0)\n"
    "#define u0 (uU[0].x)\n"
    "#define u1 (uU[0].y)\n"
    "#define u2 (uU[0].z)\n"
    "#define u3 (uU[0].w)\n"
    "#define u4 (uU[1].x)\n"
    "#define u5 (uU[1].y)\n"
    "#define u6 (uU[1].z)\n"
    "#define u7 (uU[1].w)\n"
    "highp vec4 dil_Vertex;\n"
    "highp vec2 dil_MultiTexCoord0;\n"
    "#define main dil_user_main\n"
)

CUSTOM_VERTEX_TAIL = (
    "\n#undef main\n"
    "void main()\n"
    "{\n"
    "    dil_Vertex = vec4(aPos, 0.0, 1.0);\n"
    "    dil_MultiTexCoord0 = aUV;\n"
    "    vUV = vec2(0.0);\n"   # dil_gl.cpp since the 2026-10-20 fix round
    "    vCol = aCol;\n"
    "    dil_user_main();\n"
    "}\n"
)

PREAMBLE_ES = "#version 310 es\nprecision highp float;\n"
PREAMBLE_CORE = "#version 330 core\n"

LIT = r'"(?:[^"\\\n]|\\.)*"'
ASSIGN = re.compile(r"\.(fragment|vertex)\s*=\s*((?:" + LIT + r"\s*)+);")
ONE = re.compile(LIT)

SIMPLE = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "'": "'", "?": "?",
          "a": "\a", "b": "\b", "f": "\f", "v": "\v", "0": "\0"}


def unescape(body):
    out = []
    i = 0
    while i < len(body):
        c = body[i]
        if c != "\\":
            out.append(c)
            i += 1
            continue
        i += 1
        c = body[i]
        if c == "x":
            j = i + 1
            while j < len(body) and body[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(chr(int(body[i + 1:j], 16)))
            i = j
        elif c in "01234567" and not (c == "0" and (i + 1 >= len(body) or body[i + 1] not in "01234567")):
            j = i
            while j < len(body) and j < i + 3 and body[j] in "01234567":
                j += 1
            out.append(chr(int(body[i:j], 8)))
            i = j
        else:
            out.append(SIMPLE.get(c, "\\" + c))
            i += 1
    return "".join(out)


def main():
    cpp, outdir = sys.argv[1], sys.argv[2]
    glslc = os.environ.get("GLSLC") or os.path.join(
        os.environ["LOCALAPPDATA"], r"Android\Sdk\ndk\27.0.12077973\shader-tools\windows-x86_64\glslc.exe")
    os.makedirs(outdir, exist_ok=True)
    src = open(cpp, encoding="utf-8", errors="replace").read()
    found = 0
    fails = 0
    for n, m in enumerate(ASSIGN.finditer(src), 1):
        kind = m.group(1)
        text = "".join(unescape(lit[1:-1]) for lit in ONE.findall(m.group(2)))
        found += 1
        for dialect, preamble in (("es", PREAMBLE_ES), ("core", PREAMBLE_CORE)):
            if kind == "fragment":
                whole = preamble + CUSTOM_PRELUDE + text
                stage = "frag"
            else:
                whole = preamble + CUSTOM_VERTEX_PRELUDE + text + CUSTOM_VERTEX_TAIL
                stage = "vert"
            path = os.path.join(outdir, "%d.%s.%s" % (n, dialect, stage))
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(whole)
            r = subprocess.run([glslc, "-S", "-o", "NUL", "-fshader-stage=" + stage, "-fauto-bind-uniforms",
                                "-fauto-map-locations", "--target-env=opengl", path],
                               capture_output=True, text=True)
            if r.returncode == 0:
                print("glslc ok    %s" % os.path.basename(path))
            else:
                fails += 1
                print("glslc FAIL  %s" % os.path.basename(path))
                for line in (r.stderr or r.stdout).splitlines()[:6]:
                    print("    " + line)
    if not found:
        print("(no .fragment/.vertex text found in %s)" % os.path.basename(cpp))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
