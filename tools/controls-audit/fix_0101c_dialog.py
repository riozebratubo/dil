# Sixth audit (2027-01-01), item 1: a Dialog whose content is taller than the
# window scrolls it between the title and the buttons, as the picker dialogs
# already did for themselves.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
C = os.path.join(ROOT, 'dil', 'controls', 'common')

edit(os.path.join(C, 'dialog.dil'), [
    ('''            // contentItem: a plain Item filling the padding. Its children
            // say where they go -- x, y, anchors -- and one child alone sizes it.
            Item {
                id: column
                width: fill
                height: fill
                Layout.fillHeight: true
            }
''',
     '''            // contentItem: a plain Item filling the padding. Its children
            // say where they go -- x, y, anchors -- and one child alone sizes it.
            // In a view that scrolls it once it is taller than the screen
            // leaves between the title and the buttons (a short window, a
            // phone on its side): it ran on under the buttons and out of the
            // card, and what did not fit could not be reached (controls audit
            // 2027-01-01f). A content that fits is not moved by it.
            ScrollView {
                id: contentScroller
                width: fill
                height: Math.min(column.height, control.dil_contentCap)
                Layout.fillHeight: true
                Item {
                    id: column
                    width: fill
                }
            }
''',),
    ('''    readonly property real implicitHeaderHeight: headerHolder.height
    readonly property real implicitFooterHeight: footerHolder.height
''',
     '''    readonly property real implicitHeaderHeight: headerHolder.height
    readonly property real implicitFooterHeight: footerHolder.height
    // The most its content may be tall before it scrolls: what the screen
    // leaves once the margins, the title, the buttons and the paddings are
    // taken (the sum the picker dialogs' own scroll views are sized by).
    readonly property real dil_contentCap: Math.max(48, Screen.height - 2 * Theme.popupMargin
                                                    - control.implicitHeaderHeight - control.implicitFooterHeight
                                                    - control.topPadding - control.bottomPadding)
''',),
])
print('dialog.dil edited')
