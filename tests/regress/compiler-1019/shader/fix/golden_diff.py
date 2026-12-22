"""dilc review 2026-10-19, fix round (area `shader`): what the fixes changed in
tools/linux/hlsl-cases-golden, ignoring line ends (the checkout has CRLF) and
the helper block the fix round added to both HLSL preludes (kHelpers). What
is left is printed as a unified diff, for reading before the goldens are
recaptured (tools/linux/hlsl-identity.sh capture).

    python -I golden_diff.py <dilc.exe>
"""
import difflib
import glob
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", ".."))
GOLDEN = os.path.join(ROOT, "tools", "linux", "hlsl-cases-golden")
INPUTS = sorted(glob.glob(os.path.join(ROOT, "tools", "windows", "hlsl-cases", "ok_*.dil"))) + [
    os.path.join(ROOT, "dil", "controls", "common", "checkers.dil"),
    os.path.join(ROOT, "dil", "controls", "common", "saturation_lightness_picker.dil"),
    os.path.join(ROOT, "samples", "effects", "effects.dil"),
    os.path.join(ROOT, "samples", "demo", "main_screen.dil"),
]


def norm(text):
    lines = text.replace("\r\n", "\n").split("\n")
    return [l for l in lines if not (l.startswith(("float  dil_sign", "float2 dil_sign", "float3 dil_sign",
                                                    "float4 dil_sign", "float  dil_normalize")) or
                                     " dil_asinh(" in l or " dil_acosh(" in l or " dil_atanh(" in l)]


def main():
    dilc = os.path.abspath(sys.argv[1])
    work = os.path.join(ROOT, "build", "fix1019-shader", "golden")
    shutil.rmtree(work, ignore_errors=True)
    changed = 0
    for f in INPUTS:
        name = os.path.splitext(os.path.basename(f))[0]
        out = os.path.join(work, name)
        subprocess.run([dilc, f, "-o", os.path.join(out, "gen"), "--namespace", "cases", "--hlsl-dump",
                        os.path.join(out, "hlsl")], capture_output=True)
        for g in sorted(glob.glob(os.path.join(GOLDEN, name, "*.hlsl"))):
            mine = os.path.join(out, "hlsl", os.path.basename(g))
            a = norm(open(g, encoding="utf-8").read())
            b = norm(open(mine, encoding="utf-8").read()) if os.path.exists(mine) else ["(missing)"]
            if a != b:
                changed += 1
                print("=== %s/%s" % (name, os.path.basename(g)))
                for l in difflib.unified_diff(a, b, lineterm="", n=1):
                    print(l)
        extra = set(os.listdir(os.path.join(out, "hlsl"))) - set(os.listdir(os.path.join(GOLDEN, name))) \
            if os.path.isdir(os.path.join(out, "hlsl")) else set()
        for e in sorted(extra):
            print("=== %s/%s: new (not in the golden)" % (name, e))
    print("%d golden file(s) differ beyond the helper block" % changed)


if __name__ == "__main__":
    main()
