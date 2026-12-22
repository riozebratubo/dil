# docs/GRAPHICS.md: checks that every code block in the guide that names a
# sample file in its first line ("// samples/graphicsguide/ui/x.dil") and is not
# marked abridged or "(the parts that changed)" / "(the new parts)" matches that
# file, ignoring the file's own header comment.
#
#   python tools/docs-guides/graphics/check_quotes.py
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[3]
guide = (root / 'docs' / 'GRAPHICS.md').read_text(encoding='utf-8')

bad = 0
for m in re.finditer(r'```(?:dil|cpp)\n(.*?)```', guide, re.S):
    block = m.group(1)
    first = block.split('\n', 1)[0]
    fm = re.match(r'// (samples/graphicsguide/\S+)(.*)', first)
    if not fm or fm.group(2).strip():
        continue                      # not a whole-file quote
    path = root / fm.group(1)
    body = block.split('\n', 1)[1].strip('\n')
    src = path.read_text(encoding='utf-8')
    # The file minus its leading comment block.
    lines = src.split('\n')
    i = 0
    while i < len(lines) and (lines[i].startswith('//') or not lines[i].strip()):
        i += 1
    code = '\n'.join(lines[i:]).strip('\n')
    if body == code:
        print('ok      ', fm.group(1))
    else:
        bad += 1
        print('DIFFERS ', fm.group(1))
        for a, b in zip(body.split('\n'), code.split('\n')):
            if a != b:
                print('   guide:', a)
                print('   file :', b)
                break
sys.exit(1 if bad else 0)
