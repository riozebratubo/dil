# Seventh audit's fixes (2027-01-01): a checkable row no taller than a plain
# one (fluent's MenuItem and CheckDelegate were 40 dp beside rows of 36: the
# 20 dp box stood on the text's paddings).
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

C = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil', 'controls', 'common')

edit(os.path.join(C, 'menu_item.dil'), [(
    """    implicitHeight: Math.max(Theme.menuItemHeight,
                             Math.max(lineMeasure.implicitHeight,
                                      Math.max((control.icon_source != "" || control.icon_glyph != "") && control.display != Display.TextOnly
                                               ? control.icon_height : 0,
                                               control.checkable ? control.indicatorHeight : 0))
                             + control.topPadding + control.bottomPadding)
""",
    """    // The check stands in the paddings' room, down to 4 dp over and under
    // it: on the text's whole paddings a checkable row was taller than the
    // rows beside it wherever the box is taller than a line (fluent: 40 dp
    // among rows of 36; controls audit 2027-01-01g).
    implicitHeight: Math.max(Theme.menuItemHeight,
                             Math.max(Math.max(lineMeasure.implicitHeight,
                                               (control.icon_source != "" || control.icon_glyph != "") && control.display != Display.TextOnly
                                               ? control.icon_height : 0)
                                      + control.topPadding + control.bottomPadding,
                                      control.checkable ? control.indicatorHeight + Math.min(8, control.topPadding + control.bottomPadding) : 0))
"""),
])

edit(os.path.join(C, 'check_delegate.dil'), [(
    """        leftPadding: control.leftPadding
        rightPadding: control.rightPadding
        topPadding: control.topPadding
        bottomPadding: control.bottomPadding
        spacing: Theme.indicatorSpacing
        clip: false

        IconLabel {
            alignment: "center"
""",
    """        leftPadding: control.leftPadding
        rightPadding: control.rightPadding
        // A box taller than the line takes what it is taller by from the
        // paddings (down to 4 dp): the row is then as tall as an ItemDelegate
        // beside it (fluent's was 40 dp to its 36; controls audit 2027-01-01g).
        topPadding: Math.max(Math.min(4, control.topPadding), control.topPadding - control.dil_boxOver * 0.5)
        bottomPadding: Math.max(Math.min(4, control.bottomPadding), control.bottomPadding - control.dil_boxOver * 0.5)
        spacing: Theme.indicatorSpacing
        clip: false

        IconLabel {
            alignment: "center"
"""), (
    """    width: fill
    height: content
    minHeight: Theme.touchTarget

    slot background: backgroundHolder
    slot indicator: indicatorHolder
""",
    """    width: fill
    height: content
    minHeight: Theme.touchTarget

    // How much taller the box is than the label's line (or its icon).
    readonly property real dil_boxOver: Math.max(0, Theme.indicatorSize
                                                 - Math.max(lineMeasure.implicitHeight,
                                                            (control.icon_source != "" || control.icon_glyph != "") && control.display != Display.TextOnly
                                                            ? control.icon_height : 0))
    Text {
        id: lineMeasure
        visible: false
        text: "Ag"
        font.pixelSize: control.font_pixelSize
        font.family: control.font_family
    }

    slot background: backgroundHolder
    slot indicator: indicatorHolder
"""),
])
print('ok')
