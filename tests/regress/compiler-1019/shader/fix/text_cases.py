"""dilc review 2026-10-19, fix round (area `shader`): regression cases that
look INSIDE what each backend gets, which the suites (hlsl-cases.ps1 with fxc,
spirv-cases.sh with spirv-val) cannot: the GL text the runtime compiles, the
HLSL, the MSL.

Every fix/text-cases/*.dil is compiled once by dilc with --hlsl-dump,
--hlsl-fxc, --spirv and --msl. Its header says what must hold:

    // expect: ok                 dilc exits 0 (anything else: the text dilc
                                  must print, as the suites read it)
    // gl: has <text>             a GL text (.fragment / .vertex in the
    // gl: lacks <text>           generated C++) contains / does not contain it
    // hlsl: has|lacks <text>     the same for the HLSL dumps (hlsl*.hlsl)
    // msl: has|lacks <text>      the same for the MSL dumps (*.metal)
    // spv: <n>                   that many .spv modules were written

and, for an ok case, every GL text compiles with the NDK's glslc (310 es and
330 core, wrapped as dil/render/dil_gl.cpp wraps it -- gles_check.py) and
every module passes spirv-val (fxc already ran inside dilc).

    python -I text_cases.py <dilc.exe> [filter]
"""
import glob
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import gles_check  # noqa: E402  (the review's GL wrapper and literal decoder)

ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", ".."))
NT = os.path.join(os.environ.get("LOCALAPPDATA", ""), r"Android\Sdk\ndk\27.0.12077973\shader-tools\windows-x86_64")
GLSLC = os.environ.get("GLSLC") or os.path.join(NT, "glslc.exe")
SPIRV_VAL = os.environ.get("SPIRV_VAL") or os.path.join(NT, "spirv-val.exe")


def find_fxc():
    hits = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe"))
    return hits[-1] if hits else None


def gl_texts(cpp):
    src = open(cpp, encoding="utf-8", errors="replace").read()
    out = []
    for m in gles_check.ASSIGN.finditer(src):
        text = "".join(gles_check.unescape(lit[1:-1]) for lit in gles_check.ONE.findall(m.group(2)))
        out.append((m.group(1), text))
    return out


def glslc_ok(kind, text, path):
    fails = []
    for dialect, pre in (("es", gles_check.PREAMBLE_ES), ("core", gles_check.PREAMBLE_CORE)):
        if kind == "fragment":
            whole, stage = pre + gles_check.CUSTOM_PRELUDE + text, "frag"
        else:
            whole, stage = pre + gles_check.CUSTOM_VERTEX_PRELUDE + text + gles_check.CUSTOM_VERTEX_TAIL, "vert"
        p = "%s.%s.%s" % (path, dialect, stage)
        with open(p, "w", encoding="utf-8", newline="\n") as f:
            f.write(whole)
        r = subprocess.run([GLSLC, "-S", "-o", "NUL", "-fshader-stage=" + stage, "-fauto-bind-uniforms",
                            "-fauto-map-locations", "--target-env=opengl", p], capture_output=True, text=True)
        if r.returncode != 0:
            fails.append("glslc %s: %s" % (os.path.basename(p), (r.stderr or r.stdout).strip().splitlines()[:3]))
    return fails


def main():
    dilc = os.path.abspath(sys.argv[1])
    filt = sys.argv[2] if len(sys.argv) > 2 else ""
    fxc = find_fxc()
    work = os.path.join(ROOT, "build", "fix1019-shader", "text-cases")
    passed = failed = 0
    for case in sorted(glob.glob(os.path.join(HERE, "text-cases", "*.dil"))):
        name = os.path.splitext(os.path.basename(case))[0]
        if filt and filt not in name:
            continue
        lines = open(case, encoding="utf-8").read().splitlines()
        m = re.match(r"^// expect: (.*)$", lines[0])
        if not m:
            print("%s: no '// expect:' line" % name)
            sys.exit(2)
        expect = m.group(1).strip()
        checks = []
        for ln in lines[1:]:
            c = re.match(r"^// (gl|hlsl|msl): (has|lacks) (.*)$", ln)
            if c:
                checks.append((c.group(1), c.group(2), c.group(3)))
            c = re.match(r"^// spv: (\d+)$", ln)
            if c:
                checks.append(("spv", "count", c.group(1)))
        out = os.path.join(work, name)
        shutil.rmtree(out, ignore_errors=True)
        os.makedirs(os.path.join(out, "gen"))
        cmd = [dilc, case, "-o", os.path.join(out, "gen"), "--namespace", "cases",
               "--hlsl-dump", os.path.join(out, "hlsl"), "--spirv", os.path.join(out, "spv"),
               "--msl", os.path.join(out, "msl")]
        if fxc:
            cmd += ["--hlsl-fxc", fxc]
        r = subprocess.run(cmd, capture_output=True, text=True)
        log = r.stdout + r.stderr
        problems = []
        if expect == "ok":
            if r.returncode != 0:
                problems.append("dilc exit %d: %s" % (r.returncode, log.strip().splitlines()[:4]))
        elif r.returncode == 0 or expect not in log:
            problems.append("expected `%s`; dilc exit %d: %s" % (expect, r.returncode, log.strip().splitlines()[:4]))
        texts = {"gl": "", "hlsl": "", "msl": ""}
        cpp = os.path.join(out, "gen", name + ".dil.cpp")
        if os.path.exists(cpp):
            for k, (kind, text) in enumerate(gl_texts(cpp), 1):
                texts["gl"] += text + "\n"
                if expect == "ok":
                    problems += glslc_ok(kind, text, os.path.join(out, "gl%d" % k))
        for h in glob.glob(os.path.join(out, "hlsl", "*.hlsl")):
            texts["hlsl"] += open(h, encoding="utf-8").read() + "\n"
        for h in glob.glob(os.path.join(out, "msl", "*.metal")):
            texts["msl"] += open(h, encoding="utf-8").read() + "\n"
        spvs = glob.glob(os.path.join(out, "spv", "*.spv"))
        if expect == "ok":
            for s in spvs:
                v = subprocess.run([SPIRV_VAL, "--target-env", "vulkan1.0", s], capture_output=True, text=True)
                if v.returncode != 0:
                    problems.append("spirv-val %s: %s" % (os.path.basename(s), (v.stderr or v.stdout).strip()[:200]))
        for where, how, what in checks:
            if where == "spv":
                if len(spvs) != int(what):
                    problems.append("%d .spv written, expected %s" % (len(spvs), what))
                continue
            present = what in texts[where]
            if (how == "has") != present:
                problems.append("%s %s `%s`" % (where, "lacks" if how == "has" else "has", what))
        if problems:
            failed += 1
            print("%-40s FAIL" % name)
            for p in problems:
                print("    " + str(p))
        else:
            passed += 1
            print("%-40s ok" % name)
    print("%d passed, %d failed" % (passed, failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
