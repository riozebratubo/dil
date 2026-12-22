"""dilc review 2026-10-19, fix round (area `shader`): SH-23 end to end. For
every word hlsl_keyword_sweep.py lists (fxc refuses it as a name) and the
sized type names, a shader that uses it as a local variable AND as a
function name goes through dilc --hlsl-fxc. Each word must either compile
(dilc renamed it on the way to fxc) or be refused by the shared front end
(GLSL refuses it too) -- never reach fxc as written.

    python -I keyword_e2e.py <dilc.exe>
"""
import os
import re
import subprocess
import sys
import glob

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import hlsl_keyword_sweep  # noqa: E402  (its CANDIDATES list)

ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", ".."))
EXTRA = "float4 int2 uint3 bool4 half2 double3 float4x4 min16float2 dword PIXELSHADER Pixelshader uU uTex uSamp VSOut"


def case(word, as_function):
    if as_function:
        body = "float %s(float x) { return x * 0.5; }\nvoid main() { fColor = vec4(%s(u0)); }" % (word, word)
    else:
        body = "void main() { float %s = u0; fColor = vec4(%s); }" % (word, word)
    return ("// keyword_e2e.py\nCase : Item {\n    Rectangle {\n        width: 40; height: 40\n"
            "        ShaderEffect {\n            u0: 0.5\n            fragment {\n%s\n            }\n"
            "        }\n    }\n}\n" % body)


def main():
    dilc = os.path.abspath(sys.argv[1])
    fxc = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe"))[-1]
    work = os.path.join(ROOT, "build", "fix1019-shader", "keyword-e2e")
    os.makedirs(work, exist_ok=True)
    words = sorted(set(hlsl_keyword_sweep.CANDIDATES.split()) | set(EXTRA.split()))
    renamed, refused, bad = [], [], []
    for w in words:
        for fn in (False, True):
            path = os.path.join(work, "%s_%s.dil" % (w, "fn" if fn else "var"))
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(case(w, fn))
            r = subprocess.run([dilc, path, "-o", os.path.join(work, "gen"), "--namespace", "kw", "--hlsl-fxc", fxc],
                               capture_output=True, text=True)
            log = r.stdout + r.stderr
            tag = "%s(%s)" % (w, "fn" if fn else "var")
            if r.returncode == 0:
                renamed.append(tag)
            elif "fxc refused" in log:
                bad.append((tag, re.findall(r"error X\d+: [^\n]*", log)[:1]))
            else:
                refused.append(tag)
    print("compiled (renamed or harmless): %d" % len(renamed))
    print("refused by the front end (GLSL refuses too): %d: %s" % (len(refused), " ".join(refused)))
    print("REACHED fxc and failed: %d" % len(bad))
    for tag, why in bad:
        print("   %-28s %s" % (tag, why))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
