# v13 stage 6: put the Networking section into dil/README.md.
#
# It goes after "## Using a component" and its subsections -- the two host
# sections stay together -- and before "## Versions and the generated API".
# Idempotent: running it twice replaces the section rather than adding another.

import io
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
README = os.path.join(ROOT, 'dil', 'README.md')
SECTION = os.path.join(ROOT, 'tests', 'net-core', 'readme_networking.md')

ANCHOR = '## Versions and the generated API\n'
START = '## Networking\n'

with io.open(README, encoding='utf-8') as f:
    lines = f.readlines()

with io.open(SECTION, encoding='utf-8') as f:
    section = f.readlines()

# Take an older copy out first.
if START in lines:
    a = lines.index(START)
    b = lines.index(ANCHOR, a)
    del lines[a:b]

if ANCHOR not in lines:
    sys.exit('anchor not found in dil/README.md')

at = lines.index(ANCHOR)
lines[at:at] = section

with io.open(README, 'w', encoding='utf-8', newline='') as f:
    f.writelines(lines)

print('inserted %d lines at %s:%d' % (len(section), 'dil/README.md', at + 1))
