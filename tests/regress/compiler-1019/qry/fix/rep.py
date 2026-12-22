# Exact-text replacement helper for the qry fix round: rep.py <file> <edits.py>
# edits.py defines EDITS = [(old, new), ...]; each old must occur exactly once.
import sys

path, edits_path = sys.argv[1], sys.argv[2]
ns = {}
exec(open(edits_path, encoding='utf-8').read(), ns)
s = open(path, encoding='utf-8').read()
for old, new in ns[sys.argv[3] if len(sys.argv) > 3 else 'EDITS']:
    n = s.count(old)
    if n != 1:
        print('FAIL: %d occurrences of:\n%s' % (n, old[:300]))
        sys.exit(1)
    s = s.replace(old, new)
open(path, 'w', encoding='utf-8', newline='').write(s)
print('ok')
