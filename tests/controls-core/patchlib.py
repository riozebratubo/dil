"""Exact-text replacement for the v9 and v10 patch scripts. Patterns must be raw strings
(r'''...''') so a C++ "\n" stays a backslash and an n."""
import sys

class Patch:
    def __init__(self, path):
        self.path = path
        with open(path, encoding='utf-8') as f:
            self.s = f.read()

    def rep(self, old, new, count=1):
        n = self.s.count(old)
        if n != count:
            sys.exit('%s: expected %d match(es), found %d for:\n%s' % (self.path, count, n, old[:300]))
        if new in self.s and new != old and old not in new and new not in old:
            sys.exit('%s: replacement already present:\n%s' % (self.path, new[:200]))
        self.s = self.s.replace(old, new)

    def save(self):
        with open(self.path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(self.s)
