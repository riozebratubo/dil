# Compiles every ```dil example in docs/dil_controls/ with dilc.
#
#     python tools/docs-guides/dil-controls/check_examples.py            # all of them
#     python tools/docs-guides/dil-controls/check_examples.py 02-buttons  # one chapter
#
# A block's info string may say:
#   fragment          -- a piece of a screen: not compiled
#   style=<name>      -- compile under that style (default: material, and also
#                        under every other style when `allstyles` is given)
#   allstyles         -- compile under all six styles
#   dilc=<args>       -- extra dilc arguments, comma-separated (dilc=--module,audio)
#   with=<file.dil>   -- also pass this file from examples/support/ (a .nav, a helper)
#
# Each block is written to tools/docs-guides/dil-controls/examples/<chapter>-<n>.dil
# (kept, so a failure can be looked at) and compiled into examples/gen/.

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
DOCS = os.path.join(ROOT, 'docs', 'dil_controls')
EX = os.path.join(HERE, 'examples')
DILC = os.path.join(ROOT, 'build', 'dilc', 'bin', 'dilc.exe')
STYLES = ['material', 'simple', 'material2', 'fluent', 'cupertino', 'materialyou']
FENCE = re.compile(r'^```(\S*)(.*)$')


def blocks(path):
    lines = open(path, encoding='utf-8').read().splitlines()
    i = 0
    while i < len(lines):
        m = FENCE.match(lines[i])
        if m and m.group(1) == 'dil':
            info = m.group(2).split()
            start = i + 1
            j = start
            while j < len(lines) and not lines[j].startswith('```'):
                j += 1
            yield start, info, '\n'.join(lines[start:j]) + '\n'
            i = j + 1
        elif m and m.group(1):
            # some other fenced block: skip to its end
            j = i + 1
            while j < len(lines) and not lines[j].startswith('```'):
                j += 1
            i = j + 1
        else:
            i += 1


def main(argv):
    os.makedirs(os.path.join(EX, 'gen'), exist_ok=True)
    want = argv[0] if argv else ''
    total = failed = skipped = 0
    for name in sorted(os.listdir(DOCS)):
        if not name.endswith('.md') or (want and not name.startswith(want)):
            continue
        chapter = name[:-3]
        for n, (line, info, text) in enumerate(blocks(os.path.join(DOCS, name)), 1):
            if 'fragment' in info:
                skipped += 1
                continue
            styles = ['material']
            extra = []
            withs = []
            for tok in info:
                if tok.startswith('style='):
                    styles = [tok[6:]]
                elif tok == 'allstyles':
                    styles = STYLES
                elif tok.startswith('dilc='):
                    extra += tok[5:].split(',')
                elif tok.startswith('with='):
                    withs.append(os.path.join(EX, 'support', tok[5:]))
            src = os.path.join(EX, '%s-%02d.dil' % (chapter, n))
            with open(src, 'w', encoding='utf-8', newline='\n') as f:
                f.write(text)
            for style in styles:
                total += 1
                out = os.path.join(EX, 'gen', '%s-%02d-%s' % (chapter, n, style))
                cmd = [DILC, src] + withs + ['-o', out, '--namespace', 'ui',
                                             '--controls', os.path.join(ROOT, 'dil', 'controls'),
                                             '--style', style] + extra
                r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
                if r.returncode != 0:
                    failed += 1
                    print('FAIL %s.md:%d (block %d, %s)' % (chapter, line, n, style))
                    for l in (r.stdout + r.stderr).strip().splitlines()[:12]:
                        print('     ' + l)
    print('%d compiled, %d failed, %d fragments skipped' % (total, failed, skipped))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
