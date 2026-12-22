"""Tiny exact-replacement helper for this fix round: keeps each file's line
endings, asserts every old text occurs exactly once (or `count` times), and
skips an edit already applied (new text present, old absent)."""


class Patch:
    def __init__(self, path):
        self.path = path
        raw = open(path, encoding='utf-8', newline='').read()
        self.crlf = '\r\n' in raw
        self.s = raw.replace('\r\n', '\n')

    def r(self, old, new, count=1):
        n = self.s.count(old)
        # Applied already: the new text is there (an edit that keeps the old
        # text inside the new would otherwise be applied a second time).
        # Only when the old text is gone, or the new text holds it (an edit that
        # appends): a new text that happens to occur elsewhere is not proof.
        if new in self.s and (n == 0 or old in new):
            print('  (already) ' + old.strip().splitlines()[0][:60])
            return
        assert n == count, '%s: expected %d of %r, found %d' % (self.path, count, old[:80], n)
        self.s = self.s.replace(old, new)

    def save(self):
        t = self.s.replace('\n', '\r\n') if self.crlf else self.s
        open(self.path, 'w', encoding='utf-8', newline='').write(t)
        print('patched', self.path)
