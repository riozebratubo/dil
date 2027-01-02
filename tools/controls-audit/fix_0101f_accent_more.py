"""Ninth audit, fix 1, after the first pictures: a checked button, a selected
tab's label and a chosen segment's label follow the accent where the style
draws them in it (the token equals Theme.accent), and the art's ink on the
accent is worked out for a graphic (3:1), not for text: a tick stayed white on
a mid-tone accent in every style but turned black on the control's own.

    python tools/controls-audit/fix_0101f_accent_more.py [controls dir]
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from edit_lib2 import edit   # noqa: E402

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / 'dil' / 'controls'
C = ROOT / 'common'
ON = 'control.dil_accent.a > 0'
INK = '(Dil.luminance(control.dil_accent) > 0.183 ? "#000000" : "#ffffff")'

edit(C / 'button.dil', [
    (': Theme.checkedButtonColor)',
     f': ({ON} && Dil.colorEqual(Theme.checkedButtonColor, Theme.accent)\n'
     '                                                                         ? control.dil_accent : Theme.checkedButtonColor))'),
    ('(control.checked ? Theme.flatCheckedButtonTextColor',
     f'(control.checked ? ({ON} && Dil.colorEqual(Theme.flatCheckedButtonTextColor, Theme.accent)\n'
     '                                                  ? control.dil_accent : Theme.flatCheckedButtonTextColor)'),
    (': Theme.checkedButtonTextColor)',
     f': (!({ON}) ? Theme.checkedButtonTextColor\n'
     '                                                                        : Dil.colorEqual(Theme.checkedButtonTextColor, Theme.accent) ? control.dil_accent\n'
     f'                                                                        : Dil.colorEqual(Theme.checkedButtonColor, Theme.accent) ? {INK}\n'
     '                                                                        : Theme.checkedButtonTextColor))'),
])
edit(C / 'tab_button.dil', [
    (f'({ON} && Dil.colorEqual(Theme.tabSelectedTextColor, Theme.tabIndicatorColor)',
     f'({ON} && (Dil.colorEqual(Theme.tabSelectedTextColor, Theme.tabIndicatorColor) ||\n'
     '                                                                                Dil.colorEqual(Theme.tabSelectedTextColor, Theme.accent))'),
])
edit(C / 'segmented_button.dil', [
    (f': seg.chosen ? ({ON} ? {INK} : Theme.checkedButtonTextColor) : Theme.buttonTextColor',
     f': seg.chosen ? (!({ON}) ? Theme.checkedButtonTextColor\n'
     '                                         : Dil.colorEqual(Theme.checkedButtonTextColor, Theme.accent) ? control.dil_accent\n'
     f'                                         : {INK})\n'
     '                         : Theme.buttonTextColor'),
])
n = 0
for p in sorted(ROOT.glob('*/*.dil')):
    s = open(p, encoding='utf-8', newline='').read()
    old = 'readonly property color accentInk: Dil.luminance(art.accent) > 0.3 ? "#000000" : "#ffffff"'
    if old in s:
        open(p, 'w', encoding='utf-8', newline='').write(s.replace(old, 'readonly property color accentInk: Dil.luminance(art.accent) > 0.3 ? "#000000" : "#ffffff"'))
        n += 1
print(n, 'art files')
