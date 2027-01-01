# Sixth audit (2027-01-01), API: `opened` the same everywhere -- a property a
# screen may write (or bind), which opens and closes what it is on. Where it
# could be written before (Dialog, Popup, Menu, ComboBox, ToolTip,
# AutocompleteField, ColorPickerPalette) writing it only said opened() with
# nothing shown; on the rest it was read only. And the signals a Dialog has
# on the dialogs built on it, and on a BottomSheet.
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

SYNC = '''    property bool opened: false
    // Written -- `opened: true`, or a binding -- it opens or closes: it used
    // to say opened() with nothing on the screen (controls audit
    // 2027-01-01f). Whether the popup itself is up is the runtime's to say;
    // what would not open (a list with no rows) is put back.
    function dil_isUp() -> bool native { return dil::popup_for(&self).opened(); }
    readonly property bool dil_openedNow: control.opened
    onDil_openedNowChanged: {
        if control.opened != control.dil_isUp() {
            if control.opened { control.open() } else { control.close() }
            if control.opened != control.dil_isUp() { control.opened = control.dil_isUp() }
        }
    }
'''
for name in ('popup.dil', 'dialog.dil', 'menu.dil', 'combo_box.dil', 'autocomplete_field.dil',
             'color_picker_palette.dil', 'tool_tip.dil'):
    edit(os.path.join(C, name), [('    property bool opened: false\n', SYNC)])

# -- the dialogs built on a Dialog ------------------------------------------
WRAP = '''    // Whether it is up; written (or bound), it opens and closes, as a
    // Dialog's does (it was read only here; controls audit 2027-01-01f).
    property bool opened: false
    readonly property bool dil_dlgUp: dlg.opened
    onDil_dlgUpChanged: { control.opened = control.dil_dlgUp }
    onOpenedChanged: {
        if control.opened != dlg.opened {
            if control.opened { control.open() } else { control.close() }
            if control.opened != dlg.opened { control.opened = dlg.opened }
        }
    }
'''
SIGNALS = '''    callback rejected()
    // opened() and closed(), as a Dialog and a MessageDialog say them.
    callback opened()
    callback closed()
'''
for name in ('color_dialog.dil', 'date_picker_dialog.dil', 'time_picker_dialog.dil'):
    edit(os.path.join(C, name), [
        ('    readonly property bool opened: dlg.opened\n', WRAP),
        ('    callback rejected()\n', SIGNALS),
        ('    Dialog {\n        id: dlg\n',
         '    Dialog {\n        id: dlg\n        onOpened: { control.opened() }\n        onClosed: { control.closed() }\n'),
    ])
edit(os.path.join(C, 'message_dialog.dil'), [('    readonly property bool opened: dlg.opened\n', WRAP)])

# -- Drawer -----------------------------------------------------------------
edit(os.path.join(C, 'drawer.dil'), [
    ('    readonly property bool opened: control.dil_shown\n    property bool dil_shown: false\n',
     '''    // Written (or bound), it opens and closes (it was read only; controls
    // audit 2027-01-01f): true while it is not the whole way in starts it in,
    // false while any of it shows starts it out.
    property bool opened: false
    property bool dil_shown: false
    onDil_shownChanged: { control.opened = control.dil_shown }
    onOpenedChanged: {
        if control.opened {
            if !control.dil_shown { control.open() }
        } else if control.dil_shown {
            control.close()
        }
    }
'''),
])

# -- BottomSheet --------------------------------------------------------------
p = os.path.join(C, 'bottom_sheet.dil')
s = open(p, encoding='utf-8', newline='').read()
n = len(re.findall(r'control\.opened(?!\()', s))
s = re.sub(r'control\.opened(?!\()', 'control.dil_up', s)
open(p, 'w', encoding='utf-8', newline='').write(s)
print('bottom_sheet: %d reads of opened now read dil_up' % n)
edit(p, [
    ('    readonly property bool opened: control.sheetHeight > 0.5\n',
     '''    // Whether any of it shows (what the sheet itself goes by).
    readonly property bool dil_up: control.sheetHeight > 0.5
    // The same, for a screen -- which may write it (or bind it): true opens
    // it at its detent, false shuts it (it was read only; controls audit
    // 2027-01-01f).
    property bool opened: false
    onDil_upChanged: { control.opened = control.dil_up }
    onOpenedChanged: {
        if control.opened {
            if !control.dil_up { control.open() }
        } else if control.dil_up {
            control.close()
        }
    }
'''),
    ('    callback opened()\n    callback closed()\n',
     '''    callback opened()
    callback closed()
    // Before open() starts it up and before close() starts it down, as a
    // Drawer's and a Dialog's (a drag that shuts it says closed() alone).
    callback aboutToShow()
    callback aboutToHide()
'''),
    ('    function open() { control.snapTo(control.currentDetent >= 0 ? control.currentDetent : 0) }\n'
     '    function close() { control.snapTo(-1) }\n',
     '''    function open() {
        if !control.dil_up { control.aboutToShow() }
        control.snapTo(control.currentDetent >= 0 ? control.currentDetent : 0)
    }
    function close() {
        if control.dil_up { control.aboutToHide() }
        control.snapTo(-1)
    }
'''),
])
print('opened edited')
