# v6 stage 5: the demo's first field was nameField, an id the layouts page
# already has. The card's four fields become textName, textPin, textCode and
# textPass -- in the screen, from the card's comment on, and in stage5_demo.py.
#
#   python tests/runtime-input/stage5_demo_ids.py
import io

from patchlib import ROOT

RENAME = [('nameField', 'textName'), ('pinField', 'textPin'), ('codeField', 'textCode'),
          ('passField', 'textPass')]

p = ROOT + 'ui/main_screen.dil'
s = io.open(p, encoding='utf-8').read()
i = s.index('// Stage 5: text. A tap gives a field focus')
tail = s[i:]
for a, b in RENAME:
    tail = tail.replace(a, b)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s[:i] + tail)
print('patched ui/main_screen.dil')

p = ROOT + 'tests/runtime-input/stage5_demo.py'
s = io.open(p, encoding='utf-8').read()
for a, b in RENAME:
    s = s.replace("id='%s'" % a, "id='%s'" % b).replace('{%s.' % a, '{%s.' % b)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('patched tests/runtime-input/stage5_demo.py')
