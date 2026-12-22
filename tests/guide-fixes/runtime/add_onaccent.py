"""Item 11 (fixes 2026-10-19): every style declares `onAccent` (the ink on the
accent), so a control or screen reading it compiles under any style. material
and simple compute it in accent_split.py; the four styles whose accent is
already their primary point it at their own ink. Idempotent."""
import re

INK = {
    'material2':  'primaryHighlightedTextColor',
    'fluent':      'textOnAccent',
    'cupertino':   'onPrimary',
    'materialyou': 'onPrimary',
}

for style, ink in INK.items():
    p = f'dil/controls/{style}/theme.dil'
    s = open(p, encoding='utf-8').read()
    crlf = '\r\n' in s
    s = s.replace('\r\n', '\n')
    if 'property color onAccent:' not in s:
        m = re.search(r'^    property color accent: .*\n', s, re.M)
        s = s[:m.end()] + f'    property color onAccent:        {ink}   // what is written on the accent\n' + s[m.end():]
    if crlf:
        s = s.replace('\n', '\r\n')
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('wrote', p)
