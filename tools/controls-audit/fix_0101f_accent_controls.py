"""Ninth audit, fix 1 (the controls): `Material.accent` written on a control or
on anything it is written inside is what the control is drawn with.

Each control that shows the accent declares `Material.accent` (so dilc hands
it the nearest one written above it) and `dil_accent`, clear while that is the
Theme's own; it hands `dil_accent` to its style art (fix_0101f_accent_art.py)
or reads it where it read the Theme's accent token.

    python tools/controls-audit/fix_0101f_accent_controls.py [controls dir]
"""
import re
import sys
from pathlib import Path

ROOT = (Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / 'dil' / 'controls') / 'common'

DECL = '''
    // Material.accent: the accent this is drawn with -- `Material.accent`
    // written on it or on anything it is written inside. Left alone it is the
    // Theme's, and the style's own colours for it (controls audit 2027-01-01i:
    // only a BusyIndicator and the text fields took it).
    property color Material.accent: Theme.accent
    // Clear while it is the Theme's: what the style's art is handed.
    readonly property color dil_accent: Dil.colorEqual(control.Material_accent, Theme.accent) ? "#00000000"
                                                                                               : control.Material_accent
'''
FORWARD = '''
    // Material.accent: the picker's, `Material.accent` written on the dialog
    // or on anything it is written inside.
    property color Material.accent: Theme.accent
'''

A = 'control.dil_accent'
INK = '(Dil.luminance(control.dil_accent) > 0.183 ? "#000000" : "#ffffff")'


def load(name):
    p = ROOT / name
    s = open(p, encoding='utf-8', newline='').read()
    return p, s.replace('\r\n', '\n'), '\r\n' in s


def save(p, s, crlf):
    open(p, 'w', encoding='utf-8', newline='').write(s.replace('\n', '\r\n') if crlf else s)


def declare(s, name, text=DECL):
    m = re.search(r'^    id: control\n', s, re.M)
    assert m, name
    return s[:m.end()] + text + s[m.end():]


def swap(s, name, tokens, only=None):
    """Theme.<token> -> (accented ? <expr> : Theme.<token>) on code lines; `only`: a
    line must also hold this text."""
    hits = 0
    out = []
    for line in s.split('\n'):
        if 'Theme.' in line and not line.lstrip().startswith('//') and (only is None or only in line):
            for tok, expr in tokens.items():
                pat = re.compile(r'Theme\.' + tok + r'\b')
                n = len(pat.findall(line.split('//')[0]))
                if n:
                    hits += n
                    line = pat.sub(f'(control.dil_accent.a > 0 ? {expr} : Theme.{tok})', line)
        out.append(line)
    assert hits, (name, list(tokens))
    return '\n'.join(out)


def once(s, name, old, new, count=1):
    assert s.count(old) == count, (name, s.count(old), old[:60])
    return s.replace(old, new)


def run(name, fn):
    p, s, crlf = load(name)
    if 'dil_accent' in s or 'Material.accent: the picker' in s:
        print('already done', name)
        return
    save(p, fn(s, name), crlf)
    print('fixed', name)


# ---- buttons and what is checked ---------------------------------------------

run('button_base.dil', lambda s, n: declare(s, n))
run('button.dil', lambda s, n: swap(s, n, {
    'highlightedButtonColor': A, 'highlightedCheckedButtonColor': A, 'flatHighlightedButtonTextColor': A,
    'highlightedButtonTextColor': INK, 'highlightedCheckedButtonTextColor': INK}))

ART = '            active: control.enabled\n'
for f in ('check_box.dil', 'radio_button.dil'):
    run(f, lambda s, n: once(s, n, ART + '            pressX:', '            active: control.enabled\n'
                             '            accent: control.dil_accent\n            pressX:'))
run('check_delegate.dil', lambda s, n: once(
    s, n, '                focused: false\n                active: control.enabled\n',
    '                focused: false\n                active: control.enabled\n                accent: control.dil_accent\n'))
run('switch.dil', lambda s, n: once(
    s, n, '                active: control.enabled\n                mirrored: control.mirrored\n',
    '                active: control.enabled\n                accent: control.dil_accent\n'
    '                mirrored: control.mirrored\n'))
run('menu_item.dil', lambda s, n: once(
    declare(s, n), n, '            checked: control.checked\n            active: control.enabled\n',
    '            checked: control.checked\n            active: control.enabled\n            accent: control.dil_accent\n', 2))

# ---- sliders, dials, bars ------------------------------------------------------

run('range_base.dil', lambda s, n: declare(s, n))
run('slider.dil', lambda s, n: once(
    s, n, '                tinted: control.tinted\n                tint: control.tint\n',
    '                // Its own `tint`, else the accent written for it (Material.accent).\n'
    '                tinted: control.tinted || control.dil_accent.a > 0\n'
    '                tint: control.tinted ? control.tint : control.dil_accent\n'))
run('range_slider.dil', lambda s, n: once(
    s, n, '                secondFocused: control.second_focused\n                active: control.enabled\n',
    '                secondFocused: control.second_focused\n                active: control.enabled\n'
    '                accent: control.dil_accent\n'))
run('dial.dil', lambda s, n: once(
    s, n, '            focused: control.visualFocus\n            active: control.enabled\n            startAngle:',
    '            focused: control.visualFocus\n            active: control.enabled\n'
    '            accent: control.dil_accent\n            startAngle:'))
run('progress_bar.dil', lambda s, n: once(
    declare(s, n), n, '                tint: control.color\n',
    '                tint: control.color.a > 0 ? control.color : control.dil_accent\n'))

# ---- tabs, segments, dots, navigation -----------------------------------------

run('tab_bar.dil', lambda s, n: swap(declare(s, n), n, {'tabIndicatorColor': A}, 'property color indicatorColor'))
run('tab_button.dil', lambda s, n: once(
    s, n, ': control.checked  ? Theme.tabSelectedTextColor\n',
    ': control.checked  ? (control.dil_accent.a > 0 && Dil.colorEqual(Theme.tabSelectedTextColor, Theme.tabIndicatorColor)\n'
    '                                                  ? control.dil_accent : Theme.tabSelectedTextColor)\n'))
run('segmented_button.dil', lambda s, n: swap(
    swap(declare(s, n), n, {'segmentChosenColor': A}), n, {'checkedButtonTextColor': INK}, 'seg.chosen ? Theme.checkedButtonTextColor'))
run('page_indicator.dil', lambda s, n: swap(declare(s, n), n, {'pageIndicatorCurrentColor': A}, 'property color currentColor'))


def nav(s, n):
    s = swap(s, n, {'navIndicatorColor': 'Dil.alpha(control.dil_accent, 0.24)'})
    for tok in ('navIconSelectedColor', 'navLabelSelectedColor'):
        s = once(s, n, f'control.checked ? Theme.{tok} ',
                 f'control.checked ? (control.dil_accent.a > 0 && Dil.colorEqual(Theme.{tok}, Theme.accent) '
                 f'? control.dil_accent : Theme.{tok}) ')
    return s


run('navigation_item.dil', nav)

# ---- the date and time pickers --------------------------------------------------

DATE = {'datePickerSelectedColor': A, 'datePickerTodayColor': A, 'datePickerOnSelectedColor': INK,
        'datePickerRangeColor': 'Dil.alpha(control.dil_accent, 0.18)'}


def date(s, n):
    s = swap(declare(s, n), n, DATE)
    return once(s, n, '                    mark: control.dil_mark\n',
                '                    mark: control.dil_mark\n                    dil_accent: control.dil_accent\n', 2)


def year(s, n):
    m = re.search(r'^    id: control\n', s, re.M)
    s = s[:m.end()] + ('    // The picker\'s accent when that is not the Theme\'s (DatePicker hands it in).\n'
                       '    property color dil_accent: "#00000000"\n') + s[m.end():]
    return swap(s, n, {k: v for k, v in DATE.items() if k != 'datePickerRangeColor'})


run('date_picker_year.dil', year)
run('date_picker.dil', date)
run('time_picker.dil', lambda s, n: swap(declare(s, n), n, {'timePickerHandColor': A, 'timePickerOnHandColor': INK}))
run('date_picker_dialog.dil', lambda s, n: once(
    declare(s, n, FORWARD), n, '            DatePicker {\n                id: picker\n',
    '            DatePicker {\n                id: picker\n                Material.accent: control.Material_accent\n'))
run('time_picker_dialog.dil', lambda s, n: once(
    declare(s, n, FORWARD), n, '            TimePicker {\n                id: picker\n',
    '            TimePicker {\n                id: picker\n                Material.accent: control.Material_accent\n'))
