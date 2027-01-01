# Sixth audit (2027-01-01), item 7, the Menu's half: a Menu is an overlay, so
# its own `visible` does not follow what it is written in; it asks.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

edit(os.path.join(C, 'menu.dil'), [
    ('''    // What it is written in hidden with the menu up -- a page turned under
    // it -- the menu goes too: it stayed, over nothing (controls audit
    // 2027-01-01f). `visible` here is the inherited one.
    readonly property bool dil_shownHost: control.visible
    onDil_shownHostChanged: { if !control.dil_shownHost && control.opened { control.close() } }
''',
     '''    // What it is written in hidden with the menu up -- a page turned under
    // it -- the menu goes too: it stayed, over nothing (controls audit
    // 2027-01-01f). An overlay's own `visible` does not follow what it is
    // written in, so it looks, a few times a second, only while it is up.
    function dil_hostShown() -> bool native {
        return !self.dil_overlay_parent_ || self.dil_overlay_parent_->effective_visible();
    }
    Timer {
        interval: 100
        repeat: true
        running: control.opened
        onTriggered: { if !control.dil_hostShown() { control.close() } }
    }
'''),
])
print('menu.dil edited')
