# Sixth audit (2027-01-01), API: one name for one thing, without taking the
# old name away -- `color` on the boxes that had only `background`,
# `textColor` on a Label, a TextField's fonts and textColor on an
# AutocompleteField, acceptText / rejectText on a FolderDialog, and a
# DelayButton's delay a real as a ToolTip's is.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

WHY = ('    // `color`: the fill by the name a Dialog, a ToolBar and a Drawer have it\n'
       '    // under; `background` follows it until it is written itself (controls\n'
       '    // audit 2027-01-01f: the boxes had one name each for the same thing).\n')
for name, old, default in (
        ('pane.dil', '    property color background: Theme.paneColor\n', 'Theme.paneColor'),
        ('frame.dil', '    property color background: "#00000000"\n', '"#00000000"'),
        ('page.dil', '    property color background: Theme.pageColor\n', 'Theme.pageColor'),
        ('group_box.dil', '    property color  background: "#00000000"\n', '"#00000000"')):
    edit(os.path.join(C, name), [
        (old, WHY + '    property color color: %s\n    property color background: control.color\n' % default),
    ])

edit(os.path.join(C, 'label.dil'), [
    ('    property color color: control.enabled ? control.Material_foreground : Theme.disabledText\n',
     '''    // `textColor`: the ink by the name the buttons, the boxes and the fields
    // have it under; `color` follows it until it is written itself (controls
    // audit 2027-01-01f).
    property color textColor: control.enabled ? control.Material_foreground : Theme.disabledText
    property color color: control.textColor
'''),
])

edit(os.path.join(C, 'autocomplete_field.dil'), [
    ('    property alias color: field.color\n',
     '    property alias color: field.color\n    property alias textColor: field.textColor\n'),
    ('''    property string font.family: ""
    property int    font.weight: 0
    property bool   font.italic: false
''',
     '''    property string font.family: ""
    property int    font.weight: 0
    property bool   font.italic: false
    // The rest of a TextField's font, which it is (controls audit
    // 2027-01-01f: only the three above were handed on).
    property real   font.pixelSize: control.fontSize
    property bool   font.bold: control.font_weight > 500
    property bool   font.strikeout: false
    property bool   font.underline: false
    property string font.capitalization: "MixedCase"
'''),
    ('''        font.family: control.font_family
        font.weight: control.font_weight
        font.italic: control.font_italic
        onTextEdited: {''',
     '''        font.family: control.font_family
        font.weight: control.font_weight
        font.italic: control.font_italic
        font.pixelSize: control.font_pixelSize
        font.bold: control.font_bold
        font.strikeout: control.font_strikeout
        font.underline: control.font_underline
        font.capitalization: control.font_capitalization
        onTextEdited: {'''),
])

edit(os.path.join(C, 'folder_dialog.dil'), [
    ('''    property string acceptLabel: ""
    property string rejectLabel: ""
''',
     '''    // acceptText and rejectText: the same by the names a Dialog has them
    // under; the two above follow them until they are written themselves.
    property string acceptText: ""
    property string rejectText: ""
    property string acceptLabel: control.acceptText
    property string rejectLabel: control.rejectText
'''),
])

edit(os.path.join(C, 'delay_button.dil'), [
    ('    property int  delay: 1000\n',
     '    // (a real, as a ToolTip\'s delay is: it was an int here)\n    property real delay: 1000\n'),
])
print('names edited')
