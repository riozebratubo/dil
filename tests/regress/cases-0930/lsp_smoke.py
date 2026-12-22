"""Drives `dilc --lsp` through one session: initialize, open a file with an
error, wait for its diagnostics, hover, completion, definition, formatting,
edit it clean, close it, shutdown, exit. Prints what came back.

    python tests/regress/cases-0930/lsp_smoke.py <dilc.exe> <file.dil> [more.dil ...]
"""
import json
import pathlib
import subprocess
import sys
import threading
import time
import urllib.parse

dilc = sys.argv[1]
files = [pathlib.Path(p).resolve() for p in sys.argv[2:]]

proc = subprocess.Popen([dilc, "--lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
inbox = []
lock = threading.Lock()


def reader():
    f = proc.stdout
    while True:
        headers = {}
        while True:
            line = f.readline()
            if not line:
                return
            line = line.decode("ascii", "replace").strip()
            if not line:
                break
            k, _, v = line.partition(":")
            headers[k.lower()] = v.strip()
        n = int(headers.get("content-length", 0))
        body = f.read(n)
        try:
            msg = json.loads(body.decode("utf-8"))
        except Exception as e:  # noqa
            msg = {"BAD": repr(body[:200]), "err": str(e)}
        with lock:
            inbox.append(msg)


threading.Thread(target=reader, daemon=True).start()
seq = [0]


def send(method, params, notify=False):
    msg = {"jsonrpc": "2.0", "method": method, "params": params}
    if not notify:
        seq[0] += 1
        msg["id"] = seq[0]
    b = json.dumps(msg).encode("utf-8")
    proc.stdin.write(b"Content-Length: %d\r\n\r\n" % len(b) + b)
    proc.stdin.flush()
    return msg.get("id")


def wait(pred, timeout=15):
    end = time.time() + timeout
    while time.time() < end:
        with lock:
            for m in inbox:
                if pred(m):
                    inbox.remove(m)
                    return m
        time.sleep(0.05)
    return None


def uri(p):
    # What VS Code and Zed send: the drive colon percent-encoded.
    s = p.as_posix()
    return "file:///" + urllib.parse.quote(s, safe="/")


rid = send("initialize", {"processId": None, "rootUri": uri(files[0].parent), "capabilities": {}})
print("initialize:", "ok" if wait(lambda m: m.get("id") == rid) else "NO ANSWER")
send("initialized", {}, notify=True)

for p in files:
    text = p.read_text(encoding="utf-8")
    send("textDocument/didOpen", {"textDocument": {"uri": uri(p), "languageId": "dil", "version": 1, "text": text}},
         notify=True)
    m = wait(lambda m: m.get("method") == "textDocument/publishDiagnostics")
    print("diagnostics for", p.name, "->", json.dumps(m["params"], ensure_ascii=False)[:600] if m else "NONE")

p = files[0]
u = uri(p)
for method, extra in (("textDocument/hover", {"position": {"line": 1, "character": 14}}),
                      ("textDocument/completion", {"position": {"line": 1, "character": 4}}),
                      ("textDocument/definition", {"position": {"line": 0, "character": 5}}),
                      ("textDocument/documentSymbol", {}),
                      ("textDocument/formatting", {"options": {"tabSize": 4, "insertSpaces": True}}),
                      ("textDocument/hover", {"position": {"line": 999, "character": 999}}),
                      ("textDocument/completion", {"position": {"line": -1, "character": -5}})):
    params = {"textDocument": {"uri": u}}
    params.update(extra)
    rid = send(method, params)
    m = wait(lambda m, rid=rid: m.get("id") == rid)
    print(method, extra.get("position", ""), "->", json.dumps(m, ensure_ascii=False)[:300] if m else "NO ANSWER")

# Clean it up: a fixed buffer should clear the diagnostics.
send("textDocument/didChange", {"textDocument": {"uri": u, "version": 2},
                                "contentChanges": [{"text": "U : Item {\n    property int val: 1\n}\n"}]}, notify=True)
m = wait(lambda m: m.get("method") == "textDocument/publishDiagnostics" and m["params"]["uri"] == u)
print("after fix ->", json.dumps(m["params"], ensure_ascii=False)[:300] if m else "NONE")

send("textDocument/didClose", {"textDocument": {"uri": u}}, notify=True)
rid = send("shutdown", None)
print("shutdown:", "ok" if wait(lambda m: m.get("id") == rid) else "NO ANSWER")
send("exit", None, notify=True)
try:
    print("exit code:", proc.wait(timeout=10))
except subprocess.TimeoutExpired:
    print("exit: HUNG")
    proc.kill()
with lock:
    left = [m for m in inbox if "BAD" in m]
print("malformed messages:", left)
