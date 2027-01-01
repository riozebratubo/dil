# Sixth audit (2027-01-01), items 4, 5 and 6: tracks and field fills that were
# an opaque tone picked against the window and so faded on a dialog's or a
# card's surface; Fluent's disabled dial and its row of segments on white;
# Cupertino's time picker with a face the colour of its dialog.
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls')
STYLES = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']

WHY = ('    // Translucent, not a tone of the window: an opaque one picked against the\n'
       '    // window was 1.05:1 to 1.2:1 on a dialog or a card, where this is what it\n'
       '    // is on the window (controls audit 2027-01-01f).\n')


def theme(style, pairs):
    edit(os.path.join(C, style, 'theme.dil'), pairs)


# -- tracks ---------------------------------------------------------------
theme('material', [
    ('    property color trackColor:           surfaceVariant\n',
     WHY + '    property color trackColor:           Dil.alpha(onSurface, dark ? 0.24 : 0.12)\n'),
    ('    property color timePickerDialColor:          surfaceContainerHighest\n',
     '    property color timePickerDialColor:          Dil.alpha(onSurface, dark ? 0.16 : 0.10)\n'),
    ('    property color timePickerBoxColor:           surfaceContainerHighest\n',
     '    property color timePickerBoxColor:           Dil.alpha(onSurface, dark ? 0.16 : 0.10)\n'),
])
theme('simple', [
    ('    property color trackColor:           surfaceVariant\n',
     WHY + '    property color trackColor:           Dil.alpha(onSurface, dark ? 0.14 : 0.11)\n'),
    ('    property color timePickerDialColor:          surfaceContainerHighest\n',
     '    property color timePickerDialColor:          Dil.alpha(onSurface, dark ? 0.12 : 0.09)\n'),
    ('    property color timePickerBoxColor:           surfaceContainerHighest\n',
     '    property color timePickerBoxColor:           Dil.alpha(onSurface, dark ? 0.12 : 0.09)\n'),
])
theme('materialyou', [
    ('    property color trackColor:           secondaryContainer\n',
     WHY + '    property color trackColor:           Dil.alpha(primary, dark ? 0.30 : 0.20)\n'),
    ('    property color timePickerDialColor:          surfaceContainerHighest\n',
     '    property color timePickerDialColor:          Dil.alpha(onSurface, dark ? 0.16 : 0.10)\n'),
    ('    property color timePickerBoxColor:           surfaceContainerHighest\n',
     '    property color timePickerBoxColor:           Dil.alpha(onSurface, dark ? 0.16 : 0.10)\n'),
])
# Cupertino: the system's fill colours are translucent greys; these are they.
theme('cupertino', [
    ('    property color switchTrackColor:     dark ? "#39393d" : "#e9e9ea"\n',
     WHY + '    property color switchTrackColor:     dark ? "#78788073" : "#78788029"\n'),
    ('    property color trackColor:           dark ? "#39393d" : "#e9e9ea"\n',
     '    property color trackColor:           dark ? "#78788073" : "#78788029"\n'),
    # ...and the time picker's face and boxes, which were the sheet's own
    # colour: the numbers stood on nothing.
    ('    property color timePickerDialColor:          surfaceContainerHighest\n',
     '    property color timePickerDialColor:          trackColor\n'),
    ('    property color timePickerBoxColor:           surfaceContainerHighest\n',
     '    property color timePickerBoxColor:           trackColor\n'),
])

# -- a disabled track of its own, and a row of segments' outline ------------
for style in STYLES:
    p = os.path.join(C, style, 'theme.dil')
    s = open(p, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    m = re.search(r'    property color progressTrackColor:[^\r\n]*' + nl, s)
    assert m, style
    value = 'controlStrongFillDisabled' if style == 'fluent' else 'disabledContainer'
    add = ('    // A Dial\'s and a ProgressBar\'s track, disabled (the style\'s art has a' + nl +
           '    // slider\'s): Fluent\'s disabled container is all but white, and on a white' + nl +
           '    // card the dial had no track (controls audit 2027-01-01f).' + nl +
           '    property color disabledTrackColor:   ' + value + nl)
    s = s[:m.end()] + add + s[m.end():]
    m = re.search(r'    property color segmentColor:[^\r\n]*' + nl, s)
    assert m, style
    outline = 'frameOutline' if style == 'fluent' else '"#00000000"'
    add = ('    // A line round the row, for a style whose row is the colour of a card' + nl +
           '    // (Fluent\'s, white on white; controls audit 2027-01-01f). Clear: none.' + nl +
           '    property color segmentOutline:              ' + outline + nl)
    s = s[:m.end()] + add + s[m.end():]
    open(p, 'w', encoding='utf-8', newline='').write(s)

edit(os.path.join(C, 'common', 'dial_face.dil'), [
    ('    readonly property color track: art.active ? Theme.trackColor : Theme.disabledContainer\n',
     '    readonly property color track: art.active ? Theme.trackColor : Theme.disabledTrackColor\n'),
])
edit(os.path.join(C, 'common', 'progress_track.dil'), [
    ('    readonly property color track: art.active ? Theme.progressTrackColor : Theme.disabledContainer\n',
     '    readonly property color track: art.active ? Theme.progressTrackColor : Theme.disabledTrackColor\n'),
])
edit(os.path.join(C, 'common', 'segment_background.dil'), [
    ('''    color: art.fill
    topLeftRadius:''',
     '''    color: art.fill
    // The whole row's outline, where the style has one (Theme.segmentOutline).
    border.width: !art.chosen && !art.veil && Theme.segmentOutline.a > 0 ? 1 : 0
    border.color: Theme.segmentOutline
    topLeftRadius:'''),
])

# -- Material's filled field ----------------------------------------------
FIELD_WHY = ('''        // The container as a veil of the content colour, not the tone it
        // makes on the window: on a dialog that tone was the dialog's own
        // (1.03:1), and the disabled box darker than the enabled one
        // (controls audit 2027-01-01f). Disabled, M3's 4%.
''')
edit(os.path.join(C, 'material', 'text_field_box.dil'), [
    ('        color: art.active ? Theme.surfaceContainerHighest : Theme.disabledContainer\n',
     FIELD_WHY + '        color: Dil.alpha(Theme.onSurface, !art.active ? 0.04 : Theme.dark ? 0.16 : 0.10)\n'),
])
edit(os.path.join(C, 'materialyou', 'text_field_box.dil'), [
    ('        color: art.active ? Theme.surfaceContainerHighest : Dil.alpha(Theme.onSurface, 0.04)\n',
     FIELD_WHY + '        color: Dil.alpha(Theme.onSurface, !art.active ? 0.04 : Theme.dark ? 0.16 : 0.10)\n'),
])
print('colours edited')
