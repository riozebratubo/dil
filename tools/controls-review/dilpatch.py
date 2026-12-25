# A small exact-text patcher for the controls' .dil files, kept from the
# controls review of 2026-12-24: each replacement must match exactly once (or
# the count given), and a file keeps the line endings it had.
#
#     from dilpatch import Patch
#     with Patch("dil/controls/common/dial.dil") as p:
#         p.rep("old text", "new text")
import io


class Patch:
    def __init__(self, path):
        self.path = path

    def __enter__(self):
        raw = io.open(self.path, encoding="utf-8", newline="").read()
        self.crlf = "\r\n" in raw
        self.text = raw.replace("\r\n", "\n")
        return self

    def rep(self, old, new, count=1):
        found = self.text.count(old)
        if found != count:
            raise SystemExit("%s: %d matches (wanted %d) of:\n%s" % (self.path, found, count, old))
        self.text = self.text.replace(old, new)

    def has(self, old):
        return old in self.text

    def __exit__(self, kind, value, trace):
        if kind is None:
            out = self.text.replace("\n", "\r\n") if self.crlf else self.text
            io.open(self.path, "w", encoding="utf-8", newline="").write(out)
        return False
