# Prints each line version_refs.py found with the lines around it, so it can be
# reworded in context.
#
#   python tests/runtime-platform/show_refs.py [first] [count]
import re, sys

sys.path.insert(0, __file__.rsplit('/', 1)[0].rsplit('\\', 1)[0])
import version_refs

SKIP = re.compile(r'signing|Per-monitor v2|tools.dil-v')

first = int(sys.argv[1]) if len(sys.argv) > 1 else 0
count = int(sys.argv[2]) if len(sys.argv) > 2 else 1000

hits = [h for h in version_refs.scan() if not SKIP.search(h[2])]
for path, n, _ in hits[first:first + count]:
    src = open(path, encoding='utf-8', errors='replace').read().split('\n')
    print('=== %s:%d' % (path.replace('\\', '/'), n))
    for i in range(max(0, n - 3), min(len(src), n + 3)):
        print('    ' + src[i])
