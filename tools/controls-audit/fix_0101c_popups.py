# Sixth audit (2027-01-01), items 7 and 8: a list or a menu that stayed up
# over a control (or a page) that had been hidden or disabled under it, and a
# press that went on under a modal dialog that opened in the middle of it.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

GONE = '''    property bool opened: false
    // Hidden or disabled with its list up -- a page turned under it by a
    // timer, a form greyed while it loads -- the list goes too: it stayed,
    // over nothing, and a disabled box's list took no keys and could only be
    // pressed away (controls audit 2027-01-01f).
    readonly property bool dil_usable: control.visible && control.enabled
    onDil_usableChanged: { if !control.dil_usable && control.opened { control.close() } }
'''
for name in ('combo_box.dil', 'autocomplete_field.dil', 'color_picker_palette.dil'):
    edit(os.path.join(C, name), [('    property bool opened: false\n', GONE)])

edit(os.path.join(C, 'menu.dil'), [
    ('    property bool opened: false\n',
     '''    property bool opened: false
    // What it is written in hidden with the menu up -- a page turned under
    // it -- the menu goes too: it stayed, over nothing (controls audit
    // 2027-01-01f). `visible` here is the inherited one.
    readonly property bool dil_shownHost: control.visible
    onDil_shownHostChanged: { if !control.dil_shownHost && control.opened { control.close() } }
'''),
])

DROP = '''        // A modal one opening in the middle of a press -- a timer's, a reply's
        // -- ends the press: the button under the scrim stayed down and its
        // release still clicked, a slider went on following the finger
        // (controls audit 2027-01-01f). Queued, as a host's own cancel is.
        if (!self.opened() && self.modal())
            dil::input::cancel(c.time, c.session);
        p_.open();
        self.set_opened(true);
'''
for name in ('dialog.dil', 'popup.dil'):
    edit(os.path.join(C, name), [('        p_.open();\n        self.set_opened(true);\n', DROP)])
print('popups edited')
