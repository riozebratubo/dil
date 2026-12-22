# probe_framing.py -- the JSON-RPC transport of `dilc --lsp` (dil_lsp.cpp
# reader() ~1760, JsonParser ~150, Server::run ~4100): framing edge cases,
# hostile sizes, the JSON parser's recursion, string/number ids, surrogates,
# batch requests, invalid JSON, requests before initialize / after shutdown.
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (DILC, OUT, Lsp, check, note, path_to_uri, summary, write)

FR = os.path.join(OUT, "framing")
os.makedirs(FR, exist_ok=True)


def raw_server(env=None):
    e = None
    if env:
        e = dict(os.environ)
        e.update(env)
    return subprocess.Popen([DILC, "--lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=e)


def frame(body):
    if isinstance(body, (dict, list)):
        body = json.dumps(body).encode("utf-8")
    return b"Content-Length: %d\r\n\r\n" % len(body) + body


def read_one(p, timeout=10):
    """One framed message from p.stdout, or None on EOF/timeout (blocking read with deadline via thread)."""
    import threading
    out = {}

    def rd():
        hdr = b""
        while not hdr.endswith(b"\r\n\r\n"):
            c = p.stdout.read(1)
            if not c:
                return
            hdr += c
        n = 0
        for line in hdr.split(b"\r\n"):
            if line.lower().startswith(b"content-length:"):
                n = int(line.split(b":", 1)[1].strip())
        body = p.stdout.read(n)
        try:
            out["m"] = json.loads(body)
        except Exception as ex:
            out["m"] = {"_raw": body.decode("utf-8", "replace"), "_err": str(ex)}

    t = threading.Thread(target=rd, daemon=True)
    t.start()
    t.join(timeout)
    return out.get("m")


def finish(p, timeout=10):
    try:
        p.stdin.close()
    except Exception:
        pass
    try:
        return p.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        p.kill()
        return "KILLED"


def test_split_and_multi():
    p = raw_server()
    init = frame({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"capabilities": {}}})
    # Two messages in one write, the second split across two writes with a pause.
    second = frame({"jsonrpc": "2.0", "id": "two", "method": "shutdown"})
    p.stdin.write(init + second[:20])
    p.stdin.flush()
    time.sleep(0.3)
    p.stdin.write(second[20:])
    p.stdin.flush()
    r1 = read_one(p)
    r2 = read_one(p)
    check("framing: two messages in one write, one split across writes -> both answered",
          r1 and r1.get("id") == 1 and r2 and r2.get("id") == "two", (r1 and r1.get("id"), r2 and r2.get("id")))
    check("framing: a string id is echoed as a string", r2 and r2.get("id") == "two", r2 and r2.get("id"))
    # exit after shutdown -> 0
    p.stdin.write(frame({"jsonrpc": "2.0", "method": "exit"}))
    p.stdin.flush()
    check("framing: exit after shutdown -> exit code 0", finish(p) == 0)


def test_headers():
    p = raw_server()
    body = json.dumps({"jsonrpc": "2.0", "id": 7, "method": "initialize", "params": {"capabilities": {}}}).encode()
    hdr = (b"content-type: application/vscode-jsonrpc; charset=utf-8\r\n"
           b"CONTENT-LENGTH:  %d\r\n\r\n" % len(body))
    p.stdin.write(hdr + body)
    p.stdin.flush()
    r = read_one(p)
    check("framing: lower/upper-case header names and an extra Content-Type header are fine",
          r and r.get("id") == 7, r)
    # A request with no id for a request method: treated as a notification (no answer), server alive.
    p.stdin.write(frame({"jsonrpc": "2.0", "method": "textDocument/hover", "params": {}}))
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 8, "method": "nosuch/method"}))
    p.stdin.flush()
    r = read_one(p)
    check("framing: unknown method -> error -32601 (and an id-less request was skipped quietly)",
          r and r.get("id") == 8 and (r.get("error") or {}).get("code") == -32601, r)
    # Invalid JSON: spec says -32700; the server drops it. The next request must still work.
    bad = b'{"jsonrpc": "2.0", "id": 9, "method": '
    p.stdin.write(frame(bad))
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 10, "method": "shutdown"}))
    p.stdin.flush()
    # Fix round 2026-10-20 (L-21): the server answers -32700 with a null id, then goes on.
    r = read_one(p)
    check("framing: invalid JSON gets a -32700 Parse error with a null id",
          r and r.get("id") is None and (r.get("error") or {}).get("code") == -32700, r)
    r = read_one(p)
    check("framing: ...and the server goes on (the next request is answered)", r and r.get("id") == 10, r)
    # Batch: an array of requests. JSON-RPC says answer each; LSP clients never send one.
    p2 = raw_server()
    p2.stdin.write(frame([{"jsonrpc": "2.0", "id": 11, "method": "initialize", "params": {"capabilities": {}}}]))
    p2.stdin.write(frame({"jsonrpc": "2.0", "id": 12, "method": "shutdown"}))
    p2.stdin.flush()
    r = read_one(p2)
    check("framing: each request of a batch is answered (id 11)", r and r.get("id") == 11 and "result" in r, r)
    r = read_one(p2)
    check("framing: ...and the next message is served (id 12)", r and r.get("id") == 12, r)
    finish(p)
    finish(p2)


def dead_or_hung(p, wait_s=15):
    """A fail-fast on Windows can keep the process alive for a few seconds
    while WER collects a dump; wait for the exit, then (if still alive) see
    whether it answers a request at all. Returns (exit code or None, answered)."""
    t0 = time.time()
    while time.time() - t0 < wait_s and p.poll() is None:
        time.sleep(0.2)
    code = p.poll()
    if code is not None:
        return code, False
    try:
        p.stdin.write(frame({"jsonrpc": "2.0", "id": 99, "method": "shutdown"}))
        p.stdin.flush()
    except Exception:
        return p.poll(), False
    r = read_one(p, 5)
    return p.poll(), bool(r)


def test_huge_content_length():
    for hdr in (b"Content-Length: 18446744073709551615\r\n\r\n", b"Content-Length: -5\r\n\r\n"):
        p = raw_server()
        p.stdin.write(hdr)
        p.stdin.flush()
        code, answered = dead_or_hung(p)
        note("%r: exit %r (0x%08x) answered=%r" % (hdr.split(b"\r")[0], code, (code or 0) & 0xffffffff, answered))
        check("framing: %s does not kill the server" % hdr.split(b"\r")[0].decode(), code is None and answered,
              "exit %r answered=%r" % (code, answered))
        finish(p, 3)


def test_deep_nesting():
    for depth in (2000, 20000, 200000):
        p = raw_server()
        body = (b'{"jsonrpc":"2.0","id":1,"method":"x","params":' + b"[" * depth + b"]" * depth + b"}")
        p.stdin.write(frame(body))
        p.stdin.write(frame({"jsonrpc": "2.0", "id": 2, "method": "shutdown"}))
        p.stdin.flush()
        t0 = time.time()
        r = read_one(p, 20)
        # Fix round 2026-10-20 (L-11): past 4096 levels the message is a -32700
        # (null id); the server then answers the shutdown (id 2).
        if r and r.get("id") is None and (r.get("error") or {}).get("code") == -32700:
            r = read_one(p, 20)
        code = p.poll()
        ok = bool(r) and (r.get("id") in (1, 2))
        check("framing: %d-deep nested array does not crash the server" % depth, ok,
              "answer=%r exit=%r %.1fs" % (r and r.get("id"), code, time.time() - t0))
        finish(p, 3)


def test_surrogates_and_positions():
    log = open(os.path.join(OUT, "framing_surrogates.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=FR)
        # Non-BMP in the text (json.dumps sends it as 😀), error after it on the same line.
        path = os.path.join(FR, "emoji.dil")
        line2 = '    property string e: "\U0001F600é\t" + nosuch'
        text = "Emoji : Item {\n" + line2 + "\n}\n"
        write(path, text)
        lsp.did_open(path, text)
        d = lsp.diags_for("emoji.dil", timeout=30)["diagnostics"]
        exp_char = len(line2[:line2.index("nosuch")].encode("utf-16-le")) // 2
        got = [(x["range"]["start"]["line"], x["range"]["start"]["character"]) for x in d]
        check("utf16: diagnostic column after a non-BMP char, an e-acute and a tab is in UTF-16 units",
              (1, exp_char) in got, "expected (1,%d) got %r msgs=%r" % (exp_char, got, [x["message"][:60] for x in d]))
        # Hover on `nosuch` by UTF-16 position must land on it.
        h = lsp.request("textDocument/hover", {"textDocument": {"uri": path_to_uri(path)},
                                               "position": {"line": 1, "character": exp_char + 2}})
        # (nosuch is unknown -> null hover is fine; the point is no crash and no mis-slice)
        note("hover on nosuch -> %r" % (h.get("result"),))
        # The same text sent with raw UTF-8 (ensure_ascii=False) must give the same column.
        path2 = os.path.join(FR, "emoji_raw.dil")
        write(path2, text)
        body = json.dumps({"jsonrpc": "2.0", "method": "textDocument/didOpen",
                           "params": {"textDocument": {"uri": path_to_uri(path2), "languageId": "dil",
                                                       "version": 1, "text": text}}}, ensure_ascii=False)
        lsp.send_raw(body.encode("utf-8"))
        d2 = lsp.diags_for("emoji_raw.dil", timeout=30)["diagnostics"]
        got2 = [(x["range"]["start"]["line"], x["range"]["start"]["character"]) for x in d2]
        check("utf16: raw UTF-8 and \\u-escaped text agree on the column", got == got2, (got, got2))
        # A lone high surrogate and a high surrogate followed by a non-low escape.
        path3 = os.path.join(FR, "lone.dil")
        for i, bad in enumerate(['"\\ud800"', '"\\ud800\\u0041"', '"\\udc00"']):
            body = ('{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"%s",'
                    '"languageId":"dil","version":%d,"text":"Lone : Item {\\n    property string s: %s\\n}\\n"}}}'
                    % (path_to_uri(path3), i + 1, bad.replace('"', '\\"')))
            lsp.send_raw(body.encode("utf-8"))
            r = lsp.request("textDocument/documentSymbol", {"textDocument": {"uri": path_to_uri(path3)}})
            check("surrogates: %s in a string does not break the server (documentSymbol answers)" % bad,
                  "result" in r, str(r)[:120])
        # A huge number as id -> the echo must still be the same number.
        r = lsp.request("shutdown")
        lsp.notify("exit")
        code = lsp.finish()
        check("surrogates probe: clean exit", code == 0, code)
    finally:
        lsp.kill()
        log.close()


def test_id_edge_cases():
    p = raw_server()
    p.stdin.write(frame(b'{"jsonrpc":"2.0","id":1e30,"method":"initialize","params":{"capabilities":{}}}'))
    p.stdin.write(frame(b'{"jsonrpc":"2.0","id":null,"method":"shutdown"}'))
    p.stdin.flush()
    r1 = read_one(p)
    r2 = read_one(p)
    note("id 1e30 echoed as %r; id null echoed as %r" % (r1 and r1.get("id"), r2 and ("id" in r2 and r2["id"])))
    check("ids: id 1e30 is echoed as a number near 1e30 (not a wrapped long long)",
          r1 is not None and isinstance(r1.get("id"), (int, float)) and abs(r1.get("id")) > 1e29,
          r1 and r1.get("id"))
    finish(p)
    # Requests before initialize are served (spec: -32002); after shutdown too (spec: InvalidRequest).
    p = raw_server()
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 1, "method": "workspace/symbol", "params": {"query": "x"}}))
    p.stdin.flush()
    r = read_one(p)
    note("request before initialize -> %r" % (r and ("result" in r, r.get("error")),))
    # Fix round 2026-10-20 (L-21): -32002 before initialize, -32600 after shutdown.
    check("protocol: a request before initialize gets -32002", r and (r.get("error") or {}).get("code") == -32002, r)
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 4, "method": "initialize", "params": {"capabilities": {}}}))
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 2, "method": "shutdown"}))
    p.stdin.write(frame({"jsonrpc": "2.0", "id": 3, "method": "workspace/symbol", "params": {"query": "x"}}))
    p.stdin.flush()
    read_one(p)
    read_one(p)
    r3 = read_one(p)
    note("request after shutdown -> %r" % (r3 and ("result" in r3, r3.get("error")),))
    check("protocol: a request after shutdown gets -32600", r3 and r3.get("id") == 3 and
          (r3.get("error") or {}).get("code") == -32600, r3)
    finish(p)


def main():
    test_split_and_multi()
    test_headers()
    test_huge_content_length()
    test_deep_nesting()
    test_surrogates_and_positions()
    test_id_edge_cases()
    return summary("framing")


if __name__ == "__main__":
    sys.exit(main())
