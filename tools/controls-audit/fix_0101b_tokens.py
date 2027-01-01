# Fifth audit (2027-01-01): Theme.highlightedCheckedButtonTextColor in every
# style -- the label of a button that is highlighted and checked.
import os, re
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls')
VALUE = {'material': 'checkedButtonTextColor'}   # its fill is the checked one's
for style in ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']:
    p = os.path.join(ROOT, style, 'theme.dil')
    s = open(p, encoding='utf-8', newline='').read()
    if 'highlightedCheckedButtonTextColor' in s:
        continue
    m = re.search(r'^( *)property color highlightedCheckedButtonColor:[^\n]*\n', s, re.M)
    assert m, style
    nl = '\r\n' if m.group(0).endswith('\r\n') else '\n'
    ind = m.group(1)
    add = (f'{ind}// ...and its label: what reads on that fill. It was the checked label{nl}'
           f"{ind}// colour whatever the fill, the accent's own ink on the accent in the{nl}"
           f'{ind}// styles whose checked button is not filled (controls audit 2027-01-01).{nl}'
           f'{ind}property color highlightedCheckedButtonTextColor: {VALUE.get(style, "highlightedButtonTextColor")}{nl}')
    s = s[:m.end()] + add + s[m.end():]
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('added', style)
