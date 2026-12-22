"""dilc compiler review 2026-10-19, area `shader`: the VERTEX stage's SPIR-V and
MSL never reach a file -- translate_shader_vertex() only stores them for
--spirv-embed / --msl-embed -- so this reads a <name>.dil.cpp generated with
both embed flags, pulls every `static const unsigned kSpirv[] = {...}` array
and `static const char kMsl[] = "..."` literal out, writes them next to each
other as <n>.spv / <n>.metal, and runs spirv-val (vulkan1.0) and spirv-dis on
each module. Fragment modules come out too, so the count says whether the
vertex stage was carried at all.

    python -I embed_check.py <name>.dil.cpp <out dir>
"""
import os
import re
import struct
import subprocess
import sys

SPV = re.compile(r"static const unsigned kSpirv\[\] = \{([^}]*)\};")
MSL = re.compile(r'static const char kMsl\[\] = ((?:"(?:[^"\\\n]|\\.)*"\s*)+);')
LIT = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
SIMPLE = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "'": "'", "?": "?", "0": "\0"}


def unescape(s):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c != "\\":
            out.append(c)
            i += 1
            continue
        i += 1
        c = s[i]
        if c == "x":
            j = i + 1
            while j < len(s) and s[j] in "0123456789abcdefABCDEF":
                j += 1
            out.append(chr(int(s[i + 1:j], 16)))
            i = j
        elif c in "1234567" or (c == "0" and i + 1 < len(s) and s[i + 1] in "01234567"):
            j = i
            while j < len(s) and j < i + 3 and s[j] in "01234567":
                j += 1
            out.append(chr(int(s[i:j], 8)))
            i = j
        else:
            out.append(SIMPLE.get(c, "\\" + c))
            i += 1
    return "".join(out)


def main():
    cpp, outdir = sys.argv[1], sys.argv[2]
    tools = os.environ.get("NDK_SHADER_TOOLS") or os.path.join(
        os.environ["LOCALAPPDATA"], r"Android\Sdk\ndk\27.0.12077973\shader-tools\windows-x86_64")
    os.makedirs(outdir, exist_ok=True)
    src = open(cpp, encoding="utf-8", errors="replace").read()
    n = 0
    bad = 0
    for m in SPV.finditer(src):
        n += 1
        words = [int(w.strip().rstrip("u"), 10) for w in m.group(1).split(",") if w.strip()]
        path = os.path.join(outdir, "%d.spv" % n)
        with open(path, "wb") as f:
            f.write(struct.pack("<%dI" % len(words), *words))
        subprocess.run([os.path.join(tools, "spirv-dis.exe"), path, "-o", path + ".dis"], capture_output=True)
        r = subprocess.run([os.path.join(tools, "spirv-val.exe"), "--target-env", "vulkan1.0", path],
                           capture_output=True, text=True)
        stage = "?"
        try:
            dis = open(path + ".dis", encoding="utf-8", errors="replace").read()
            stage = "Vertex" if "OpEntryPoint Vertex" in dis else "Fragment" if "OpEntryPoint Fragment" in dis else "?"
        except OSError:
            pass
        if r.returncode == 0:
            print("embedded spirv-val ok   %d.spv (%s)" % (n, stage))
        else:
            bad += 1
            print("embedded spirv-val FAIL %d.spv (%s)" % (n, stage))
            for line in (r.stderr or r.stdout).splitlines()[:4]:
                print("    " + line)
    k = 0
    for m in MSL.finditer(src):
        k += 1
        text = "".join(unescape(x) for x in LIT.findall(m.group(1)))
        path = os.path.join(outdir, "%d.metal" % k)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        kind = "vertex" if "\nvertex " in text else "fragment"
        print("embedded msl written    %d.metal (%s)" % (k, kind))
    if not n and not k:
        print("(no embedded SPIR-V / MSL in %s)" % os.path.basename(cpp))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
