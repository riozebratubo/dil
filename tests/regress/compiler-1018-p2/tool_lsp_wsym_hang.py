# tool_lsp_wsym_hang.py -- reproduce the workspace/symbol hang in isolation.
# Usage: python tool_lsp_wsym_hang.py [rootdir]
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tool_lsp_lib import Lsp

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out-tool")
os.makedirs(OUT, exist_ok=True)


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else HERE
    log = open(os.path.join(OUT, "lsp_wsym_hang.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=root)
        t0 = time.time()
        try:
            r = lsp.request("workspace/symbol", {"query": "zzz_nothing"}, timeout=10)
            print("answered in %.1fs: %r" % (time.time() - t0, str(r)[:150]))
        except TimeoutError:
            alive = lsp.p.poll() is None
            print("TIMED OUT after 10s; process alive=%r returncode=%r" % (alive, lsp.p.returncode))
            # is it still answering anything? (should be same thread -> no)
            try:
                lsp.request("some/unknown", {}, timeout=5)
                print("...but still answers other requests (worker stuck, not main)")
            except TimeoutError:
                print("...and does not answer other requests: MAIN THREAD STUCK")
        code = lsp.shutdown_exit(timeout=5)
        print("exit code: %r" % code)
    finally:
        lsp.kill()
        log.close()


if __name__ == "__main__":
    main()
