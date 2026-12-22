# Checks the links in docs/dil_controls/*.md: every relative file exists, every
# #anchor is a heading of the file it points into (GitHub's slug rules), and
# every image exists.
#
#     python tools/docs-guides/dil-controls/check_links.py

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
DOCS = os.path.join(ROOT, 'docs', 'dil_controls')
LINK = re.compile(r'(!?)\[[^\]]*\]\(([^)\s]+)\)')


def slug(heading):
    s = heading.strip().lower()
    s = re.sub(r'[`*_~]', '', s)
    s = re.sub(r'[^\w\- ]', '', s)
    return s.replace(' ', '-')


def anchors(path):
    out = set()
    counts = {}
    in_code = False
    for line in open(path, encoding='utf-8'):
        if line.startswith('```'):
            in_code = not in_code
            continue
        if in_code:
            continue
        m = re.match(r'^(#{1,6})\s+(.*)$', line.rstrip())
        if m:
            base = slug(m.group(2))
            n = counts.get(base, 0)
            counts[base] = n + 1
            out.add(base if n == 0 else '%s-%d' % (base, n))
    return out


def main():
    bad = 0
    cache = {}
    for name in sorted(os.listdir(DOCS)):
        if not name.endswith('.md'):
            continue
        path = os.path.join(DOCS, name)
        in_code = False
        for no, line in enumerate(open(path, encoding='utf-8'), 1):
            if line.startswith('```'):
                in_code = not in_code
                continue
            if in_code:
                continue
            for img, target in LINK.findall(line):
                if re.match(r'^[a-z]+:', target):
                    continue
                file_part, _, anchor = target.partition('#')
                dest = os.path.normpath(os.path.join(DOCS, file_part)) if file_part else path
                if not os.path.exists(dest):
                    print('%s:%d missing %s' % (name, no, target))
                    bad += 1
                    continue
                if anchor and dest.endswith('.md'):
                    if dest not in cache:
                        cache[dest] = anchors(dest)
                    if anchor not in cache[dest]:
                        print('%s:%d no anchor #%s in %s' % (name, no, anchor, os.path.relpath(dest, ROOT)))
                        bad += 1
    print(bad, 'bad links')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
