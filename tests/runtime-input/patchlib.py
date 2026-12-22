# Shared by the v5 patch scripts: exact-text replacement that refuses to guess.
# Every anchor must occur exactly once, or the script stops before writing.
import io

ROOT = '.'

def patch(path, pairs):
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    for i, (old, new) in enumerate(pairs):
        n = s.count(old)
        assert n == 1, '%s: anchor %d found %d times:\n%s' % (path, i, n, old[:200])
        s = s.replace(old, new, 1)
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)

def patch_all(path, old, new, expect=None):
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    n = s.count(old)
    assert n > 0 and (expect is None or n == expect), '%s: %d occurrences of %r' % (path, n, old[:80])
    s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path, '(%d)' % n)

def write(path, text):
    io.open(ROOT + path, 'w', encoding='utf-8', newline='\n').write(text)
    print('wrote', path)

def patch_multi(path, items):
    # items: (old, new, count). Every count is checked before anything is
    # written, so a file is either fully patched or left alone.
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    for i, (old, new, count) in enumerate(items):
        n = s.count(old)
        assert n == count, '%s: item %d found %d times, expected %d:\n%s' % (path, i, n, count, old[:200])
        s = s.replace(old, new)
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)
