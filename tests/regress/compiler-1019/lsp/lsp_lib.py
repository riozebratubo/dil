# tool_lsp_lib.py -- speak JSON-RPC (Content-Length framed) to `dilc --lsp`.
# Pass 2 compiler review probes, 2026-10-18. Used by the tool_lsp_*.py probes.
import json
import os
import subprocess
import threading
import time

# DILC_EXE overrides, so the fix rounds can point the probes at their own
# build without touching build\dilc (dilc review pass 2 fixes, 2026-10-19).
DILC = os.environ.get("DILC_EXE", r"build\dilc\bin\dilc.exe")


class Lsp:
    def __init__(self, extra_args=None, log=None, env=None):
        args = [DILC, "--lsp"] + (extra_args or [])
        run_env = None
        if env:
            run_env = dict(os.environ)
            run_env.update(env)
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, env=run_env)
        self.msgs = []          # every message received, in order
        self.lock = threading.Lock()
        self.next_id = 1
        self.log = log
        self.reader = threading.Thread(target=self._read_loop, daemon=True)
        self.reader.start()

    def _read_loop(self):
        f = self.p.stdout
        buf = b""
        while True:
            # headers
            length = None
            while True:
                nl = buf.find(b"\n")
                while nl < 0:
                    chunk = f.read(1)
                    if not chunk:
                        return
                    buf += chunk
                    nl = buf.find(b"\n")
                line = buf[:nl].rstrip(b"\r")
                buf = buf[nl + 1:]
                if not line:
                    break
                low = line.lower()
                if low.startswith(b"content-length:"):
                    length = int(line.split(b":", 1)[1].strip())
            if length is None:
                continue
            while len(buf) < length:
                chunk = f.read(length - len(buf))
                if not chunk:
                    return
                buf += chunk
            body, buf = buf[:length], buf[length:]
            try:
                msg = json.loads(body.decode("utf-8", "replace"))
            except Exception as e:
                msg = {"_parse_error": str(e), "_raw": body.decode("utf-8", "replace")}
            if self.log:
                self.log.write("<< " + json.dumps(msg)[:800] + "\n")
                self.log.flush()
            with self.lock:
                self.msgs.append(msg)

    def send_raw(self, body_bytes):
        header = ("Content-Length: %d\r\n\r\n" % len(body_bytes)).encode()
        self.p.stdin.write(header + body_bytes)
        self.p.stdin.flush()

    def send(self, msg):
        if self.log:
            self.log.write(">> " + json.dumps(msg)[:800] + "\n")
            self.log.flush()
        self.send_raw(json.dumps(msg).encode("utf-8"))

    def notify(self, method, params=None):
        m = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            m["params"] = params
        self.send(m)

    def request(self, method, params=None, timeout=15):
        rid = self.next_id
        self.next_id += 1
        m = {"jsonrpc": "2.0", "id": rid, "method": method}
        if params is not None:
            m["params"] = params
        self.send(m)
        return self.wait(lambda x: x.get("id") == rid and ("result" in x or "error" in x),
                         timeout, "response to %s (id %d)" % (method, rid))

    def mark(self):
        """Index of the next message: pass it as `since` to wait()/diags_for() so a
        later publish for the same URI is not mistaken for an earlier one
        (compiler review 2026-10-19: the pass-2 copy scanned from 0 every time)."""
        with self.lock:
            return len(self.msgs)

    def wait(self, pred, timeout=15, what="message", since=0):
        end = time.time() + timeout
        seen = since
        while time.time() < end:
            with self.lock:
                while seen < len(self.msgs):
                    m = self.msgs[seen]
                    seen += 1
                    if pred(m):
                        return m
            time.sleep(0.02)
        raise TimeoutError("timed out waiting for " + what)

    def diags_for(self, uri_tail, timeout=20, since=0):
        """Diagnostics for a URI ending in uri_tail. Pass a full path (anything
        with a drive letter or a slash) to match that file exactly: every
        publish_all() resends every file, so a bare `main.dil` can match another
        open main.dil first (compiler review 2026-10-19)."""
        if ":" in uri_tail or "/" in uri_tail or "\\" in uri_tail:
            if not uri_tail.startswith("file://"):
                uri_tail = path_to_uri(uri_tail)
            want = uri_tail.lower()

            def pred(m):
                return (m.get("method") == "textDocument/publishDiagnostics"
                        and m["params"]["uri"].lower() == want)
        else:
            def pred(m):
                if m.get("method") != "textDocument/publishDiagnostics":
                    return False
                return m["params"]["uri"].lower().endswith(uri_tail.lower())
        return self.wait(pred, timeout, "diagnostics for " + uri_tail, since)["params"]

    def initialize(self, root=None):
        params = {"processId": os.getpid(), "capabilities": {}}
        if root:
            params["rootUri"] = path_to_uri(root)
        return self.request("initialize", params)

    def did_open(self, path, text, version=1, language="dil"):
        self.notify("textDocument/didOpen", {"textDocument": {
            "uri": path_to_uri(path), "languageId": language,
            "version": version, "text": text}})

    def did_change_full(self, path, text, version):
        self.notify("textDocument/didChange", {
            "textDocument": {"uri": path_to_uri(path), "version": version},
            "contentChanges": [{"text": text}]})

    def shutdown_exit(self, timeout=10):
        try:
            self.request("shutdown", timeout=timeout)
            self.notify("exit")
        except Exception:
            pass
        return self.finish(timeout)

    def finish(self, timeout=10):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        try:
            code = self.p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            self.p.kill()
            code = "KILLED after %ss" % timeout
        return code

    def kill(self):
        try:
            self.p.kill()
        except Exception:
            pass


def path_to_uri(path):
    p = path.replace("\\", "/")
    out = "file:///"
    for ch in p:
        if ch.isalnum() or ch in "/-_.~:":
            out += ch
        else:
            out += "".join("%%%02X" % b for b in ch.encode("utf-8"))
    return out
