"""Ninth audit, fix 1 (the styles' art): an accent of the control's own.

Every check, radio, switch, range and dial art of every style gets

    property color accent: "#00000000"      (transparent: the style's own)
    readonly property bool  accented
    readonly property color accentInk       (what is drawn on it)

and reads them wherever it read the style's accent token. The control hands
its `Material.accent` in when that is not the Theme's (fix_0101f_accent_controls.py).

    python tools/controls-audit/fix_0101f_accent_art.py [controls dir]
"""
import re
import sys
from pathlib import Path

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / 'dil' / 'controls'

PROPS = '''    // An accent of the control's own -- `Material.accent` written on it or on
    // what it is written in -- drawn in place of the style's, with an ink
    // worked out for what lies on it. Transparent: the style's.
    property color accent: "#00000000"
    readonly property bool  accented: art.accent.a > 0
    readonly property color accentInk: Dil.luminance(art.accent) > 0.3 ? "#000000" : "#ffffff"
'''

KIND = {
    'A':   'art.accent',
    'I':   'art.accentInk',
    'A9':  'Dil.alpha(art.accent, 0.9)',
    'A8':  'Dil.alpha(art.accent, 0.8)',
    'A54': 'Dil.alpha(art.accent, 0.54)',
    'A33': 'Dil.alpha(art.accent, 0.33)',
}

FLUENT = {'accentFill': 'A', 'accentFillSecondary': 'A9', 'accentFillTertiary': 'A8', 'textOnAccent': 'I'}
CHECK = {'checkedIndicatorColor': 'A', 'indicatorTickColor': 'I'}
RANGE = {'trackActiveColor': 'A', 'handleColor': 'A', 'trackColor': 'A33'}

FILES = {
    'simple/check_indicator.dil': CHECK,
    'material/check_indicator.dil': CHECK,
    'material2/check_indicator.dil': CHECK,
    'materialyou/check_indicator.dil': dict(CHECK, primary='A'),
    'fluent/check_indicator.dil': FLUENT,
    'cupertino/check_indicator.dil': CHECK,
    'neu/check_indicator.dil': {'indicatorTickColor': 'A'},

    'simple/radio_indicator.dil': {'checkedIndicatorColor': 'A'},
    'material/radio_indicator.dil': {'checkedIndicatorColor': 'A'},
    'material2/radio_indicator.dil': {'checkedIndicatorColor': 'A'},
    'materialyou/radio_indicator.dil': {'checkedIndicatorColor': 'A', 'primary': 'A'},
    'fluent/radio_indicator.dil': FLUENT,
    'cupertino/radio_indicator.dil': {'checkedIndicatorColor': 'A'},
    'neu/radio_indicator.dil': {'checkedIndicatorColor': 'A'},

    'simple/switch_indicator.dil': {'switchTrackOnColor': 'A', 'switchThumbOnColor': 'I'},
    'material/switch_indicator.dil': {'switchTrackOnColor': 'A', 'switchThumbOnColor': 'I'},
    'material2/switch_indicator.dil': {'switchTrackOnColor': 'A54', 'switchThumbOnColor': 'A'},
    'materialp/switch_indicator.dil': {'switchTrackOnColor': 'A', 'switchThumbOnColor': 'I'},
    'materialyou/switch_indicator.dil': {'switchTrackOnColor': 'A', 'switchThumbOnColor': 'I', 'primary': 'A',
                                         'primaryContainer': 'I', 'switchIconOnColor': 'A'},
    'fluent/switch_indicator.dil': dict(FLUENT, switchThumbOnColor='I'),
    'cupertino/switch_indicator.dil': {'switchTrackOnColor': 'A'},
    'neu/switch_indicator.dil': {'switchTrackOnColor': 'A'},

    'common/range_groove.dil': RANGE,
    'simple/range_groove.dil': RANGE,
    'material/range_groove.dil': RANGE,
    'material2/range_groove.dil': RANGE,
    'materialyou/range_groove.dil': dict(RANGE, trackStopColor='A', onPrimary='I'),
    'fluent/range_groove.dil': dict(FLUENT, trackActiveColor='A', trackColor='A33'),
    'cupertino/range_groove.dil': {'trackActiveColor': 'A', 'trackColor': 'A33'},
    'neu/range_groove.dil': {'trackActiveColor': 'A'},

    'common/dial_face.dil': {'trackActiveColor': 'A'},
    'neu/dial_face.dil': {'trackActiveColor': 'A', 'accent': 'A'},
}

ANCHOR = re.compile(r'^    property bool active: true[^\n]*\n', re.M)


def fix(rel, tokens):
    p = ROOT / rel
    s = open(p, encoding='utf-8', newline='').read()
    crlf = '\r\n' in s
    s = s.replace('\r\n', '\n')
    if 'readonly property bool  accented' in s:
        print('already done', rel)
        return
    m = ANCHOR.search(s)
    assert m, rel
    hits = 0
    out = []
    for line in s.split('\n'):
        code = line.split('//')[0]
        if 'Theme.' in code and not line.lstrip().startswith('//'):
            for tok, kind in tokens.items():
                pat = re.compile(r'Theme\.' + tok + r'\b')
                n = len(pat.findall(code))
                if n:
                    hits += n
                    line = pat.sub(f'(art.accented ? {KIND[kind]} : Theme.{tok})', line)
        out.append(line)
    assert hits, rel
    s = '\n'.join(out)
    m = ANCHOR.search(s)
    s = s[:m.end()] + PROPS + s[m.end():]
    if crlf:
        s = s.replace('\n', '\r\n')
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print(f'{rel}: {hits} reads')


for rel, tokens in FILES.items():
    fix(rel, tokens)
