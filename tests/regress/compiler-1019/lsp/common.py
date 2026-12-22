# common.py -- shared bits for the dilc --lsp review probes (compiler review
# 2026-10-19, area `lsp`). Points lsp_lib (a copy of the pass-2 harness) at
# build\dilc-host\dilc.exe unless DILC_EXE says otherwise, keeps every output
# under build\compiler-1019\lsp, and offers a few helpers the probes share.
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))   # the repo
os.environ.setdefault("DILC_EXE", os.path.join(ROOT, "build", "dilc-host", "dilc.exe"))
sys.path.insert(0, HERE)
from lsp_lib import Lsp, path_to_uri, DILC   # noqa: E402

try:   # the probes print paths with accents and CJK letters; the console may be cp1252
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

OUT = os.path.join(ROOT, "build", "compiler-1019", "lsp")
CONTROLS = os.path.join(ROOT, "dil", "controls")
os.makedirs(OUT, exist_ok=True)

results = []


def check(name, cond, detail=""):
    results.append(("PASS" if cond else "FAIL", name, detail))
    print(("PASS " if cond else "FAIL ") + name + ("  -- " + str(detail)[:400] if detail else ""), flush=True)
    return cond


def note(text):
    results.append(("NOTE", text, ""))
    print("NOTE " + text, flush=True)


def summary(tag):
    fails = [r for r in results if r[0] == "FAIL"]
    print("\n%s: %d checks, %d FAIL" % (tag, len([r for r in results if r[0] != "NOTE"]), len(fails)))
    with open(os.path.join(OUT, tag + ".results.txt"), "w", encoding="utf-8") as f:
        for r in results:
            f.write("%s %s %s\n" % r)
    return 1 if fails else 0


def write(path, text, binary=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if binary:
        with open(path, "wb") as f:
            f.write(text)
    else:
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(text)
    return text


def read(path):
    with open(path, "r", encoding="utf-8", newline="") as f:
        return f.read()


def utf16_col(line_text, byte_prefix):
    """UTF-16 units before `byte_prefix` (a str prefix of the line)."""
    return len(byte_prefix.encode("utf-16-le")) // 2


def find_pos(text, needle, nth=0):
    """(line, utf16 character) of the nth occurrence of needle in text."""
    at = -1
    for _ in range(nth + 1):
        at = text.find(needle, at + 1)
        if at < 0:
            raise ValueError("not found: " + needle)
    before = text[:at]
    line = before.count("\n")
    col_text = before.rsplit("\n", 1)[-1]
    return line, utf16_col(col_text, col_text)


class PMC_EX(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t),
                ("PrivateUsage", ctypes.c_size_t)]


def mem_mb(pid):
    """(working set MB, private bytes MB) of a process, via psapi."""
    k32 = ctypes.windll.kernel32
    h = k32.OpenProcess(0x1000 | 0x0010, False, pid)
    if not h:
        return (-1, -1)
    pmc = PMC_EX()
    pmc.cb = ctypes.sizeof(pmc)
    ok = ctypes.windll.psapi.GetProcessMemoryInfo(h, ctypes.byref(pmc), pmc.cb)
    k32.CloseHandle(h)
    if not ok:
        return (-1, -1)
    return (pmc.WorkingSetSize / 1048576.0, pmc.PrivateUsage / 1048576.0)


def run_dilc(args, timeout=120, cwd=None):
    """Runs dilc with args; returns (code, combined output, seconds)."""
    t0 = time.time()
    p = subprocess.run([DILC] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout, cwd=cwd)
    return p.returncode, p.stdout.decode("utf-8", "replace"), time.time() - t0


def quiet(lsp, idle_s, timeout_s, method="textDocument/publishDiagnostics"):
    """Waits until no `method` notification arrived for idle_s; returns (count seen, seconds)."""
    t0 = time.time()
    last = t0
    seen = 0
    with lsp.lock:
        base = len(lsp.msgs)
    while time.time() - t0 < timeout_s:
        with lsp.lock:
            new = lsp.msgs[base:]
            base = len(lsp.msgs)
        for m in new:
            if m.get("method") == method:
                seen += 1
                last = time.time()
        if time.time() - last >= idle_s:
            break
        time.sleep(0.05)
    return seen, time.time() - t0
